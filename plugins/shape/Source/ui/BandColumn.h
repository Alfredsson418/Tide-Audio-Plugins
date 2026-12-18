// One band's controls in the strip under the display: on/off, type, frequency, gain, Q, slope, channel.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Controls.h"

namespace tide::shape
{
class BandColumn : public juce::Component
{
public:
    BandColumn (juce::AudioProcessorValueTreeState&, int band);

    /** Once per frame: dims what the band's type doesn't use and shows the channel switch when
        bands can be placed on one channel. Repaints only what changed. */
    void update (int channelMode, bool isSelected);

    std::function<void (int)> onSelect;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    int band;
    juce::Colour colour;
    juce::RangedAudioParameter &onParam, &typeParam;
    tide::PowerButton power;
    ChoiceButton type;
    ValueField freq, gain, q;
    ChoiceButton slope;
    tide::Segmented placeLeftRight, placeMidSide;
    bool selected = false, wasOn = false;
    int lastChannelMode = -1, lastType = -1;
};
} // namespace tide::shape
