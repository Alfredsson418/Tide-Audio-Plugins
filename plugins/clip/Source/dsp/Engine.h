// Tide Clip — the engine: drive, an oversampled clipper with a variable knee, the output, the mix
// and the "clipped" listen.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Header-only, allocation-free after prepare() and independent of JUCE, so it can be tested and
// benchmarked on its own (see tests/DspTests.cpp).
#pragma once

#include "tide_dsp/Constants.h"
#include "tide_dsp/Dynamics.h"
#include "tide_dsp/Halfband.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace tide::dsp
{
inline constexpr int kNumOversampling = 5; // off, 2x, 4x, 8x, 16x: the choice parameter's order
inline constexpr float kMaxDriveDb = 24.0f, kMinCeilingDb = -24.0f, kMaxCeilingDb = 0.0f;

struct EngineParams
{
    float driveDb = 0.0f;
    float ceilingDb = -0.3f;
    float softness = 0.3f;  // 0 hard .. 1 the knee spans the whole way up to the ceiling
    int oversampling = 2;   // 0..4: 1x, 2x, 4x, 8x, 16x
    float outputDb = 0.0f;
    bool match = false;     // turn the output down by the drive, to compare at the same level
    float mix = 1.0f;
    bool listenClipped = false; // hear only what the clipper takes off, at the input's level
    bool hardCeiling = false;   // a last clip at the base rate: not a sample over the ceiling
};

struct EngineMeters
{
    float clipDb = 0.0f;  // the most the peaks were brought down in this block, >= 0
    float inPeak = 0.0f;  // driven, before the clipper (linear)
    float outPeak = 0.0f; // the plug-in's output (linear)
};

/** Gets the waveform display's data: one call per kChunkMs, both peaks linear, in step. */
struct ChunkSink
{
    virtual ~ChunkSink() = default;
    virtual void pushChunk (float drivenPeak, float clippedPeak) noexcept = 0;
};

/** The clipper's curve, for a level relative to the ceiling: straight up to 1 - k, then a
    quadratic knee that meets the ceiling at 1 + k with a flat tangent, then flat. k = 0 is a hard
    clip; the knee is smooth (no corner) for any k > 0, which keeps the upper harmonics down. */
inline float clipCurve (float x, float k) noexcept
{
    const float a = std::abs (x);
    if (a <= 1.0f - k)
        return x;
    const float d = a - (1.0f - k);
    const float y = a >= 1.0f + k ? 1.0f : a - d * d / (4.0f * k);
    return x < 0.0f ? -y : y;
}

inline constexpr int kMaxStages = kNumOversampling - 1; // 16x

/** The half-band of each stage, the first (at the base rate) the longest: later stages only have
    to keep out images an octave or more away. Lengths are such that every round trip is a whole
    number of base-rate samples. */
inline constexpr int kStageTaps[kMaxStages] = { 95, 33, 17, 17 };
inline constexpr double kStageBeta[kMaxStages] = { 9.0, 8.0, 7.0, 7.0 };

/** Latency of a chain of `stages` 2x stages, in base-rate samples. */
constexpr int chainLatency (int stages) noexcept
{
    int total = 0;
    for (int s = 0; s < stages; ++s)
        total += ((kStageTaps[s] - 1) / 2) >> s; // the stage's centre, at its lower rate
    return total;
}

class Engine
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr double kChunkMs = 5.0; // one waveform column

    /** Every choice is padded to the longest, so the latency never changes with the setting. */
    static constexpr int kLatency = chainLatency (kMaxStages);

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        for (int s = 0; s < kMaxStages; ++s)
        {
            const auto h = halfband (kStageTaps[s], kStageBeta[s]);
            for (auto& chain : chains)
                for (auto& ch : chain.channels)
                    ch.stages[(size_t) s].prepare (h);
        }
        for (auto& chain : chains)
            for (auto& ch : chain.channels)
                ch.pad.prepare (kLatency);
        for (auto& d : dryLine)
            d.prepare (kLatency);
        for (auto& d : drivenLine)
            d.prepare (kLatency);

        for (auto* s : { &drive, &ceiling, &output, &mixSmooth })
            s->prepare (sr, 20.0);
        listen.prepare (sr, 20.0);
        fadeLength = std::max (1, (int) std::lround (0.02 * sr));
        softCoeff = timeConstantCoeff (20.0, sr);
        chunkLength = std::max (1, (int) std::lround (kChunkMs * 0.001 * sr));
        reset();
    }

    void reset() noexcept
    {
        for (auto& chain : chains)
            resetChain (chain);
        for (auto& d : dryLine)
            d.clear();
        for (auto& d : drivenLine)
            d.clear();
        audible = std::clamp (params.oversampling, 0, kNumOversampling - 1);
        incoming = -1;
        fadeRemaining = primeRemaining = 0;
        drive.snap (dbToGain (params.driveDb));
        ceiling.snap (dbToGain (params.ceilingDb));
        output.snap (outputGain());
        mixSmooth.snap (params.mix);
        listen.snap (params.listenClipped ? 1.0f : 0.0f);
        knee = std::clamp (params.softness, 0.0f, 1.0f);
        chunkCount = 0;
        chunkIn = chunkOut = 0.0f;
    }

    void setParams (const EngineParams& p) noexcept { params = p; }
    int getLatencySamples() const noexcept { return kLatency; }
    double getSampleRate() const noexcept { return sr; }

    /** In place. */
    void process (float* const* channels, int numChannels, int numSamples, EngineMeters& meters,
                  ChunkSink* sink = nullptr) noexcept
    {
        numChannels = std::min (numChannels, kMaxChannels);
        drive.setTarget (dbToGain (params.driveDb));
        ceiling.setTarget (dbToGain (std::clamp (params.ceilingDb, kMinCeilingDb, kMaxCeilingDb)));
        output.setTarget (outputGain());
        mixSmooth.setTarget (std::clamp (params.mix, 0.0f, 1.0f));
        listen.setTarget (params.listenClipped ? 1.0f : 0.0f);
        const float kneeTarget = std::clamp (params.softness, 0.0f, 1.0f);

        // A new oversampling choice runs unheard until its filters are full, then fades in over
        // the one it replaces. Both are padded to the same latency: they line up sample for sample.
        const int wanted = std::clamp (params.oversampling, 0, kNumOversampling - 1);
        if (wanted == audible)
            incoming = -1;
        else if (wanted != incoming)
        {
            incoming = wanted;
            resetChain (chains[(size_t) incoming]);
            primeRemaining = 2 * kLatency + 16;
            fadeRemaining = fadeLength;
        }
        const bool hard = params.hardCeiling;

        float maxIn = 0.0f, maxClipped = 0.0f, maxOut = 0.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            const float g = drive.next();
            const float c = ceiling.next();
            const float out = output.next();
            const float wet = mixSmooth.next();
            const float l = listen.next();
            knee = kneeTarget + softCoeff * (knee - kneeTarget);
            float fade = 0.0f; // weight of the incoming chain
            if (incoming >= 0)
            {
                if (primeRemaining > 0)
                    --primeRemaining;
                else
                    fade = 1.0f - (float) --fadeRemaining / (float) fadeLength;
            }
            const float mix = wet + l * (1.0f - wet); // listening to the clipped part is all wet

            float sampleIn = 0.0f, sampleClipped = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float x = channels[ch][i];
                const float driven = x * g;
                float clipped = run (chains[(size_t) audible].channels[(size_t) ch], audible, driven, c);
                if (incoming >= 0)
                {
                    const float next = run (chains[(size_t) incoming].channels[(size_t) ch], incoming, driven, c);
                    clipped += fade * (next - clipped);
                }
                // The filters on the way down ring past the ceiling (up to about 2 dB, driven hard).
                // A last clip at the base rate stops that, but aliases again: the user's choice.
                if (hard)
                    clipped = std::clamp (clipped, -c, c);

                const float drivenLate = drivenLine[(size_t) ch].process (driven, kLatency);
                const float dryLate = dryLine[(size_t) ch].process (x, kLatency);
                // What was taken off, at the input's level (before the drive): with the clipped
                // signal taken back down by the drive, it adds up to the dry input again.
                const float delta = (drivenLate - clipped) / g;
                const float y = out * clipped + l * (delta - out * clipped);
                channels[ch][i] = dryLate + mix * (y - dryLate);

                sampleIn = std::max (sampleIn, std::abs (drivenLate));
                sampleClipped = std::max (sampleClipped, std::abs (clipped));
                maxOut = std::max (maxOut, std::abs (channels[ch][i]));
            }
            maxIn = std::max (maxIn, sampleIn);
            maxClipped = std::max (maxClipped, sampleClipped);
            if (incoming >= 0 && primeRemaining == 0 && fadeRemaining == 0)
            {
                audible = incoming;
                incoming = -1;
            }

            chunkIn = std::max (chunkIn, sampleIn);
            chunkOut = std::max (chunkOut, sampleClipped);
            if (++chunkCount >= chunkLength)
            {
                if (sink != nullptr)
                    sink->pushChunk (chunkIn, chunkOut);
                chunkCount = 0;
                chunkIn = chunkOut = 0.0f;
            }
        }

        meters.inPeak = maxIn;
        meters.outPeak = maxOut;
        meters.clipDb = maxIn > 1.0e-6f && maxClipped > 1.0e-9f ? std::max (0.0f, 20.0f * std::log10 (maxIn / maxClipped)) : 0.0f;
    }

