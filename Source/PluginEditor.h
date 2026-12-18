// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "PluginProcessor.h"
#include "ui/Meters.h"
#include "ui/SpectrumAnalyser.h"
#include "ui/SpectrumView.h"

#include <tide_style/tide_style.h>

namespace tide::press
{
/** The editor lays out one fixed-size design (kBaseWidth x kBaseHeight) and scales it with an
    affine transform. Everything is vector-drawn, so it is sharp at any size and on Retina screens. */
class TidePressEditor final : public juce::AudioProcessorEditor
{
public:
    static constexpr int kBaseWidth = 1000, kBaseHeight = 640;

    explicit TidePressEditor (TidePressProcessor&);
    ~TidePressEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class Content;
    void tick();

    TidePressProcessor& pressProcessor;
    tide::LookAndFeel lookAndFeel; // must outlive every child component
    std::unique_ptr<Content> content;
    juce::TooltipWindow tooltips { this, 700 };
    SpectrumAnalyser outputAnalyser, sidechainAnalyser;
    double lastFrameTime = 0.0;
    juce::VBlankAttachment vblank;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TidePressEditor)
};
} // namespace tide::press
