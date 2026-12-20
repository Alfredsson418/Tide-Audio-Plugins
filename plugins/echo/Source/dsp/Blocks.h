// Tide Echo — DSP building blocks: state-variable filter, smoothers. The fractional delay line is
// shared (tide_dsp/FractionalDelay.h).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Header-only, allocation-free after prepare() and independent of JUCE, so it can be
// unit-tested and benchmarked on its own (see tests/DspTests.cpp).
#pragma once

#include "tide_dsp/FractionalDelay.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace tide::dsp
{
constexpr double kPi = 3.14159265358979323846;

/** One-pole coefficient that reaches 1 - 1/e of a step in `ms` milliseconds at any sample rate. */
inline float timeConstantCoeff (double ms, double sampleRate, int samplesPerStep = 1) noexcept
{
    if (ms <= 0.0)
        return 0.0f;
    return (float) std::exp (-(double) samplesPerStep / (0.001 * ms * sampleRate));
}

inline float gainToDb (float gain) noexcept { return 20.0f * std::log10 (gain + 1.0e-6f); }
inline float dbToGain (float db) noexcept { return std::exp (db * 0.11512925465f); } // ln(10)/20

/** Bilinear-transform prewarp, g = tan(pi * f / fs). Cutoff is clamped to a safe range. */
inline float prewarp (double freqHz, double sampleRate) noexcept
{
    const double f = std::clamp (freqHz, 1.0, 0.49 * sampleRate);
    return (float) std::tan (kPi * f / sampleRate);
}

/** Linear per-sample ramp toward a target, for gains that must not zipper. */
struct LinearSmoother
{
    float current = 0.0f, target = 0.0f, step = 0.0f;
    int remaining = 0, rampLength = 1;

    void prepare (double sampleRate, double rampMs) noexcept { rampLength = std::max (1, (int) (sampleRate * rampMs * 0.001)); }
    void snap (float v) noexcept { current = target = v; remaining = 0; }
    void setTarget (float v) noexcept
    {
        if (std::abs (v - target) <= 1.0e-9f * std::max (1.0f, std::abs (v)))
            return;
        target = v;
        remaining = rampLength;
        step = (target - current) / (float) rampLength;
    }
    inline float next() noexcept
    {
        if (remaining <= 0)
            return current;
        current = (--remaining == 0) ? target : current + step;
        return current;
    }
};

/** Second-order Butterworth high- or low-pass as a topology-preserving (trapezoidal)
    state-variable filter. Its cutoff can glide every few samples without the
    instability a direct-form biquad shows under modulation, which matters inside a
    feedback loop. */
struct Svf
{
    static constexpr float kButterworthDamping = 1.41421356f; // 1/Q, Q = 0.707

    float a1 = 1.0f, a2 = 0.0f, a3 = 0.0f;
    float s1 = 0.0f, s2 = 0.0f;

    void setCutoff (float g) noexcept
    {
        a1 = 1.0f / (1.0f + g * (g + kButterworthDamping));
        a2 = g * a1;
        a3 = g * a2;
    }

    void reset() noexcept { s1 = s2 = 0.0f; }

    /** Returns the low-pass output and writes the high-pass one, from one pass of the state. */
    inline float process (float x, float& highpass) noexcept
    {
        const float v3 = x - s2;
        const float v1 = a1 * s1 + a2 * v3; // band-pass
        const float v2 = s2 + a2 * s1 + a3 * v3; // low-pass
        s1 = 2.0f * v1 - s1;
        s2 = 2.0f * v2 - s2;
        highpass = x - kButterworthDamping * v1 - v2;
        return v2;
    }

    /** Analog magnitudes at frequency ratio f / fc, for the display. */
    static float lowpassMagnitude (float ratio) noexcept { return 1.0f / std::sqrt (1.0f + ratio * ratio * ratio * ratio); }
    static float highpassMagnitude (float ratio) noexcept
    {
        const float r2 = ratio * ratio;
        return r2 / std::sqrt (1.0f + r2 * r2);
    }
};

/** Transparent below 1.0 (0 dBFS), then bends smoothly toward 2.0. Keeps the feedback loop
    bounded at 100 % feedback without colouring repeats at normal levels. */
inline float softLimit (float x) noexcept
{
    const float m = std::abs (x);
    if (m <= 1.0f)
        return x;
    const float y = 1.0f + std::tanh (m - 1.0f);
    return x < 0.0f ? -y : y;
}

} // namespace tide::dsp
