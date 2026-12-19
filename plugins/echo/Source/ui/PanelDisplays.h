// Small displays that sit on the glass panels: the feedback filters' response per repeat, and the ducking history.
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

/** Scrolling history of the ducking: the key's level with the threshold over it (drag it to
    set the threshold, double-click to reset it), and how far the repeats are pulled down hanging
    from the top in amber, with the amount now in the corner. */
class DuckHistory : public juce::Component,
                    public juce::SettableTooltipClient
{
public:
    static constexpr float kSeconds = 4.0f;
    static constexpr float kPointsPerSecond = 60.0f;

    explicit DuckHistory (juce::RangedAudioParameter& threshold);

    /** Feed with the maxima since the previous frame; external says the key is the side chain. */
    void update (float duckDb, float keyDb, bool external, float dt);
    void paint (juce::Graphics&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    struct Point { float duck = 0.0f, key = -120.0f; };

    juce::Rectangle<float> plotArea() const noexcept;
    float yForKey (float db) const noexcept;
    float keyForY (float y) const noexcept;
    bool nearThreshold (float y) const noexcept;

    juce::RangedAudioParameter& threshold;
    juce::ParameterAttachment thresholdAttachment;
    std::vector<Point> points;
    int head = 0;
    float accumulated = 0.0f;
    Point pending;
    float shown = 0.0f;
    bool external = false, hot = false, dragging = false;
};
} // namespace tide::echo
