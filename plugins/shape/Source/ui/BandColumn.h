// One band's controls in the strip under the display: on/off and type, then either the EQ page
// (frequency, gain, Q, slope, channel) or the dynamics page (threshold, range, ratio, times, key).
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Controls.h"

namespace tide::shape
{
class BandColumn : public juce::Component
{
public:
    BandColumn (juce::AudioProcessorValueTreeState&, int band);

    enum class Page { eq, dynamics };

    /** Once per frame: shows the page, dims what the band's type and the phase mode don't use, and
        shows the channel switch when bands can be placed on one channel. Repaints only what changed. */
    void update (Page, int channelMode, bool linearPhase, bool isSelected);

    std::function<void (int)> onSelect;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    int band;
    juce::Colour colour;
    juce::RangedAudioParameter &onParam, &typeParam, &dynamicParam;
    tide::PowerButton power;
    ChoiceButton type;
    ValueField freq, gain, q;
    ChoiceButton slope;
    tide::Segmented placeLeftRight, placeMidSide;
    tide::Segmented dynamic;
    ValueField threshold, range, ratio, attack, release;
    tide::Segmented key;
    Page page = Page::eq;
    bool selected = false, wasOn = false, wasDynamic = false, wasLinear = false;
    int lastChannelMode = -1, lastType = -1;

    std::array<juce::Component*, 6> eqControls();
    std::array<juce::Component*, 7> dynamicControls();
};
} // namespace tide::shape
