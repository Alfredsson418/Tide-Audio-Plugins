// SPDX-License-Identifier: GPL-3.0-or-later
#include "SpectrumAnalyser.h"

namespace tide::shape
{
SpectrumAnalyser::SpectrumAnalyser()
    : ring ((size_t) kSize, 0.0f), scratch (4096, 0.0f), fftData ((size_t) kSize * 2, 0.0f), levels ((size_t) kNumPoints, -120.0f)
{
}

float SpectrumAnalyser::frequencyAt (int point) noexcept
{
    return kMinHz * std::pow (kMaxHz / kMinHz, (float) point / (float) (kNumPoints - 1));
}

void SpectrumAnalyser::update (AnalyzerFifo& fifo, double sampleRate, float dt)
{
    int received = 0;
    for (int n; (n = fifo.pull (scratch.data(), (int) scratch.size())) > 0;)
    {
        if (onSamples)
            onSamples (scratch.data(), n);
        for (int i = 0; i < n; ++i)
        {
            ring[(size_t) writePos] = scratch[(size_t) i];
            writePos = (writePos + 1) & (kSize - 1);
        }
        received += n;
    }

    // Falling ballistics: the curve drops at a fixed rate, so it reads as a calm, continuous shape.
    const float fall = 45.0f * dt;

    if (received == 0)
    {
        for (auto& l : levels)
            l = juce::jmax (-120.0f, l - fall);
        return;
    }

    for (int i = 0; i < kSize; ++i)
        fftData[(size_t) i] = ring[(size_t) ((writePos + i) & (kSize - 1))];
    std::fill (fftData.begin() + kSize, fftData.end(), 0.0f);
    window.multiplyWithWindowingTable (fftData.data(), (size_t) kSize);
    fft.performFrequencyOnlyForwardTransform (fftData.data(), true);

    const float binHz = (float) sampleRate / (float) kSize;
    const float norm = 2.0f / (float) kSize; // full-scale sine -> 0 dB
    const int maxBin = kSize / 2 - 1;

    for (int p = 0; p < kNumPoints; ++p)
    {
        // Each display point covers the bins between its neighbours (geometric midpoints).
        const float f = frequencyAt (p);
        const float lo = f / std::pow (kMaxHz / kMinHz, 0.5f / (float) (kNumPoints - 1));
        const float hi = f * std::pow (kMaxHz / kMinHz, 0.5f / (float) (kNumPoints - 1));
        const int b0 = juce::jlimit (1, maxBin, (int) std::floor (lo / binHz));
        const int b1 = juce::jlimit (b0, maxBin, (int) std::ceil (hi / binHz));

        float mag = 0.0f;
        if (b1 - b0 <= 1)
        {
            // Fewer bins than points (low frequencies): interpolate.
            const float pos = juce::jlimit (1.0f, (float) maxBin, f / binHz);
            const int i0 = (int) pos;
            const float frac = pos - (float) i0;
            mag = fftData[(size_t) i0] + frac * (fftData[(size_t) juce::jmin (maxBin, i0 + 1)] - fftData[(size_t) i0]);
        }
        else
        {
            for (int b = b0; b <= b1; ++b)
                mag = juce::jmax (mag, fftData[(size_t) b]);
        }

        const float tilt = 3.0f * std::log2 (f / 1000.0f);
        const float db = juce::Decibels::gainToDecibels (mag * norm, -120.0f) + tilt;
        auto& l = levels[(size_t) p];
        l = db > l ? db : juce::jmax (db, l - fall);
    }
}
} // namespace tide::shape
