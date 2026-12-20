// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace tide
{
/** Look-and-feel shared by every Tide plug-in. Install it once on the editor:
    setLookAndFeel (&lnf) — and clear it again in the editor's destructor. */
class LookAndFeel : public juce::LookAndFeel_V4
{
public:
    LookAndFeel();

    /** Slider property (double, plain value) the value arc of a rotary starts from. Default: range start. */
    static inline const juce::Identifier arcOriginProperty { "tideArcOrigin" };
    /** Slider property (double, plain value) something else pushes the control to, such as a macro:
        drawn as a faint arc on from the value. Absent: none. */
    static inline const juce::Identifier arcReachProperty { "tideArcReach" };

    void drawRotarySlider (juce::Graphics&, int x, int y, int width, int height, float sliderPos,
                           float rotaryStartAngle, float rotaryEndAngle, juce::Slider&) override;

    void drawComboBox (juce::Graphics&, int width, int height, bool isButtonDown,
                       int buttonX, int buttonY, int buttonW, int buttonH, juce::ComboBox&) override;
    juce::Font getComboBoxFont (juce::ComboBox&) override;
    void positionComboBoxText (juce::ComboBox&, juce::Label&) override;

    void drawPopupMenuBackground (juce::Graphics&, int width, int height) override;
    juce::Font getPopupMenuFont() override;

    void fillTextEditorBackground (juce::Graphics&, int width, int height, juce::TextEditor&) override;
    void drawTextEditorOutline (juce::Graphics&, int width, int height, juce::TextEditor&) override;

    void drawTooltip (juce::Graphics&, const juce::String& text, int width, int height) override;
    juce::Rectangle<int> getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos, juce::Rectangle<int> parentArea) override;

    void drawCornerResizer (juce::Graphics&, int w, int h, bool isMouseOver, bool isMouseDragging) override;
};

/** Shared drawing helpers. */
namespace paint
{
    /** A raised panel with an optional caption, as used for control sections. Returns the content area. */
    juce::Rectangle<float> panel (juce::Graphics&, juce::Rectangle<float> bounds, const juce::String& caption = {});

    /** A recessed "well" for displays (spectrum, meters, graphs). */
    void well (juce::Graphics&, juce::Rectangle<float> bounds, float cornerRadius = 5.0f);

    /** The header strip that runs along the top of every Tide plug-in. */
    void header (juce::Graphics&, juce::Rectangle<float> bounds);

    /** "TIDE  Press" wordmark. */
    void wordmark (juce::Graphics&, juce::Rectangle<float> area, const juce::String& productName);
} // namespace paint
} // namespace tide
