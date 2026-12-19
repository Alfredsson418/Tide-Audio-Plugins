// Tide Press — the complete audio engine, independent of JUCE.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Signal flow, per channel:
//
//   main in ──► delay (max lookahead) ──► LR split @ low edge ──► low ──► allpass(high edge) ──┐
//                                                    └─► upper ─► LR split @ high edge ─► mid ─×gain─┼─► out
//                                                                                   └─► high ───────┘
//   sidechain (external or main) ──► delay (max − lookahead) ──► HPF/LPF ──► peak/RMS ──► link ──►
//   gain computer ──► attack/release ──► gain on the mid band only
//
// With the gain at unity the three bands sum to AP_high(AP_low(x)): an allpass, so
// the uncompressed parts of the spectrum come back with a flat magnitude response.
//
// Real-time safety: prepare() is the only function that allocates. process() and
// processBypassed() do no allocation, locking or I/O, and their cost does not
// depend on the parameter values.
#pragma once

#include "tide_dsp/Dynamics.h"
#include "tide_dsp/Filters.h"

#include <array>
#include <cmath>

namespace tide::dsp
{
struct EngineParams
{
    float thresholdDb = -20.0f;
    float ratio = 4.0f;
    float kneeDb = 6.0f;
    float attackMs = 10.0f;
    float releaseMs = 150.0f;
    float makeupDb = 0.0f;
    float lookaheadMs = 0.0f;
    float mix = 1.0f;  // 0..1
    float link = 1.0f; // 0..1
    bool rms = false;
    bool external = false;

    bool lowEdgeOn = true, highEdgeOn = true;
    float lowEdgeHz = 100.0f, highEdgeHz = 1000.0f;
    int lowSlope = 1, highSlope = 1; // 0: 12, 1: 24, 2: 48 dB/oct

    bool scHpfOn = false, scLpfOn = false;
    float scHpfHz = 40.0f, scLpfHz = 200.0f;

    bool listen = false;
};

struct EngineMeters
{
    float maxGainReductionDb = 0.0f; // positive number of dB, largest in the block
    float maxSidechainDb = -120.0f;  // detector input peak after the SC filters
};

/** Receives mono analysis signals in chunks of at most Engine::kSubBlock samples: the output, the
    key as the detector hears it (after the side-chain filters), and the key before those filters. */
class AnalyzerSink
{
public:
    virtual ~AnalyzerSink() = default;
    virtual void pushAnalysis (const float* output, const float* sidechain, const float* sidechainUnfiltered, int numSamples) noexcept = 0;
};

class Engine
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr int kSubBlock = 32;
    static constexpr float kMaxLookaheadMs = 10.0f;
    /** A switched-off edge glides here instead of disappearing, so toggling it never clicks. */
    static constexpr float kLowEdgeOffHz = 10.0f;
    static constexpr float kHighEdgeOffFraction = 0.45f; // of the sample rate
    static constexpr float kRmsWindowMs = 10.0f;
    static constexpr float kFrequencyGlideMs = 20.0f;

