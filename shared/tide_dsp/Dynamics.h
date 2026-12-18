// Tide suite — shared dynamics building blocks: the gain computer and its smoothing, used by every
// plug-in that reacts to a level (Press's compressor, Shape's dynamic bands).
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Header-only, allocation-free and independent of JUCE. Include it as "tide_dsp/Dynamics.h", with
// shared/ on the include path.
#pragma once

#include <algorithm>
#include <cmath>
#include <vector>

namespace tide::dsp
{
/** One-pole coefficient that reaches 1 - 1/e of a step in `ms` milliseconds at any sample rate. */
inline float timeConstantCoeff (double ms, double sampleRate, int samplesPerStep = 1) noexcept
{
    if (ms <= 0.0)
        return 0.0f;
    return (float) std::exp (-(double) samplesPerStep / (0.001 * ms * sampleRate));
}

inline float powerToDb (float power) noexcept { return 10.0f * std::log10 (power + 1.0e-20f); }
inline float dbToGain (float db) noexcept { return std::exp (db * 0.11512925465f); } // ln(10)/20

/** Static curve: level in dB -> gain change in dB (<= 0), with a quadratic soft knee. */
struct GainComputer
{
    float thresholdDb = -20.0f;
    float kneeDb = 6.0f;
    float slope = -0.75f; // 1/ratio - 1

    void set (float threshold, float ratio, float knee) noexcept
    {
        thresholdDb = threshold;
        kneeDb = std::max (0.0f, knee);
        slope = 1.0f / std::max (1.0f, ratio) - 1.0f;
    }

    inline float gainDb (float levelDb) const noexcept
    {
        const float over = levelDb - thresholdDb;
        const float halfKnee = 0.5f * kneeDb;
        if (over <= -halfKnee)
            return 0.0f;
        if (over < halfKnee) // inside the knee (only reachable when kneeDb > 0)
        {
            const float d = over + halfKnee;
            return slope * d * d / (2.0f * kneeDb);
        }
        return slope * over;
    }
};

/** Attack/release smoothing of the gain change in the dB domain. */
struct GainSmoother
{
    float attackCoeff = 0.0f, releaseCoeff = 0.0f;
    float state = 0.0f;

    void setTimes (float attackMs, float releaseMs, double sampleRate) noexcept
    {
        attackCoeff = timeConstantCoeff (attackMs, sampleRate);
        releaseCoeff = timeConstantCoeff (releaseMs, sampleRate);
    }

    inline float process (float targetDb) noexcept
    {
        const float c = targetDb < state ? attackCoeff : releaseCoeff;
        state = targetDb + c * (state - targetDb);
        return state;
    }
};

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

/** Integer delay line. Storage is allocated in prepare() only. */
class DelayLine
{
public:
    void prepare (int maxDelaySamples)
    {
        int size = 1;
        while (size < maxDelaySamples + 1)
            size <<= 1;
        buffer.assign ((size_t) size, 0.0f);
        mask = size - 1;
        writePos = 0;
    }

    void clear() noexcept { std::fill (buffer.begin(), buffer.end(), 0.0f); }

    /** Writes x and returns the sample from `delay` samples ago (0 <= delay <= max). */
    inline float process (float x, int delay) noexcept
    {
        buffer[(size_t) writePos] = x;
        const float y = buffer[(size_t) ((writePos - delay) & mask)];
        writePos = (writePos + 1) & mask;
        return y;
    }

private:
    std::vector<float> buffer;
    int mask = 0, writePos = 0;
};

} // namespace tide::dsp
