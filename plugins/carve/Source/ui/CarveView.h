// The spectrum Carve works on: the key's level in each band rising from the bottom in violet, the
// track's level as it comes in drawn over it as a white line on the same scale, and the cut carved
// into the track hanging from the top in amber. Drag the threshold (violet line),
// the depth (amber line) and the two edges of the frequency range.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../Parameters.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

#include <array>

namespace tide::carve
{
class CarveView : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    explicit CarveView (juce::AudioProcessorValueTreeState&);

    /** Once per frame: the settings, each band's key and track level (dB RMS) and each bell's gain (dB). */
    void setFrame (const dsp::EngineParams&, const std::array<float, dsp::kNumBands>& keyDb,
                   const std::array<float, dsp::kNumBands>& trackDb, const std::array<float, dsp::kNumBands>& bellDb,
                   int activeBands, double sampleRate);

    /** The part of the view not covered by glass, in local coordinates. Live drawing stays inside it. */
    void setClearArea (juce::Rectangle<float> area);

    /** Changes whenever what lies under the glass changes. */
    juce::String staticKey() const;

    float xForFreq (float hz) const noexcept;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    enum class Handle { none, threshold, depth, low, high };

    float freqForX (float x) const noexcept;
    float yForKey (float db) const noexcept;   // the key scale: rising from the bottom
    float keyForY (float y) const noexcept;
    float yForCut (float db) const noexcept;   // the cut scale: hanging from the top
    float cutForY (float y) const noexcept;
    Handle handleAt (juce::Point<float>) const;
    juce::RangedAudioParameter* paramFor (Handle) const;
    void setFromMouse (Handle, juce::Point<float>);

    void drawStaticLayer (juce::Graphics&);
    void paintBackground (juce::Graphics&);
    void paintGrid (juce::Graphics&);
    void paintKey (juce::Graphics&);
    void paintTrack (juce::Graphics&);
    void paintCut (juce::Graphics&);
    void paintHandles (juce::Graphics&);

    juce::RangedAudioParameter &threshold, &depth, &low, &high;
    std::array<std::unique_ptr<juce::ParameterAttachment>, 4> attachments; // carry the drag gestures

    dsp::EngineParams params;
    std::array<float, dsp::kNumBands> key {}, track {}, bells {};
    int numActive = dsp::kNumBands;
    double sampleRate = 48000.0;

    juce::Rectangle<float> clear, plot;
    std::vector<float> curveFreqs, curveDb;
    Handle hover = Handle::none, dragging = Handle::none;

    struct StaticLayer
    {
        juce::Image image;
        juce::String key;
        float scale = 0.0f;
    };
    StaticLayer staticLayers[2]; // screen scale and backdrop-capture scale
    int nextStaticLayer = 0;
};
} // namespace tide::carve
