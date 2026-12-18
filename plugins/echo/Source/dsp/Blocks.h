// Tide Echo — DSP building blocks: fractional delay line, state-variable filter, smoothers.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Header-only, allocation-free after prepare() and independent of JUCE, so it can be
// unit-tested and benchmarked on its own (see tests/DspTests.cpp).
#pragma once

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

/** Delay line read at fractional positions (4-point Catmull-Rom interpolation), so the
    delay time can glide smoothly. Storage is allocated in prepare() only. */
class DelayLine
{
public:
    /** Shortest readable delay: the interpolator needs one newer sample than the one it reads. */
    static constexpr float kMinDelaySamples = 2.0f;

    void prepare (int maxDelaySamples)
    {
        int size = 1;
        while (size < maxDelaySamples + 4)
            size <<= 1;
        buffer.assign ((size_t) size, 0.0f);
        mask = size - 1;
        writePos = 0;
        maxDelay = (float) maxDelaySamples;
    }

    void clear() noexcept { std::fill (buffer.begin(), buffer.end(), 0.0f); }

    /** The sample written `delay` samples before the next write. Call before write(). */
    inline float read (float delay) const noexcept
    {
        delay = std::clamp (delay, kMinDelaySamples, maxDelay);
        const int whole = (int) delay;
        const float t = delay - (float) whole;
        const int a = writePos - whole; // t = 0 reads exactly this sample; t = 1 the one before
        const float ym1 = at (a + 1), y0 = at (a), y1 = at (a - 1), y2 = at (a - 2);
        const float c1 = 0.5f * (y1 - ym1);
        const float c2 = ym1 - 2.5f * y0 + 2.0f * y1 - 0.5f * y2;
        const float c3 = 0.5f * (y2 - ym1) + 1.5f * (y0 - y1);
        return ((c3 * t + c2) * t + c1) * t + y0;
    }

    inline void write (float x) noexcept
    {
        buffer[(size_t) writePos] = x;
        writePos = (writePos + 1) & mask;
    }

private:
    inline float at (int index) const noexcept { return buffer[(size_t) (index & mask)]; }

    std::vector<float> buffer;
    int mask = 0, writePos = 0;
    float maxDelay = 0.0f;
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
