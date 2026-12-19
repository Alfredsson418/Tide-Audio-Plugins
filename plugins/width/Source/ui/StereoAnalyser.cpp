// SPDX-License-Identifier: GPL-3.0-or-later
#include "StereoAnalyser.h"

namespace tide::width
{
namespace
{
    constexpr float kRiseSeconds = 0.05f, kFallSeconds = 0.35f; // the map: quick to light, slower to fade
    constexpr float kStatsSeconds = 0.3f;                        // the correlation meters
    constexpr float kIdleSeconds = 0.25f;
    constexpr float kRandomPhase = 0.3f;                        // no audio for this long: let the map fade

    float smoothCoeff (float dt, float seconds) { return 1.0f - std::exp (-dt / seconds); }
} // namespace

StereoAnalyser::StereoAnalyser()
    : window ((size_t) kSize), ring ((size_t) kSize), pulled ((size_t) kSize),
      fftL ((size_t) kSize * 2), fftR ((size_t) kSize * 2),
      heat ((size_t) (kRows * kColumns)), heatCross (heat.size()), heatMag (heat.size()), bright (heat.size()), anti (heat.size()),
      frame (heat.size()), frameCross (heat.size()), frameMag (heat.size())
{
    // Hann, scaled to a mean of 1 so a full-scale sine reads about 0 dB whatever the FFT size.
    for (int i = 0; i < kSize; ++i)
        window[(size_t) i] = 1.0f - std::cos (2.0f * juce::MathConstants<float>::pi * (float) i / (float) kSize);
}

float StereoAnalyser::rowFrequency (float row) noexcept
{
    return kMinHz * std::pow (kMaxHz / kMinHz, row / (float) (kRows - 1));
}

float StereoAnalyser::rowForFrequency (float hz) noexcept
{
    return (float) (kRows - 1) * std::log (juce::jlimit (kMinHz, kMaxHz, hz) / kMinHz) / std::log (kMaxHz / kMinHz);
}

void StereoAnalyser::update (StereoFifo& fifo, double sampleRate, float dt)
{
    int got = 0;
    for (int n; (n = fifo.pull (pulled.data(), kSize)) > 0;)
    {
        for (int i = 0; i < n; ++i)
        {
            ring[(size_t) writePos] = pulled[(size_t) i];
            writePos = (writePos + 1) & (kSize - 1);
        }
        got += n;
    }

    if (got > 0)
    {
        idleSeconds = 0.0f;
        analyse (sampleRate, dt);
    }
    else if ((idleSeconds += dt) > kIdleSeconds)
    {
        decay (dt); // the host stopped calling us: let the map go dark instead of freezing
    }
}

void StereoAnalyser::clearFrame()
{
    std::fill (frame.begin(), frame.end(), 0.0f);
    std::fill (frameCross.begin(), frameCross.end(), 0.0f);
    std::fill (frameMag.begin(), frameMag.end(), 0.0f);
    frameRows.fill ({});
}

void StereoAnalyser::decay (float dt)
{
    clearFrame();
    analyse (0.0, dt);
}

void StereoAnalyser::analyse (double sampleRate, float dt)
{
    if (sampleRate > 0.0)
    {
        for (int i = 0; i < kSize; ++i)
        {
            const auto& f = ring[(size_t) ((writePos + i) & (kSize - 1))];
            fftL[(size_t) i] = f.l * window[(size_t) i];
            fftR[(size_t) i] = f.r * window[(size_t) i];
        }
        fft.performRealOnlyForwardTransform (fftL.data(), true);
        fft.performRealOnlyForwardTransform (fftR.data(), true);

        clearFrame();

        const float binHz = (float) sampleRate / (float) kSize;
        const float norm = 4.0f / ((float) kSize * (float) kSize); // |X|^2 -> peak amplitude^2 of a sine
        const int lastBin = kSize / 2 - 1;

        auto bin = [&] (int k) {
            const std::complex<float> l { fftL[(size_t) (2 * k)], fftL[(size_t) (2 * k + 1)] };
            const std::complex<float> r { fftR[(size_t) (2 * k)], fftR[(size_t) (2 * k + 1)] };
            return RowStats { std::norm (l) * norm, std::norm (r) * norm, (l * std::conj (r)).real() * norm };
        };
        auto deposit = [&] (int row, const RowStats& s, float weight) {
            const float power = 0.5f * (s.ll + s.rr) * weight;
            if (power <= 1.0e-14f)
                return;
            const float pos = (s.rr - s.ll) / (s.ll + s.rr);
            const float cross = s.lr * weight, mag = std::sqrt (s.ll * s.rr) * weight;
            const float c = columnForPosition (pos);
            const int c0 = juce::jlimit (0, kColumns - 1, (int) c);
            const int c1 = juce::jmin (kColumns - 1, c0 + 1);
            const float t = c - (float) c0;
            frame[index (row, c0)] += power * (1.0f - t);
            frame[index (row, c1)] += power * t;
            frameCross[index (row, c0)] += cross * (1.0f - t);
            frameCross[index (row, c1)] += cross * t;
            frameMag[index (row, c0)] += mag * (1.0f - t);
            frameMag[index (row, c1)] += mag * t;
            auto& stats = frameRows[(size_t) row];
            stats.ll += s.ll * weight;
            stats.rr += s.rr * weight;
            stats.lr += s.lr * weight;
        };

        for (int row = 0; row < kRows; ++row)
        {
            const float lo = rowFrequency ((float) row - 0.5f), hi = rowFrequency ((float) row + 0.5f);
            const int kLo = juce::jmax (1, (int) std::ceil (lo / binHz));
            const int kHi = juce::jmin (lastBin, (int) std::floor (hi / binHz));
            if (kLo <= kHi)
            {
                for (int k = kLo; k <= kHi; ++k)
                    deposit (row, bin (k), 1.0f); // each bin at its own position
            }
            else
            {
                // Narrower than a bin (the low rows): interpolate between the two nearest, scaled to the
                // row's share of a bin so the brightness per octave stays even.
                const float kf = juce::jlimit (1.0f, (float) lastBin, rowFrequency ((float) row) / binHz);
                const int k0 = juce::jmin (lastBin - 1, (int) kf);
                const float t = kf - (float) k0;
                const auto a = bin (k0), b = bin (k0 + 1);
                const RowStats s { a.ll + (b.ll - a.ll) * t, a.rr + (b.rr - a.rr) * t, a.lr + (b.lr - a.lr) * t };
                deposit (row, s, (hi - lo) / binHz);
            }
        }
    }

    // Smooth over time: the map rises quickly and fades slowly; the meters move evenly.
    const float rise = smoothCoeff (dt, kRiseSeconds), fall = smoothCoeff (dt, kFallSeconds), stats = smoothCoeff (dt, kStatsSeconds);
    for (size_t i = 0; i < heat.size(); ++i)
    {
        const float k = frame[i] > heat[i] ? rise : fall;
        heat[i] += (frame[i] - heat[i]) * k;
        // The phase terms average evenly, so random phases cancel out over a few frames.
        heatCross[i] += (frameCross[i] - heatCross[i]) * stats;
        heatMag[i] += (frameMag[i] - heatMag[i]) * stats;
    }
    for (int row = 0; row < kRows; ++row)
    {
        auto& s = rows[(size_t) row];
        const auto& f = frameRows[(size_t) row];
        s.ll += (f.ll - s.ll) * stats;
        s.rr += (f.rr - s.rr) * stats;
        s.lr += (f.lr - s.lr) * stats;
    }

    // Display values, softened across a column either side so single bins don't look like specks.
    const float range = kTopDb - kFloorDb;
    columns.fill (0.0f);
    for (int row = 0; row < kRows; ++row)
        for (int c = 0; c < kColumns; ++c)
        {
            const auto i = index (row, c);
            const float left = heat[index (row, juce::jmax (0, c - 1))], right = heat[index (row, juce::jmin (kColumns - 1, c + 1))];
            const float h = 0.5f * heat[i] + 0.25f * (left + right);
            const float db = 10.0f * std::log10 (h + 1.0e-20f);
            bright[i] = juce::jlimit (0.0f, 1.0f, (db - kFloorDb) / range);
            // Random phases average to about +-0.25 over the meters' time: only what is clearly
            // more inverted than that counts.
            const float inverted = heatMag[i] > 1.0e-20f ? -heatCross[i] / heatMag[i] : 0.0f;
            anti[i] = juce::jlimit (0.0f, 1.0f, (inverted - kRandomPhase) / (1.0f - kRandomPhase));
            columns[(size_t) c] += h;
        }
    for (auto& c : columns)
        c = juce::jlimit (0.0f, 1.0f, (10.0f * std::log10 (c + 1.0e-20f) - (kFloorDb + 12.0f)) / range);
}

float StereoAnalyser::correlation (float loHz, float hiHz) const noexcept
{
    RowStats sum;
    const int r0 = juce::jlimit (0, kRows - 1, juce::roundToInt (rowForFrequency (loHz)));
    const int r1 = juce::jlimit (0, kRows - 1, juce::roundToInt (rowForFrequency (hiHz)));
    for (int r = r0; r <= r1; ++r)
    {
        sum.ll += rows[(size_t) r].ll;
        sum.rr += rows[(size_t) r].rr;
        sum.lr += rows[(size_t) r].lr;
    }
    if (sum.ll + sum.rr < 1.0e-9f) // under about -90 dB: nothing to measure
        return 1.0f;
    return juce::jlimit (-1.0f, 1.0f, sum.lr / std::sqrt (sum.ll * sum.rr + 1.0e-30f));
}

bool StereoAnalyser::hasSignal (float loHz, float hiHz) const noexcept
{
    float total = 0.0f;
    const int r0 = juce::jlimit (0, kRows - 1, juce::roundToInt (rowForFrequency (loHz)));
    const int r1 = juce::jlimit (0, kRows - 1, juce::roundToInt (rowForFrequency (hiHz)));
    for (int r = r0; r <= r1; ++r)
        total += rows[(size_t) r].ll + rows[(size_t) r].rr;
    return total > 1.0e-9f;
}
} // namespace tide::width
