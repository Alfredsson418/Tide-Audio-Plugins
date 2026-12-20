// SPDX-License-Identifier: GPL-3.0-or-later
#include "Meters.h"

namespace tide::press
{
//==============================================================================
GainReductionMeter::GainReductionMeter()
{
    setTitle ("Gain reduction");
    setTooltip ("Gain reduction. Click to reset the peak hold.");
}

namespace
{
    constexpr float kSwing = 55.0f; // degrees either side of pointing straight left
}

void GainReductionMeter::update (float gr, float dt)
{
    needle.update (gr, dt);
    // The peak hold reads the reduction itself, not the needle, so the readout stays exact.
    level = gr > level ? gr : juce::jmax (gr, level - 30.0f * dt);
    if (gr >= peak)
    {
        peak = gr;
        peakAge = 0.0f;
    }
    else if ((peakAge += dt) > 2.0f)
    {
        peak = juce::jmax (level, peak - 20.0f * dt);
    }
    repaint();
}

void GainReductionMeter::mouseDown (const juce::MouseEvent&)
{
    peak = level;
    peakAge = 0.0f;
    repaint();
}

void GainReductionMeter::setScale (float zero, float pixelsPerDb)
{
    zeroY = zero;
    pxPerDb = pixelsPerDb;
    layout();
}

void GainReductionMeter::resized() { layout(); }

void GainReductionMeter::layout()
{
    // The arc spans the curve's whole range, so each mark on it is level with the same cut on the curve.
    const float top = zeroY, bottom = zeroY + NeedleBallistics::kRangeDb * pxPerDb;
    radius = (bottom - top) * 0.5f / std::sin (juce::degreesToRadians (kSwing));
    pivot = { (float) getWidth() - 14.0f, (top + bottom) * 0.5f };
    face = juce::Rectangle<float>::leftTopRightBottom (pivot.x - radius - 12.0f, top - 12.0f, (float) getWidth() - 2.0f, bottom + 12.0f);
    // The readout inside the arc, below the middle, where the needle passes only at heavy cuts.
    readout = juce::Rectangle<float> (radius * 0.9f, 24.0f).withCentre (pivot.translated (-radius * 0.40f, radius * 0.28f));
    faceImage = {};
}

juce::Point<float> GainReductionMeter::direction (float db) const noexcept
{
    // Where the scale crosses the height of `db` on the curve: straight left at mid-range.
    const float y = zeroY + juce::jlimit (-0.4f, NeedleBallistics::kRangeDb * 1.1f, db) * pxPerDb;
    const float s = juce::jlimit (-1.0f, 1.0f, (y - pivot.y) / radius);
    return { -std::sqrt (1.0f - s * s), s };
}

void GainReductionMeter::paintFace (juce::Graphics& g) const
{
    // Drawn on a glass panel: no window of its own.
    const float a0 = std::atan2 (direction (0.0f).x, -direction (0.0f).y);
    const float a1 = std::atan2 (direction (NeedleBallistics::kRangeDb).x, -direction (NeedleBallistics::kRangeDb).y);
    juce::Path arc;
    arc.addCentredArc (pivot.x, pivot.y, radius, radius, 0.0f, a0, a1, true);
    g.setColour (colours::text.withAlpha (0.28f));
    g.strokePath (arc, juce::PathStrokeType (1.0f));

    g.setFont (Fonts::get (9.5f));
    for (float db : { 0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 8.0f, 10.0f, 12.0f, 15.0f, 18.0f, 21.0f, 24.0f })
    {
        const bool major = db == 0.0f || db == 3.0f || db == 6.0f || db == 12.0f || db == 18.0f || db == 24.0f;
        const auto dir = direction (db);
        g.setColour (colours::text.withAlpha (major ? 0.55f : 0.30f));
        g.drawLine (juce::Line<float> (pivot + dir * radius, pivot + dir * (radius + (major ? 6.0f : 3.5f))), 1.0f);
        if (major)
        {
            g.setColour (colours::textDim);
            g.drawText (juce::String ((int) db), juce::Rectangle<float> (22.0f, 12.0f).withCentre (pivot + dir * (radius - 13.0f)),
                        juce::Justification::centred, false);
        }
    }
}

void GainReductionMeter::paint (juce::Graphics& g)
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

