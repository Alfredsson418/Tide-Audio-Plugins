// Two cycles of the modulation against the beat: the gain each part gets (left and right, or the
// lows and highs in harmonic mode), with a playhead where the LFO is now.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../Parameters.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

#include <array>

namespace tide::pulse
{
class PulseView : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    static constexpr int kCycles = 2;

    PulseView();

    /** Once per frame: the settings, the host tempo, where the playhead is (0..kCycles, in
        cycles, phase offset included), whether the song is playing, and the gains the engine
        applies now ([0] left or lows, [1] right or highs). Repaints only the clear area. */
    void setFrame (const dsp::EngineParams&, float bpm, float playheadCycles, bool locked, std::array<float, 2> liveGains);

    /** The part of the view not covered by glass, in local coordinates. Live drawing stays
        inside it; only the background runs on underneath the glass. */
    void setClearArea (juce::Rectangle<float> area);

    /** Changes whenever what lies under the glass changes. */
    juce::String staticKey() const;

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    float xForCycles (float c) const noexcept;
    float yForGain (float g) const noexcept;
    float gainMax() const noexcept;
    /** The two curves the view draws, at cycle position c. */
    std::array<float, 2> curveGains (double c) const noexcept;
    bool showsSecondCurve() const noexcept;

    void drawStaticLayer (juce::Graphics&);
    void paintBackground (juce::Graphics&);
    void paintGrid (juce::Graphics&);
    void paintCurves (juce::Graphics&);
    void paintLive (juce::Graphics&);

    dsp::EngineParams params;
    float bpm = 120.0f, playhead = 0.0f;
    bool lockedToSong = false;
    std::array<float, 2> live { 1.0f, 1.0f };

    juce::Rectangle<float> clear, plot;

    struct StaticLayer
    {
        juce::Image image;
        juce::String key;
        float scale = 0.0f;
    };
    StaticLayer staticLayers[2]; // screen scale and backdrop-capture scale
    int nextStaticLayer = 0;
};
} // namespace tide::pulse
