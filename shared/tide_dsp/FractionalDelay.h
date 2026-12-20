// Tide suite — a delay line read at fractional positions. Used by Echo's repeats and Analog's wow
// and flutter.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <algorithm>
#include <vector>

namespace tide::dsp
{
/** Delay line read at fractional positions (4-point Catmull-Rom interpolation), so the
    delay time can glide smoothly. Storage is allocated in prepare() only. */
class FractionalDelay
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
} // namespace tide::dsp