    /** Allocates. Call from prepareToPlay(), never from the audio thread. */
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        maxLookahead = (int) std::ceil (kMaxLookaheadMs * 0.001 * sr);
        for (auto& ch : chans)
        {
            ch.mainDelay.prepare (maxLookahead);
            ch.scDelay.prepare (maxLookahead);
        }
        freqGlide = 1.0f - timeConstantCoeff (kFrequencyGlideMs, sr, kSubBlock);
        rmsCoeff = timeConstantCoeff (kRmsWindowMs, sr);
        makeup.prepare (sr, 20.0);
        mix.prepare (sr, 20.0);
        reset();
    }

    void reset() noexcept
    {
        for (auto& ch : chans)
        {
            ch.mainDelay.clear();
            ch.scDelay.clear();
            ch.lowXover.reset();
            ch.highXover.reset();
            ch.hpf.reset();
            ch.lpf.reset();
            ch.gain.state = 0.0f;
            ch.power = 0.0f;
        }
        snapOnNextBlock = true;
    }

    /** Latency is constant (the maximum lookahead) so lookahead itself can be automated freely. */
    int getLatencySamples() const noexcept { return maxLookahead; }
    double getSampleRate() const noexcept { return sr; }

    void setParams (const EngineParams& p) noexcept { params = p; }

    /** main: numMainChannels (1 or 2) channels, processed in place.
        sidechain: numSidechain (0..2) channels, may be null when numSidechain is 0. */
    void process (float* const* main, int numMainChannels, const float* const* sidechain, int numSidechain,
                  int numSamples, EngineMeters& meters, AnalyzerSink* analyzer) noexcept
    {
        numMain = std::clamp (numMainChannels, 1, kMaxChannels);
        const bool useExternal = params.external && numSidechain > 0 && sidechain != nullptr;
        updateBlockParams();

        float grMax = 0.0f, scPeak = 0.0f;
        float outTap[kSubBlock], scTap[kSubBlock], scRawTap[kSubBlock];

        for (int start = 0; start < numSamples; start += kSubBlock)
        {
            const int len = std::min (kSubBlock, numSamples - start);
            updateFilters();

            for (int i = 0; i < len; ++i)
            {
                const int n = start + i;
                float scSig[kMaxChannels], level[kMaxChannels];
                float scRawSum = 0.0f;

                // 1. Sidechain: pick the source, apply the lookahead offset, filter, detect.
                for (int c = 0; c < numMain; ++c)
                {
                    float s;
                    if (! useExternal)
                        s = main[c][n];
                    else if (numSidechain >= numMain)
                        s = sidechain[c][n];
                    else if (numSidechain == 1)
                        s = sidechain[0][n];
                    else
                        s = 0.5f * (sidechain[0][n] + sidechain[1][n]);

                    auto& ch = chans[(size_t) c];
                    s = ch.scDelay.process (s, scDelaySamples);
                    scRawSum += s;
                    s = ch.lpf.process (ch.hpf.process (s));
                    scSig[c] = s;

                    const float sq = s * s;
                    ch.power = params.rms ? sq + rmsCoeff * (ch.power - sq) : sq;
                    level[c] = ch.power;
                }

                // 2. Stereo link (in the power domain), gain computer, ballistics.
                float linked = level[0];
                if (numMain == 2)
                    linked = std::max (level[0], level[1]);

                float outSum = 0.0f, scSum = 0.0f;
                const float makeupGain = makeup.next();
                const float wet = mix.next();

                for (int c = 0; c < numMain; ++c)
                {
                    auto& ch = chans[(size_t) c];
                    const float p = level[c] + params.link * (linked - level[c]);
                    const float targetDb = computer.gainDb (powerToDb (p));
                    const float gDb = ch.gain.process (targetDb);
                    grMax = std::max (grMax, -gDb);

                    const float bandGain = 1.0f + wet * (dbToGain (gDb) * makeupGain - 1.0f);

                    // 3. Main path: delay, three-way split, gain on the mid band, sum.
                    const float x = ch.mainDelay.process (main[c][n], maxLookahead);
                    float low, upper, mid, high;
                    ch.lowXover.split (x, low, upper);
                    ch.highXover.split (upper, mid, high);
                    low = ch.highXover.allpass (low);

                    const float y = low + mid * bandGain + high;
                    main[c][n] = params.listen ? scSig[c] : y;

                    outSum += main[c][n];
                    scSum += scSig[c];
                    scPeak = std::max (scPeak, std::abs (scSig[c]));
                }

                outTap[i] = outSum;
                scTap[i] = scSum;
                scRawTap[i] = scRawSum;
            }

            if (analyzer != nullptr)
                analyzer->pushAnalysis (outTap, scTap, scRawTap, len);
        }

        meters.maxGainReductionDb = grMax;
        meters.maxSidechainDb = 20.0f * std::log10 (scPeak + 1.0e-6f);
    }

    /** Keeps the latency (and the delay lines) consistent while the host bypasses us. */
    void processBypassed (float* const* main, int numMainChannels, int numSamples) noexcept
    {
        numMainChannels = std::clamp (numMainChannels, 1, kMaxChannels);
        for (int c = 0; c < numMainChannels; ++c)
            for (int n = 0; n < numSamples; ++n)
                main[c][n] = chans[(size_t) c].mainDelay.process (main[c][n], maxLookahead);
    }

