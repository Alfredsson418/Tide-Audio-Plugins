// Tide suite — shared filter building blocks: TPT sections, Butterworth plans, Linkwitz-Riley
// crossovers. Used by every plug-in that splits the spectrum into bands.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Header-only, allocation-free and independent of JUCE, so it can be unit-tested on its own
// (shared/tide_dsp/tests/DspTests.cpp) and included by any plug-in's engine. Include it as
// "tide_dsp/Filters.h", with shared/ on the include path.
#pragma once

#include <algorithm>
#include <cmath>

namespace tide::dsp
{
constexpr double kPi = 3.14159265358979323846;

/** Bilinear-transform prewarp, g = tan(pi * f / fs). Cutoff is clamped to a safe range. */
inline float prewarp (double freqHz, double sampleRate) noexcept
{
    const double f = std::clamp (freqHz, 1.0, 0.49 * sampleRate);
    return (float) std::tan (kPi * f / sampleRate);
}

enum class FilterMode { lowpass, highpass, allpass };

/** One first- or second-order section, implemented as a topology-preserving
    (trapezoidal) state-variable filter. TPT filters stay well behaved when their
    cutoff is modulated, which matters because every cutoff here is automatable.
    Coefficients and state are kept separate from each other so reconfiguring a
    section never disturbs the signal running through it. */
struct Section
{
    // coefficients
    int order = 2;
    float k = 1.41421356f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f; // 2nd order
    float G = 0.0f;                                          // 1st order
    // state
    float s1 = 0.0f, s2 = 0.0f;

    void configure (int sectionOrder, float g, float q) noexcept
    {
        order = sectionOrder;
        if (order == 1)
        {
            G = g / (1.0f + g);
        }
        else
        {
            k = 1.0f / q;
            a1 = 1.0f / (1.0f + g * (g + k));
            a2 = g * a1;
            a3 = g * a2;
        }
    }

    void reset() noexcept { s1 = s2 = 0.0f; }

    template <FilterMode mode>
    inline float process (float x) noexcept
    {
        if (order == 1)
        {
            const float v = (x - s1) * G;
            const float lp = v + s1;
            s1 = lp + v;
            if constexpr (mode == FilterMode::lowpass)  return lp;
            if constexpr (mode == FilterMode::highpass) return x - lp;
            return lp - (x - lp); // (1 - s) / (1 + s)
        }

        const float v3 = x - s2;
        const float v1 = a1 * s1 + a2 * v3; // band-pass
        const float v2 = s2 + a2 * s1 + a3 * v3; // low-pass
        s1 = 2.0f * v1 - s1;
        s2 = 2.0f * v2 - s2;
        if constexpr (mode == FilterMode::lowpass)  return v2;
        if constexpr (mode == FilterMode::highpass) return x - k * v1 - v2;
        return x - 2.0f * k * v1; // (s^2 - ks + 1) / (s^2 + ks + 1)
    }
};

/** The second-order sections that make up a Butterworth filter of order 1, 2 or 4. */
struct ButterworthPlan
{
    int order;        // Butterworth order N
    int numSections;  // sections in one Butterworth filter
    int sectionOrder; // 1 or 2
    float q[2];

    static constexpr ButterworthPlan forOrder (int n) noexcept
    {
        if (n == 1) return { 1, 1, 1, { 0.0f, 0.0f } };
        if (n == 2) return { 2, 1, 2, { 0.70710678f, 0.0f } };
        return { 4, 2, 2, { 0.54119610f, 1.30656296f } };
    }
};

/** Slope choices offered to the user, index 0..2. Linkwitz-Riley order 2N = two cascaded Butterworth N. */
constexpr int kNumSlopes = 3;
constexpr int butterworthOrderForSlope (int slopeIndex) noexcept
{
    return slopeIndex <= 0 ? 1 : (slopeIndex == 1 ? 2 : 4); // 12, 24, 48 dB/oct
}
constexpr int dbPerOctaveForSlope (int slopeIndex) noexcept { return 12 * butterworthOrderForSlope (slopeIndex); }

/** One Linkwitz-Riley crossover point for one channel.

    split() gives a low and a high band whose sum is an allpass:
      LR(2N): LP_B(N)^2 + HP_B(N)^2 = B(-s)/B(s)   for even N
              LP_B(N)^2 - HP_B(N)^2 = B(-s)/B(s)   for odd N (so the high output is inverted)
    allpass() runs a signal through that same allpass B(-s)/B(s) on its own. It
    is used to phase-align a band that bypasses this crossover, which is what
    keeps a three-band split summing to a flat magnitude response. */
class LinkwitzRiley
{
public:
    void setSlope (int slopeIndex) noexcept
    {
        const auto order = butterworthOrderForSlope (slopeIndex);
        if (order == plan.order)
            return;
        plan = ButterworthPlan::forOrder (order);
        reset(); // the topology changed; stale state would be meaningless
    }

    int getSlope() const noexcept { return plan.order == 1 ? 0 : (plan.order == 2 ? 1 : 2); }

    void setCutoff (float g) noexcept
    {
        const int n = plan.numSections;
        for (int i = 0; i < 2 * n; ++i)
        {
            lp[i].configure (plan.sectionOrder, g, plan.q[i % n]);
            hp[i].configure (plan.sectionOrder, g, plan.q[i % n]);
        }
        for (int i = 0; i < n; ++i)
            ap[i].configure (plan.sectionOrder, g, plan.q[i]);
    }

    inline void split (float x, float& low, float& high) noexcept
    {
        const int count = 2 * plan.numSections;
        float l = x, h = x;
        for (int i = 0; i < count; ++i)
        {
            l = lp[i].process<FilterMode::lowpass> (l);
            h = hp[i].process<FilterMode::highpass> (h);
        }
        low = l;
        high = (plan.order & 1) ? -h : h;
    }

    inline float allpass (float x) noexcept
    {
        for (int i = 0; i < plan.numSections; ++i)
            x = ap[i].process<FilterMode::allpass> (x);
        return x;
    }

    void reset() noexcept
    {
        for (auto& s : lp) s.reset();
        for (auto& s : hp) s.reset();
        for (auto& s : ap) s.reset();
    }

    /** Magnitude of the LR low-pass / high-pass at frequency ratio f/fc (used by the UI). */
    static float lowpassMagnitude (float ratio, int slopeIndex) noexcept
    {
        const float p = std::pow (ratio, 2.0f * (float) butterworthOrderForSlope (slopeIndex));
        return 1.0f / (1.0f + p);
    }
    static float highpassMagnitude (float ratio, int slopeIndex) noexcept
    {
        const float p = std::pow (ratio, 2.0f * (float) butterworthOrderForSlope (slopeIndex));
        return p / (1.0f + p);
    }

private:
    ButterworthPlan plan = ButterworthPlan::forOrder (2);
    Section lp[4], hp[4], ap[2];
};

/** 24 dB/oct Butterworth high- or low-pass, used to shape the detector signal. */
template <FilterMode mode>
class Butterworth4
{
public:
    void setCutoff (float g) noexcept
    {
        s[0].configure (2, g, 0.54119610f);
        s[1].configure (2, g, 1.30656296f);
    }
    inline float process (float x) noexcept { return s[1].template process<mode> (s[0].template process<mode> (x)); }
    void reset() noexcept { s[0].reset(); s[1].reset(); }

private:
    Section s[2];
};

} // namespace tide::dsp
