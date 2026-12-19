// Tide Carve — the audio engine: makes room in a track for a key track (the side chain).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Signal flow:
//
//   side chain ──► mono ──► 30 band passes (third-octave centres, 24 dB/oct skirts) ──► RMS ──► dB ──┐
//   main in ──► mono ──► the same 30 band passes ──► RMS ──► dB (the track, before any cut) ──────────┤
//     cut wanted per band, at most Depth, inside the frequency range:                                │
//       Key mode:    level of the key − threshold                                                   ◄┘
//       Unmask mode: track − key + margin (as much as the track covers the key), where the key is over the threshold
//     ──► attack/release ──► bell gains that add up to those cuts ──┐
//   main in ──► 30 matched bells in series (one gain per band, both channels) ──► output gain ──► out
//
// The track is measured before the bells: measured after them, an Unmask cut would lower the level
// that asked for it, let go, and never settle.
//
// The bells overlap, so a cut in one band also cuts its neighbours a little. prepare() works out
// how much (the overlap matrix) and its inverse; each sub-block the wanted cuts go through the
// inverse, so the cascade's response at each band's centre is the cut that band asked for. A
// result that would boost is clipped to 0 dB: Carve only ever cuts.
//
// No latency. prepare() is the only function that allocates (and this engine allocates nothing at
// all: every buffer is a fixed array). process() takes no locks and does no I/O.
#pragma once

#include "tide_dsp/Dynamics.h"
#include "tide_dsp/EqDesign.h"

#include <algorithm>
#include <array>
#include <cmath>

// Exact float comparisons here ask "has this changed at all?", not "is it close?".
#if defined(__clang__)
 #pragma clang diagnostic push
 #pragma clang diagnostic ignored "-Wfloat-equal"
#endif

namespace tide::dsp
{
inline constexpr int kNumBands = 30;

/** How a band's cut is worked out. Stored by index in sessions: append only. */
enum class Mode
{
    key,    // by how far the key is over the threshold, whatever the track has there
    unmask, // by how much the track covers the key there, plus the margin
};

struct EngineParams
{
    Mode mode = Mode::key;
    float marginDb = 3.0f;      // Unmask: how far the key should end up over the track in each band
    float thresholdDb = -36.0f; // key level per band, dB RMS, above which the track is cut
    float depthDb = 6.0f;       // the deepest cut in any band
    float attackMs = 10.0f, releaseMs = 150.0f;
    float lowHz = 80.0f, highHz = 12000.0f; // only bands inside this range are cut
    float outputDb = 0.0f;
};

struct EngineMeters
{
    std::array<float, kNumBands> keyDb {};   // the loudest key level in each band, dB RMS
    std::array<float, kNumBands> trackDb {}; // the loudest track level in each band before the cut, dB RMS
    std::array<float, kNumBands> cutDb {}; // each band's cut at the end of the block, dB (<= 0)
    float maxCutDb = 0.0f;                 // the deepest of those, dB (<= 0)
    float maxKeyDb = -120.0f;              // the side chain's peak, dB
};

class Engine
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr int kSubBlock = 32; // bell gains are recomputed this often, coefficients interpolated between
    static constexpr double kBellQ = 3.0;
    static constexpr double kMinRmsMs = 10.0; // the detector's RMS window, and at least two periods of the band
    static constexpr float kKneeDb = 6.0f;
    static constexpr float kMaxDepthDb = 24.0f;
    static constexpr float kMinMarginDb = -6.0f, kMaxMarginDb = 12.0f;
    static constexpr double kMaxBandRatio = 0.45; // bands above this fraction of the sample rate are left out
    static constexpr double kRangeTaperOctaves = 1.0 / 3.0; // bands fade in and out of the range over this
    static constexpr double kOutputGlideMs = 20.0;
    static constexpr double kSilentCutDb = 0.01;

    /** Centre frequency of band k: third octaves from 25 Hz to 20 kHz, on 1 kHz. */
    static double bandHz (int k) noexcept { return 1000.0 * std::exp2 ((k - 16) / 3.0); }

    /** How much of band k the frequency range lets through, 0..1, with a third-octave taper. */
    static double rangeWeight (int k, double lowHz, double highHz) noexcept
    {
        const double f = bandHz (k);
        auto ramp = [] (double octaves) { return std::clamp (octaves / kRangeTaperOctaves + 0.5, 0.0, 1.0); };
        return ramp (std::log2 (f / std::max (1.0, lowHz))) * ramp (std::log2 (std::max (1.0, highHz) / f));
    }

