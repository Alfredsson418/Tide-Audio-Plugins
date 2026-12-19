// What Clip does, over the whole window. Left: the last three seconds scrolling by, what goes in
// (after the drive) in amber and what comes out in Clip's green over it, so the amber left showing
// is what was clipped off; the ceiling is the dashed amber line, to drag. Right: the curve, input
// against output relative to the ceiling, with the knee shaded; drag it sideways for the softness.
// Option-click resets either.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../Parameters.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

#include <vector>

namespace tide::clip
{
class ClipView : public juce::Component,
                 public juce::SettableTooltipClient
{
public:
    static constexpr int kHistory = 620; // waveform columns, one per chunk (5 ms): 3.1 s

    explicit ClipView (juce::AudioProcessorValueTreeState&);

    /** New chunks, oldest first: the driven and the clipped peak, linear. */
    void pushChunks (const float* in, const float* out, int count);
    /** Once per frame: the settings, the clipping now (dB, held by the editor), and the editor's
        two lights (0..1): how much is clipped off, and how loud the output is. */
    void setFrame (const dsp::EngineParams&, float clipDb, float clipLight, float outLight);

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

private:
    enum class Handle { none, ceiling, softness };

    /** Height above the centre line, 0..1 of the half height: linear up to 0 dBFS at 3/4, then
        squeezed, so a driven input far over full scale still fits. */
    static float levelToHeight (float amplitude) noexcept;
    static float heightToLevel (float height) noexcept;
    float ceilingY (bool upper) const noexcept;
    juce::Point<float> curvePoint (float in, float out) const noexcept; // both relative to the ceiling
    Handle handleAt (juce::Point<float>) const noexcept;

    void drawStaticLayer (juce::Graphics&);
    void paintBackground (juce::Graphics&);
    void paintGrid (juce::Graphics&);
    void paintWaveform (juce::Graphics&);
    void paintCurve (juce::Graphics&);
    void paintGlow (juce::Graphics&);
    /** A soft glow in `colour` filling the ellipse in `area`, kept inside the clear area. */
    void glow (juce::Graphics&, juce::Rectangle<float> area, juce::Colour colour, float amount);

    /** Glows drawn once at the screen's resolution and then only faded: an image drawn without
        scaling is the one cheap way to put this much soft light on screen every frame. */
    struct GlowLayer
    {
        juce::Image image;
        juce::String key;
        juce::Rectangle<float> area;
    };
    void drawLayer (juce::Graphics&, GlowLayer&, const juce::String& key, juce::Rectangle<float> area, float opacity,
                    const std::function<void (juce::Graphics&)>& paintLights);

    juce::RangedAudioParameter &ceiling, &softness;
    juce::ParameterAttachment ceilingAttachment, softnessAttachment; // carry the drag gestures
    Handle hover = Handle::none, dragging = Handle::none;
    float dragStartSoftness = 0.0f, dragStartX = 0.0f;

    dsp::EngineParams params;
    float clipDb = 0.0f, clipLight = 0.0f, outLight = 0.0f;
    juce::Image amberGlow, greenGlow; // soft round lights, the source of every glow
    GlowLayer heatTop, heatBottom;
    std::vector<float> historyIn, historyOut; // rings of kHistory
    int historyWrite = 0;
    float lastIn = 0.0f; // the newest driven peak, for the dot on the curve

    juce::Rectangle<float> clear, wavePlot, curvePlot;

    struct StaticLayer
    {
        juce::Image image;
        juce::String key;
        float scale = 0.0f;
    };
    StaticLayer staticLayers[2]; // screen scale and backdrop-capture scale
    int nextStaticLayer = 0;
};
} // namespace tide::clip
