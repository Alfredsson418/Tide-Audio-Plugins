// The stereo field Width works on: left to right is the position, bottom to top the frequency,
// brightness the energy, and red what is out of phase. Each band is a bracket over its range of
// frequencies: drag its edges for the width, its middle to move it, and the lines between bands
// for the crossovers. Bass mono shades the bottom; drag its line. Each band's correlation is on
// the right. Option-click resets.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../Parameters.h"
#include "StereoAnalyser.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

#include <array>

namespace tide::width
{
class StereoMap : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    /** How far past the speakers (position +-1) the map reaches, for widths over 100 %. */
    static constexpr float kPositionRange = 1.5f;

    explicit StereoMap (juce::AudioProcessorValueTreeState&);

    /** Once per frame: the settings and the latest analysis. */
    void setFrame (const dsp::EngineParams&, const StereoAnalyser&, bool monoInput);

    /** The part of the view not covered by glass, in local coordinates. Live drawing stays inside it. */
    void setClearArea (juce::Rectangle<float> area);

    /** Changes whenever what lies under the glass changes. */
    juce::String staticKey() const;

    float xForPosition (float pos) const noexcept;
    float yForFreq (float hz) const noexcept;

    /** The frequencies a band covers, with the bands past the count merged into the last. */
    static std::pair<float, float> bandRange (const dsp::EngineParams&, int band) noexcept;

    /** Where a hard-left (or hard-right) source of a band ends up: -1..1 between the speakers,
        beyond them when the band makes it partly out of phase. */
    static std::pair<float, float> bandEdges (const dsp::EngineParams&, int band) noexcept;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    enum class Kind { none, crossover, mono, body, leftEdge, rightEdge };
    struct Target
    {
        Kind kind = Kind::none;
        int index = 0; // the crossover or band
        bool operator== (const Target& o) const noexcept { return kind == o.kind && index == o.index; }
    };

    float freqForY (float y) const noexcept;
    Target targetAt (juce::Point<float>) const;
    juce::ParameterAttachment* attachmentFor (Target) const;
    juce::RangedAudioParameter* paramFor (Target) const;
    void setFromMouse (const juce::MouseEvent&);

    void drawStaticLayer (juce::Graphics&);
    void paintBackground (juce::Graphics&);
    void paintGrid (juce::Graphics&);
    void paintBandFills (juce::Graphics&);
    void paintField (juce::Graphics&);
    void paintBandEdges (juce::Graphics&);
    void paintMono (juce::Graphics&);
    void paintCrossovers (juce::Graphics&);
    void paintCorrelation (juce::Graphics&);

    struct Bound
    {
        juce::RangedAudioParameter* param = nullptr;
        std::unique_ptr<juce::ParameterAttachment> attachment; // carries the drag gestures
    };
    std::array<Bound, dsp::kNumCrossovers> crossovers;
    std::array<Bound, dsp::kMaxBands> widths, pans;
    Bound monoFreq;

    dsp::EngineParams params;
    std::array<float, dsp::kMaxBands> correlations {};
    std::array<bool, dsp::kMaxBands> bandHasSignal {};
    bool monoIn = false;

    juce::Image field { juce::Image::ARGB, StereoAnalyser::kColumns, StereoAnalyser::kRows, true };
    juce::Rectangle<float> clear, plot;
    Target hover, dragging;
    float dragStartValue = 0.0f, dragStartX = 0.0f;

    struct StaticLayer
    {
        juce::Image image;
        juce::String key;
        float scale = 0.0f;
    };
    StaticLayer staticLayers[2]; // screen scale and backdrop-capture scale
    int nextStaticLayer = 0;
};
} // namespace tide::width
