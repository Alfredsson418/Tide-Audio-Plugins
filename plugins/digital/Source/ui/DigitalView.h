// What Digital does, over the whole window. The spectrum in bands: a pale ghost bar for what goes
// in and a rust bar for what the codec keeps, so the gap between them is what it threw away.
// Bands that drop out sparkle as they go. The lowpass the bitrate affords is the glowing edge on
// the right: drag it to set the bitrate. Underneath, the stream: one cell per display frame,
// hollow where frames were lost. Option-click on the edge resets the bitrate. For the sampler the
// edge is its Nyquist and sets its rate; a glitch has no edge, and its stream shows the glitches.
// The character object follows the type: a MiniDisc, a sampler's pads and screen, a CD in a tray.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../Parameters.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

#include <array>
#include <functional>
#include <vector>

namespace tide::digital
{
class DigitalView : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    static constexpr int kStreamCells = 150; // one per display frame: 2.5 s at 60 Hz

    explicit DigitalView (juce::AudioProcessorValueTreeState&);

    /** Frames the codec made since the last display frame, oldest first. */
    void pushFrames (const dsp::FrameView* frames, int count);
    /** Once per display frame: the settings, the time since the last one, and the editor's light
        for what is thrown away (0..1). */
    void setFrame (const dsp::EngineParams&, float dt, float lostLight);

    /** The share of the energy the codec kept, smoothed, and whether frames were lost just now. */
    float keptShare() const noexcept { return kept; }
    float recentLoss() const noexcept { return lossFlash; }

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
    static constexpr int kBands = dsp::kDisplayBands;
    static constexpr float kFloorDb = -90.0f;

    float hzToX (float hz) const noexcept;
    float xToHz (float x) const noexcept;
    float dbToY (float db) const noexcept;
    juce::Rectangle<float> barArea (int band) const noexcept;
    bool overEdge (juce::Point<float>) const noexcept;
    /** The bitrate whose lowpass sits at hz. */
    static float bitrateForCutoff (float hz) noexcept;

    void drawStaticLayer (juce::Graphics&);
    void paintBackground (juce::Graphics&);
    void paintGrid (juce::Graphics&);
    void paintEdge (juce::Graphics&);
    void paintBars (juce::Graphics&);
    void paintStream (juce::Graphics&);
    void paintReadout (juce::Graphics&);
    void paintDisc (juce::Graphics&);
    void paintSampler (juce::Graphics&);
    void paintCd (juce::Graphics&);
    /** Where the edge sits, or 0 when the type has none. */
    float edgeHz() const noexcept;
    juce::RangedAudioParameter& edgeParameter() noexcept;
    juce::ParameterAttachment& edgeAttachment() noexcept;
    void updateTooltip();

    /** Light drawn once at the screen's resolution and then only faded: an image drawn without
        scaling is the one cheap way to put soft light on screen every frame. */
    struct GlowLayer
    {
        juce::Image image;
        juce::String key;
        juce::Rectangle<float> area;
    };
    void drawLayer (juce::Graphics&, GlowLayer&, const juce::String& key, juce::Rectangle<float> area, float opacity,
                    const std::function<void (juce::Graphics&)>& paintLight);

    juce::RangedAudioParameter& bitrate;
    juce::ParameterAttachment bitrateAttachment; // carries the drag gestures
    juce::RangedAudioParameter& rate;
    juce::ParameterAttachment rateAttachment;
    dsp::Type tooltipType = dsp::Type::codec;
    bool hover = false, dragging = false, draggingRate = false;

    dsp::EngineParams params;
    std::array<float, kBands> inDb {}, outDb {}, sparkle {};
    std::array<float, kBands> frameIn {}, frameOut {}; // the loudest of the frames since the last display frame
    bool framesArrived = false;
    float cutoffHz = 20000.0f, kept = 1.0f, lostLight = 0.0f, lossFlash = 0.0f;
    int lostThisFrame = 0, framesThisFrame = 0;
    // Rings of kStreamCells, one cell per display frame: frames lost and frames made (for the
    // readout), and what the cell shows (0 nothing, 1 frames, 2 a loss), carried over the
    // display frames that got no codec frame.
    std::vector<int> streamLost, streamFrames, streamShown;
    int streamWrite = 0;
    float framesSilent = 0.0f; // seconds since the codec last made a frame
    float discTurn = 0.0f;     // the MiniDisc's angle, radians: it spins while frames arrive and skips at a loss
    float cdTurn = 0.0f, cdRead = 0.0f; // the CD's angle, and where its laser reads, 0 inside to 1 outside
    std::array<float, 16> pads {};      // the sampler's pads, lit by hits
    std::array<float, dsp::kDisplayBands> bandAverage {}; // each band's recent level, dB, to hear hits by
    float sinceHit = 1.0f;

    juce::Image sparkleImage;
    GlowLayer edgeLayer;
    juce::Rectangle<float> clear, plot, strip;

    struct StaticLayer
    {
        juce::Image image;
        juce::String key;
        float scale = 0.0f;
    };
    StaticLayer staticLayers[2]; // screen scale and backdrop-capture scale
    int nextStaticLayer = 0;
};
} // namespace tide::digital
