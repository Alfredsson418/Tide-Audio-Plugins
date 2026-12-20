// Tide Waver — the complete audio engine, independent of JUCE.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Signal flow, per channel:
//
//   in ─► LR split @ low edge ─► low ───────────────────────────► allpass(high, split) ──┐
//              └─► upper ─► LR split @ high edge ─► band ─► LR split @ split ─► A ─×gA ──┼─► out
//                                    │                                  └─► B ─×gB ──┤
//                                    └─► high ──────────────────────────► allpass(split) ┘
//
//   LFO (free, or locked to the song position) ─► shape ─► gA, gB per channel:
//     tremolo:  gA = gB = 1 - depth * (1 - u)           u = (1 + lfo) / 2, 1 = full level
//     pan:      equal power, left and right in opposite directions (the stereo offset is ignored)
//     harmonic: gA from the LFO, gB from the LFO half a cycle later: lows and highs alternate
//
// Only the band between the edges is modulated. With every gain at 1 the parts sum to an
// allpass, so the rest of the spectrum comes back with a flat magnitude response.
//
// Real-time safety: prepare() is the only function that allocates (it allocates nothing at
// all today). process() does no allocation, locking or I/O, and its cost does not depend on
// the parameter values.
#pragma once

#include "tide_dsp/Filters.h"

#include <array>
#include <cmath>

namespace tide::dsp
{
/** Note values for tempo sync, in quarter notes, shortest first. The order is saved in
    sessions (the "note" choice parameter): append only, never reorder. */
inline constexpr std::array<float, 17> kNoteBeats { 0.125f, 1.0f / 6.0f, 0.25f, 1.0f / 3.0f, 0.375f, 0.5f,
                                                    2.0f / 3.0f, 0.75f, 1.0f, 4.0f / 3.0f, 1.5f, 2.0f,
                                                    8.0f / 3.0f, 3.0f, 4.0f, 8.0f, 16.0f };

/** Saved in sessions (choice parameters): append only. */
enum class Shape { sine = 0, triangle, square, rampUp, rampDown };
enum class Mode { tremolo = 0, pan, harmonic };

struct EngineParams
{
    bool sync = true;
    float rateHz = 4.0f; // used when sync is off
    int note = 5;        // index into kNoteBeats, used when sync is on (1/8)
    Shape shape = Shape::sine;
    float smooth = 0.0f; // 0..1: rounds the square's and ramps' edges, bends the triangle toward a sine
    float depth = 0.5f;  // 0..1
    float phase = 0.0f;  // 0..1 of a cycle: where in the beat the cycle starts
    float stereo = 0.0f; // 0..0.5 of a cycle: the right channel runs this far ahead (not in pan)
    Mode mode = Mode::tremolo;

    bool lowEdgeOn = false, highEdgeOn = false;
    float lowEdgeHz = 200.0f, highEdgeHz = 5000.0f;
    float splitHz = 800.0f; // harmonic mode: lows below, highs above
};

/** Where the host's song is. ppq is the position at the start of the block, in quarter notes. */
struct Transport
{
    bool playing = false;
    double ppq = 0.0;
    float bpm = 120.0f;
};

struct EngineMeters
{
    float phase = 0.0f;                       // the left channel's LFO phase (0..1) at the end of the block, offset included
    std::array<std::array<float, 2>, 2> gain {}; // [channel][A, B] at the end of the block
    float maxInputDb = -120.0f;
};

class Engine
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr int kSubBlock = 32;
    static constexpr float kMinRateHz = 0.05f, kMaxRateHz = 20.0f;
    /** Square and ramp edges never get shorter than this, so even a hard chop does not click. */
    static constexpr float kMinEdgeMs = 2.0f;
    /** A shape or mode change, or a phase jump (the playhead moved), crossfades over this. */
    static constexpr float kSwitchFadeMs = 20.0f;
    /** Phase errors below this (in cycles) are corrected at once; larger ones crossfade. */
    static constexpr double kPhaseSnap = 0.002;
    static constexpr float kParamGlideMs = 20.0f; // depth, phase and stereo offsets
    static constexpr float kLowEdgeOffHz = 10.0f;
    static constexpr float kHighEdgeOffFraction = 0.45f; // of the sample rate
    static constexpr float kFrequencyGlideMs = 20.0f;
    static constexpr int kEdgeSlope = 1;  // 24 dB/oct band edges
    static constexpr int kSplitSlope = 0; // 12 dB/oct split: harmonic tremolo wants a gentle crossover

