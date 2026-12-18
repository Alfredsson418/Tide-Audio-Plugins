// Compact controls for the band strip: value fields and choice buttons, in the manner of Logic's Channel EQ.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

namespace tide::shape
{
/** Each band's colour: in the strip, on its node and on its curve. Amber and violet are kept out,
    because the Tide suite reserves them for gain reduction and the side chain. */
juce::Colour bandColour (int band);

/** A number bound to a parameter. Drag up and down (Cmd or Alt for fine), scroll, Alt-click to
    reset, double-click to type a value. Automatable and accessible like a slider. */
class ValueField : public juce::Component,
                   public juce::SettableTooltipClient
{
public:
    ValueField (juce::RangedAudioParameter&, const juce::String& caption, juce::Colour accent);

    /** Inactive fields (gain on a low-pass, say) are dimmed and ignore the mouse. */
    void setActive (bool);

    /** One line, caption on the left and value on the right, for fields stacked closely. */
    void setInline (bool shouldBeInline) { inlineLayout = shouldBeInline; repaint(); }

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

private:
    void setNormalised (float, bool asGesture);
    void showEditor();

    juce::RangedAudioParameter& param;
    juce::String caption;
    juce::Colour accent;
    juce::ParameterAttachment attachment;
    bool active = true, hover = false, dragging = false, inlineLayout = false;
    float dragStart = 0.0f;
    std::unique_ptr<juce::TextEditor> editor;
};

/** A choice parameter shown as a small pop-up button. */
class ChoiceButton : public juce::Component,
                     public juce::SettableTooltipClient
{
public:
    ChoiceButton (juce::RangedAudioParameter&, juce::StringArray displayNames, juce::Colour accent);

    void setActive (bool);
    int getIndex() const noexcept { return index; }

    void paint (juce::Graphics&) override;
    void mouseEnter (const juce::MouseEvent&) override { hover = true; repaint(); }
    void mouseExit (const juce::MouseEvent&) override { hover = false; repaint(); }
    void mouseDown (const juce::MouseEvent&) override;
    std::unique_ptr<juce::AccessibilityHandler> createAccessibilityHandler() override;

    /** Called after the value changes, on the message thread. */
    std::function<void()> onChange;

    /** When set, the button shows this glyph for the current choice instead of its name. */
    std::function<void (juce::Graphics&, juce::Rectangle<float>, int index, juce::Colour)> paintIcon;

private:
    void showMenu();

    juce::RangedAudioParameter& param;
    juce::StringArray names;
    juce::Colour accent;
    juce::ParameterAttachment attachment;
    int index = 0;
    bool active = true, hover = false;
};

/** A segmented switch bound to a juce::Value rather than a parameter, for view settings that don't
    change the sound (and so mustn't be automatable). */
class ViewSwitch : public juce::Component,
                   public juce::SettableTooltipClient,
                   private juce::Value::Listener
{
public:
    ViewSwitch (juce::Value value, juce::StringArray labels, juce::Colour accent);
    ~ViewSwitch() override;

    void paint (juce::Graphics&) override;
    void mouseDown (const juce::MouseEvent&) override;

private:
    void valueChanged (juce::Value&) override { repaint(); }

    juce::Value value;
    juce::StringArray labels;
    juce::Colour accent;
};

/** Small curve glyph for a filter type, drawn in `area`. */
void paintTypeIcon (juce::Graphics&, juce::Rectangle<float> area, int type, juce::Colour);
} // namespace tide::shape
