// Tide Width — audio engine: width and position per band, mid/side balance and bass mono.
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   L, R ──► LR4 tree (3 crossovers) ──► 4 bands ──► per band: mid/side balance, width, pan ──┐
//                                                                                              Σ
//   out ◄── output gain ◄── bass mono: S split at the mono frequency, low part faded out ◄────┘
//
// Every band of the tree is phase-aligned with allpasses, so the four bands sum to one allpass
// (the product of the crossovers' allpasses), the same on both channels: with every band at its
// default the output has a flat magnitude and an unchanged stereo image. The bass-mono stage
// always runs, its low part only faded in and out, and bands past the band count copy the last
// band's settings instead of being removed. So no setting changes the topology, and none clicks.
//
// Pan moves a band's content from one side into the other (L' = (1-p)L, R' = R + pL for p > 0)
// instead of turning one side down, so the mono sum L + R never changes with it.
//
// No latency. Allocates nothing at all, so prepare() is cheap.
#pragma once

#include "tide_dsp/Dynamics.h"
#include "tide_dsp/Filters.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace tide::dsp
{
constexpr int kMaxBands = 4;
constexpr int kNumCrossovers = kMaxBands - 1;

struct BandSettings
{
    float width = 1.0f; // 0 = mono, 1 = unchanged, 2 = twice the side
    float pan = 0.0f;   // -1 = all left .. 1 = all right
};

struct EngineParams
{
    int numBands = 3; // 1..4; bands past it follow the last one
    std::array<float, kNumCrossovers> crossoverHz { 150.0f, 1500.0f, 6000.0f };
    std::array<BandSettings, kMaxBands> bands {};
    float balance = 0.0f; // -1 = mid only, 0 = both, 1 = side only
    bool monoOn = false;
    float monoHz = 120.0f;
    float outputDb = 0.0f;
};

/** out = m00 * L + m01 * R, m10 * L + m11 * R */
struct Matrix
{
    float m00 = 1.0f, m01 = 0.0f, m10 = 0.0f, m11 = 1.0f;
};

class Engine
{
public:
    static constexpr int kChunk = 32;           // samples per smoothing step
    static constexpr double kSmoothMs = 20.0;   // glide of every setting
    static constexpr float kMinCrossoverHz = 20.0f, kMaxCrossoverHz = 20000.0f;

    void prepare (double newSampleRate) noexcept
    {
        sampleRate = newSampleRate;
        glide = timeConstantCoeff (kSmoothMs, sampleRate, kChunk);
        for (auto& ch : channels)
        {
            for (auto& x : ch.split) x.setSlope (1); // LR4, 24 dB/oct
            for (auto& x : ch.align) x.setSlope (1);
        }
        monoSplit.setSlope (1);
        monoAlign.setSlope (1);
        snap();
        reset();
    }

    void reset() noexcept
    {
        for (auto& ch : channels)
        {
            for (auto& x : ch.split) x.reset();
            for (auto& x : ch.align) x.reset();
        }
        monoSplit.reset();
        monoAlign.reset();
    }

    void setParams (const EngineParams& p) noexcept { params = p; }

    /** io: numChannels (1 or 2) channels, processed in place. With one channel only the output gain applies. */
    void process (float* const* io, int numChannels, int numSamples) noexcept
    {
        for (int done = 0; done < numSamples; done += kChunk)
        {
            const int n = std::min (kChunk, numSamples - done);
            step();
            if (numChannels < 2)
                processMono (io[0] + done, n);
            else
                processStereo (io[0] + done, io[1] + done, n);
        }
    }

    /** The settings a band actually uses: bands past the count follow the last one. */
    static const BandSettings& effectiveBand (const EngineParams& p, int band) noexcept
    {
        return p.bands[(size_t) std::clamp (std::min (band, p.numBands - 1), 0, kMaxBands - 1)];
    }

    /** The crossovers in use, in order: each one at or above the one below it. */
    static std::array<float, kNumCrossovers> orderedCrossovers (const EngineParams& p) noexcept
    {
        std::array<float, kNumCrossovers> f {};
        float below = kMinCrossoverHz;
        for (int i = 0; i < kNumCrossovers; ++i)
            below = f[(size_t) i] = std::clamp (p.crossoverHz[(size_t) i], below, kMaxCrossoverHz);
        return f;
    }

    /** Balance, width and pan of one band as one matrix on L and R. */
    static Matrix bandMatrix (const BandSettings& b, float balance) noexcept
    {
        const float bal = std::clamp (balance, -1.0f, 1.0f);
        const float mid = bal > 0.0f ? 1.0f - bal : 1.0f;
        const float side = (bal < 0.0f ? 1.0f + bal : 1.0f) * std::max (0.0f, b.width);
        const float a = 0.5f * (mid + side), c = 0.5f * (mid - side); // L1 = aL + cR, R1 = cL + aR
        const float p = std::clamp (b.pan, -1.0f, 1.0f);
        if (p >= 0.0f) // move left into right
            return { (1.0f - p) * a, (1.0f - p) * c, c + p * a, a + p * c };
        const float q = -p; // move right into left
        return { a + q * c, c + q * a, (1.0f - q) * c, (1.0f - q) * a };
    }

private:
    struct Smoothed
    {
        std::array<float, kNumCrossovers> logHz {};
        std::array<BandSettings, kMaxBands> bands {};
        float balance = 0.0f, mono = 0.0f, logMonoHz = 0.0f, gain = 1.0f;
    };

    Smoothed targets() const noexcept
    {
        Smoothed t;
        const auto f = orderedCrossovers (params);
        for (int i = 0; i < kNumCrossovers; ++i)
            t.logHz[(size_t) i] = std::log2 (f[(size_t) i]);
        for (int b = 0; b < kMaxBands; ++b)
            t.bands[(size_t) b] = effectiveBand (params, b);
        t.balance = std::clamp (params.balance, -1.0f, 1.0f);
        t.mono = params.monoOn ? 1.0f : 0.0f;
        t.logMonoHz = std::log2 (std::clamp (params.monoHz, kMinCrossoverHz, kMaxCrossoverHz));
        t.gain = dbToGain (params.outputDb);
        return t;
    }

    void snap() noexcept
    {
        now = targets();
        for (int b = 0; b < kMaxBands; ++b)
            matrix[(size_t) b] = bandMatrix (now.bands[(size_t) b], now.balance);
        monoNow = now.mono;
        gainNow = now.gain;
        configureFilters();
    }

    /** One glide step toward the parameters, then the filters for this chunk. */
    void step() noexcept
    {
        const auto t = targets();
        auto glideTo = [this] (float& v, float target) { v = target + glide * (v - target); };
        for (int i = 0; i < kNumCrossovers; ++i)
            glideTo (now.logHz[(size_t) i], t.logHz[(size_t) i]);
        for (int b = 0; b < kMaxBands; ++b)
        {
            glideTo (now.bands[(size_t) b].width, t.bands[(size_t) b].width);
            glideTo (now.bands[(size_t) b].pan, t.bands[(size_t) b].pan);
        }
        glideTo (now.balance, t.balance);
        glideTo (now.mono, t.mono);
        glideTo (now.logMonoHz, t.logMonoHz);
        glideTo (now.gain, t.gain);
        configureFilters();
    }

    void configureFilters() noexcept
    {
        std::array<float, kNumCrossovers> g {};
        for (int i = 0; i < kNumCrossovers; ++i)
            g[(size_t) i] = prewarp (std::exp2 (now.logHz[(size_t) i]), sampleRate);
        for (auto& ch : channels)
        {
            for (int i = 0; i < kNumCrossovers; ++i)
                ch.split[(size_t) i].setCutoff (g[(size_t) i]);
            ch.align[0].setCutoff (g[1]); // band 0 through crossovers 1 and 2
            ch.align[1].setCutoff (g[2]);
            ch.align[2].setCutoff (g[2]); // band 1 through crossover 2
        }
        const float gm = prewarp (std::exp2 (now.logMonoHz), sampleRate);
        monoSplit.setCutoff (gm);
        monoAlign.setCutoff (gm);
    }

    void processMono (float* x, int n) noexcept
    {
        const float dg = (now.gain - gainNow) / (float) n;
        for (int i = 0; i < n; ++i)
            x[i] *= (gainNow += dg);
        gainNow = now.gain;
    }

    void processStereo (float* left, float* right, int n) noexcept
    {
        // Each band's matrix ramps linearly over the chunk to the glided settings, so even the
        // chunk boundaries carry no steps.
        std::array<Matrix, kMaxBands> dm {};
        const float inv = 1.0f / (float) n;
        for (int b = 0; b < kMaxBands; ++b)
        {
            const auto target = bandMatrix (now.bands[(size_t) b], now.balance);
            auto& m = matrix[(size_t) b];
            dm[(size_t) b] = { (target.m00 - m.m00) * inv, (target.m01 - m.m01) * inv,
                               (target.m10 - m.m10) * inv, (target.m11 - m.m11) * inv };
        }
        const float dMono = (now.mono - monoNow) * inv;
        const float dGain = (now.gain - gainNow) * inv;

        auto& cl = channels[0];
        auto& cr = channels[1];
        for (int i = 0; i < n; ++i)
        {
            float bl[kMaxBands], br[kMaxBands];
            cl.bands (left[i], bl);
            cr.bands (right[i], br);

            float l = 0.0f, r = 0.0f;
            for (int b = 0; b < kMaxBands; ++b)
            {
                auto& m = matrix[(size_t) b];
                const auto& d = dm[(size_t) b];
                m.m00 += d.m00; m.m01 += d.m01; m.m10 += d.m10; m.m11 += d.m11;
                l += m.m00 * bl[b] + m.m01 * br[b];
                r += m.m10 * bl[b] + m.m11 * br[b];
            }

            // Bass mono: the side below the mono frequency fades out; the mid gets the same allpass.
            monoNow += dMono;
            const float mid = monoAlign.allpass (0.5f * (l + r));
            float sideLow, sideHigh;
            monoSplit.split (0.5f * (l - r), sideLow, sideHigh);
            const float side = sideHigh + (1.0f - monoNow) * sideLow;

            gainNow += dGain;
            left[i] = gainNow * (mid + side);
            right[i] = gainNow * (mid - side);
        }

        for (int b = 0; b < kMaxBands; ++b) // drop the ramps' rounding
            matrix[(size_t) b] = bandMatrix (now.bands[(size_t) b], now.balance);
        monoNow = now.mono;
        gainNow = now.gain;
    }

    struct Channel
    {
        std::array<LinkwitzRiley, kNumCrossovers> split;
        std::array<LinkwitzRiley, 3> align; // used only for their allpasses

        inline void bands (float x, float* out) noexcept
        {
            float upper, top;
            split[0].split (x, out[0], upper);
            split[1].split (upper, out[1], top);
            split[2].split (top, out[2], out[3]);
            out[0] = align[1].allpass (align[0].allpass (out[0]));
            out[1] = align[2].allpass (out[1]);
        }
    };

    EngineParams params;
    double sampleRate = 44100.0;
    float glide = 0.0f;

    Smoothed now;
    std::array<Matrix, kMaxBands> matrix {};
    float monoNow = 0.0f, gainNow = 1.0f;

    std::array<Channel, 2> channels;
    LinkwitzRiley monoSplit, monoAlign;
};
} // namespace tide::dsp
