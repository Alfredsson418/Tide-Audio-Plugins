// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "PluginProcessor.h"
#include "ui/BandEnergy.h"

#include <tide_analysis/tide_analysis.h>
#include <tide_style/tide_style.h>

namespace tide::shape
{
/** The editor lays out one fixed-size design (kBaseWidth x kBaseHeight) and scales it with an
    affine transform. Everything is vector-drawn, so it is sharp at any size and on Retina screens. */
class TideShapeEditor final : public juce::AudioProcessorEditor
{
public:
    static constexpr int kBaseWidth = 1000, kBaseHeight = 640;

    explicit TideShapeEditor (TideShapeProcessor&);
    ~TideShapeEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    /** Updates the displays for one frame. Called on every vertical blank; `nowSeconds` is a
        monotonic clock. The snapshot tool calls it with simulated time. */
    void advanceFrame (double nowSeconds);

    /** For the snapshot tool: show a band as selected, as if it had been clicked. */
    void selectBand (int band);

private:
    class Content;

    TideShapeProcessor& shapeProcessor;
    tide::LookAndFeel lookAndFeel; // must outlive every child component
    std::unique_ptr<Content> content;
    juce::TooltipWindow tooltips { this, 700 };
    SpectrumAnalyser preAnalyser, postAnalyser;
    BandEnergy<dsp::kNumBands> bandEnergy; // fed by postAnalyser's samples
    double lastFrameTime = 0.0;
    tide::FrameClock vblank; // 30 fps in a lite build

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TideShapeEditor)
};
} // namespace tide::shape
