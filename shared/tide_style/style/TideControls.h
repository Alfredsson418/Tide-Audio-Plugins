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
    /** Shows where something else, such as a macro, takes this control: a faint arc on from its
        own value. Pass no value to hide it. */
    void setReach (std::optional<float> plainValue);

    juce::Slider& getSlider() noexcept { return slider; }

    static constexpr int kMaxDialSize = 58;

    void resized() override;
    void paint (juce::Graphics&) override;

private:
    void updateValueText();

    juce::RangedAudioParameter& param;
    juce::String caption;
    bool showCaption = true;
    juce::Rectangle<int> captionArea;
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

namespace tide
{
/** A floating glass panel. Its bounds include a margin for the drop shadow; lay it out with
    setGlassBounds() and place its controls inside getContentBounds(). Mouse clicks outside the
    glass (on the shadow) pass through to whatever is underneath. */
class GlassPanel : public juce::Component
{
public:
    static constexpr int kShadowMargin = 24;

    GlassPanel (const glass::Backdrop& backdrop, const juce::String& caption = {}, glass::SurfaceStyle style = {});

    void setGlassBounds (juce::Rectangle<int> glassAreaInParent) { setBounds (glassAreaInParent.expanded (kShadowMargin)); }
    juce::Rectangle<int> getGlassBoundsInParent() const { return getBounds().reduced (kShadowMargin); }

    /** Area for controls, in the parent's coordinates: inside the padding, below the caption row. */
    juce::Rectangle<int> getContentBounds() const;
    /** The caption row, in the parent's coordinates (to put a switch at its right end, for example). */
    juce::Rectangle<int> getCaptionBounds() const;

    void paint (juce::Graphics&) override;
    bool hitTest (int x, int y) override { return getLocalBounds().reduced (kShadowMargin).contains (x, y); }

private:
    const glass::Backdrop& backdrop;
    juce::String caption;
    glass::SurfaceStyle style;

    juce::Image shadow, lighting; // cached: they don't depend on the backdrop
    float cacheScale = 0.0f;
};
} // namespace tide
