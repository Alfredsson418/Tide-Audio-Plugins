// Scrolling gain-reduction history. The meter itself is tide::NeedleMeter.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>


namespace tide::press
{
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
