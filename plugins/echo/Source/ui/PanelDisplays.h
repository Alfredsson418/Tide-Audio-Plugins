// Small displays that sit on the glass panels: the feedback filters' response per repeat, and the duck meter.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../Parameters.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

namespace tide::echo
{
/** What the feedback loop does to the spectrum: the first repeat bright, later ones fainter and
    lower, since repeat n has passed through the filters n times and the feedback n - 1 times. */
class FilterCurve : public juce::Component
{
public:
    static constexpr int kRepeatsShown = 4;

    /** Repaints only when the settings changed. */
    void setParams (const dsp::EngineParams&);
    void paint (juce::Graphics&) override;

private:
    float xForFreq (float hz) const noexcept;
    float magnitude (float hz, int repeat) const noexcept;

    dsp::EngineParams params;
    juce::String key;
};

/** Horizontal amber bar: how far the repeats are ducked right now. */
class DuckMeter : public juce::Component
{
public:
    void update (float duckDb, float dt);
    void paint (juce::Graphics&) override;

private:
    float shown = 0.0f, peak = 0.0f, peakHold = 0.0f;
};
} // namespace tide::echo