    /** The matched bell for band k at `gainDb`. The display uses it too. */
    static Coeffs bell (int k, double gainDb, double sampleRate) noexcept
    {
        const auto proto = makePrototype (FilterType::bell, gainDb, kBellQ, 0);
        return designMatchedSection (proto.sections[0], bandHz (k), sampleRate);
    }

    void prepare (double newSampleRate)
    {
        sampleRate = newSampleRate;
        numActive = 0;
        while (numActive < kNumBands && bandHz (numActive) < kMaxBandRatio * sampleRate)
            ++numActive;

        for (int k = 0; k < numActive; ++k)
        {
            auto& d = detectors[(size_t) k];
            d.g = std::tan (kPi * bandHz (k) / sampleRate);
            d.k = 1.0 / kBellQ;
            d.a = 1.0 / (1.0 + d.g * (d.g + d.k));
            d.rmsCoeff = timeConstantCoeff (std::max (kMinRmsMs, 2000.0 / bandHz (k)), sampleRate);
            trackDetectors[(size_t) k] = d;
        }
        buildOverlapInverse();
        outputGlide = (float) (1.0 - std::exp (-1.0 / (kOutputGlideMs * 0.001 * sampleRate)));
        reset();
    }

    void reset() noexcept
    {
        for (auto& d : detectors)
            d.ic = {}, d.power = 0.0f;
        for (auto& d : trackDetectors)
            d.ic = {}, d.power = 0.0f;
        for (auto& s : smoothers)
            s.state = 0.0f;
        for (auto& b : bells)
            b = {};
        gains = {};
        outputGain = dbToGain (params.outputDb);
    }

    void setParams (const EngineParams& p) noexcept { params = p; }
    int getLatencySamples() const noexcept { return 0; }
    double getSampleRate() const noexcept { return sampleRate; }

    /** The gain each bell has now, dB: the display draws the cascade from these. */
    const std::array<double, kNumBands>& getBellGainsDb() const noexcept { return gains; }
    int getNumActiveBands() const noexcept { return numActive; }

