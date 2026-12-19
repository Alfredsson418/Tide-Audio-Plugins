// Gain-reduction meter and scrolling history.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

namespace tide::press
{
/** Vertical gain-reduction meter, 0 dB at the top, with peak hold and a numeric readout. Click to reset the hold. */
class GainReductionMeter : public juce::Component,
                           public juce::SettableTooltipClient
{
public:
    static constexpr float kRangeDb = 24.0f;

    GainReductionMeter();
    void update (float gainReductionDb, float dt);
    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    float yFor (float db, juce::Rectangle<float> bar) const noexcept;

    float level = 0.0f, peak = 0.0f, peakAge = 0.0f;
};

/** An analogue gain-reduction needle, inset in the display's corner. It swings like a VU meter:
    weighted, about 300 ms to settle, with a little overshoot, so it reads the compressor's push
    rather than every peak. Its scale is cached; only the needle is drawn each frame. */
class NeedleMeter : public juce::Component
{
public:
    static constexpr float kRangeDb = 20.0f;

    NeedleMeter();
    void update (float gainReductionDb, float dt);
    void paint (juce::Graphics&) override;

private:
    float angleFor (float db) const noexcept;
    juce::Point<float> pivot() const noexcept;
    void paintHood (juce::Graphics&);
    void paintScale (juce::Graphics&);

    float position = 0.0f, velocity = 0.0f; // the needle, in dB of reduction
    float shown = -1.0f;
    juce::Image scale, hood;
    float scaleFor = 0.0f;
};

/** Scrolling history: gain reduction hanging from the top, sidechain level and threshold underneath. */
class HistoryView : public juce::Component
{
public:
    static constexpr float kSeconds = 6.0f;
    static constexpr float kPointsPerSecond = 60.0f;

    explicit HistoryView (juce::RangedAudioParameter& threshold);

    /** Feed with the maxima since the previous frame. Scrolls at a fixed rate whatever the display refresh rate. */
    void update (float gainReductionDb, float sidechainDb, float dt);
    void paint (juce::Graphics&) override;

private:
    struct Point { float gr = 0.0f, sc = -120.0f; };

    juce::RangedAudioParameter& threshold;
    std::vector<Point> points;
    int head = 0;
    float accumulated = 0.0f;
    Point pending;
};
} // namespace tide::press