    /** Cycle length in quarter notes when synced. */
    static float cycleBeats (const EngineParams& p) noexcept
    {
        return kNoteBeats[(size_t) std::clamp (p.note, 0, (int) kNoteBeats.size() - 1)];
    }

    /** LFO cycles per second. */
    static double rateHz (const EngineParams& p, float bpm) noexcept
    {
        if (! p.sync)
            return std::clamp ((double) p.rateHz, (double) kMinRateHz, (double) kMaxRateHz);
        return std::clamp ((double) bpm, 20.0, 999.0) / 60.0 / (double) cycleBeats (p);
    }

    /** The LFO's raw wave in [-1, 1] at phase (any real number; one cycle per unit). `minEdge`
        is the shortest edge as a fraction of a cycle. Shared with the display, which draws it. */
    static float wave (Shape shape, double phase, float smooth, float minEdge) noexcept
    {
        const float x = (float) (phase - std::floor (phase));
        smooth = std::clamp (smooth, 0.0f, 1.0f);
        constexpr float pi = (float) kPi;
        switch (shape)
        {
            case Shape::sine:
                return std::sin (2.0f * pi * x);
            case Shape::triangle:
            {
                const float tri = x < 0.25f ? 4.0f * x : (x < 0.75f ? 2.0f - 4.0f * x : 4.0f * x - 4.0f);
                return tri + smooth * (std::sin (2.0f * pi * x) - tri);
            }
            case Shape::square:
            {
                // Raised-cosine edges centred on 0 (rising, like the sine) and 0.5 (falling).
                const float w = std::clamp (std::max (minEdge, 0.25f * smooth), 1.0e-4f, 0.25f);
                float y = x + 0.5f * w;
                y -= std::floor (y);
                if (y < w)        return -std::cos (pi * y / w);
                if (y < 0.5f)     return 1.0f;
                if (y < 0.5f + w) return std::cos (pi * (y - 0.5f) / w);
                return -1.0f;
            }
            case Shape::rampUp:
            case Shape::rampDown:
            {
                // Rises across the cycle, then falls back along a half cosine.
                const float w = std::clamp (std::max (minEdge, 0.5f * smooth), 1.0e-4f, 0.5f);
                const float v = x < 1.0f - w ? -1.0f + 2.0f * x / (1.0f - w) : std::cos (pi * (x - (1.0f - w)) / w);
                return shape == Shape::rampUp ? v : -v;
            }
        }
        return 0.0f;
    }

    /** Gains (A, B) for one channel, from its LFO phase. */
    static std::array<float, 2> gains (Mode mode, Shape shape, double phase, float smooth, float minEdge, float depth, int channel) noexcept
    {
        depth = std::clamp (depth, 0.0f, 1.0f);
        const float lfo = wave (shape, phase, smooth, minEdge);
        auto tremolo = [depth] (float l) { return 1.0f - depth * 0.5f * (1.0f - l); };
        switch (mode)
        {
            case Mode::tremolo:
            {
                const float g = tremolo (lfo);
                return { g, g };
            }
            case Mode::pan:
            {
                // Equal power: left² + right² stays 2, so a centred mono signal keeps its loudness;
                // at depth 0 both gains are exactly 1.
                const float p = depth * lfo;
                const float angle = 0.25f * (float) kPi * (p + 1.0f);
                const float g = 1.41421356f * (channel == 0 ? std::cos (angle) : std::sin (angle));
                return { g, g };
            }
            case Mode::harmonic:
                return { tremolo (lfo), tremolo (wave (shape, phase + 0.5, smooth, minEdge)) };
        }
        return { 1.0f, 1.0f };
    }