    /** main: numMain (1 or 2) channels, processed in place. sidechain: numSidechain (0..2)
        channels, the key; may be null when numSidechain is 0 (then nothing is cut). */
    void process (float* const* main, int numMain, const float* const* sidechain, int numSidechain,
                  int numSamples, EngineMeters& meters) noexcept
    {
        numMain = std::clamp (numMain, 1, kMaxChannels);
        if (sidechain == nullptr)
            numSidechain = 0;

        computer.set (params.thresholdDb, 1.0e6f, kKneeDb); // one dB of cut per dB over the threshold
        const float depth = std::clamp (params.depthDb, 0.0f, kMaxDepthDb);
        const bool unmask = params.mode == Mode::unmask;
        const float margin = std::clamp (params.marginDb, kMinMarginDb, kMaxMarginDb);
        for (int k = 0; k < numActive; ++k)
        {
            smoothers[(size_t) k].setTimes (params.attackMs, params.releaseMs, sampleRate);
            weights[(size_t) k] = (float) rangeWeight (k, params.lowHz, params.highHz);
        }
        const float outputTarget = dbToGain (params.outputDb);

        meters.keyDb.fill (-120.0f);
        meters.trackDb.fill (-120.0f);
        float keyPeak = 0.0f;

        for (int start = 0; start < numSamples; start += kSubBlock)
        {
            const int m = std::min (kSubBlock, numSamples - start);

            // 1. The key: each band's level, and the cut it asks for, smoothed.
            std::array<float, kNumBands> loudest {}, loudestTrack {};
            for (int i = start; i < start + m; ++i)
            {
                // The track as it comes in: the bells run on this sub-block only after this loop.
                const float track = numMain == 1 ? main[0][i] : 0.5f * (main[0][i] + main[1][i]);
                float key = 0.0f;
                if (numSidechain == 1)
                    key = sidechain[0][i];
                else if (numSidechain > 1)
                    key = 0.5f * (sidechain[0][i] + sidechain[1][i]);
                keyPeak = std::max (keyPeak, std::abs (key));

                for (int k = 0; k < numActive; ++k)
                {
                    auto& d = detectors[(size_t) k];
                    const float y = (float) d.bandPass (key);
                    d.power = y * y + d.rmsCoeff * (d.power - y * y);
                    loudest[(size_t) k] = std::max (loudest[(size_t) k], d.power);
                    auto& t = trackDetectors[(size_t) k];
                    const float yt = (float) t.bandPass (track);
                    t.power = yt * yt + t.rmsCoeff * (t.power - yt * yt);
                    loudestTrack[(size_t) k] = std::max (loudestTrack[(size_t) k], t.power);

                    const float keyDb = powerToDb (d.power);
                    float wanted = 0.0f;
                    if (unmask)
                    {
                        // Opens over the same knee as Key mode's threshold, so the key must be there at all.
                        const float gate = std::clamp ((keyDb - params.thresholdDb) / kKneeDb + 0.5f, 0.0f, 1.0f);
                        const float covered = std::max (0.0f, powerToDb (t.power) - keyDb + margin);
                        wanted = -std::min (covered, depth) * gate;
                    }
                    else
                        wanted = std::max (computer.gainDb (keyDb), -depth);
                    smoothers[(size_t) k].process (wanted * weights[(size_t) k]);
                }
            }
            for (int k = 0; k < numActive; ++k)
            {
                meters.keyDb[(size_t) k] = std::max (meters.keyDb[(size_t) k], powerToDb (loudest[(size_t) k]));
                meters.trackDb[(size_t) k] = std::max (meters.trackDb[(size_t) k], powerToDb (loudestTrack[(size_t) k]));
            }

            // 2. Bell gains whose cascade gives each band its cut, then the coefficients to glide to.
            for (int j = 0; j < numActive; ++j)
            {
                double g = 0.0;
                for (int k = 0; k < numActive; ++k)
                    g += inverse[(size_t) j][(size_t) k] * (double) smoothers[(size_t) k].state;
                // Cuts this small are inaudible; calling them 0 dB lets idle bells turn back into wires.
                gains[(size_t) j] = g > -kSilentCutDb ? 0.0 : std::max (g, -2.0 * (double) kMaxDepthDb);
            }
            for (int k = 0; k < numActive; ++k)
                retarget (bells[(size_t) k], k, gains[(size_t) k], m);

            // 3. The track through the bells.
            for (int c = 0; c < numMain; ++c)
            {
                float* x = main[c] + start;
                for (int k = 0; k < numActive; ++k)
                    runBell (bells[(size_t) k], c, x, m);
            }
            for (auto& b : bells)
                if (b.moving)
                {
                    b.current = b.target; // exact, whatever rounding the per-sample steps collected
                    b.moving = false;
                }

            for (int i = 0; i < m; ++i)
            {
                outputGain += (outputTarget - outputGain) * outputGlide;
                for (int c = 0; c < numMain; ++c)
                    main[c][start + i] *= outputGain;
            }
        }

        meters.maxCutDb = 0.0f;
        for (int k = 0; k < kNumBands; ++k)
        {
            meters.cutDb[(size_t) k] = k < numActive ? smoothers[(size_t) k].state : 0.0f;
            meters.maxCutDb = std::min (meters.maxCutDb, meters.cutDb[(size_t) k]);
        }
        meters.maxKeyDb = 20.0f * std::log10 (keyPeak + 1.0e-6f);
    }

private:
    /** Two TPT state-variable band passes in series at a band's centre, unity gain there. One
        alone falls only 12 dB/oct: a loud key would reach the threshold of bands three octaves away. */
    struct Detector
    {
        double g = 0.0, k = 1.0, a = 1.0;
        std::array<double, 4> ic {};
        float rmsCoeff = 0.0f, power = 0.0f;

        double bandPass (double x) noexcept
        {
            for (size_t s = 0; s < 4; s += 2)
            {
                const double v3 = x - ic[s + 1];
                const double v1 = a * (ic[s] + g * v3);
                const double v2 = ic[s + 1] + g * v1;
                ic[s] = 2.0 * v1 - ic[s];
                ic[s + 1] = 2.0 * v2 - ic[s + 1];
                x = k * v1;
            }
            return x;
        }
    };

