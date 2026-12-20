// The spectrum Carve works on, all on one level scale (dB RMS per band): the key filled in violet,
// brighter above the threshold; the track in Carve's blue, dashed as it comes in and solid as it
// goes out; and the cut as the amber gap between those two lines. The dotted amber line is the
// floor the cut can reach (the track in, less the depth). Drag the threshold, the floor and the two
// edges of the frequency range; Option-click resets.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../Parameters.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

#include <array>
#include <vector>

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
    float yForLevel (float db) const noexcept;
    float levelForY (float y) const noexcept;
    /** A curve's value at x, between its sample points. */
    float curveAt (const std::vector<float>& curve, float x) const noexcept;
    bool inRange (float x) const noexcept;
    Handle handleAt (juce::Point<float>) const;
    juce::RangedAudioParameter* paramFor (Handle) const;
    void setFromMouse (Handle, juce::Point<float>);

    /** Bands to curve: smooth between band centres, at every sample point. */
    void sampleBands (const std::array<float, dsp::kNumBands>& db, std::vector<float>& out) const;
    juce::Path linePath (const std::vector<float>& curve) const;
    juce::Path areaPath (const std::vector<float>& curve) const; // down to the floor of the scale

    void drawStaticLayer (juce::Graphics&);
    void paintBackground (juce::Graphics&);
    void paintGrid (juce::Graphics&);
    void paintKey (juce::Graphics&);
    void paintTrack (juce::Graphics&);
    void paintHandles (juce::Graphics&);
    void paintLacquer (juce::Graphics&); // cached: the disc, its grooves and label
    void paintLathe (juce::Graphics&);   // live: the groove being cut and the cutting head
    juce::Point<float> discCentre() const noexcept;
    float discRadius() const noexcept;
    int grooveStepUnderStylus() const noexcept;

    juce::RangedAudioParameter &threshold, &depth, &low, &high;
    std::array<std::unique_ptr<juce::ParameterAttachment>, 4> attachments; // carry the drag gestures

    dsp::EngineParams params;
    std::array<float, dsp::kNumBands> key {}, track {}, bells {};
    int numActive = dsp::kNumBands;
    double sampleRate = 48000.0;

    juce::Rectangle<float> clear, plot;
    // One entry per sample point across the plot, so the cut's area lines up with both track lines.
    std::vector<float> curveX, curveFreqs, keyCurve, inCurve, outCurve;
    Handle hover = Handle::none, dragging = Handle::none;

    // The lathe: how far the disc has turned, and the groove cut over its last revolution: at each
    // angle on the disc, the cut's strength (0..1) and where the head was (0 at the rim, 1 at the label).
    static constexpr int kGrooveSteps = 240;
    std::array<float, kGrooveSteps> groove {}, grooveTravel {};
    float headTravel = 0.3f; // where the cutting head is now, gliding toward the cut's frequency
    float discTurn = 0.0f; // radians
    int lastGrooveStep = -1;
    double lastFrameSeconds = 0.0;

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
