// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace tide
{
/** Rotary control bound to a parameter: caption above, dial, value below.
    Drag (vertical or horizontal), Cmd/Ctrl/Alt-drag for fine, double-click the dial to reset,
    double-click the value to type one in. Fully automatable and accessible. */
class Knob : public juce::Component
{
public:
    Knob (juce::RangedAudioParameter& parameter, const juce::String& caption, juce::Colour accent = colours::accent);

    /** Starts the value arc at this plain value (e.g. 0 dB for a bipolar gain). */
    void setArcOrigin (float plainValue);
    void setCaptionVisible (bool shouldShow);

    juce::Slider& getSlider() noexcept { return slider; }

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    void updateValueText();

    juce::RangedAudioParameter& param;
    juce::String caption;
    bool showCaption = true;
    juce::Slider slider;
    juce::Label value;
    juce::SliderParameterAttachment attachment;
};

/** Round power switch with a label, bound to a boolean parameter. Lit = on. */
class PowerButton : public juce::ToggleButton
{
public:
    PowerButton (juce::RangedAudioParameter& parameter, const juce::String& label, juce::Colour accent = colours::accent);
    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;

private:
    juce::Colour accent;
    juce::ButtonParameterAttachment attachment;
};

/** Segmented control (like a macOS NSSegmentedControl) bound to a choice or boolean parameter. */
class Segmented : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    Segmented (juce::RangedAudioParameter& parameter, juce::StringArray segmentLabels, juce::Colour accent = colours::accent);

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    int segmentAt (juce::Point<float>) const;
    void select (int index);

    juce::StringArray labels;
    juce::Colour accent;
    int selected = 0, hovered = -1;
    juce::ParameterAttachment attachment;
};
} // namespace tide
