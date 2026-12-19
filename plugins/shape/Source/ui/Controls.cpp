// SPDX-License-Identifier: GPL-3.0-or-later
#include "Controls.h"

namespace tide::shape
{
juce::Colour bandColour (int band)
{
    // A sweep from the lows to the highs, kept clear of the suite's reserved colours (amber, violet,
    // the warning red) and of Shape's own coral pink: a dynamic band turns amber while it cuts, so
    // no band may already look amber.
    static const juce::Colour colours[] = {
        juce::Colour (0xffeedd55), // yellow
        juce::Colour (0xff9ee26a), // lime
        juce::Colour (0xff4fe0a8), // mint
        juce::Colour (0xff3fd2c8), // teal
        juce::Colour (0xff4fb4f0), // sky
        juce::Colour (0xff6c84ff), // blue
        juce::Colour (0xffd86af2), // orchid: purple enough to leave the coral pink, bright enough to leave violet
        juce::Colour (0xffb6ecff), // pale ice blue
    };
    return colours[juce::jlimit (0, 7, band)];
}

//==============================================================================
ValueField::ValueField (juce::RangedAudioParameter& p, const juce::String& captionText, juce::Colour accentColour)
    : param (p), caption (captionText), accent (accentColour), attachment (p, [this] (float) { repaint(); })
{
    setTitle (param.getName (64));
    setTooltip ("Drag or scroll to change. Double-click to type, Option-click to reset.");
    setMouseCursor (juce::MouseCursor::UpDownResizeCursor);
    attachment.sendInitialUpdate();
}

void ValueField::setActive (bool shouldBeActive)
{
    if (active == shouldBeActive)
        return;
    active = shouldBeActive;
    setInterceptsMouseClicks (active, false);
    repaint();
}

void ValueField::setNormalised (float normalised, bool asGesture)
{
    const float plain = param.convertFrom0to1 (juce::jlimit (0.0f, 1.0f, normalised));
    if (asGesture)
        attachment.setValueAsCompleteGesture (plain);
    else
        attachment.setValueAsPartOfGesture (plain);
}

void ValueField::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat();
    if (hover || dragging)
        glass::paintCapsule (g, r.reduced (1.0f), 7.0f, false);

    const float alpha = active ? 1.0f : 0.35f;
    const auto valueText = active ? param.getCurrentValueAsText() : juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x94"));
    if (inlineLayout)
    {
        auto line = r.reduced (7.0f, 0.0f);
        g.setFont (Fonts::caption (8.0f));
        g.setColour (colours::textFaint.withMultipliedAlpha (alpha));
        g.drawText (caption.toUpperCase(), line, juce::Justification::centredLeft, false);
        g.setFont (Fonts::get (11.5f, Fonts::Weight::medium));
        g.setColour ((dragging ? accent : colours::text).withMultipliedAlpha (alpha));
        g.drawText (valueText, line, juce::Justification::centredRight, false);
        return;
    }

    auto area = r.reduced (6.0f, 2.0f);
    g.setFont (Fonts::caption (8.5f));
    g.setColour (colours::textFaint.withMultipliedAlpha (alpha));
    g.drawText (caption.toUpperCase(), area.removeFromTop (11.0f), juce::Justification::centred, false);

    g.setFont (Fonts::get (13.0f, Fonts::Weight::medium));
    g.setColour ((dragging ? accent : colours::text).withMultipliedAlpha (alpha));
    g.drawText (valueText, area, juce::Justification::centred, false);
}

void ValueField::mouseEnter (const juce::MouseEvent&) { hover = true; repaint(); }
void ValueField::mouseExit (const juce::MouseEvent&) { hover = false; repaint(); }

void ValueField::mouseDown (const juce::MouseEvent& e)
{
    if (e.mods.isAltDown())
    {
        attachment.setValueAsCompleteGesture (param.convertFrom0to1 (param.getDefaultValue()));
        return;
    }
    dragging = true;
    dragStart = param.getValue();
    attachment.beginGesture();
    repaint();
}

void ValueField::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;
    const float pixelsForFullRange = e.mods.isCommandDown() || e.mods.isCtrlDown() ? 1600.0f : 240.0f;
    setNormalised (dragStart - (float) e.getDistanceFromDragStartY() / pixelsForFullRange, false);
}

void ValueField::mouseUp (const juce::MouseEvent&)
{
    if (! dragging)
        return;
    dragging = false;
    attachment.endGesture();
    repaint();
}

void ValueField::mouseDoubleClick (const juce::MouseEvent&) { showEditor(); }

void ValueField::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    const float delta = (wheel.isReversed ? -wheel.deltaY : wheel.deltaY) * (e.mods.isCommandDown() ? 0.01f : 0.06f);
    setNormalised (param.getValue() + delta, true);
}

