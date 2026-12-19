// Tide Swell — audio engine: a volume shape and a filter shape, drawn over one cycle and repeated
// in time with the song. No JUCE.
// SPDX-License-Identifier: GPL-3.0-or-later
//
//   song position ─► cycle phase ─► volume shape ─► depth ─► gain ─────────────┐
//                               └─► filter shape ─► cutoff (Low..High, log) ─► SVF ─► × gain ─► output
//
// Each shape is up to kMaxPoints points (time, value, and the curve of the segment that leaves
// it), every one a parameter, so the whole shape is automatable and saved with the session. The
// points may arrive in any order (automation can move one past another): each block sorts a copy.
// The shape wraps: the last point's segment runs on to the first point of the next cycle.
//
// A shape may jump (a vertical edge for a gated rhythm), and the playhead may jump. Both values
// pass through two one-poles of kEdgeMs each, which round every edge to about 3 ms; reading the
// shape that much ahead keeps the edges on the beat.
//
// No latency. Allocates nothing at all.
#pragma once

#include "tide_dsp/Constants.h"
#include "tide_dsp/Dynamics.h"
#include "tide_dsp/Filters.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace tide::dsp
{
constexpr int kMaxPoints = 8;

/** Cycle lengths in quarter notes. The order is saved in sessions (the "length" choice): append only. */
inline constexpr std::array<float, 7> kLengthBeats { 0.25f, 0.5f, 1.0f, 2.0f, 4.0f, 8.0f, 16.0f };

/** Saved in sessions (a choice parameter): append only. */
enum class FilterType { lowpass = 0, highpass };

struct Point
{
    float time = 0.0f;  // 0..1 of the cycle
    float value = 1.0f; // 0..1: full volume, or the filter fully open
    float curve = 0.0f; // -1..1: how the segment to the next point bends (0 = straight)
};

struct Lane
{
    int count = 2;
    std::array<Point, kMaxPoints> points {};
};

struct EngineParams
{
    int length = 2;      // index into kLengthBeats (1/4)
    float offset = 0.0f; // 0..1 of a cycle: shifts the shape later in the beat

    Lane volume;
    float depth = 1.0f; // 0..1: how far the shape's lowest value turns the volume down

    bool filterOn = false;
    FilterType filterType = FilterType::lowpass;
    float lowHz = 200.0f, highHz = 12000.0f; // cutoff at shape value 0 and 1
    float resonance = 0.25f;                 // 0..1
    Lane filter;

    float outputDb = 0.0f;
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
    float phase = 0.0f;       // where in the cycle the shapes are, offset included
    float gain = 1.0f;        // the volume shape's gain now
    float filterValue = 1.0f; // the filter shape's value now (0..1)
    float cutoffHz = 1000.0f;
    float maxInputDb = -120.0f;
};

/** A lane's points in time order, ready to read. */
struct SortedLane
{
    int count = 0;
    std::array<Point, kMaxPoints> points {};
    std::array<int, kMaxPoints> slot {}; // which of the lane's points each sorted one came from, for editing

    static SortedLane from (const Lane& lane) noexcept
    {
        SortedLane s;
        s.count = std::clamp (lane.count, 1, kMaxPoints);
        for (int i = 0; i < s.count; ++i)
        {
            auto p = lane.points[(size_t) i];
            p.time = std::clamp (p.time, 0.0f, 1.0f);
            p.value = std::clamp (p.value, 0.0f, 1.0f);
            p.curve = std::clamp (p.curve, -1.0f, 1.0f);
            s.points[(size_t) i] = p;
            s.slot[(size_t) i] = i;
        }
        // Insertion sort: eight points at most, and stable, so equal times keep their order.
        for (int i = 1; i < s.count; ++i)
            for (int j = i; j > 0 && s.points[(size_t) j].time < s.points[(size_t) j - 1].time; --j)
            {
                std::swap (s.points[(size_t) j], s.points[(size_t) j - 1]);
                std::swap (s.slot[(size_t) j], s.slot[(size_t) j - 1]);
            }
        return s;
    }

    /** The shape's value (0..1) at a phase (any real number; one cycle per unit). */
    float valueAt (double phase) const noexcept
    {
        if (count == 1)
            return points[0].value;
        const float x = (float) (phase - std::floor (phase));
        // The segment that contains x: from the last point at or before it, wrapping around.
        int i = count - 1;
        for (int k = 0; k < count; ++k)
            if (points[(size_t) k].time <= x)
                i = k;
        const auto& a = points[(size_t) i];
        const auto& b = points[(size_t) ((i + 1) % count)];
        float start = a.time, end = b.time;
        float at = x;
        if (end <= start) // the wrapping segment
        {
            end += 1.0f;
            if (at < start)
                at += 1.0f;
        }
        const float span = end - start;
        if (span <= 1.0e-6f)
            return b.value; // a vertical edge
        return a.value + (b.value - a.value) * bend ((at - start) / span, a.curve);
    }

    /** Bends 0..1 to 0..1: curve > 0 starts slowly and ends fast, curve < 0 the opposite. */
    static float bend (float u, float curve) noexcept
    {
        u = std::clamp (u, 0.0f, 1.0f);
        if (curve >= 0.0f)
            return std::pow (u, 1.0f + 4.0f * curve);
        return 1.0f - std::pow (1.0f - u, 1.0f - 4.0f * curve);
    }
};

class Engine
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr float kEdgeMs = 0.7f;        // each of the two one-poles that round the edges
    static constexpr float kGlideMs = 20.0f;      // depth, the filter switch and type, the range, output
    static constexpr float kMinQ = 0.5f, kMaxQ = 10.0f;

    static float cycleBeats (const EngineParams& p) noexcept
    {
        return kLengthBeats[(size_t) std::clamp (p.length, 0, (int) kLengthBeats.size() - 1)];
    }

    static float qFor (float resonance) noexcept
    {
        return kMinQ * std::pow (kMaxQ / kMinQ, std::clamp (resonance, 0.0f, 1.0f));
    }

    /** Cutoff for a filter shape value: from Low to High along a log scale. */
    static float cutoffFor (const EngineParams& p, float value) noexcept
    {
        const float lo = std::log2 (std::clamp (p.lowHz, 20.0f, 20000.0f));
        const float hi = std::log2 (std::clamp (p.highHz, 20.0f, 20000.0f));
        return std::exp2 (lo + (hi - lo) * std::clamp (value, 0.0f, 1.0f));
    }

    /** The volume shape's gain for a shape value. */
    static float gainFor (float value, float depth) noexcept
    {
        return 1.0f - std::clamp (depth, 0.0f, 1.0f) * (1.0f - std::clamp (value, 0.0f, 1.0f));
    }

    void prepare (double sampleRate) noexcept
    {
        sr = sampleRate;
        edge = timeConstantCoeff (kEdgeMs, sr);
        glide = timeConstantCoeff (kGlideMs, sr);
        reset();
    }

    void reset() noexcept
    {
        for (auto& f : filters)
            f = {};
        snap = true;
    }

    void setParams (const EngineParams& p) noexcept { params = p; }
    void setTransport (const Transport& t) noexcept { transport = t; }

    /** io: numChannels (1 or 2) channels, processed in place. */
    void process (float* const* io, int numChannels, int numSamples, EngineMeters& meters) noexcept
    {
        const int nch = std::clamp (numChannels, 1, kMaxChannels);
        const auto volume = SortedLane::from (params.volume);
        const auto filter = SortedLane::from (params.filter);

        // Where the cycle is: locked to the song while it plays, running on at its tempo otherwise.
        const double beats = (double) cycleBeats (params);
        const double bpm = std::clamp ((double) transport.bpm, 20.0, 999.0);
        const double increment = bpm / 60.0 / beats / sr;
        if (transport.playing)
            phase = wrap (transport.ppq / beats);
        // The edges' smoothing delays them by about two time constants; read that far ahead.
        const double lead = 2.0 * 0.001 * kEdgeMs * bpm / 60.0 / beats;

        const float depthTarget = std::clamp (params.depth, 0.0f, 1.0f);
        const float mixTarget = params.filterOn ? 1.0f : 0.0f;
        const float typeTarget = params.filterType == FilterType::highpass ? 1.0f : 0.0f;
        const float loTarget = std::log2 (std::clamp (params.lowHz, 20.0f, 20000.0f));
        const float hiTarget = std::log2 (std::clamp (params.highHz, 20.0f, 20000.0f));
        const float k = 1.0f / qFor (params.resonance);
        const float outTarget = dbToGain (params.outputDb);
        const double offset = (double) std::clamp (params.offset, 0.0f, 1.0f);

        if (snap)
        {
            const double at = phase - offset + lead;
            gainA = gainB = gainFor (volume.valueAt (at), depthTarget);
            valueA = valueB = filter.valueAt (at);
            depth = depthTarget;
            mix = mixTarget;
            type = typeTarget;
            logLo = loTarget;
            logHi = hiTarget;
            out = outTarget;
            snap = false;
        }

        float peak = 0.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            const double at = phase - offset + lead;
            depth = depthTarget + glide * (depth - depthTarget);
            mix = mixTarget + glide * (mix - mixTarget);
            type = typeTarget + glide * (type - typeTarget);
            logLo = loTarget + glide * (logLo - loTarget);
            logHi = hiTarget + glide * (logHi - hiTarget);
            out = outTarget + glide * (out - outTarget);

            const float g = gainFor (volume.valueAt (at), depth);
            gainA = g + edge * (gainA - g);
            gainB = gainA + edge * (gainB - gainA);

            const float v = filter.valueAt (at);
            valueA = v + edge * (valueA - v);
            valueB = valueA + edge * (valueB - valueA);

            phase = wrap (phase + increment);

            float wet = 1.0f;
            if (mix > 1.0e-5f)
            {
                const float hz = std::exp2 (logLo + (logHi - logLo) * valueB);
                coefficients (prewarp (hz, sr), k);
                wet = mix;
            }
            for (int c = 0; c < nch; ++c)
            {
                const float x = io[c][i];
                peak = std::max (peak, std::abs (x));
                float y = x;
                if (mix > 1.0e-5f)
                {
                    float lp, hp;
                    filters[(size_t) c].process (x, a1, a2, a3, k, lp, hp);
                    y = x + wet * (lp + type * (hp - lp) - x);
                }
                io[c][i] = y * gainB * out;
            }
        }

        meters.phase = (float) wrap (phase - offset);
        meters.gain = gainB;
        meters.filterValue = valueB;
        meters.cutoffHz = std::exp2 (logLo + (logHi - logLo) * valueB);
        meters.maxInputDb = 20.0f * std::log10 (peak + 1.0e-6f);
    }

