// What Analog does, over the whole window. On the left, the tape's speed: a trace of its pitch in
// cents scrolling past the head, dimmed where a dropout thinned the oxide and specked with crackle. On the right, the tone:
// the high end Wear leaves, over the hiss floor. Drag the knee of the curve to set Wear;
// Option-click it to reset. Both show the controls as Memory has aged them. Behind the trace, the
// medium turns at its speed: a cassette's two reels, a reel-to-reel's open reels, a video cassette,
// or a record on its platter with the tone arm moving in as Wear dulls the top (shellac's heavier
// and darker). The preset is written on the tape's label, or on the record's.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../PluginProcessor.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

#include <functional>
#include <vector>

namespace tide::analog
{
class AnalogView : public juce::Component,
                 public juce::SettableTooltipClient
{
public:
    using Chunk = TideAnalogProcessor::UiFeed::Chunk;
    static constexpr int kHistory = 400; // chunks of 10 ms: 4 s across the trace
    static constexpr float kCentsRange = 25.0f;

    explicit AnalogView (juce::AudioProcessorValueTreeState&);

    /** Chunks the engine made since the last display frame, oldest first. */
    void pushChunks (const Chunk* chunks, int count);
    /** Once per display frame: the settings, the time since the last one, and whether audio is running. */
    void setFrame (const dsp::EngineParams&, float dt, bool audio);
    /** What is written on the tape's label: the preset's name. */
    void setLabel (const juce::String& name);

    /** For the editor's lights: how far the tape is off speed just now (0..1 of the range), and
        how deep a dropout it is in (0 none, 1 silent). */
    float wobble() const noexcept { return wobbleNow; }
    float dropout() const noexcept { return dropoutNow; }
    /** A flash for crackle and clicks just now (0..1). */
    float pops() const noexcept { return popFlash; }

    /** The part of the view not covered by glass, in local coordinates. Live drawing stays inside it. */
    void setClearArea (juce::Rectangle<float> area);
    /** Changes whenever what lies under the glass changes. */
    juce::String staticKey() const;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;

private:
    static constexpr float kTopDb = 6.0f, kFloorDb = -96.0f;
    static constexpr float kLowHz = 20.0f, kHighHz = 20000.0f;

    float centsToY (float cents) const noexcept;
    float hzToX (float hz) const noexcept;
    float xToHz (float x) const noexcept;
    float dbToY (float db) const noexcept;
    /** The tone Wear leaves at hz (dB), with the effective wear w: the same blend as the engine's. */
    static float wearDb (float hz, float w) noexcept;
    juce::Point<float> knee() const noexcept;
    float reelRadius() const noexcept { return speedPlot.getHeight() * 0.36f; }
    juce::Point<float> reelCentre (int reel) const noexcept;
    static float reelPack (int reel) noexcept;
    bool overKnee (juce::Point<float>) const noexcept;

    void drawStaticLayer (juce::Graphics&);
    void paintBackground (juce::Graphics&);
    void paintGrid (juce::Graphics&);
    void paintLabel (juce::Graphics&);
    void paintReelBodies (juce::Graphics&);
    void paintReels (juce::Graphics&);
    /** The medium's object: what does not turn (cached), and what does (each frame). */
    void paintObjectBody (juce::Graphics&);
    void paintObject (juce::Graphics&);
    float recordRadius() const noexcept { return speedPlot.getHeight() * 0.47f; }
    juce::Point<float> recordCentre() const noexcept { return { speedPlot.getCentreX() + 40.0f, speedPlot.getCentreY() }; }
    /** A reel's centre and radius for the tape media (cassette, reel-to-reel, VHS). */
    float reelRadiusFor (dsp::Medium) const noexcept;
    juce::Point<float> reelCentreFor (dsp::Medium, int reel) const noexcept;
    juce::Rectangle<float> vhsShell() const noexcept;
    void paintTrace (juce::Graphics&);
    void paintDust (juce::Graphics&);
    void paintTone (juce::Graphics&);
    void paintReadouts (juce::Graphics&);

    juce::RangedAudioParameter& wear;
    juce::ParameterAttachment wearAttachment; // carries the drag gestures
    bool hover = false, dragging = false;

    dsp::EngineParams params;
    dsp::Effective effective {};
    std::vector<Chunk> history; // a ring of kHistory, oldest at `write`
    int write = 0;
    uint32_t chunksSeen = 0; // every chunk so far, so a speck keeps its place as it scrolls
    /** The running number of the chunk at place i of the trace (0 oldest). */
    uint32_t serial (int i) const noexcept { return chunksSeen - (uint32_t) kHistory + (uint32_t) i; }
    float silentFor = 1.0f;
    float wobbleNow = 0.0f, dropoutNow = 0.0f, centsNow = 0.0f, popFlash = 0.0f;
    // The reels: how far each has turned, and how fast the tape runs (1 playing, 0 stopped).
    float reelAngle[2] {}, transport = 0.0f, discAngle = 0.0f;
    dsp::Medium medium = dsp::Medium::cassette;
    juce::String label;
    bool running = false;

    juce::Image headImage;
    juce::Rectangle<float> clear, speedPlot, tonePlot;

    struct StaticLayer
    {
        juce::Image image;
        juce::String key;
        float scale = 0.0f;
    };
    StaticLayer staticLayers[2]; // screen scale and backdrop-capture scale
    int nextStaticLayer = 0;
};
} // namespace tide::analog