void ValueField::showEditor()
{
    editor = std::make_unique<juce::TextEditor>();
    editor->setBounds (inlineLayout ? getLocalBounds().reduced (2, 0).withTrimmedLeft (getWidth() / 3)
                                    : getLocalBounds().reduced (2, 4).withTrimmedTop (9));
    editor->setJustification (juce::Justification::centred);
    editor->setFont (Fonts::get (13.0f, Fonts::Weight::medium));
    editor->setText (param.getCurrentValueAsText(), false);
    editor->selectAll();
    auto finish = [this] (bool commit)
    {
        if (editor == nullptr)
            return;
        if (commit)
            attachment.setValueAsCompleteGesture (param.convertFrom0to1 (param.getValueForText (editor->getText())));
        // Deleting the editor from inside its own callback is unsafe: do it on the next message.
        juce::MessageManager::callAsync ([safe = juce::Component::SafePointer<ValueField> (this)] {
            if (safe != nullptr)
                safe->editor.reset();
        });
    };
    editor->onReturnKey = [finish] { finish (true); };
    editor->onFocusLost = [finish] { finish (true); };
    editor->onEscapeKey = [finish] { finish (false); };
    addAndMakeVisible (*editor);
    editor->grabKeyboardFocus();
}

std::unique_ptr<juce::AccessibilityHandler> ValueField::createAccessibilityHandler()
{
    struct Value : juce::AccessibilityRangedNumericValueInterface
    {
        explicit Value (ValueField& f) : owner (f) {}
        bool isReadOnly() const override { return ! owner.active; }
        double getCurrentValue() const override { return owner.param.getValue(); }
        void setValue (double v) override { owner.setNormalised ((float) v, true); }
        AccessibleValueRange getRange() const override { return { { 0.0, 1.0 }, 0.01 }; }
        ValueField& owner;
    };
    return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::slider, juce::AccessibilityActions(),
                                                         juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
}

//==============================================================================
ChoiceButton::ChoiceButton (juce::RangedAudioParameter& p, juce::StringArray displayNames, juce::Colour accentColour)
    : param (p), names (std::move (displayNames)), accent (accentColour),
      attachment (p, [this] (float v) {
          index = juce::jlimit (0, names.size() - 1, juce::roundToInt (v));
          repaint();
          if (onChange)
              onChange();
      })
{
    setTitle (param.getName (64));
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    attachment.sendInitialUpdate();
}

void ChoiceButton::setActive (bool shouldBeActive)
{
    if (active == shouldBeActive)
        return;
    active = shouldBeActive;
    setInterceptsMouseClicks (active, false);
    repaint();
}

void ChoiceButton::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (1.0f);
    const float alpha = active ? 1.0f : 0.35f;
    glass::paintCapsule (g, r, r.getHeight() * 0.5f, false, hover);

    auto area = r.reduced (8.0f, 0.0f);
    // Chevron, pointing down.
    const auto chev = area.removeFromRight (7.0f).withSizeKeepingCentre (7.0f, 4.0f);
    juce::Path p;
    p.startNewSubPath (chev.getX(), chev.getY());
    p.lineTo (chev.getCentreX(), chev.getBottom());
    p.lineTo (chev.getRight(), chev.getY());
    g.setColour (colours::textDim.withMultipliedAlpha (alpha));
    g.strokePath (p, juce::PathStrokeType (1.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    if (paintIcon)
    {
        paintIcon (g, area.withSizeKeepingCentre (juce::jmin (area.getWidth() - 4.0f, 26.0f), area.getHeight() - 9.0f), index,
                   (hover ? accent.brighter (0.3f) : accent).withMultipliedAlpha (alpha));
        return;
    }
    g.setColour ((hover ? colours::text : colours::textDim).withMultipliedAlpha (alpha));
    g.setFont (Fonts::get (11.0f, Fonts::Weight::medium));
    g.drawFittedText (names[index], area.toNearestInt(), juce::Justification::centred, 1, 0.8f);
}

void ChoiceButton::mouseDown (const juce::MouseEvent&) { showMenu(); }

void ChoiceButton::showMenu()
{
    juce::PopupMenu menu;
    for (int i = 0; i < names.size(); ++i)
        menu.addItem (i + 1, names[i], true, i == index);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (this).withMinimumWidth (getWidth()),
                        [safe = juce::Component::SafePointer<ChoiceButton> (this)] (int result) {
                            if (safe != nullptr && result > 0)
                                safe->attachment.setValueAsCompleteGesture ((float) (result - 1));
                        });
}

std::unique_ptr<juce::AccessibilityHandler> ChoiceButton::createAccessibilityHandler()
{
    struct Value : juce::AccessibilityTextValueInterface
    {
        explicit Value (ChoiceButton& b) : owner (b) {}
        bool isReadOnly() const override { return true; }
        juce::String getCurrentValueAsString() const override { return owner.names[owner.index]; }
        void setValueAsString (const juce::String&) override {}
        ChoiceButton& owner;
    };
    return std::make_unique<juce::AccessibilityHandler> (*this, juce::AccessibilityRole::comboBox,
                                                         juce::AccessibilityActions().addAction (juce::AccessibilityActionType::showMenu, [this] { showMenu(); }),
                                                         juce::AccessibilityHandler::Interfaces { std::make_unique<Value> (*this) });
}

