// Gain-reduction meter and scrolling history.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

#include <array>

namespace tide::press
{
/** A moving-coil needle's motion, in dB of gain reduction. It swings like a VU meter: weighted,
    about 300 ms to settle, with a little overshoot, so it reads the compressor's push rather than
    every peak. */
class NeedleBallistics
{
public:
    static constexpr float kRangeDb = 24.0f; // as the spectrum's response curve

    /** Moves toward the gain reduction; returns where the needle now is. */
    float update (float gainReductionDb, float dt) noexcept;
    float position() const noexcept { return pos; }

private:
    float pos = 0.0f, velocity = 0.0f;
};

/** The gain-reduction meter: a moving-coil meter, as on a studio compressor, on its side beside the
    spectrum. Its pivot is on the right and the needle swings up and down, its tip level with the
    same cut on the band's response curve. The needle swings with the reduction (`NeedleBallistics`);
    an amber mark holds the peak, which the readout inside the arc gives exactly, in Nixie tubes. Drawn on a glass panel. Its face is cached; only the
    needle and the peak are drawn each frame. Click to reset the hold. */
class GainReductionMeter : public juce::Component,
                           public juce::SettableTooltipClient
{
public:
    GainReductionMeter();
    void update (float gainReductionDb, float dt);
    /** The response curve's scale in local coordinates: the y of no cut, and pixels per dB. */
    void setScale (float zeroY, float pixelsPerDb);
    /** Where the needle points now, in dB: the meter's light follows it. */
    float needleDb() const noexcept { return needle.position(); }
    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    void paintFace (juce::Graphics&) const;
    juce::Point<float> direction (float db) const noexcept;
    void paintReadout (juce::Graphics&);
    void layout();

    NeedleBallistics needle;
    float level = 0.0f, peak = 0.0f, peakAge = 0.0f;

    juce::Rectangle<float> face, readout;
    juce::Point<float> pivot;
    float radius = 0.0f, zeroY = 0.0f, pxPerDb = 1.0f;
    juce::Image faceImage;
    std::array<juce::Path, 10> digits; // the tubes' numerals, built once from the suite's font
    float faceScale = 0.0f;
};

/** Scrolling history: gain reduction hanging from the top, sidechain level and threshold underneath. */
class HistoryView : public juce::Component
{
public:
    static constexpr float kSeconds = 6.0f;
    static constexpr float kPointsPerSecond = 60.0f;

    explicit HistoryView (juce::RangedAudioParameter& threshold);

    /** Feed with the maxima since the previous frame. Scrolls at a fixed rate whatever the display refresh rate. */
    void update (float gainReductionDb, float sidechainDb, float dt);
    void paint (juce::Graphics&) override;

private:
    struct Point { float gr = 0.0f, sc = -120.0f; };

    juce::RangedAudioParameter& threshold;
    std::vector<Point> points;
    int head = 0;
    float accumulated = 0.0f;
    Point pending;
};
} // namespace tide::press
