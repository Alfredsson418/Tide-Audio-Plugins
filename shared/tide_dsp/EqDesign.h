// Tide suite — parametric EQ design. Every band is described once as a cascade of analog prototype
// sections; the digital filters (bilinear or matched), a linear-phase kernel and a display can all
// derive from it. Used by Shape's bands and Carve's bells.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Header-only, allocation-free and independent of JUCE. Include it as "tide_dsp/EqDesign.h", with
// shared/ on the include path.
#pragma once

#include "Constants.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace tide::dsp
{
/** Order is the order of the "Type" choice parameter: never reorder. */
enum class FilterType { lowPass, highPass, lowShelf, highShelf, bell, notch, bandPass, allPass };
inline constexpr int kNumFilterTypes = 8;

/** Order is the order of the "Slope" choice parameter: never reorder. */
inline constexpr int kSlopesDbPerOct[] = { 6, 12, 18, 24, 36, 48, 72, 96 };
inline constexpr int kNumSlopes = 8;

/** Band-pass at 96 dB/oct needs one second-order section per 6 dB/oct of skirt. */
inline constexpr int kMaxSections = 16;

enum class PhaseMode { minimum, matched, linear };

constexpr bool typeUsesGain (FilterType t) noexcept
{
    return t == FilterType::lowShelf || t == FilterType::highShelf || t == FilterType::bell;
}

/** Bells and notches keep one section: cascading them only narrows them, which Q already does. */
constexpr bool typeUsesSlope (FilterType t) noexcept
{
    return t != FilterType::bell && t != FilterType::notch;
}

constexpr int slopeDbPerOct (int slopeIndex) noexcept
{
    return kSlopesDbPerOct[std::clamp (slopeIndex, 0, kNumSlopes - 1)];
}

/** One analog section with s normalised to the band frequency (s = j f / fc):
    (n2 s² + n1 s + n0) / (d2 s² + d1 s + d0). n2 = d2 = 0 makes it first order. */
struct AnalogSection
{
    double n0 = 1.0, n1 = 0.0, n2 = 0.0, d0 = 1.0, d1 = 0.0, d2 = 0.0;

    bool isFirstOrder() const noexcept { return d2 == 0.0 && n2 == 0.0; }

    /** |H|² at normalised frequency w = f / fc. */
    double magnitudeSquared (double w) const noexcept
    {
        const double w2 = w * w;
        const double nr = n0 - n2 * w2, ni = n1 * w;
        const double dr = d0 - d2 * w2, di = d1 * w;
        return (nr * nr + ni * ni) / std::max (1.0e-300, dr * dr + di * di);
    }
};

struct AnalogCascade
{
    std::array<AnalogSection, kMaxSections> sections {};
    int count = 0;

    void add (const AnalogSection& s) noexcept
    {
        if (count < kMaxSections)
            sections[(size_t) count++] = s;
    }

    double magnitudeSquared (double w) const noexcept
    {
        double m = 1.0;
        for (int i = 0; i < count; ++i)
            m *= sections[(size_t) i].magnitudeSquared (w);
        return m;
    }
};

/** The analog prototype of one band. Gain and Q are used only where the type has them. */
inline AnalogCascade makePrototype (FilterType type, double gainDb, double q, int slopeIndex) noexcept
{
    AnalogCascade c;
    q = std::clamp (q, 0.025, 100.0);
    const int order = typeUsesSlope (type) ? slopeDbPerOct (slopeIndex) / 6 : 2;

    switch (type)
    {
        case FilterType::lowPass:
        case FilterType::highPass:
        {
            // Butterworth, with Q as resonance: Q = 0.707 is the plain Butterworth response, and the
            // section nearest the corner (the highest-Q one) takes the extra resonance.
            const bool hp = type == FilterType::highPass;
            if (order % 2 == 1)
                c.add (hp ? AnalogSection { 0.0, 1.0, 0.0, 1.0, 1.0, 0.0 } : AnalogSection { 1.0, 0.0, 0.0, 1.0, 1.0, 0.0 });
            for (int k = 1; k <= order / 2; ++k)
            {
                double sq = 1.0 / (2.0 * std::sin ((2.0 * k - 1.0) * kPi / (2.0 * order)));
                if (k == 1) // the section with the highest Q
                    sq *= q / std::sqrt (0.5);
                c.add (hp ? AnalogSection { 0.0, 0.0, 1.0, 1.0, 1.0 / sq, 1.0 }
                          : AnalogSection { 1.0, 0.0, 0.0, 1.0, 1.0 / sq, 1.0 });
            }
            break;
        }

        case FilterType::lowShelf:
        case FilterType::highShelf:
        {
            // Steeper shelves are cascades with the gain shared out by order, so the midpoint stays at fc.
            const bool low = type == FilterType::lowShelf;
            if (order % 2 == 1)
            {
                const double g = std::sqrt (std::pow (10.0, gainDb / order / 20.0)); // √(linear gain)
                c.add (low ? AnalogSection { g, 1.0, 0.0, 1.0 / g, 1.0, 0.0 }
                           : AnalogSection { 1.0, g, 0.0, 1.0, 1.0 / g, 0.0 });
            }
            for (int k = 0; k < order / 2; ++k)
            {
                const double a = std::pow (10.0, gainDb * 2.0 / order / 40.0);
                const double sa = std::sqrt (a);
                if (low)
                    c.add ({ a * a, a * sa / q, a, 1.0, sa / q, a });
                else
                    c.add ({ a, a * sa / q, a * a, a, sa / q, 1.0 });
            }
            break;
        }

        case FilterType::bell:
        {
            const double a = std::pow (10.0, gainDb / 40.0);
            c.add ({ 1.0, a / q, 1.0, 1.0, 1.0 / (a * q), 1.0 });
            break;
        }

        case FilterType::notch:
            c.add ({ 1.0, 0.0, 1.0, 1.0, 1.0 / q, 1.0 });
            break;

        case FilterType::bandPass:
            // Each section adds 6 dB/oct to both skirts and peaks at 0 dB.
            for (int k = 0; k < order; ++k)
                c.add ({ 0.0, 1.0 / q, 0.0, 1.0, 1.0 / q, 1.0 });
            break;

        case FilterType::allPass:
            if (order % 2 == 1)
                c.add ({ 1.0, -1.0, 0.0, 1.0, 1.0, 0.0 });
            for (int k = 0; k < order / 2; ++k)
                c.add ({ 1.0, -1.0 / q, 1.0, 1.0, 1.0 / q, 1.0 });
            break;
    }
    return c;
}

//==============================================================================
/** Digital section: (b0 + b1 z⁻¹ + b2 z⁻²) / (1 + a1 z⁻¹ + a2 z⁻²). */
struct Coeffs
{
    double b0 = 1.0, b1 = 0.0, b2 = 0.0, a1 = 0.0, a2 = 0.0;

    double magnitudeSquared (double omega) const noexcept
    {
        const double c1 = std::cos (omega), s1 = std::sin (omega);
        const double c2 = std::cos (2.0 * omega), s2 = std::sin (2.0 * omega);
        const double nr = b0 + b1 * c1 + b2 * c2, ni = -(b1 * s1 + b2 * s2);
        const double dr = 1.0 + a1 * c1 + a2 * c2, di = -(a1 * s1 + a2 * s2);
        return (nr * nr + ni * ni) / std::max (1.0e-300, dr * dr + di * di);
    }
};

/** Transposed direct form II: well behaved with coefficients that change every sample. */
struct SectionState
{
    double s1 = 0.0, s2 = 0.0;

    double tick (const Coeffs& c, double x) noexcept
    {
        const double y = c.b0 * x + s1;
        s1 = c.b1 * x - c.a1 * y + s2;
        s2 = c.b2 * x - c.a2 * y;
        return y;
    }
};

/** Highest band frequency we design for, as a fraction of the sample rate. */
inline constexpr double kMaxFreqRatio = 0.48;

inline double clampFrequency (double fc, double sampleRate) noexcept
{
    return std::clamp (fc, 5.0, kMaxFreqRatio * sampleRate);
}

/** Bilinear transform, prewarped so the section's corner lands exactly on fc. */
inline Coeffs designBilinear (const AnalogSection& s, double fc, double sampleRate) noexcept
{
    const double k = 1.0 / std::tan (kPi * clampFrequency (fc, sampleRate) / sampleRate);
    Coeffs c;
    if (s.isFirstOrder())
    {
        const double a0 = s.d1 * k + s.d0;
        c.b0 = (s.n1 * k + s.n0) / a0;
        c.b1 = (s.n0 - s.n1 * k) / a0;
        c.a1 = (s.d0 - s.d1 * k) / a0;
        return c;
    }

    const double k2 = k * k;
    const double a0 = s.d2 * k2 + s.d1 * k + s.d0;
    c.b0 = (s.n2 * k2 + s.n1 * k + s.n0) / a0;
    c.b1 = 2.0 * (s.n0 - s.n2 * k2) / a0;
    c.b2 = (s.n2 * k2 - s.n1 * k + s.n0) / a0;
    c.a1 = 2.0 * (s.d0 - s.d2 * k2) / a0;
    c.a2 = (s.d2 * k2 - s.d1 * k + s.d0) / a0;
    return c;
}

/** Matched design: the poles are those of the analog section sampled (z = e^sT), and the zeros are
    chosen so the magnitude equals the analog one at DC, at Nyquist and at the band frequency. Unlike
    the bilinear transform, nothing is squeezed towards Nyquist, so high bells and shelves keep their
    analog shape. Minimum phase, so the phase differs from analog; all-passes use the bilinear design,
    since magnitude matching would turn them into wires. */
inline Coeffs designMatched (const AnalogSection& s, double fc, double sampleRate) noexcept
{
    fc = clampFrequency (fc, sampleRate);
    const double w0 = 2.0 * kPi * fc / sampleRate; // band frequency, radians per sample
    const double nyquistW = kPi / w0;              // Nyquist in the section's normalised frequency

    Coeffs c;
    if (s.isFirstOrder())
    {
        const double pole = std::exp (-s.d0 / s.d1 * w0);
        c.a1 = -pole;
        const double b0sq = s.magnitudeSquared (0.0) * (1.0 - pole) * (1.0 - pole);
        const double b1sq = s.magnitudeSquared (nyquistW) * (1.0 + pole) * (1.0 + pole);
        const double r0 = std::sqrt (b0sq), r1 = std::sqrt (b1sq);
        c.b0 = 0.5 * (r0 + r1);
        c.b1 = 0.5 * (r0 - r1);
        return c;
    }

    // Poles: roots of d2 s² + d1 s + d0, scaled to radians per sample, then mapped by z = e^s.
    const double disc = s.d1 * s.d1 - 4.0 * s.d2 * s.d0;
    if (disc < 0.0)
    {
        const double sigma = -s.d1 / (2.0 * s.d2) * w0;
        const double omega = std::min (kPi, std::sqrt (-disc) / (2.0 * s.d2) * w0);
        c.a1 = -2.0 * std::exp (sigma) * std::cos (omega);
        c.a2 = std::exp (2.0 * sigma);
    }
    else
    {
        const double r = std::sqrt (disc);
        const double p1 = (-s.d1 + r) / (2.0 * s.d2) * w0, p2 = (-s.d1 - r) / (2.0 * s.d2) * w0;
        c.a1 = -(std::exp (p1) + std::exp (p2));
        c.a2 = std::exp (p1 + p2);
    }

    // |polynomial|² in the basis φ0 = cos²(ω/2), φ1 = sin²(ω/2), φ2 = sin²ω:
    // P0 φ0 + P1 φ1 + P2 φ2, with P0 = (sum)², P1 = (alternating sum)², P2 = -4·first·last.
    const double a0sq = (1.0 + c.a1 + c.a2) * (1.0 + c.a1 + c.a2);
    const double a1sq = (1.0 - c.a1 + c.a2) * (1.0 - c.a1 + c.a2);
    const double a2sq = -4.0 * c.a2;
    auto denominator = [&] (double omega)
    {
        const double p1 = std::sin (omega * 0.5) * std::sin (omega * 0.5), p0 = 1.0 - p1;
        return a0sq * p0 + a1sq * p1 + a2sq * 4.0 * p0 * p1;
    };

    const double big0 = s.magnitudeSquared (0.0) * a0sq;
    const double big1 = s.magnitudeSquared (nyquistW) * a1sq;
    const double wm = std::min (w0, 0.95 * kPi);
    const double phi1 = std::sin (wm * 0.5) * std::sin (wm * 0.5), phi0 = 1.0 - phi1, phi2 = 4.0 * phi0 * phi1;
    const double target = s.magnitudeSquared (wm / w0) * denominator (wm);
    const double big2 = (target - big0 * phi0 - big1 * phi1) / phi2;

    const double r0 = std::sqrt (big0), r1 = std::sqrt (big1);
    const double w = 0.5 * (r0 + r1);
    const double root = std::sqrt (std::max (0.0, w * w + big2));
    c.b0 = 0.5 * (w + root);
    c.b1 = 0.5 * (r0 - r1);
    c.b2 = w - c.b0;
    return c;
}

/** Matched design for any section. Impulse invariance places resonant poles well but magnitude
    matching shapes resonant zeros poorly, so a section whose zeros are sharper than its poles (a cut)
    is designed as its inverse (a boost) and then inverted. For bells and shelves that is exact. */
inline Coeffs designMatchedSection (const AnalogSection& s, double fc, double sampleRate) noexcept
{
    const bool invertible = ! s.isFirstOrder() && s.n0 > 0.0 && s.n1 > 0.0 && s.n2 > 0.0;
    if (! invertible || s.n1 * s.n1 * s.d0 * s.d2 >= s.d1 * s.d1 * s.n0 * s.n2) // compares damping without square roots
        return designMatched (s, fc, sampleRate);

    const auto boost = designMatched ({ s.d0, s.d1, s.d2, s.n0, s.n1, s.n2 }, fc, sampleRate);
    Coeffs c;
    c.b0 = 1.0 / boost.b0;
    c.b1 = boost.a1 / boost.b0;
    c.b2 = boost.a2 / boost.b0;
    c.a1 = boost.b1 / boost.b0;
    c.a2 = boost.b2 / boost.b0;
    return c;
}

/** Fills `out` with the digital sections for one band and returns how many there are. */
inline int designBand (const AnalogCascade& proto, FilterType type, PhaseMode mode, double fc, double sampleRate,
                       std::array<Coeffs, kMaxSections>& out) noexcept
{
    const bool matched = mode == PhaseMode::matched && type != FilterType::allPass;
    for (int i = 0; i < proto.count; ++i)
        out[(size_t) i] = matched ? designMatchedSection (proto.sections[(size_t) i], fc, sampleRate)
                                  : designBilinear (proto.sections[(size_t) i], fc, sampleRate);
    return proto.count;
}

/** The magnitude a band has in a given mode, in dB: what the display draws. */
inline double bandResponseDb (const AnalogCascade& proto, FilterType type, PhaseMode mode, double fc,
                              double sampleRate, double hz) noexcept
{
    double m = 1.0;
    if (mode == PhaseMode::linear)
    {
        // The linear-phase kernel follows the analog prototype up to Nyquist.
        m = hz < 0.5 * sampleRate ? proto.magnitudeSquared (hz / fc) : 1.0;
    }
    else
    {
        std::array<Coeffs, kMaxSections> sections;
        const int n = designBand (proto, type, mode, fc, sampleRate, sections);
        const double omega = 2.0 * kPi * std::min (hz, 0.4999 * sampleRate) / sampleRate;
        for (int i = 0; i < n; ++i)
            m *= sections[(size_t) i].magnitudeSquared (omega);
    }
    return 10.0 * std::log10 (std::max (m, 1.0e-30));
}
} // namespace tide::dsp
