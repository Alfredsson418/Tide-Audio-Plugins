// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace tide
{
/** A moving-coil needle's motion. It swings like a VU meter: weighted, about 300 ms to settle,
    with a little overshoot, so it reads what the plug-in is doing rather than every peak. */
class NeedleBallistics
{
public:
    /** Moves toward `target` (0..range); returns where the needle now is. */
    float update (float target, float range, float dt) noexcept;
    float position() const noexcept { return pos; }

private:
    float pos = 0.0f, velocity = 0.0f;
};

/** A moving-coil meter on its side, for a glass panel: the pivot on the right and the needle
    swinging up and down, 0 at the top and full scale at the bottom. A plug-in can put the scale on
    the heights of its own display (setSpan), so the needle's tip is level with the same value
    there. The value reads out inside the arc in Nixie tubes: the suite's font filled and haloed
    behind a mesh, not a bundled typeface. With a peak hold, an amber mark holds the peak and the
    tubes show it; click to reset. The face is cached; only the needle, the mark and the tubes are
    drawn each frame. Give it the whole glass panel's bounds: it leaves the caption row free. */
class NeedleMeter : public juce::Component,
                    public juce::SettableTooltipClient
{
public:
    struct Options
    {
        float range = 24.0f;                 // full scale, at the bottom
        std::vector<float> marks, labelled;  // ticks on the scale, and the ones with a number
        juce::String unit;                   // after the tubes, such as "dB" or "%"
        int wholeDigits = 2, fractionDigits = 1;
        bool holdPeak = true;
        juce::Colour colour = colours::reduction;
    };

    explicit NeedleMeter (Options);

    /** Once per frame: the value now (0..range). */
    void update (float value, float dt);
    /** Where 0 and full scale sit, in local y. Without it, the scale fills the panel. */
    void setSpan (float topY, float bottomY);
    /** Where the needle points now. */
    float needleValue() const noexcept { return needle.position(); }

    /** The light behind the glass, for Backdrop::relight, in the parent's coordinates: it hangs
        from the top of the glass, brightest in the middle, down to where the needle points. */
    void paintLight (juce::Graphics&, float amount = 0.5f) const;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    void layout();
    float yFor (float value) const noexcept;
    juce::Point<float> direction (float value) const noexcept;
    void paintFace (juce::Graphics&) const;
    void paintReadout (juce::Graphics&);

    Options options;
    NeedleBallistics needle;
    float level = 0.0f, peak = 0.0f, peakAge = 0.0f;

    std::optional<std::pair<float, float>> span;
    float top = 0.0f, bottom = 0.0f, radius = 0.0f;
    juce::Rectangle<float> face, readout;
    juce::Point<float> pivot;
    juce::Image faceImage;
    float faceScale = 0.0f;
    std::array<juce::Path, 10> digits; // the tubes' numerals, built once from the suite's font
};
} // namespace tide
