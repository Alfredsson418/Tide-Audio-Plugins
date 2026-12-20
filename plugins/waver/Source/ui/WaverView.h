// Two cycles of the modulation against the beat, split at a centre line: the gain the left (or,
// in harmonic mode, the lows) gets rises above it and the right's (or the highs') hangs below, with
// a playhead where the LFO is now.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../Parameters.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

#include <array>

namespace tide::waver
{
class WaverView : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    static constexpr int kCycles = 2;

    WaverView();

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
    /** half 0 is the upper one (left or lows), 1 the lower (right or highs); gain 0 sits on the centre line. */
    float yForGain (float g, int half) const noexcept;
    float gainMax() const noexcept;
    /** The two curves the view draws, at cycle position c. */
    std::array<float, 2> curveGains (double c) const noexcept;

    void drawStaticLayer (juce::Graphics&);
    void paintBackground (juce::Graphics&);
    void paintGrid (juce::Graphics&);
    void paintCurves (juce::Graphics&);
    void paintLive (juce::Graphics&);
    void paintLamps (juce::Graphics&);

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
} // namespace tide::waver
