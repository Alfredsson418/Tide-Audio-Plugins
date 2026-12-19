// UI-thread spectrum analysis. The audio thread only copies samples into a FIFO; the FFT runs here.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "AnalyzerFifo.h"

#include <juce_dsp/juce_dsp.h>

namespace tide
{
class SpectrumAnalyser
{
public:
    static constexpr int kOrder = 12;
    static constexpr int kSize = 1 << kOrder;
    static constexpr int kNumPoints = 300;
    static constexpr float kMinHz = 20.0f, kMaxHz = 20000.0f;

    SpectrumAnalyser();

    /** Sees every sample drained from the FIFO, before analysis (for anything else that needs the samples, such as Shape's band lights). */
    std::function<void (const float*, int)> onSamples;

    /** Drains the FIFO and updates the smoothed curve. dt: seconds since the last call. */
    void update (AnalyzerFifo& fifo, double sampleRate, float dt);

    /** dBFS (with a +3 dB/oct display tilt around 1 kHz) at kNumPoints log-spaced frequencies. */
    const std::vector<float>& getLevels() const noexcept { return levels; }

    static float frequencyAt (int point) noexcept;

private:
    juce::dsp::FFT fft { kOrder };
    juce::dsp::WindowingFunction<float> window { (size_t) kSize, juce::dsp::WindowingFunction<float>::hann, true };
    std::vector<float> ring, scratch, fftData, levels;
    int writePos = 0;
};
} // namespace tide
