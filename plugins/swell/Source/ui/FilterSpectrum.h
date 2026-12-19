// The Filter panel's display: the input's spectrum, the output's, and the filter's response at the
// cutoff the filter shape has reached now, so the sweep can be seen moving through the sound.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../Parameters.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

#include <vector>

namespace tide::swell
{
class FilterSpectrum : public juce::Component,
                       public juce::SettableTooltipClient
{
public:
    FilterSpectrum();

    /** Once per frame: both spectra (dB at SpectrumAnalyser points), the settings, and the filter
        shape's value now (0..1). */
    void setFrame (const std::vector<float>& inputLevels, const std::vector<float>& outputLevels,
                   const dsp::EngineParams&, float filterValue);
    void paint (juce::Graphics&) override;

private:
    float xForFreq (float hz) const noexcept;
    /** The filter's analog magnitude in dB at hz: what the trapezoidal SVF follows below ~15 kHz. */
    float responseDb (float hz) const noexcept;

    std::vector<float> input, output;
    dsp::EngineParams params;
    float cutoffHz = 1000.0f;
};
} // namespace tide::swell
