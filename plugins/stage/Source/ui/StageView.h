// The stage seen from above, over the whole window. The listener sits at the bottom, in the middle;
// the sound is a light on the stage in front of them: drag it left and right and back and forth
// (Option-click puts it back). Distance runs up the stage on a log scale. Further back, the light
// grows softer and wider; it swells with the level. The room's walls are drawn around the stage,
// with the paths of the first reflections off them. "Heard from" draws where the listener is: a
// wall with a door, the club's brick, water, open country, or a small speaker where the sound is.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../Parameters.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

namespace tide::stage
{
class StageView : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    explicit StageView (juce::AudioProcessorValueTreeState&);

    /** Once per display frame: the settings, the time since the last one, and the levels going out
        (linear peaks): the direct sound, the reflections and the output. */
    void setFrame (const dsp::EngineParams&, float dt, float direct, float reflections, float out);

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
    float yFor (float metres) const noexcept;
    float metresFor (float y) const noexcept;
    float roomHalfWidth() const noexcept;
    juce::Point<float> sourcePoint() const noexcept;
    juce::Rectangle<float> roomRect() const noexcept;
    bool overSource (juce::Point<float>) const noexcept;

    void drawStaticLayer (juce::Graphics&);
    void paintBackground (juce::Graphics&);
    void paintGrid (juce::Graphics&);
    void paintRoom (juce::Graphics&);
    void paintPlace (juce::Graphics&);
    void paintSource (juce::Graphics&);
    void paintReadout (juce::Graphics&);

    juce::RangedAudioParameter &pan, &distance;
    juce::ParameterAttachment panAttachment, distanceAttachment; // carry the drag gestures
    bool hover = false, dragging = false;

    dsp::EngineParams params;
    float level = 0.0f, roomLevel = 0.0f, outLevel = 0.0f; // 0..1, smoothed
    std::array<float, dsp::kNumPlaces> amount {};           // how far each place is drawn in, following the engine's glide
    float time = 0.0f;

    juce::Image glow; // the source's light, drawn once and scaled
    juce::Rectangle<float> clear, plan;
    juce::Point<float> listener;

    struct StaticLayer
    {
        juce::Image image;
        juce::String key;
        float scale = 0.0f;
    };
    StaticLayer staticLayers[2]; // screen scale and backdrop-capture scale
    int nextStaticLayer = 0;
};
} // namespace tide::stage