    /** Allocates nothing, but call it from prepareToPlay(), never from the audio thread. */
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        freqGlide = 1.0f - (float) std::exp (-(double) kSubBlock / (0.001 * kFrequencyGlideMs * sr));
        paramGlide = 1.0f - (float) std::exp (-1.0 / (0.001 * kParamGlideMs * sr));
        fadeStep = (float) (1.0 / (0.001 * kSwitchFadeMs * sr));
        reset();
    }

    void reset() noexcept
    {
        for (auto& ch : chans)
        {
            ch.lowXover.reset();
            ch.highXover.reset();
            ch.splitXover.reset();
        }
        now = {};
        old = {};
        fade = 1.0f;
        snapOnNextBlock = true;
    }

    /** No latency: the crossovers are minimum phase. */
    int getLatencySamples() const noexcept { return 0; }

    void setParams (const EngineParams& p) noexcept { params = p; }
    void setTransport (const Transport& t) noexcept { transport = t; }

    /** main: numMainChannels (1 or 2) channels, processed in place. */
    void process (float* const* main, int numMainChannels, int numSamples, EngineMeters& meters) noexcept
    {
        const int numMain = std::clamp (numMainChannels, 1, kMaxChannels);
        updateBlockParams();

        float inPeak = 0.0f;
        for (int start = 0; start < numSamples; start += kSubBlock)
        {
            const int len = std::min (kSubBlock, numSamples - start);
            updateFilters (numMain);

            for (int i = 0; i < len; ++i)
            {
                const int n = start + i;
                depth.step (paramGlide);
                phaseOffset.step (paramGlide);
                stereoOffset.step (paramGlide);

                std::array<std::array<float, 2>, 2> g;
                for (int c = 0; c < numMain; ++c)
                {
                    // Pan mirrors the channels on its own, so the stereo offset leaves it alone: offset,
                    // the two sides would no longer add up to the same power.
                    auto off = [&] (Mode m) { return phaseOffset.value + (c == 1 && m != Mode::pan ? stereoOffset.value : 0.0f); };
                    g[(size_t) c] = gains (now.mode, now.shape, now.phase + off (now.mode), params.smooth, minEdge, depth.value, c);
                    if (fade < 1.0f)
                    {
                        const auto o = gains (old.mode, old.shape, old.phase + off (old.mode), params.smooth, minEdge, depth.value, c);
                        for (int k = 0; k < 2; ++k)
                            g[(size_t) c][(size_t) k] = o[(size_t) k] + fade * (g[(size_t) c][(size_t) k] - o[(size_t) k]);
                    }
                }
                now.phase = wrap (now.phase + increment);
                if (fade < 1.0f)
                {
                    old.phase = wrap (old.phase + increment);
                    fade = std::min (1.0f, fade + fadeStep);
                }

                for (int c = 0; c < numMain; ++c)
                {
                    auto& ch = chans[(size_t) c];
                    const float x = main[c][n];
                    inPeak = std::max (inPeak, std::abs (x));

                    float low, upper, band, high, a, b;
                    ch.lowXover.split (x, low, upper);
                    ch.highXover.split (upper, band, high);
                    low = ch.highXover.allpass (low);
                    ch.splitXover.split (band, a, b);
                    const float rest = ch.splitXover.allpass (low + high);
                    main[c][n] = rest + g[(size_t) c][0] * a + g[(size_t) c][1] * b;
                    meters.gain[(size_t) c] = g[(size_t) c];
                }
            }
        }
        if (numMain == 1)
            meters.gain[1] = meters.gain[0];
        meters.phase = (float) wrap (now.phase + phaseOffset.value);
        meters.maxInputDb = 20.0f * std::log10 (inPeak + 1.0e-6f);
    }

