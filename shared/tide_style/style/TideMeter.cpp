// SPDX-License-Identifier: GPL-3.0-or-later

namespace tide
{
namespace
{
    constexpr float kSwing = 55.0f; // degrees either side of pointing straight left
}

//==============================================================================
float NeedleBallistics::update (float target, float range, float dt) noexcept
{
    // A damped spring, as a moving-coil meter is: about 2 Hz, damped to overshoot by a few per cent.
    constexpr float omega = juce::MathConstants<float>::twoPi * 2.1f, damping = 0.62f;
    const float goal = juce::jlimit (0.0f, range * 1.08f, target);
    const int steps = juce::jmax (1, (int) std::ceil (dt / 0.002f));
    const float h = dt / (float) steps;
    for (int i = 0; i < steps; ++i)
    {
        velocity += h * (omega * omega * (goal - pos) - 2.0f * damping * omega * velocity);
        pos += h * velocity;
    }
    pos = juce::jlimit (-0.017f * range, range * 1.1f, pos); // the pins at either end
    return pos;
}

//==============================================================================
NeedleMeter::NeedleMeter (Options o) : options (std::move (o)) {}

void NeedleMeter::update (float value, float dt)
{
    needle.update (value, options.range, dt);
    // The peak hold reads the value itself, not the needle, so the readout stays exact.
    level = value > level ? value : juce::jmax (value, level - options.range * 1.25f * dt);
    if (value >= peak)
    {
        peak = value;
        peakAge = 0.0f;
    }
    else if ((peakAge += dt) > 2.0f)
    {
        peak = juce::jmax (level, peak - options.range * 0.83f * dt);
    }
    if (! options.holdPeak)
        level = value;
    repaint();
}

void NeedleMeter::mouseDown (const juce::MouseEvent&)
{
    peak = level;
    peakAge = 0.0f;
    repaint();
}

void NeedleMeter::setSpan (float topY, float bottomY)
{
    span = std::make_pair (topY, bottomY);
    layout();
}

void NeedleMeter::resized() { layout(); }

void NeedleMeter::layout()
{
    // Without a span, the scale fills the panel below the caption, as far as its width lets the arc go.
    auto fit = [&]
    {
        const float availTop = 56.0f, availBottom = (float) getHeight() - 32.0f;
        const float widest = 2.0f * std::sin (juce::degreesToRadians (kSwing)) * ((float) getWidth() - 14.0f - 30.0f);
        const float h = juce::jmin (availBottom - availTop, widest), mid = (availTop + availBottom) * 0.5f;
        return std::make_pair (mid - h * 0.5f, mid + h * 0.5f);
    };
    const auto [t, b] = span.value_or (fit());
    top = t;
    bottom = b;
    radius = (bottom - top) * 0.5f / std::sin (juce::degreesToRadians (kSwing));
    pivot = { (float) getWidth() - 14.0f, (top + bottom) * 0.5f };
    face = juce::Rectangle<float>::leftTopRightBottom (pivot.x - radius - 12.0f, top - 12.0f, (float) getWidth() - 2.0f, bottom + 12.0f);
    // The readout inside the arc, below the middle, where the needle passes only near full scale.
    readout = juce::Rectangle<float> (radius * 0.9f, 24.0f).withCentre (pivot.translated (-radius * 0.40f, radius * 0.28f));
    faceImage = {};
}

float NeedleMeter::yFor (float value) const noexcept
{
    return top + (bottom - top) * juce::jlimit (-0.017f, 1.1f, value / options.range);
}

juce::Point<float> NeedleMeter::direction (float value) const noexcept
{
    // Where the scale crosses the height of `value`: straight left at mid-scale.
    const float s = juce::jlimit (-1.0f, 1.0f, (yFor (value) - pivot.y) / radius);
    return { -std::sqrt (1.0f - s * s), s };
}

void NeedleMeter::paintFace (juce::Graphics& g) const
{
    // Drawn on a glass panel: no window of its own.
    const float a0 = std::atan2 (direction (0.0f).x, -direction (0.0f).y);
    const float a1 = std::atan2 (direction (options.range).x, -direction (options.range).y);
    juce::Path arc;
    arc.addCentredArc (pivot.x, pivot.y, radius, radius, 0.0f, a0, a1, true);
    g.setColour (colours::text.withAlpha (0.28f));
    g.strokePath (arc, juce::PathStrokeType (1.0f));

    g.setFont (Fonts::get (9.5f));
    for (float v : options.marks)
    {
        const bool major = std::find (options.labelled.begin(), options.labelled.end(), v) != options.labelled.end();
        const auto dir = direction (v);
        g.setColour (colours::text.withAlpha (major ? 0.55f : 0.30f));
        g.drawLine (juce::Line<float> (pivot + dir * radius, pivot + dir * (radius + (major ? 6.0f : 3.5f))), 1.0f);
        if (major)
        {
            g.setColour (colours::textDim);
            const auto text = juce::String (juce::roundToInt (v));
            const float inset = 13.0f + 2.5f * (float) juce::jmax (0, text.length() - 2); // wider numbers sit further in
            g.drawText (text, juce::Rectangle<float> (24.0f, 12.0f).withCentre (pivot + dir * (radius - inset)),
                        juce::Justification::centred, false);
        }
    }
}

void NeedleMeter::paint (juce::Graphics& g)
{
    // The face is cached at the screen's scale.
    const float scale = juce::jmax (0.1f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (! faceImage.isValid() || ! juce::approximatelyEqual (faceScale, scale))
    {
        faceImage = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * scale)),
                                 juce::jmax (1, juce::roundToInt ((float) getHeight() * scale)), true);
        juce::Graphics fg (faceImage);
        fg.addTransform (juce::AffineTransform::scale (scale));
        paintFace (fg);
        faceScale = scale;
    }
    g.drawImage (faceImage, getLocalBounds().toFloat());

    const auto colour = options.colour;
    if (options.holdPeak && peak > options.range * 0.002f)
    {
        // The peak: a mark just outside the scale.
        const auto dir = direction (peak);
        g.setColour (colour);
        g.drawLine (juce::Line<float> (pivot + dir * (radius + 1.0f), pivot + dir * (radius + 8.0f)), 2.0f);
    }

    // The needle, with a soft shadow on the face.
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (face.getSmallestIntegerContainer());
        const auto dir = direction (juce::jmax (0.0f, needle.position()));
        const juce::Line<float> line (pivot + dir * 8.0f, pivot + dir * (radius + 3.0f));
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.drawLine ({ line.getStart().translated (0.0f, 1.5f), line.getEnd().translated (0.0f, 1.5f) }, 2.0f);
        g.setColour (colour.withAlpha (0.18f));
        g.drawLine (line, 4.0f);
        g.setColour (colour);
        g.drawLine (line, 1.5f);
    }
    // The pivot's cover.
    const auto hub = juce::Rectangle<float> (16.0f, 16.0f).withCentre (pivot);
    g.setColour (juce::Colour (0xff17181b));
    g.fillEllipse (hub);
    g.setColour (colours::text.withAlpha (0.16f));
    g.drawEllipse (hub.reduced (0.5f), 1.0f);

    paintReadout (g);
}

