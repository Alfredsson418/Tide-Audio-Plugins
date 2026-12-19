// Tide Align — Analyse: measures how far the track is from the key, and whether it is turned over.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Runs on the message thread over the engine's capture, never on the audio thread: it allocates.
// Independent of JUCE, so tests/DspTests.cpp checks it against offsets it knows.
#pragma once

#include "Engine.h"

#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

namespace tide::dsp
{
inline constexpr int kCurvePoints = 600;          // the correlation drawn across the delay range
inline constexpr double kMinAnalysisSeconds = 0.2; // less than this, and the answer is a guess
inline constexpr double kSearchMarginMs = 15.0;    // searched past each end, to tell an offset out of reach

struct AlignResult
{
    bool valid = false;
    float delayMs = 0.0f;  // the delay that lines the track up with the key
    bool invert = false;   // the track is turned over against the key
    float match = 0.0f;    // how alike the two are once lined up, 0..1 (normalised correlation)
    bool outOfRange = false; // the best match lies beyond the range: delayMs is as near as it goes
    float seconds = 0.0f;  // how much sound it looked at
    std::vector<float> curve; // kCurvePoints from kMinDelayMs to kMaxDelayMs, -1..1, the peak at ±1
};

/** In-place radix-2 FFT; a.size() must be a power of two. The inverse is not scaled. */
inline void fft (std::vector<std::complex<double>>& a, bool inverse)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i)
    {
        size_t bit = n >> 1;
        for (; (j & bit) != 0; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap (a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1)
    {
        const double angle = (inverse ? 2.0 : -2.0) * kPi / (double) len;
        const std::complex<double> step (std::cos (angle), std::sin (angle));
        for (size_t start = 0; start < n; start += len)
        {
            std::complex<double> w (1.0, 0.0);
            for (size_t k = 0; k < len / 2; ++k)
            {
                const auto u = a[start + k];
                const auto v = a[start + k + len / 2] * w;
                a[start + k] = u + v;
                a[start + k + len / 2] = u - v;
                w *= step;
            }
        }
    }
}

/** Finds the delay (within kMinDelayMs..kMaxDelayMs) and polarity that line `track` up with `key`.
    Both are mono, the same length, recorded at the same time.

    A plain cross-correlation is broad wherever the two are dominated by low end, and two mics on
    one source rarely share a tone (a kick's inside mic is all click, the outside one all boom). So
    the cross spectrum is whitened first (a generalised cross-correlation, PHAT weighted with
    β < 1 to keep some of the strong bins' say), which leaves one sharp peak at the offset whatever
    the tone. Its sign is the polarity; a parabola through its top gives the fraction of a sample. */
inline AlignResult analyse (const std::vector<float>& track, const std::vector<float>& key, double sampleRate)
{
    constexpr double beta = 0.8;
    constexpr double lowHz = 30.0, highHz = 16000.0;

    AlignResult result;
    const int n = (int) std::min (track.size(), key.size());
    result.seconds = (float) (n / sampleRate);
    if (n < (int) (kMinAnalysisSeconds * sampleRate))
        return result;

    // A track that is late (lag > 0) needs a delay below 0, so the lags searched mirror the range.
    // The search goes past both ends: a peak out there means the offset is out of reach, which is
    // better said than answered with the best peak inside.
    const int maxLate = (int) std::ceil (-kMinDelayMs * 0.001 * sampleRate);
    const int maxEarly = (int) std::ceil (kMaxDelayMs * 0.001 * sampleRate);
    const int margin = (int) std::ceil (kSearchMarginMs * 0.001 * sampleRate);
    const int searchLate = maxLate + margin, searchEarly = maxEarly + margin;
    size_t m = 1;
    while (m < (size_t) (n + std::max (searchLate, searchEarly) + 1)) // padding enough that no lag searched wraps
        m <<= 1;

    // Both real signals in one complex FFT: track in the real part, key in the imaginary.
    std::vector<std::complex<double>> z (m);
    for (int i = 0; i < n; ++i)
        z[(size_t) i] = { (double) track[(size_t) i], (double) key[(size_t) i] };
    fft (z, false);

    std::vector<std::complex<double>> cross (m);
    const size_t lowBin = (size_t) std::ceil (lowHz * (double) m / sampleRate);
    const size_t highBin = (size_t) std::min ((double) m / 2 - 1, std::floor (std::min (highHz, 0.45 * sampleRate) * (double) m / sampleRate));
    double peakMagnitude = 0.0;
    for (size_t f = lowBin; f <= highBin; ++f)
    {
        const auto a = z[f], b = std::conj (z[m - f]);
        const auto x = 0.5 * (a + b);
        const auto k = std::complex<double> (0.0, -0.5) * (a - b);
        cross[f] = x * std::conj (k);
        peakMagnitude = std::max (peakMagnitude, std::abs (cross[f]));
    }
    if (peakMagnitude <= 0.0)
        return result;
    for (size_t f = lowBin; f <= highBin; ++f)
    {
        const double mag = std::abs (cross[f]);
        cross[f] = mag > 1.0e-12 * peakMagnitude ? cross[f] / std::pow (mag, beta) : 0.0;
        cross[m - f] = std::conj (cross[f]);
    }
    fft (cross, true);

    auto r = [&] (int lag) { return cross[(size_t) (lag >= 0 ? lag : (int) m + lag)].real(); };
    int best = 0;
    double bestAbs = -1.0;
    for (int lag = -searchEarly; lag <= searchLate; ++lag)
        if (std::abs (r (lag)) > bestAbs)
        {
            bestAbs = std::abs (r (lag));
            best = lag;
        }
    if (bestAbs <= 0.0)
        return result;

    const double sign = r (best) < 0.0 ? -1.0 : 1.0;
    double offset = 0.0;
    if (best > -searchEarly && best < searchLate)
    {
        const double ym = sign * r (best - 1), y0 = sign * r (best), yp = sign * r (best + 1);
        const double denominator = ym - 2.0 * y0 + yp;
        if (denominator < 0.0)
            offset = std::clamp (0.5 * (ym - yp) / denominator, -0.5, 0.5);
    }
    const double lag = best + offset;
    result.delayMs = std::clamp ((float) (-lag / sampleRate * 1000.0), kMinDelayMs, kMaxDelayMs);
    result.invert = sign < 0.0;
    result.outOfRange = lag < -maxEarly || lag > maxLate;

    // How alike they are once lined up: the plain normalised correlation at the whole-sample lag.
    {
        const int shift = (int) std::lround (lag);
        double xy = 0.0, xx = 0.0, yy = 0.0;
        for (int i = std::max (0, -shift); i < std::min (n, n - shift); ++i)
        {
            const double x = track[(size_t) (i + shift)], y = key[(size_t) i];
            xy += x * y;
            xx += x * x;
            yy += y * y;
        }
        result.match = xx > 0.0 && yy > 0.0 ? (float) std::min (1.0, std::abs (xy) / std::sqrt (xx * yy)) : 0.0f;
    }

    // The curve, by delay: each point keeps the strongest value in its slice, so the peak shows.
    result.curve.assign ((size_t) kCurvePoints, 0.0f);
    const double msPerPoint = (double) (kMaxDelayMs - kMinDelayMs) / (kCurvePoints - 1);
    for (int p = 0; p < kCurvePoints; ++p)
    {
        const double from = kMinDelayMs + (p - 0.5) * msPerPoint, to = from + msPerPoint;
        // delay D shows lag -D
        const int lagLo = std::max (-maxEarly, (int) std::ceil (-to * 0.001 * sampleRate));
        const int lagHi = std::min (maxLate, (int) std::floor (-from * 0.001 * sampleRate));
        double v = 0.0;
        for (int l = lagLo; l <= lagHi; ++l)
            if (std::abs (r (l)) > std::abs (v))
                v = r (l);
        if (lagLo > lagHi) // a slice narrower than a sample: the nearest lag
            v = r (std::clamp ((int) std::lround (-(from + to) * 0.0005 * sampleRate), -maxEarly, maxLate));
        result.curve[(size_t) p] = (float) (v / bestAbs);
    }

    result.valid = true;
    return result;
}

} // namespace tide::dsp
