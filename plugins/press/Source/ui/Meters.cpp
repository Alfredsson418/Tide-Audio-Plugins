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

void GainReductionMeter::update (float gr, float dt)
{
    // Instant attack, 30 dB/s fall: readable without hiding fast transients.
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

float GainReductionMeter::yFor (float db, juce::Rectangle<float> bar) const noexcept
{
    return bar.getY() + bar.getHeight() * juce::jlimit (0.0f, 1.0f, db / kRangeDb);
}

void GainReductionMeter::paint (juce::Graphics& g)
{
    // Drawn on a glass panel: no background of its own.
    auto r = getLocalBounds().toFloat();
    auto inner = r.reduced (2.0f, 4.0f);
    auto readout = inner.removeFromBottom (18.0f);
    inner.removeFromTop (16.0f);
    g.setFont (Fonts::caption (9.5f));
    g.setColour (colours::textDim);
    g.drawText ("GR", r.withHeight (22.0f), juce::Justification::centred, false);

    auto bar = inner.removeFromLeft (inner.getWidth() * 0.42f).withTrimmedLeft (4.0f);
    auto scale = inner.withTrimmedLeft (5.0f);

    glass::paintCapsule (g, bar, 3.0f, false);

    if (level > 0.01f)
    {
        const auto fill = bar.withBottom (yFor (level, bar));
        g.setGradientFill (juce::ColourGradient (colours::reduction.brighter (0.15f), 0.0f, bar.getY(),
                                                 colours::reduction.darker (0.35f), 0.0f, bar.getBottom(), false));
        g.fillRoundedRectangle (fill, 2.5f);
    }
    if (peak > 0.05f)
    {
        g.setColour (colours::reduction.brighter (0.4f));
        g.fillRect (bar.withY (yFor (peak, bar) - 1.0f).withHeight (2.0f));
    }

    g.setFont (Fonts::get (9.5f));
    for (float db : { 0.0f, 3.0f, 6.0f, 10.0f, 15.0f, 20.0f })
    {
        const float y = yFor (db, bar);
        g.setColour (colours::textFaint);
        g.fillRect (juce::Rectangle<float> (scale.getX() - 4.0f, y - 0.5f, 3.0f, 1.0f));
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (scale.getX(), y - 6.0f, scale.getWidth(), 12.0f),
                    juce::Justification::centredLeft, false);
    }

    g.setColour (peak > 0.05f ? colours::reduction : colours::textFaint);
    g.setFont (Fonts::get (11.5f, Fonts::Weight::semibold));
    g.drawText (peak > 0.05f ? "-" + juce::String (peak, 1) : "0.0", readout, juce::Justification::centred, false);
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
NeedleMeter::NeedleMeter()
{
    setInterceptsMouseClicks (false, false);
    setTitle ("Gain reduction needle");
}

void NeedleMeter::update (float gainReductionDb, float dt)
{
    // A damped spring, as a moving-coil meter is: about 2 Hz, damped to overshoot by a few per cent.
    constexpr float omega = juce::MathConstants<float>::twoPi * 2.1f, damping = 0.62f;
    const float target = juce::jlimit (0.0f, kRangeDb * 1.08f, gainReductionDb);
    const int steps = juce::jmax (1, (int) std::ceil (dt / 0.002f));
    const float h = dt / (float) steps;
    for (int i = 0; i < steps; ++i)
    {
        velocity += h * (omega * omega * (target - position) - 2.0f * damping * omega * velocity);
        position += h * velocity;
    }
    position = juce::jlimit (-0.4f, kRangeDb * 1.1f, position); // the pins at either end
    if (std::abs (position - shown) > 0.01f)
    {
        shown = position;
        repaint();
    }
}

namespace
{
    constexpr float kSwingDegrees = 42.0f, kSideRoom = 26.0f, kTopRoom = 26.0f, kHood = 20.0f;

    // Sized from the width, so the scale's ends and their labels stay on the plate.
    float scaleRadius (juce::Rectangle<float> b) noexcept
    {
        return (b.getWidth() * 0.5f - kSideRoom) / std::sin (juce::degreesToRadians (kSwingDegrees));
    }
}

juce::Point<float> NeedleMeter::pivot() const noexcept
{
    const auto b = getLocalBounds().toFloat();
    return { b.getCentreX(), b.getY() + kTopRoom + scaleRadius (b) };
}

float NeedleMeter::angleFor (float db) const noexcept
{
    // Spread like a VU's scale: the first few dB, where most compression lives, get the most room.
    const float t = std::sqrt (juce::jlimit (0.0f, 1.12f, db / kRangeDb));
    return juce::degreesToRadians (-kSwingDegrees + 2.0f * kSwingDegrees * t);
}

void NeedleMeter::paintScale (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    const auto plate = b.reduced (0.5f);
    g.setColour (juce::Colour (0xf0101012));
    g.fillRoundedRectangle (plate, 10.0f);
    g.setGradientFill (juce::ColourGradient (colours::reduction.withAlpha (0.10f), b.getCentreX(), b.getBottom(),
                                             colours::reduction.withAlpha (0.0f), b.getCentreX(), b.getY(), false));
    g.fillRoundedRectangle (plate, 10.0f);
    g.setColour (colours::panelEdge);
    g.drawRoundedRectangle (plate, 10.0f, 1.0f);

    const auto c = pivot();
    const float radius = scaleRadius (b);
    juce::Path arc;
    arc.addCentredArc (c.x, c.y, radius, radius, 0.0f, angleFor (0.0f), angleFor (kRangeDb), true);
    g.setColour (colours::textDim.withAlpha (0.6f));
    g.strokePath (arc, juce::PathStrokeType (1.0f));

    g.setFont (Fonts::get (9.5f));
    for (float db : { 0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 8.0f, 10.0f, 15.0f, 20.0f })
    {
        const bool major = db == 0.0f || db == 3.0f || db == 6.0f || db == 10.0f || db == 20.0f;
        const float a = angleFor (db);
        const juce::Point<float> dir (std::sin (a), -std::cos (a));
        g.setColour (major ? colours::text.withAlpha (0.75f) : colours::textFaint);
        g.drawLine (juce::Line<float> (c + dir * radius, c + dir * (radius + (major ? 6.0f : 3.5f))), major ? 1.2f : 1.0f);
        if (major)
            g.drawText (juce::String (juce::roundToInt (db)), juce::Rectangle<float> (24.0f, 12.0f).withCentre (c + dir * (radius + 13.0f)),
                        juce::Justification::centred, false);
    }
}

void NeedleMeter::paintHood (juce::Graphics& g)
{
    // The hood over the needle's base, as on a moving-coil meter: drawn over the needle, so it lives here, not in the scale.
    const auto b = getLocalBounds().toFloat().reduced (0.5f);
    juce::Path hood;
    hood.addRoundedRectangle (b.getX(), b.getBottom() - kHood, b.getWidth(), kHood, 10.0f, 10.0f, false, false, true, true);
    g.setColour (juce::Colour (0xff17171a));
    g.fillPath (hood);
    g.setColour (colours::panelEdge);
    g.drawLine (b.getX() + 1.0f, b.getBottom() - kHood, b.getRight() - 1.0f, b.getBottom() - kHood, 1.0f);
    g.setFont (Fonts::caption (9.5f));
    g.setColour (colours::reduction.withAlpha (0.8f));
    g.drawText ("GR dB", b.withTrimmedTop (b.getHeight() - kHood), juce::Justification::centred, false);
}

void NeedleMeter::paint (juce::Graphics& g)
{
    const float s = juce::jmax (0.1f, g.getInternalContext().getPhysicalPixelScaleFactor());
    if (! scale.isValid() || ! juce::approximatelyEqual (s, scaleFor))
    {
        scale = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * s)),
                             juce::jmax (1, juce::roundToInt ((float) getHeight() * s)), true);
        juce::Graphics sg (scale);
        sg.addTransform (juce::AffineTransform::scale (s));
        paintScale (sg);
        hood = juce::Image (juce::Image::ARGB, scale.getWidth(), scale.getHeight(), true);
        juce::Graphics hg (hood);
        hg.addTransform (juce::AffineTransform::scale (s));
        paintHood (hg);
        scaleFor = s;
    }
    g.drawImage (scale, getLocalBounds().toFloat());

    // The needle: from the pivot, hidden below the plate, up to just past the scale.
    const auto b = getLocalBounds().toFloat();
    juce::Graphics::ScopedSaveState clip (g);
    g.reduceClipRegion (getLocalBounds().reduced (1));
    const auto c = pivot();
    const float a = angleFor (juce::jmax (0.0f, position));
    const juce::Point<float> dir (std::sin (a), -std::cos (a));
    const auto tip = c + dir * (scaleRadius (b) + 4.0f);
    const auto from = c + dir * (c.y - b.getBottom() + kHood);
    g.setColour (colours::reduction.withAlpha (0.22f));
    g.drawLine (juce::Line<float> (from, tip), 4.0f);
    g.setColour (colours::reduction);
    g.drawLine (juce::Line<float> (from, tip), 1.5f);
    g.drawImage (hood, getLocalBounds().toFloat());
}

} // namespace tide::press