private:
    static double wrap (double x) noexcept { return x - std::floor (x); }

    void coefficients (float g, float k) noexcept
    {
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }

    /** Trapezoidal state-variable filter: low- and high-pass from one state, so a change of type
        crossfades between them instead of restarting the filter. Stays stable when the cutoff
        moves every sample. */
    struct Svf
    {
        float s1 = 0.0f, s2 = 0.0f;

        inline void process (float x, float c1, float c2, float c3, float k, float& lp, float& hp) noexcept
        {
            const float v3 = x - s2;
            const float v1 = c1 * s1 + c2 * v3;
            const float v2 = s2 + c2 * s1 + c3 * v3;
            s1 = 2.0f * v1 - s1;
            s2 = 2.0f * v2 - s2;
            lp = v2;
            hp = x - k * v1 - v2;
        }
    };

    EngineParams params;
    Transport transport;
    double sr = 48000.0, phase = 0.0;
    float edge = 0.0f, glide = 0.0f;
    bool snap = true;

    float gainA = 1.0f, gainB = 1.0f, valueA = 1.0f, valueB = 1.0f;
    float depth = 1.0f, mix = 0.0f, type = 0.0f, logLo = 0.0f, logHi = 0.0f, out = 1.0f;
    float a1 = 0.0f, a2 = 0.0f, a3 = 0.0f;
    std::array<Svf, kMaxChannels> filters {};
};
} // namespace tide::dsp