private:
    struct Channel
    {
        LinkwitzRiley lowXover, highXover, splitXover;
    };

    struct LfoState
    {
        double phase = 0.0;
        Mode mode = Mode::tremolo;
        Shape shape = Shape::sine;
    };

    struct Smoothed
    {
        float value = 0.0f, target = 0.0f;
        void step (float amount) noexcept { value += amount * (target - value); }
    };

    // Frequencies glide in log2(Hz) so automation and edge toggles stay smooth.
    struct Glide
    {
        float current = 0.0f, target = 0.0f;
        void step (float amount, bool snap) noexcept { current = snap ? target : current + amount * (target - current); }
        float hz() const noexcept { return std::exp2 (current); }
    };

    static double wrap (double phase) noexcept { return phase - std::floor (phase); }

    /** Starts a crossfade from what is playing now to `next`. A switch that arrives during a fade
        restarts it from the state now playing, which is the one the listener mostly hears. */
    void switchTo (const LfoState& next) noexcept
    {
        old = now;
        now = next;
        fade = 0.0f;
    }

    void updateBlockParams() noexcept
    {
        const bool snap = snapOnNextBlock;
        const double hz = rateHz (params, transport.bpm);
        increment = hz / sr;
        minEdge = (float) std::min (0.25, kMinEdgeMs * 0.001 * hz);

        LfoState next = now;
        next.mode = params.mode;
        next.shape = params.shape;
        if (params.sync && transport.playing)
            next.phase = wrap (transport.ppq / (double) cycleBeats (params)); // locked to the song

        const double drift = std::abs (next.phase - now.phase);
        const bool phaseJump = std::min (drift, 1.0 - drift) > kPhaseSnap;
        if (snap)
        {
            now = next;
            fade = 1.0f;
        }
        else if (next.mode != now.mode || next.shape != now.shape || phaseJump)
            switchTo (next);
        else
            now.phase = next.phase; // only a rounding-size correction

        depth.target = std::clamp (params.depth, 0.0f, 1.0f);
        phaseOffset.target = std::clamp (params.phase, 0.0f, 1.0f);
        stereoOffset.target = std::clamp (params.stereo, 0.0f, 0.5f);
        if (snap)
            for (auto* s : { &depth, &phaseOffset, &stereoOffset })
                s->value = s->target;

        const float highOff = kHighEdgeOffFraction * (float) sr;
        lowEdge.target = std::log2 (params.lowEdgeOn ? std::clamp (params.lowEdgeHz, kLowEdgeOffHz, highOff) : kLowEdgeOffHz);
        highEdge.target = std::log2 (params.highEdgeOn ? std::clamp (params.highEdgeHz, kLowEdgeOffHz, highOff) : highOff);
        split.target = std::log2 (std::clamp (params.splitHz, kLowEdgeOffHz, highOff));
    }

    void updateFilters (int numMain) noexcept
    {
        const bool snap = snapOnNextBlock;
        snapOnNextBlock = false;
        lowEdge.step (freqGlide, snap);
        highEdge.step (freqGlide, snap);
        split.step (freqGlide, snap);
        const float gLow = prewarp (lowEdge.hz(), sr), gHigh = prewarp (highEdge.hz(), sr), gSplit = prewarp (split.hz(), sr);
        for (int c = 0; c < numMain; ++c)
        {
            auto& ch = chans[(size_t) c];
            ch.lowXover.setSlope (kEdgeSlope);
            ch.highXover.setSlope (kEdgeSlope);
            ch.splitXover.setSlope (kSplitSlope);
            ch.lowXover.setCutoff (gLow);
            ch.highXover.setCutoff (gHigh);
            ch.splitXover.setCutoff (gSplit);
        }
    }

    EngineParams params;
    Transport transport;
    std::array<Channel, kMaxChannels> chans;
    LfoState now, old;
    float fade = 1.0f, fadeStep = 0.001f;
    Smoothed depth, phaseOffset, stereoOffset;
    Glide lowEdge, highEdge, split;

    double sr = 48000.0, increment = 0.0;
    float minEdge = 0.01f, freqGlide = 0.1f, paramGlide = 0.001f;
    bool snapOnNextBlock = true;
};

} // namespace tide::dsp