    struct Bell
    {
        Coeffs current {}, target {}, step {};
        std::array<SectionState, kMaxChannels> state {};
        double designedDb = 0.0;
        bool moving = false;
    };

    /** The inverse of the overlap matrix: entry (j, k) of the matrix is how many dB a 1 dB cut of
        bell k cuts at band j's centre. Solved once, by Gauss-Jordan with partial pivoting. */
    void buildOverlapInverse() noexcept
    {
        std::array<std::array<double, 2 * kNumBands>, kNumBands> m {};
        const int n = numActive;
        for (int j = 0; j < n; ++j)
        {
            const double omega = 2.0 * kPi * bandHz (j) / sampleRate;
            for (int k = 0; k < n; ++k)
                m[(size_t) j][(size_t) k] = -10.0 * std::log10 (bell (k, -1.0, sampleRate).magnitudeSquared (omega));
            m[(size_t) j][(size_t) (n + j)] = 1.0;
        }
        for (int col = 0; col < n; ++col)
        {
            int pivot = col;
            for (int r = col + 1; r < n; ++r)
                if (std::abs (m[(size_t) r][(size_t) col]) > std::abs (m[(size_t) pivot][(size_t) col]))
                    pivot = r;
            std::swap (m[(size_t) col], m[(size_t) pivot]);
            const double p = m[(size_t) col][(size_t) col];
            for (int c = 0; c < 2 * n; ++c)
                m[(size_t) col][(size_t) c] /= p;
            for (int r = 0; r < n; ++r)
            {
                if (r == col)
                    continue;
                const double f = m[(size_t) r][(size_t) col];
                if (f != 0.0)
                    for (int c = 0; c < 2 * n; ++c)
                        m[(size_t) r][(size_t) c] -= f * m[(size_t) col][(size_t) c];
            }
        }
        inverse = {};
        for (int j = 0; j < n; ++j)
            for (int k = 0; k < n; ++k)
                inverse[(size_t) j][(size_t) k] = m[(size_t) j][(size_t) (n + k)];
    }

    void retarget (Bell& b, int k, double gainDb, int m) noexcept
    {
        if (std::abs (gainDb - b.designedDb) < 1.0e-4)
            return;
        b.designedDb = gainDb;
        b.target = gainDb == 0.0 ? Coeffs {} : bell (k, gainDb, sampleRate);
        const double inv = 1.0 / m;
        b.step = { (b.target.b0 - b.current.b0) * inv, (b.target.b1 - b.current.b1) * inv, (b.target.b2 - b.current.b2) * inv,
                   (b.target.a1 - b.current.a1) * inv, (b.target.a2 - b.current.a2) * inv };
        b.moving = true;
    }

    static bool isWire (const Coeffs& c) noexcept { return c.b0 == 1.0 && c.b1 == 0.0 && c.b2 == 0.0 && c.a1 == 0.0 && c.a2 == 0.0; }

    void runBell (Bell& b, int channel, float* x, int m) noexcept
    {
        auto& s = b.state[(size_t) channel];
        // A bell at 0 dB is a wire; once its state has rung out it costs nothing.
        if (! b.moving && isWire (b.current) && std::abs (s.s1) < 1.0e-12 && std::abs (s.s2) < 1.0e-12)
        {
            s = {};
            return;
        }
        auto c = b.current;
        for (int i = 0; i < m; ++i)
        {
            x[i] = (float) s.tick (c, (double) x[i]);
            if (b.moving)
            {
                c.b0 += b.step.b0; c.b1 += b.step.b1; c.b2 += b.step.b2; c.a1 += b.step.a1; c.a2 += b.step.a2;
            }
        }
    }

    EngineParams params;
    double sampleRate = 48000.0;
    int numActive = kNumBands;

    std::array<Detector, kNumBands> detectors {};      // the key
    std::array<Detector, kNumBands> trackDetectors {}; // the track, before the cut
    std::array<GainSmoother, kNumBands> smoothers {};
    std::array<float, kNumBands> weights {};
    std::array<Bell, kNumBands> bells {};
    std::array<double, kNumBands> gains {};
    std::array<std::array<double, kNumBands>, kNumBands> inverse {};
    GainComputer computer;
    float outputGain = 1.0f, outputGlide = 0.0f;
};
} // namespace tide::dsp

#if defined(__clang__)
 #pragma clang diagnostic pop
#endif
