// The Band panel's display: which part of the spectrum moves, and in harmonic mode where the
// lows end and the highs begin.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../Parameters.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

namespace tide::pulse
{
class BandDisplay : public juce::Component
{
public:
    /** Repaints only when the settings changed. */
    void setParams (const dsp::EngineParams&);
    void paint (juce::Graphics&) override;

    /** x (local) of a frequency, for lights that sit under the lows and the highs. */
    float xForFreq (float hz) const noexcept;

private:
    float bandWeight (float hz) const noexcept;

    dsp::EngineParams params;
    juce::String key;
};
} // namespace tide::pulse
