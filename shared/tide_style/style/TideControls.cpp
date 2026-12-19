// SPDX-License-Identifier: GPL-3.0-or-later

namespace tide
{
//==============================================================================
Knob::Knob (juce::RangedAudioParameter& p, const juce::String& captionText, juce::Colour accent)
    : param (p), caption (captionText), attachment (p, slider)
{
    constexpr float pi = juce::MathConstants<float>::pi;
    slider.setSliderStyle (juce::Slider::RotaryHorizontalVerticalDrag);
    slider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    slider.setRotaryParameters (pi * 1.25f, pi * 2.75f, true);
    slider.setMouseDragSensitivity (220);
    slider.setColour (juce::Slider::rotarySliderFillColourId, accent);
    slider.setTitle (param.getName (64));
    slider.setTooltip (param.getName (64));
    slider.onValueChange = [this] { updateValueText(); };
    addAndMakeVisible (slider);

    value.setJustificationType (juce::Justification::centred);
    value.setEditable (false, true, false);
    value.setColour (juce::Label::textColourId, colours::textDim);
    value.setFont (Fonts::get (12.0f, Fonts::Weight::medium));
    value.setTooltip ("Double-click to type a value");
    value.onEditorShow = [this] {
        if (auto* editor = value.getCurrentTextEditor())
        {
            editor->setJustification (juce::Justification::centred);
            editor->setText (slider.getTextFromValue (slider.getValue()), false);
            editor->selectAll();
        }
    };
    value.onTextChange = [this] {
        slider.setValue (slider.getValueFromText (value.getText()), juce::sendNotificationSync);
        updateValueText();
    };
    addAndMakeVisible (value);
    updateValueText();
}

void Knob::setArcOrigin (float plainValue)
{
    slider.getProperties().set (LookAndFeel::arcOriginProperty, plainValue);
    slider.repaint();
}

void Knob::setReach (std::optional<float> plainValue)
{
    auto& props = slider.getProperties();
    const bool had = props.contains (LookAndFeel::arcReachProperty);
    if (! plainValue.has_value())
    {
        if (had)
        {
            props.remove (LookAndFeel::arcReachProperty);
            slider.repaint();
        }
        return;
    }
    // Repaint only on a visible change: callers may set it every display frame.
    if (had && std::abs ((double) props[LookAndFeel::arcReachProperty] - (double) *plainValue) < 1.0e-3 * (slider.getMaximum() - slider.getMinimum()))
        return;
    props.set (LookAndFeel::arcReachProperty, *plainValue);
    slider.repaint();
}

void Knob::setCaptionVisible (bool shouldShow)
{
    showCaption = shouldShow;
    resized();
    repaint();
}

void Knob::updateValueText()
{
    value.setText (slider.getTextFromValue (slider.getValue()), juce::dontSendNotification);
}

void Knob::resized()
{
    // Caption, dial and value as one block, centred, so the dial size is the same everywhere.
    const auto r = getLocalBounds();
    const int captionH = showCaption ? 15 : 0, valueH = 16;
    const int dial = juce::jmax (8, juce::jmin (r.getWidth(), r.getHeight() - captionH - valueH - 2, kMaxDialSize));
    auto block = r.withSizeKeepingCentre (r.getWidth(), captionH + dial + valueH + 2);
    captionArea = block.removeFromTop (captionH);
    slider.setBounds (block.removeFromTop (dial).withSizeKeepingCentre (dial, dial));
    block.removeFromTop (2);
    value.setBounds (block);
}

void Knob::paint (juce::Graphics& g)
{
    if (! showCaption)
        return;
    g.setColour (colours::textDim);
    g.setFont (Fonts::get (11.5f, Fonts::Weight::medium));
    g.drawText (caption, captionArea, juce::Justification::centred, false);
}

//==============================================================================
PowerButton::PowerButton (juce::RangedAudioParameter& p, const juce::String& label, juce::Colour accentColour)
    : juce::ToggleButton (label), accent (accentColour), attachment (p, *this)
{
    setTitle (p.getName (64));
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
}

void PowerButton::paintButton (juce::Graphics& g, bool isHighlighted, bool)
{
    using namespace colours;
    const bool on = getToggleState();
    auto r = getLocalBounds().toFloat();
    const float d = juce::jmin (14.0f, r.getHeight() - 2.0f);
    const auto dot = juce::Rectangle<float> (d, d).withCentre ({ r.getX() + d * 0.5f + 1.0f, r.getCentreY() });

    glass::paintBead (g, dot, isHighlighted);

    // Power glyph: open ring with a vertical stroke, lit in the accent colour when on.
    const auto glyph = dot.reduced (d * 0.26f);
    const auto c = glyph.getCentre();
    const float gr = glyph.getWidth() * 0.5f;
    juce::Path p;
    p.addCentredArc (c.x, c.y, gr, gr, 0.0f, 0.7f, juce::MathConstants<float>::twoPi - 0.7f, true);
    p.startNewSubPath (c.x, c.y - gr - 0.6f);
    p.lineTo (c.x, c.y - gr * 0.15f);
    const auto glyphColour = on ? accent : colours::textFaint;
    if (on)
    {
        g.setColour (accent.withAlpha (0.35f));
        g.strokePath (p, juce::PathStrokeType (3.2f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }
    g.setColour (glyphColour);
    g.strokePath (p, juce::PathStrokeType (1.3f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    r.removeFromLeft (d + 7.0f);
    g.setColour (on ? colours::text : colours::textDim);
    g.setFont (Fonts::get (11.5f, Fonts::Weight::medium));
    g.drawText (getButtonText(), r, juce::Justification::centredLeft, true);
}

//==============================================================================
Segmented::Segmented (juce::RangedAudioParameter& p, juce::StringArray segmentLabels, juce::Colour accentColour)
    : labels (std::move (segmentLabels)),
      accent (accentColour),
      attachment (p, [this] (float v) { selected = juce::jlimit (0, labels.size() - 1, juce::roundToInt (v)); repaint(); })
{
    setTitle (p.getName (64));
    setMouseCursor (juce::MouseCursor::PointingHandCursor);
    attachment.sendInitialUpdate();
}

int Segmented::segmentAt (juce::Point<float> pos) const
{
    if (labels.isEmpty() || ! getLocalBounds().toFloat().contains (pos))
        return -1;
    return juce::jlimit (0, labels.size() - 1, (int) (pos.x / ((float) getWidth() / (float) labels.size())));
}

void Segmented::select (int index)
{
    if (index >= 0 && index != selected)
        attachment.setValueAsCompleteGesture ((float) index);
}

void Segmented::mouseDown (const juce::MouseEvent& e) { select (segmentAt (e.position)); }

void Segmented::mouseMove (const juce::MouseEvent& e)
{
    const int h = segmentAt (e.position);
    if (h != hovered)
    {
        hovered = h;
        repaint();
    }
}

void Segmented::mouseExit (const juce::MouseEvent&)
{
    hovered = -1;
    repaint();
}

void Segmented::paint (juce::Graphics& g)
{
    using namespace colours;
    const auto r = getLocalBounds().toFloat().reduced (0.5f);
    const float radius = r.getHeight() * 0.5f; // capsule, as in macOS's segmented controls
    glass::paintCapsule (g, r, radius, false);

    const float w = r.getWidth() / (float) juce::jmax (1, labels.size());
    g.setFont (Fonts::get (juce::jmin (12.0f, r.getHeight() * 0.52f), Fonts::Weight::medium));
    for (int i = 0; i < labels.size(); ++i)
    {
        const auto seg = juce::Rectangle<float> (r.getX() + w * (float) i, r.getY(), w, r.getHeight());
        if (i == selected)
        {
            const auto puck = seg.reduced (2.0f);
            glass::paintCapsule (g, puck, puck.getHeight() * 0.5f, true, i == hovered);
        }
        else if (i > 0 && i - 1 != selected)
        {
            g.setColour (juce::Colours::white.withAlpha (0.10f));
            g.fillRect (juce::Rectangle<float> (seg.getX() - 0.5f, seg.getY() + 5.0f, 1.0f, seg.getHeight() - 10.0f));
        }

        g.setColour (i == selected ? accent : (i == hovered ? text : textDim));
        g.drawText (labels[i], seg, juce::Justification::centred, false);
    }
}

std::unique_ptr<juce::AccessibilityHandler> Segmented::createAccessibilityHandler()
{
    struct ValueInterface : juce::AccessibilityTextValueInterface
    {
        explicit ValueInterface (Segmented& s) : owner (s) {}
        bool isReadOnly() const override { return true; }
        juce::String getCurrentValueAsString() const override { return owner.labels[owner.selected]; }
        void setValueAsString (const juce::String&) override {}
        Segmented& owner;
    };

    return std::make_unique<juce::AccessibilityHandler> (
        *this, juce::AccessibilityRole::group,
        juce::AccessibilityActions().addAction (juce::AccessibilityActionType::press,
                                                [this] { select ((selected + 1) % juce::jmax (1, labels.size())); }),
        juce::AccessibilityHandler::Interfaces { std::make_unique<ValueInterface> (*this) });
}
} // namespace tide

namespace tide
{
//==============================================================================
GlassPanel::GlassPanel (const glass::Backdrop& b, const juce::String& captionText, glass::SurfaceStyle s)
    : backdrop (b), caption (captionText), style (s)
{
}

juce::Rectangle<int> GlassPanel::getCaptionBounds() const
{
    return getGlassBoundsInParent().reduced (14, 10).withHeight (caption.isEmpty() ? 0 : 18);
}

juce::Rectangle<int> GlassPanel::getContentBounds() const
{
    auto r = getGlassBoundsInParent().reduced (14, 10);
    if (caption.isNotEmpty())
        r.removeFromTop (22);
    return r;
}

void GlassPanel::paint (juce::Graphics& g)
{
    const auto glassArea = getLocalBounds().reduced (kShadowMargin).toFloat();

    if (! backdrop.isValid() || glass::prefersReducedTransparency())
    {
        glass::paintSurface (g, *this, glassArea, nullptr, style); // solid fallback
    }
    else
    {
        // Only the backdrop changes from frame to frame. The shadow (a blur) and the lighting
        // (large gradients) are the expensive parts, so they are rendered once and cached.
        const float scale = juce::jmax (1.0f, g.getInternalContext().getPhysicalPixelScaleFactor());
        const int w = juce::roundToInt ((float) getWidth() * scale), h = juce::roundToInt ((float) getHeight() * scale);
        if (! lighting.isValid() || lighting.getWidth() != w || lighting.getHeight() != h || ! juce::approximatelyEqual (scale, cacheScale))
        {
            juce::Path p;
            p.addRoundedRectangle (glassArea, style.cornerRadius);

            shadow = juce::Image (juce::Image::ARGB, w, h, true);
            if (style.shadow > 0.0f)
            {
                juce::Graphics sg (shadow);
                sg.addTransform (juce::AffineTransform::scale (scale));
                juce::DropShadow (juce::Colours::black.withAlpha (style.shadow), 22, { 0, 8 }).drawForPath (sg, p);
            }

            lighting = juce::Image (juce::Image::ARGB, w, h, true);
            {
                juce::Graphics lg (lighting);
                lg.addTransform (juce::AffineTransform::scale (scale));
                glass::paintSurfaceLighting (lg, glassArea, style);
            }
            cacheScale = scale;
        }

        g.drawImage (shadow, getLocalBounds().toFloat());
        {
            juce::Graphics::ScopedSaveState state (g);
            juce::Path p;
            p.addRoundedRectangle (glassArea, style.cornerRadius);
            g.reduceClipRegion (p);
            backdrop.draw (g, *this, glassArea, style.magnify);
        }
        g.drawImage (lighting, getLocalBounds().toFloat());
    }

    if (caption.isNotEmpty())
    {
        g.setColour (colours::textDim);
        g.setFont (Fonts::caption());
        g.drawText (caption.toUpperCase(), getCaptionBounds().translated (-getX(), -getY()).toFloat(), juce::Justification::centredLeft, false);
    }
}

} // namespace tide