private:
    struct Channel
    {
        std::array<HalfbandStage, kMaxStages> stages;
        DelayLine pad;
    };
    struct Chain
    {
        std::array<Channel, kMaxChannels> channels;
    };

    float outputGain() const noexcept { return dbToGain (params.outputDb - (params.match ? params.driveDb : 0.0f)); }

    static void resetChain (Chain& chain) noexcept
    {
        for (auto& ch : chain.channels)
        {
            for (auto& s : ch.stages)
                s.reset();
            ch.pad.clear();
        }
    }

    /** One base-rate sample through a chain of `stages` 2x stages: up, the curve at the top rate,
        down, then the padding to kLatency. Each stage takes its samples oldest first. */
    inline float run (Channel& ch, int stages, float x, float c) noexcept
    {
        float a[1 << kMaxStages], b[1 << kMaxStages];
        float* src = a;
        float* dst = b;
        src[0] = x;
        int n = 1;
        for (int s = 0; s < stages; ++s)
        {
            for (int j = 0; j < n; ++j)
                ch.stages[(size_t) s].up (src[j], dst[2 * j], dst[2 * j + 1]);
            std::swap (src, dst);
            n *= 2;
        }
        const float inv = 1.0f / c;
        for (int j = 0; j < n; ++j)
            src[j] = c * clipCurve (src[j] * inv, knee);
        for (int s = stages - 1; s >= 0; --s)
        {
            n /= 2;
            for (int j = 0; j < n; ++j)
                dst[j] = ch.stages[(size_t) s].down2 (src[2 * j], src[2 * j + 1]);
            std::swap (src, dst);
        }
        return ch.pad.process (src[0], kLatency - chainLatency (stages));
    }

    double sr = 48000.0;
    EngineParams params;
    std::array<Chain, kNumOversampling> chains;
    std::array<DelayLine, kMaxChannels> dryLine, drivenLine;
    int audible = 2, incoming = -1, fadeRemaining = 0, primeRemaining = 0, fadeLength = 1;
    LinearSmoother drive, ceiling, output, mixSmooth, listen;
    float knee = 0.3f, softCoeff = 0.0f;
    int chunkLength = 1, chunkCount = 0;
    float chunkIn = 0.0f, chunkOut = 0.0f;
};

} // namespace tide::dsp
