// The repeats on a timeline: left channel above the centre line, right below, each as tall as it
// is loud and lit while it sounds. Drag the first left repeat to set the time, the first right
// repeat to set the offset.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../Parameters.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

#include <array>

#include <vector>

namespace tide::echo
{
class EchoView : public juce::Component,
                 public juce::SettableTooltipClient
{
public:
    static constexpr int kMaxTaps = 48;

    explicit EchoView (juce::AudioProcessorValueTreeState& state);

    /** Once per frame: the settings (with the host tempo), how lit each tap is (0..1, by index
        into getTaps(); may be shorter), how sharply the engine's repeats got louder since the last
        frame (dB, EngineMeters::maxWetRiseDb) and the seconds since then. A tap whose light jumps
        up sends a ripple out from its tip, but only if the output really rose, and as strongly as
        it did. Repaints only the clear area. */
    void setFrame (const dsp::EngineParams& params, const std::vector<float>& tapLights, float wetRiseDb, float dt);

    const std::vector<dsp::Engine::Tap>& getTaps() const noexcept { return taps; }

    /** The part of the view not covered by glass, in local coordinates. Live drawing and
        interaction stay inside it; only the background runs on underneath the glass. */
    void setClearArea (juce::Rectangle<float> area);

    /** Changes whenever what lies under the glass changes. */
    juce::String staticKey() const;

    float xForSeconds (float s) const noexcept;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    enum class Target { none, time, offset };

    float secondsForX (float x) const noexcept;
    float tapHeight (float gain) const noexcept;
    int firstTap (int channel) const noexcept;
    Target targetAt (juce::Point<float>) const;
    void chooseSpan();

    void drawStaticLayer (juce::Graphics&);
    void paintBackground (juce::Graphics&);
    void paintGrid (juce::Graphics&);
    void paintTaps (juce::Graphics&);
    void paintReadout (juce::Graphics&);
    void paintRipples (juce::Graphics&);

    juce::RangedAudioParameter &time, &note, &offset;
    juce::ParameterAttachment timeAttachment, noteAttachment, offsetAttachment;

    dsp::EngineParams params;
    std::vector<dsp::Engine::Tap> taps;
    std::vector<float> lights;

    // A ring that spreads out from a repeat's tip as it starts, fading as it grows. Fixed slots, so
    // a busy echo reuses the oldest instead of allocating.
    struct Ripple
    {
        float x = 0.0f, y = 0.0f, age = 1.0e9f, strength = 0.0f;
    };
    std::array<Ripple, 24> ripples;
    std::array<float, kMaxTaps> previousLights {};
    float recentRiseDb = 0.0f; // the output's rise over the last few frames
    float spanSeconds = 1.0f;

    juce::Rectangle<float> clear, plot;
    float centreY = 0.0f;

    struct StaticLayer
    {
        juce::Image image;
        juce::String key;
        float scale = 0.0f;
    };
    StaticLayer staticLayers[2]; // screen scale and backdrop-capture scale
    int nextStaticLayer = 0;
    Target hover = Target::none, dragging = Target::none;
    float dragStartLeftMs = 0.0f, dragStartX = 0.0f;
};
} // namespace tide::echo