    // The peak: an amber mark just outside the scale.
    if (peak > 0.05f)
    {
        const auto dir = direction (peak);
        g.setColour (colours::reduction);
        g.drawLine (juce::Line<float> (pivot + dir * (radius + 1.0f), pivot + dir * (radius + 8.0f)), 2.0f);
    }

    // The needle, amber as gain reduction always is, with a soft shadow on the face.
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (face.getSmallestIntegerContainer());
        const auto dir = direction (juce::jmax (0.0f, needle.position()));
        const juce::Line<float> line (pivot + dir * 8.0f, pivot + dir * (radius + 3.0f));
        g.setColour (juce::Colours::black.withAlpha (0.45f));
        g.drawLine ({ line.getStart().translated (0.0f, 1.5f), line.getEnd().translated (0.0f, 1.5f) }, 2.0f);
        g.setColour (colours::reduction.withAlpha (0.18f));
        g.drawLine (line, 4.0f);
        g.setColour (colours::reduction);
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

void GainReductionMeter::paintReadout (juce::Graphics& g)
{
    // The peak in Nixie tubes, as on old studio gear: a tube per digit, the numeral glowing in
    // amber (the colour of gain reduction) through a fine mesh, and a tube left dark when there is
    // no tens digit. The numerals are the suite's font, filled and haloed, not a bundled typeface.
    if (digits[0].isEmpty())
        for (int d = 0; d < 10; ++d)
        {
            juce::GlyphArrangement ga;
            ga.addLineOfText (Fonts::get (17.0f), juce::String (d), 0.0f, 0.0f);
            ga.createPath (digits[(size_t) d]);
        }

    const float value = juce::jlimit (0.0f, 99.9f, std::round (peak * 10.0f) / 10.0f);
    const int tenths = juce::roundToInt (value * 10.0f);
    const int tens = tenths / 100, ones = (tenths / 10) % 10, frac = tenths % 10;
    const bool quiet = peak <= 0.05f;

    constexpr float tubeW = 14.0f, tubeH = 22.0f, gap = 2.5f;
    const float unitW = 14.0f;
    const float total = tubeW * 3.0f + gap * 2.0f + 4.0f + unitW;
    float x = readout.getCentreX() - total * 0.5f;
    const float y = readout.getCentreY() - tubeH * 0.5f;

    const auto glow = colours::reduction;
    const auto core = colours::reduction.brighter (0.7f);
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
        const auto& placed = path;
        const auto t = juce::AffineTransform::translation (r.getCentreX() - b.getCentreX(), r.getCentreY() - b.getCentreY());
        if (lit)
        {
            const float a = quiet ? 0.45f : 1.0f;
            g.setColour (glow.withAlpha (0.14f * a));
            g.strokePath (placed, juce::PathStrokeType (3.5f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded), t);
            g.setColour (glow.withAlpha (0.35f * a));
            g.strokePath (placed, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded), t);
            g.setColour (core.withAlpha (a));
            g.fillPath (placed, t);
        }
        else
        {
            g.setColour (colours::text.withAlpha (0.07f)); // the cold cathode
            g.strokePath (placed, juce::PathStrokeType (0.8f), t);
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
    tube (tens, tens > 0, false);
    tube (ones, true, true);
    tube (frac, true, false);

    g.setColour (colours::textFaint);
    g.setFont (Fonts::get (9.5f, Fonts::Weight::medium));
    g.drawText ("dB", juce::Rectangle<float> (x + 1.0f, y, unitW + 4.0f, tubeH - 3.0f), juce::Justification::bottomLeft, false);
}

//==============================================================================
HistoryView::HistoryView (juce::RangedAudioParameter& t)
    : threshold (t), points ((size_t) (kSeconds * kPointsPerSecond))
{
    setTitle ("Gain reduction history");
}

void HistoryView::update (float gr, float sc, float dt)
{
    pending.gr = juce::jmax (pending.gr, gr);
    pending.sc = juce::jmax (pending.sc, sc);
    accumulated += dt;
    const float step = 1.0f / kPointsPerSecond;
    if (accumulated < step)
        return;

    // Catch up if a frame was late, so the time axis stays honest.
    for (int n = juce::jmin ((int) points.size(), (int) (accumulated / step)); n > 0; --n)
    {
        points[(size_t) head] = pending;
        head = (head + 1) % (int) points.size();
    }
    accumulated = std::fmod (accumulated, step);
    pending = {};
    repaint();
}

void HistoryView::paint (juce::Graphics& g)
{
    // Drawn on a glass panel: no background of its own.
    const auto bounds = getLocalBounds().toFloat();
    const auto area = bounds.reduced (0.0f, 2.0f);

    constexpr float grRange = 24.0f, scTop = 0.0f, scBottom = -60.0f;
    auto yGr = [&] (float db) { return area.getY() + area.getHeight() * juce::jlimit (0.0f, 1.0f, db / grRange); };
    auto ySc = [&] (float db) { return juce::jmap (juce::jlimit (scBottom, scTop, db), scTop, scBottom, area.getY(), area.getBottom()); };

    const int n = (int) points.size();
    const float dx = area.getWidth() / (float) (n - 1);
    auto at = [&] (int i) -> const Point& { return points[(size_t) ((head + i) % n)]; }; // 0 = oldest

    // Sidechain level.
    juce::Path sc;
    for (int i = 0; i < n; ++i)
    {
        const float x = area.getX() + dx * (float) i, y = ySc (at (i).sc);
        if (i == 0) sc.startNewSubPath (x, y);
        else        sc.lineTo (x, y);
    }
    g.setColour (colours::sidechain.withAlpha (0.55f));
    g.strokePath (sc, juce::PathStrokeType (1.0f));

    // Threshold.
    const float thr = threshold.convertFrom0to1 (threshold.getValue());
    const float dashes[] = { 4.0f, 4.0f };
    g.setColour (colours::textFaint);
    g.drawDashedLine (juce::Line<float> (area.getX(), ySc (thr), area.getRight(), ySc (thr)), dashes, 2, 1.0f);

    // Gain reduction curtain.
    juce::Path gr;
    gr.startNewSubPath (area.getX(), area.getY());
    for (int i = 0; i < n; ++i)
        gr.lineTo (area.getX() + dx * (float) i, yGr (at (i).gr));
    gr.lineTo (area.getRight(), area.getY());
    gr.closeSubPath();
    g.setGradientFill (juce::ColourGradient (colours::reduction.withAlpha (0.55f), 0.0f, area.getY(),
                                             colours::reduction.withAlpha (0.15f), 0.0f, area.getBottom(), false));
    g.fillPath (gr);

    // Legend.
    g.setFont (Fonts::get (10.0f, Fonts::Weight::medium));
    auto legend = bounds.withTop (bounds.getBottom() - 13.0f).withWidth (220.0f);
    auto item = [&] (const juce::String& label, juce::Colour c)
    {
        auto r = legend.removeFromLeft (70.0f);
        g.setColour (c);
        g.fillRoundedRectangle (r.removeFromLeft (8.0f).withSizeKeepingCentre (8.0f, 3.0f), 1.5f);
        r.removeFromLeft (5.0f);
        g.setColour (colours::textDim);
        g.drawText (label, r, juce::Justification::centredLeft, false);
    };
    item ("Reduction", colours::reduction);
    item ("Key", colours::sidechain);
    item ("Threshold", colours::textFaint);
}
//==============================================================================
float NeedleBallistics::update (float gainReductionDb, float dt) noexcept
{
    // A damped spring, as a moving-coil meter is: about 2 Hz, damped to overshoot by a few per cent.
    constexpr float omega = juce::MathConstants<float>::twoPi * 2.1f, damping = 0.62f;
    const float target = juce::jlimit (0.0f, kRangeDb * 1.08f, gainReductionDb);
    const int steps = juce::jmax (1, (int) std::ceil (dt / 0.002f));
    const float h = dt / (float) steps;
    for (int i = 0; i < steps; ++i)
    {
        velocity += h * (omega * omega * (target - pos) - 2.0f * damping * omega * velocity);
        pos += h * velocity;
    }
    pos = juce::jlimit (-0.4f, kRangeDb * 1.1f, pos); // the pins at either end
    return pos;
}

} // namespace tide::press
