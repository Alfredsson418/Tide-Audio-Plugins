// SPDX-License-Identifier: GPL-3.0-or-later

namespace tide
{
LookAndFeel::LookAndFeel()
{
    using namespace colours;
    setColour (juce::ResizableWindow::backgroundColourId, window);
    setColour (juce::Label::textColourId, text);
    setColour (juce::Label::textWhenEditingColourId, text);
    setColour (juce::TextEditor::textColourId, text);
    setColour (juce::TextEditor::highlightColourId, accent.withAlpha (0.35f));
    setColour (juce::TextEditor::highlightedTextColourId, text);
    setColour (juce::CaretComponent::caretColourId, accent);
    setColour (juce::ComboBox::textColourId, text);
    setColour (juce::ComboBox::arrowColourId, textDim);
    setColour (juce::ComboBox::backgroundColourId, control);
    setColour (juce::ComboBox::outlineColourId, panelEdge);
    setColour (juce::PopupMenu::backgroundColourId, juce::Colour (0xf22a2b2f));
    setColour (juce::PopupMenu::textColourId, text);
    setColour (juce::PopupMenu::highlightedBackgroundColourId, accent.withAlpha (0.85f));
    setColour (juce::PopupMenu::highlightedTextColourId, juce::Colours::black);
    setColour (juce::PopupMenu::headerTextColourId, textDim);
    setColour (juce::Slider::rotarySliderFillColourId, accent);
    setColour (juce::Slider::rotarySliderOutlineColourId, juce::Colours::white.withAlpha (0.10f));
    setColour (juce::TooltipWindow::backgroundColourId, juce::Colour (0xf0303135));
    setColour (juce::TooltipWindow::textColourId, text);
    setColour (juce::TooltipWindow::outlineColourId, panelEdge);
}

void LookAndFeel::drawRotarySlider (juce::Graphics& g, int x, int y, int width, int height, float pos,
                                    float startAngle, float endAngle, juce::Slider& slider)
{
    using namespace colours;
    const auto bounds = juce::Rectangle<int> (x, y, width, height).toFloat();
    const float size = juce::jmin (bounds.getWidth(), bounds.getHeight());
    const auto centre = bounds.getCentre();
    const float arcRadius = size * 0.5f - 2.5f;
    const float arcWidth = juce::jmax (2.0f, size * 0.045f);
    const float bodyRadius = arcRadius * 0.74f;
    const bool hot = slider.isMouseOverOrDragging() && slider.isEnabled();
    const float alpha = slider.isEnabled() ? 1.0f : 0.4f;

    // Track.
    juce::Path trackArc;
    trackArc.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, startAngle, endAngle, true);
    g.setColour (slider.findColour (juce::Slider::rotarySliderOutlineColourId).withMultipliedAlpha (alpha));
    g.strokePath (trackArc, juce::PathStrokeType (arcWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Value arc, drawn from the origin (range start, or e.g. 0 dB for a bipolar control).
    const auto range = slider.getNormalisableRange();
    float originPos = 0.0f;
    if (slider.getProperties().contains (arcOriginProperty))
        originPos = (float) range.convertTo0to1 (juce::jlimit (range.start, range.end, (double) slider.getProperties()[arcOriginProperty]));
    const float originAngle = startAngle + originPos * (endAngle - startAngle);
    const float valueAngle = startAngle + pos * (endAngle - startAngle);
    if (std::abs (valueAngle - originAngle) > 0.001f)
    {
        juce::Path valueArc;
        valueArc.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f,
                                juce::jmin (originAngle, valueAngle), juce::jmax (originAngle, valueAngle), true);
        const auto fill = slider.findColour (juce::Slider::rotarySliderFillColourId).withMultipliedAlpha (alpha);
        g.setColour (fill.withMultipliedAlpha (0.25f));
        g.strokePath (valueArc, juce::PathStrokeType (arcWidth * 2.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (fill);
        g.strokePath (valueArc, juce::PathStrokeType (arcWidth, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    // Reach: where something else (a macro) takes the control, on from its own value.
    if (slider.getProperties().contains (arcReachProperty))
    {
        const float reachPos = (float) range.convertTo0to1 (juce::jlimit (range.start, range.end, (double) slider.getProperties()[arcReachProperty]));
        const float reachAngle = startAngle + reachPos * (endAngle - startAngle);
        if (std::abs (reachAngle - valueAngle) > 0.01f)
        {
            juce::Path reachArc;
            reachArc.addCentredArc (centre.x, centre.y, arcRadius, arcRadius, 0.0f, juce::jmin (valueAngle, reachAngle),
                                    juce::jmax (valueAngle, reachAngle), true);
            g.setColour (slider.findColour (juce::Slider::rotarySliderFillColourId).withMultipliedAlpha (0.5f * alpha));
            g.strokePath (reachArc, juce::PathStrokeType (arcWidth, juce::PathStrokeType::curved, juce::PathStrokeType::butt));
        }
    }

    // Body: a glass bead.
    const auto body = juce::Rectangle<float> (bodyRadius * 2.0f, bodyRadius * 2.0f).withCentre (centre);
    glass::paintBead (g, body, hot, alpha);

    // Pointer.
    const auto dir = juce::Point<float> (std::sin (valueAngle), -std::cos (valueAngle));
    g.setColour (text.withMultipliedAlpha (alpha));
    g.drawLine (juce::Line<float> (centre + dir * (bodyRadius * 0.35f), centre + dir * (bodyRadius * 0.82f)), juce::jmax (1.6f, size * 0.035f));
}

void LookAndFeel::drawComboBox (juce::Graphics& g, int width, int height, bool, int, int, int, int, juce::ComboBox& box)
{
    const auto r = juce::Rectangle<float> (0.0f, 0.0f, (float) width, (float) height).reduced (1.0f);
    glass::paintCapsule (g, r, r.getHeight() * 0.5f, true, box.isMouseOver (true));

    // Up/down chevrons, as in Logic's own plug-in headers.
    const float cx = (float) width - 12.0f, cy = (float) height * 0.5f;
    juce::Path chevrons;
    chevrons.startNewSubPath (cx - 3.0f, cy - 1.5f);
    chevrons.lineTo (cx, cy - 4.5f);
    chevrons.lineTo (cx + 3.0f, cy - 1.5f);
    chevrons.startNewSubPath (cx - 3.0f, cy + 1.5f);
    chevrons.lineTo (cx, cy + 4.5f);
    chevrons.lineTo (cx + 3.0f, cy + 1.5f);
    g.setColour (box.findColour (juce::ComboBox::arrowColourId));
    g.strokePath (chevrons, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

juce::Font LookAndFeel::getComboBoxFont (juce::ComboBox& box)
{
    return Fonts::get (juce::jmin (14.0f, (float) box.getHeight() * 0.55f), Fonts::Weight::medium);
}

void LookAndFeel::positionComboBoxText (juce::ComboBox& box, juce::Label& label)
{
    label.setBounds (8, 1, box.getWidth() - 28, box.getHeight() - 2);
    label.setFont (getComboBoxFont (box));
    label.setJustificationType (juce::Justification::centred);
}

void LookAndFeel::drawPopupMenuBackground (juce::Graphics& g, int width, int height)
{
    g.fillAll (findColour (juce::PopupMenu::backgroundColourId));
    g.setColour (colours::panelEdge);
    g.drawRect (0, 0, width, height);
}

juce::Font LookAndFeel::getPopupMenuFont() { return Fonts::get (14.0f); }

void LookAndFeel::fillTextEditorBackground (juce::Graphics& g, int width, int height, juce::TextEditor&)
{
    g.setColour (colours::well);
    g.fillRoundedRectangle (juce::Rectangle<float> ((float) width, (float) height), 3.0f);
}

void LookAndFeel::drawTextEditorOutline (juce::Graphics& g, int width, int height, juce::TextEditor&)
{
    g.setColour (colours::accent.withAlpha (0.7f));
    g.drawRoundedRectangle (juce::Rectangle<float> ((float) width, (float) height).reduced (0.5f), 3.0f, 1.0f);
}

void LookAndFeel::drawTooltip (juce::Graphics& g, const juce::String& text, int width, int height)
{
    const auto r = juce::Rectangle<float> ((float) width, (float) height);
    g.setColour (findColour (juce::TooltipWindow::backgroundColourId));
    g.fillRoundedRectangle (r, 4.0f);
    g.setColour (findColour (juce::TooltipWindow::outlineColourId));
    g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);
    g.setColour (findColour (juce::TooltipWindow::textColourId));
    g.setFont (Fonts::get (12.5f));
    g.drawFittedText (text, r.toNearestInt().reduced (8, 4), juce::Justification::centredLeft, 3);
}

juce::Rectangle<int> LookAndFeel::getTooltipBounds (const juce::String& tipText, juce::Point<int> screenPos, juce::Rectangle<int> parentArea)
{
    const auto font = Fonts::get (12.5f);
    const int w = juce::jmin (320, (int) std::ceil (juce::GlyphArrangement::getStringWidth (font, tipText)) + 18);
    const int h = 24;
    return juce::Rectangle<int> (screenPos.x > parentArea.getCentreX() ? screenPos.x - (w + 12) : screenPos.x + 24,
                                 screenPos.y > parentArea.getCentreY() ? screenPos.y - (h + 6) : screenPos.y + 6, w, h)
        .constrainedWithin (parentArea);
}

void LookAndFeel::drawCornerResizer (juce::Graphics& g, int w, int h, bool isMouseOver, bool isMouseDragging)
{
    g.setColour (colours::textFaint.withAlpha (isMouseOver || isMouseDragging ? 0.9f : 0.5f));
    for (int i = 1; i <= 3; ++i)
    {
        const float o = (float) i * 4.0f;
        g.drawLine ((float) w - o, (float) h - 2.0f, (float) w - 2.0f, (float) h - o, 1.0f);
    }
}

namespace paint
{
    juce::Rectangle<float> panel (juce::Graphics& g, juce::Rectangle<float> b, const juce::String& caption)
    {
        using namespace colours;
        g.setColour (juce::Colours::black.withAlpha (0.35f));
        g.fillRoundedRectangle (b.translated (0.0f, 1.0f), 7.0f);
        g.setGradientFill (juce::ColourGradient (panelTop, 0.0f, b.getY(), panelBottom, 0.0f, b.getBottom(), false));
        g.fillRoundedRectangle (b, 7.0f);
        g.setGradientFill (juce::ColourGradient (juce::Colours::white.withAlpha (0.09f), 0.0f, b.getY(),
                                                 juce::Colours::white.withAlpha (0.015f), 0.0f, b.getBottom(), false));
        g.drawRoundedRectangle (b.reduced (0.5f), 7.0f, 1.0f);

        auto content = b.reduced (10.0f, 8.0f);
        if (caption.isNotEmpty())
        {
            auto title = content.removeFromTop (16.0f);
            g.setColour (textDim);
            g.setFont (Fonts::caption());
            g.drawText (caption.toUpperCase(), title, juce::Justification::centredLeft, false);
        }
        return content;
    }

    void well (juce::Graphics& g, juce::Rectangle<float> b, float cornerRadius)
    {
        g.setColour (colours::well);
        g.fillRoundedRectangle (b, cornerRadius);
        // Inner shadow along the top edge, hairline highlight along the bottom.
        g.setGradientFill (juce::ColourGradient (juce::Colours::black.withAlpha (0.45f), 0.0f, b.getY(),
                                                 juce::Colours::transparentBlack, 0.0f, b.getY() + 10.0f, false));
        g.fillRoundedRectangle (b.withHeight (10.0f), cornerRadius);
        g.setColour (juce::Colours::white.withAlpha (0.06f));
        g.drawRoundedRectangle (b.reduced (0.5f), cornerRadius, 1.0f);
    }

    void header (juce::Graphics& g, juce::Rectangle<float> b)
    {
        using namespace colours;
        g.setGradientFill (juce::ColourGradient (headerTop, 0.0f, b.getY(), headerBottom, 0.0f, b.getBottom(), false));
        g.fillRect (b);
        g.setColour (juce::Colours::white.withAlpha (0.07f));
        g.fillRect (b.withHeight (1.0f));
        g.setColour (juce::Colours::black.withAlpha (0.6f));
        g.fillRect (b.withTop (b.getBottom() - 1.0f));
    }

    void wordmark (juce::Graphics& g, juce::Rectangle<float> area, const juce::String& productName)
    {
        const auto tideFont = Fonts::get (area.getHeight() * 0.62f, Fonts::Weight::semibold).withExtraKerningFactor (0.22f);
        const auto productFont = Fonts::get (area.getHeight() * 0.62f, Fonts::Weight::regular);
        const float tideW = juce::GlyphArrangement::getStringWidth (tideFont, "TIDE");

        g.setFont (tideFont);
        g.setColour (colours::accent);
        g.drawText ("TIDE", area.removeFromLeft (tideW + 2.0f), juce::Justification::centredLeft, false);
        area.removeFromLeft (area.getHeight() * 0.3f);
        g.setFont (productFont);
        g.setColour (colours::text);
        g.drawText (productName, area, juce::Justification::centredLeft, false);
    }
} // namespace paint
} // namespace tide
