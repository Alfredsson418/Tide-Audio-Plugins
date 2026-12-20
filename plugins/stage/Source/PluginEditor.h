// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "PluginProcessor.h"

#include <tide_style/tide_style.h>

namespace tide::stage
{
/** The editor lays out one fixed-size design (kBaseWidth x kBaseHeight) and scales it with an
    affine transform. Everything is vector-drawn, so it is sharp at any size and on Retina screens. */
class TideStageEditor final : public juce::AudioProcessorEditor
{
public:
    static constexpr int kBaseWidth = 1000, kBaseHeight = 640;

    explicit TideStageEditor (TideStageProcessor&);
    ~TideStageEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Updates meters and displays for one display frame. Called on every vertical blank;
        `nowSeconds` is a monotonic clock. The snapshot tool calls it with simulated time. */
    void advanceFrame (double nowSeconds);

private:
    class Content;

    TideStageProcessor& stageProcessor;
    tide::LookAndFeel lookAndFeel; // must outlive every child component
    std::unique_ptr<Content> content;
    juce::TooltipWindow tooltips { this, 700 };
    double lastFrameTime = 0.0;

    // Display frames and audio blocks don't line up: a frame can arrive before the next block.
    std::uint32_t lastBlockCount = 0;
    float secondsWithoutAudio = 0.0f;
    float heldOut = 0.0f, heldDirect = 0.0f, heldReflections = 0.0f;
    tide::FrameClock vblank; // 30 fps in a lite build

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TideStageEditor)
};
} // namespace tide::stage
