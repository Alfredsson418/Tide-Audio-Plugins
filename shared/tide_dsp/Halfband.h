// Tide suite — half-band 2x oversampling: a Kaiser-windowed half-band design and one polyphase
// stage that interpolates up and decimates down with it. Cascade stages for 4x and more. Used by
// Clip's clipper and Analog's tape saturation.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Constants.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace tide::dsp
{
/** Kaiser-windowed half-band low-pass, cutoff at a quarter of its rate. Every second tap away
    from the centre is zero, which the polyphase stages below skip. */
inline std::vector<double> halfband (int taps, double beta)
{
    auto i0 = [] (double x) {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 40; ++k)
        {
            term *= (x / (2.0 * k)) * (x / (2.0 * k));
            sum += term;
        }
        return sum;
    };
    const int c = (taps - 1) / 2;
    std::vector<double> h ((size_t) taps, 0.0);
    double odd = 0.0;
    for (int k = 0; k < taps; ++k)
    {
        const int j = k - c;
        if (j == 0 || j % 2 == 0)
            continue;
        const double u = (double) j / (double) (c + 1);
        h[(size_t) k] = std::sin (kPi * j / 2.0) / (kPi * j) * i0 (beta * std::sqrt (1.0 - u * u)) / i0 (beta);
        odd += h[(size_t) k];
    }
    for (auto& v : h)
        v *= 0.5 / odd; // the odd taps sum to a half exactly: flat at DC through both phases
    h[(size_t) c] = 0.5;
    return h;
}

/** One 2x stage: interpolation up and decimation down with the same half-band. Its round trip
    delays by the filter's centre, (taps - 1) / 2 samples at its lower rate. */
class HalfbandStage
{
public:
    void prepare (const std::vector<double>& h)
    {
        const int n = (int) h.size();
        centre = (n - 1) / 2;
        for (int p = 0; p < 2; ++p)
        {
            phase[p].clear();
            for (int k = p; k < n; k += 2)
                if (h[(size_t) k] != 0.0)
                    phase[p].push_back ({ (k - p) / 2, (float) (2.0 * h[(size_t) k]) });
        }
        down.clear();
        for (int k = 0; k < n; ++k)
            if (h[(size_t) k] != 0.0)
                down.push_back ({ k, (float) h[(size_t) k] });
        upLength = centre + 2;
        downLength = n + 1;
        upHistory.assign ((size_t) upLength * 2, 0.0f);
        downHistory.assign ((size_t) downLength * 2, 0.0f);
        reset();
    }

    void reset() noexcept
    {
        std::fill (upHistory.begin(), upHistory.end(), 0.0f);
        std::fill (downHistory.begin(), downHistory.end(), 0.0f);
        upPos = downPos = 0;
    }

    /** One sample in, two out (at twice the rate). */
    inline void up (float x, float& y0, float& y1) noexcept
    {
        // The history is stored twice over, so a run of taps never wraps.
        upPos = upPos == 0 ? upLength - 1 : upPos - 1;
        upHistory[(size_t) upPos] = upHistory[(size_t) (upPos + upLength)] = x;
        const float* hist = upHistory.data() + upPos; // hist[d] = x[n - d]
        y0 = dot (phase[0], hist);
        y1 = dot (phase[1], hist);
    }

    /** Two samples in (the earlier first), one out. */
    inline float down2 (float a, float b) noexcept
    {
        push (a);
        const float* hist = downHistory.data() + downPos; // hist[k] = w[2n - k]
        float acc = 0.0f;
        for (const auto& t : down)
            acc += t.coeff * hist[t.offset];
        push (b);
        return acc;
    }

    int getCentre() const noexcept { return centre; }

private:
    struct Tap
    {
        int offset;
        float coeff;
    };

    static inline float dot (const std::vector<Tap>& taps, const float* hist) noexcept
    {
        float acc = 0.0f;
        for (const auto& t : taps)
            acc += t.coeff * hist[t.offset];
        return acc;
    }

    inline void push (float v) noexcept
    {
        downPos = downPos == 0 ? downLength - 1 : downPos - 1;
        downHistory[(size_t) downPos] = downHistory[(size_t) (downPos + downLength)] = v;
    }

    std::vector<Tap> phase[2], down;
    std::vector<float> upHistory, downHistory;
    int upLength = 1, downLength = 1, upPos = 0, downPos = 0, centre = 0;
};
} // namespace tide::dsp