//==============================================================================
ViewSwitch::ViewSwitch (juce::Value v, juce::StringArray l, juce::Colour a)
    : value (v), labels (std::move (l)), accent (a)
{
    value.addListener (this);
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

ViewSwitch::~ViewSwitch() { value.removeListener (this); }

void ViewSwitch::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    glass::paintCapsule (g, r, r.getHeight() * 0.5f, false);
    const int selected = juce::jlimit (0, labels.size() - 1, (int) value.getValue());
    const float w = r.getWidth() / (float) labels.size();
    g.setFont (Fonts::get (juce::jmin (11.0f, r.getHeight() * 0.52f), Fonts::Weight::medium));
    for (int i = 0; i < labels.size(); ++i)
    {
        const auto seg = juce::Rectangle<float> (r.getX() + w * (float) i, r.getY(), w, r.getHeight());
        if (i == selected)
            glass::paintCapsule (g, seg.reduced (2.0f), (seg.getHeight() - 4.0f) * 0.5f, true);
        g.setColour (i == selected ? accent : colours::textDim);
        g.drawText (labels[i], seg, juce::Justification::centred, false);
    }
}

void ViewSwitch::mouseDown (const juce::MouseEvent& e)
{
    const int i = juce::jlimit (0, labels.size() - 1, (int) (e.position.x / ((float) getWidth() / (float) labels.size())));
    value = i;
}

//==============================================================================
void paintTypeIcon (juce::Graphics& g, juce::Rectangle<float> a, int type, juce::Colour colour)
{
    const float x0 = a.getX(), x1 = a.getRight(), w = a.getWidth();
    const float top = a.getY(), bottom = a.getBottom(), mid = a.getCentreY();
    juce::Path p;
    switch (type)
    {
        case 0: // low pass
            p.startNewSubPath (x0, mid);
            p.lineTo (x0 + w * 0.45f, mid);
            p.quadraticTo (x0 + w * 0.7f, mid, x1, bottom);
            break;
        case 1: // high pass
            p.startNewSubPath (x0, bottom);
            p.quadraticTo (x0 + w * 0.3f, mid, x0 + w * 0.55f, mid);
            p.lineTo (x1, mid);
            break;
        case 2: // low shelf
            p.startNewSubPath (x0, top + 1.0f);
            p.lineTo (x0 + w * 0.3f, top + 1.0f);
            p.cubicTo (x0 + w * 0.5f, top + 1.0f, x0 + w * 0.5f, bottom - 2.0f, x0 + w * 0.7f, bottom - 2.0f);
            p.lineTo (x1, bottom - 2.0f);
            break;
        case 3: // high shelf
            p.startNewSubPath (x0, bottom - 2.0f);
            p.lineTo (x0 + w * 0.3f, bottom - 2.0f);
            p.cubicTo (x0 + w * 0.5f, bottom - 2.0f, x0 + w * 0.5f, top + 1.0f, x0 + w * 0.7f, top + 1.0f);
            p.lineTo (x1, top + 1.0f);
            break;
        case 4: // bell
            p.startNewSubPath (x0, bottom - 2.0f);
            p.cubicTo (x0 + w * 0.35f, bottom - 2.0f, x0 + w * 0.38f, top, x0 + w * 0.5f, top);
            p.cubicTo (x0 + w * 0.62f, top, x0 + w * 0.65f, bottom - 2.0f, x1, bottom - 2.0f);
            break;
        case 5: // notch
            p.startNewSubPath (x0, top + 2.0f);
            p.lineTo (x0 + w * 0.4f, top + 2.0f);
            p.quadraticTo (x0 + w * 0.5f, top + 2.0f, x0 + w * 0.5f, bottom);
            p.quadraticTo (x0 + w * 0.5f, top + 2.0f, x0 + w * 0.6f, top + 2.0f);
            p.lineTo (x1, top + 2.0f);
            break;
        case 6: // band pass
            p.startNewSubPath (x0, bottom);
            p.quadraticTo (x0 + w * 0.45f, top, x0 + w * 0.5f, top);
            p.quadraticTo (x0 + w * 0.55f, top, x1, bottom);
            break;
        default: // all pass: flat, with the phase turning
            p.startNewSubPath (x0, mid);
            p.lineTo (x1, mid);
            p.addCentredArc (a.getCentreX(), mid, w * 0.18f, w * 0.18f, 0.0f, 0.4f, juce::MathConstants<float>::twoPi - 0.4f, true);
            break;
    }
    g.setColour (colour);
    g.strokePath (p, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}
} // namespace tide::shape