void NeedleMeter::paintReadout (juce::Graphics& g)
{
    // Nixie tubes, as on old studio gear: a tube per digit, the numeral glowing in the meter's
    // colour through a fine mesh, and leading tubes left dark when the number has no digit there.
    if (digits[0].isEmpty())
        for (int d = 0; d < 10; ++d)
        {
            juce::GlyphArrangement ga;
            ga.addLineOfText (Fonts::get (17.0f), juce::String (d), 0.0f, 0.0f);
            ga.createPath (digits[(size_t) d]);
        }

    const float shown = options.holdPeak ? peak : level;
    const int tubes = options.wholeDigits + options.fractionDigits;
    const float scaleTo = std::pow (10.0f, (float) options.fractionDigits);
    const int maxCount = (int) std::pow (10.0f, (float) tubes) - 1;
    const int count = juce::jlimit (0, maxCount, juce::roundToInt (juce::jmax (0.0f, shown) * scaleTo));
    const bool quiet = shown <= options.range * 0.002f;

    constexpr float tubeW = 14.0f, tubeH = 22.0f, gap = 2.5f;
    g.setFont (Fonts::get (9.5f, Fonts::Weight::medium));
    const float unitW = options.unit.isEmpty() ? 0.0f : juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), options.unit) + 4.0f;
    const float total = tubeW * (float) tubes + gap * (float) (tubes - 1) + unitW;
    float x = readout.getCentreX() - total * 0.5f;
    const float y = readout.getCentreY() - tubeH * 0.5f;

    const auto glow = options.colour;
    const auto core = options.colour.brighter (0.7f);
    auto tube = [&] (int digit, bool lit, bool point)
    {
        const auto r = juce::Rectangle<float> (x, y, tubeW, tubeH);
        x += tubeW + gap;
        g.setColour (juce::Colour (0xff110c09).withAlpha (0.88f));
        g.fillRoundedRectangle (r, 4.5f);
        if (lit)
        {
            g.setColour (glow.withAlpha (quiet ? 0.04f : 0.10f));
            g.fillRoundedRectangle (r.reduced (1.5f), 3.5f); // the glow lighting the tube's glass
        }

        const auto& path = digits[(size_t) digit];
        const auto b = path.getBounds();
        const auto t = juce::AffineTransform::translation (r.getCentreX() - b.getCentreX(), r.getCentreY() - b.getCentreY());
        if (lit)
        {
            const float a = quiet ? 0.45f : 1.0f;
            g.setColour (glow.withAlpha (0.14f * a));
            g.strokePath (path, juce::PathStrokeType (3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded), t);
            g.setColour (glow.withAlpha (0.35f * a));
            g.strokePath (path, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded), t);
            g.setColour (core.withAlpha (a));
            g.fillPath (path, t);
        }
        else
        {
            g.setColour (colours::text.withAlpha (0.07f)); // the cold cathode
            g.strokePath (path, juce::PathStrokeType (0.8f), t);
        }
        if (point)
        {
            const auto dot = juce::Rectangle<float> (2.4f, 2.4f).withCentre ({ r.getRight() - 2.5f, r.getBottom() - 4.5f });
            g.setColour (glow.withAlpha (quiet ? 0.2f : 0.4f));
            g.fillEllipse (dot.expanded (1.5f));
            g.setColour (core.withAlpha (quiet ? 0.45f : 1.0f));
            g.fillEllipse (dot);
        }

        // The mesh in front of the numerals, and the glass's highlight.
        g.setColour (juce::Colours::black.withAlpha (0.22f));
        for (float my = r.getY() + 3.0f; my < r.getBottom() - 2.0f; my += 2.5f)
            g.fillRect (juce::Rectangle<float> (r.getX() + 2.0f, my, r.getWidth() - 4.0f, 0.6f));
        g.setColour (colours::text.withAlpha (0.14f));
        g.drawRoundedRectangle (r.reduced (0.5f), 4.5f, 1.0f);
        g.setColour (colours::text.withAlpha (0.08f));
        g.fillRoundedRectangle (juce::Rectangle<float> (r.getX() + 2.5f, r.getY() + 3.0f, 1.2f, r.getHeight() - 8.0f), 0.6f);
    };

    int divisor = maxCount + 1;
    bool started = false;
    for (int i = 0; i < tubes; ++i)
    {
        divisor /= 10;
        const int digit = (count / divisor) % 10;
        const bool lastWhole = i == options.wholeDigits - 1;
        started = started || digit > 0 || i >= options.wholeDigits - 1; // the ones digit always lights
        tube (digit, started, lastWhole && options.fractionDigits > 0);
    }

    if (unitW > 0.0f)
    {
        g.setColour (colours::textFaint);
        g.drawText (options.unit, juce::Rectangle<float> (x + 1.0f, y, unitW + 4.0f, tubeH - 3.0f), juce::Justification::bottomLeft, false);
    }
}

void NeedleMeter::paintLight (juce::Graphics& g, float amount) const
{
    const float value = juce::jmax (0.0f, needle.position());
    if (value < options.range * 0.002f)
        return;
    const auto glass = getBounds().toFloat();
    const float levelY = glass.getY() + yFor (value);
    const float edge = 26.0f, lightTop = glass.getY() - 10.0f, depth = levelY + edge - lightTop;
    const float halfWidth = glass.getWidth() * 0.62f;
    juce::Graphics::ScopedSaveState save (g);
    g.addTransform (juce::AffineTransform::scale (halfWidth / depth, 1.0f, glass.getCentreX(), lightTop));
    juce::ColourGradient grad (options.colour.withAlpha (amount), glass.getCentreX(), lightTop,
                               options.colour.withAlpha (0.0f), glass.getCentreX() + depth, lightTop, true);
    grad.addColour (juce::jlimit (0.0, 1.0, (double) ((depth - edge * 1.5f) / depth)), options.colour.withAlpha (amount * 0.7f));
    g.setGradientFill (grad);
    g.fillRect (juce::Rectangle<float> (glass.getCentreX() - depth, lightTop, depth * 2.0f, depth));
}
} // namespace tide
