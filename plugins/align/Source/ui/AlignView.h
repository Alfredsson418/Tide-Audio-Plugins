// What Align sees, over the whole window. Above: the last hit on the key (violet) with the track as
// it goes out (Align's magenta), each scaled to its own peak, so you can see whether their first
// swings line up. Below: the offset strip, Analyse's correlation across the delay range (up in
// phase, down turned over), with the delay as a line to drag. Option-click resets the delay;
// double-click goes back to the analysed one.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../Parameters.h"
#include "../dsp/Analysis.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

#include <vector>

namespace tide::align
{
class AlignView : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    explicit AlignView (juce::AudioProcessorValueTreeState&);

    /** Once per frame: the settings, the sample rate, and whether a key is routed. */
    void setFrame (const dsp::EngineParams&, double sampleRate, bool hasKey);
    /** A new picture of the last hit: both traces, in step, `preMs` of it before the hit. */
    void setScope (const std::vector<float>& track, const std::vector<float>& key, double preMs, double sampleRate);
    void setResult (const dsp::AlignResult&);

    /** The part of the view not covered by glass, in local coordinates. Live drawing stays inside it. */
    void setClearArea (juce::Rectangle<float> area);
    /** Changes whenever what lies under the glass changes. */
    juce::String staticKey() const;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    float xForTime (float ms) const noexcept;
    float xForDelay (float ms) const noexcept;
    float delayForX (float x) const noexcept;
    bool overStrip (juce::Point<float>) const noexcept;
    void setDelayFromMouse (const juce::MouseEvent&);

    void drawStaticLayer (juce::Graphics&);
    void paintBackground (juce::Graphics&);
    void paintGrid (juce::Graphics&);
    void paintScope (juce::Graphics&);
    void paintStrip (juce::Graphics&);
    void paintTape (juce::Graphics&);

    juce::RangedAudioParameter& delay;
    juce::ParameterAttachment attachment; // carries the drag gestures
    bool dragging = false;

    dsp::EngineParams params;
    double sampleRate = 48000.0;
    bool keyRouted = false;

    std::vector<float> scopeTrack, scopeKey;
    double scopePreMs = dsp::Engine::kScopePreMs, scopeRate = 48000.0;
    dsp::AlignResult result;
    bool haveResult = false;

    juce::Rectangle<float> clear, scopePlot, stripPlot;

    struct StaticLayer
    {
        juce::Image image;
        juce::String key;
        float scale = 0.0f;
    };
    StaticLayer staticLayers[2]; // screen scale and backdrop-capture scale
    int nextStaticLayer = 0;
};
} // namespace tide::align