private:
    struct Channel
    {
        DelayLine mainDelay, scDelay;
        LinkwitzRiley lowXover, highXover;
        Butterworth4<FilterMode::highpass> hpf;
        Butterworth4<FilterMode::lowpass> lpf;
        GainSmoother gain;
        float power = 0.0f;
    };

    // Frequencies glide in log2(Hz) so automation and edge toggles stay smooth.
    struct Glide
    {
        float current = 0.0f, target = 0.0f;
        void step (float amount, bool snap) noexcept { current = snap ? target : current + amount * (target - current); }
        float hz() const noexcept { return std::exp2 (current); }
    };

    void updateBlockParams() noexcept
    {
        computer.set (params.thresholdDb, params.ratio, params.kneeDb);
        for (auto& ch : chans)
        {
            ch.gain.setTimes (params.attackMs, params.releaseMs, sr);
            ch.lowXover.setSlope (params.lowSlope);
            ch.highXover.setSlope (params.highSlope);
        }

        const float la = std::clamp (params.lookaheadMs, 0.0f, kMaxLookaheadMs);
        scDelaySamples = std::clamp (maxLookahead - (int) std::lround (la * 0.001 * sr), 0, maxLookahead);

        const float highOff = kHighEdgeOffFraction * (float) sr;
        lowEdge.target = std::log2 (params.lowEdgeOn ? std::clamp (params.lowEdgeHz, 10.0f, highOff) : kLowEdgeOffHz);
        highEdge.target = std::log2 (params.highEdgeOn ? std::clamp (params.highEdgeHz, 10.0f, highOff) : highOff);
        hpfEdge.target = std::log2 (params.scHpfOn ? std::clamp (params.scHpfHz, 10.0f, highOff) : kLowEdgeOffHz);
        lpfEdge.target = std::log2 (params.scLpfOn ? std::clamp (params.scLpfHz, 10.0f, highOff) : highOff);

        const float makeupGain = dbToGain (params.makeupDb);
        const float wet = std::clamp (params.mix, 0.0f, 1.0f);
        if (snapOnNextBlock)
        {
            makeup.snap (makeupGain);
            mix.snap (wet);
        }
        else
        {
            makeup.setTarget (makeupGain);
            mix.setTarget (wet);
        }
    }

    void updateFilters() noexcept
    {
        const bool snap = snapOnNextBlock;
        snapOnNextBlock = false;
        lowEdge.step (freqGlide, snap);
        highEdge.step (freqGlide, snap);
        hpfEdge.step (freqGlide, snap);
        lpfEdge.step (freqGlide, snap);

        const float gLow = prewarp (lowEdge.hz(), sr);
        const float gHigh = prewarp (highEdge.hz(), sr);
        const float gHpf = prewarp (hpfEdge.hz(), sr);
        const float gLpf = prewarp (lpfEdge.hz(), sr);
        for (int c = 0; c < numMain; ++c)
        {
            auto& ch = chans[(size_t) c];
            ch.lowXover.setCutoff (gLow);
            ch.highXover.setCutoff (gHigh);
            ch.hpf.setCutoff (gHpf);
            ch.lpf.setCutoff (gLpf);
        }
    }

    EngineParams params;
    std::array<Channel, kMaxChannels> chans;
    GainComputer computer;
    LinearSmoother makeup, mix;
    Glide lowEdge, highEdge, hpfEdge, lpfEdge;

    double sr = 48000.0;
    int maxLookahead = 0, scDelaySamples = 0, numMain = 2;
    float freqGlide = 0.1f, rmsCoeff = 0.0f;
    bool snapOnNextBlock = true;
};

} // namespace tide::dsp
