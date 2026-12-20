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
    constexpr float kSwing = 38.0f; // degrees either side of upright

    // Spread like a VU's scale: the first few dB, where most compression lives, get the most room.
    float angleFor (float db) noexcept
    {
        const float t = std::sqrt (juce::jlimit (0.0f, 1.12f, db / NeedleBallistics::kRangeDb));
        return juce::degreesToRadians (-kSwing + 2.0f * kSwing * t);
    }

    juce::Point<float> direction (float angle) noexcept { return { std::sin (angle), -std::cos (angle) }; }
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

void GainReductionMeter::resized()
{
    auto r = getLocalBounds().toFloat();
    r.removeFromTop (18.0f); // the caption
    readout = r.removeFromBottom (24.0f);
    face = r.reduced (0.0f, 4.0f);
    pivot = { face.getCentreX(), face.getBottom() - 12.0f };
    // The end labels sit 14 px past the arc and are up to 24 px wide: keep them inside the window.
    radius = juce::jmin ((face.getWidth() * 0.5f - 26.0f) / std::sin (juce::degreesToRadians (kSwing)) - 14.0f,
                         face.getHeight() - 36.0f);
    faceImage = {};
}

void GainReductionMeter::paintFace (juce::Graphics& g) const
{
    g.setFont (Fonts::caption (9.5f));
    g.setColour (colours::textDim);
    g.drawText ("GAIN REDUCTION", getLocalBounds().toFloat().withHeight (14.0f), juce::Justification::centred, false);

    // The meter's window, dark on the glass.
    g.setColour (juce::Colours::black.withAlpha (0.38f));
    g.fillRoundedRectangle (face, 8.0f);
    g.setColour (colours::text.withAlpha (0.08f));
    g.drawRoundedRectangle (face.reduced (0.5f), 8.0f, 1.0f);

    juce::Path arc;
    arc.addCentredArc (pivot.x, pivot.y, radius, radius, 0.0f, angleFor (0.0f), angleFor (NeedleBallistics::kRangeDb), true);
    g.setColour (colours::text.withAlpha (0.28f));
    g.strokePath (arc, juce::PathStrokeType (1.0f));

    g.setFont (Fonts::get (9.5f));
    for (float db : { 0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 8.0f, 10.0f, 15.0f, 20.0f })
    {
        const bool major = db == 0.0f || db == 3.0f || db == 6.0f || db == 10.0f || db == 20.0f;
        const auto dir = direction (angleFor (db));
        g.setColour (colours::text.withAlpha (major ? 0.55f : 0.30f));
        g.drawLine (juce::Line<float> (pivot + dir * radius, pivot + dir * (radius + (major ? 6.0f : 3.5f))), 1.0f);
        if (major)
        {
            g.setColour (colours::textDim);
            g.drawText (juce::String ((int) db), juce::Rectangle<float> (24.0f, 12.0f).withCentre (pivot + dir * (radius + 14.0f)),
                        juce::Justification::centred, false);
        }
    }
    g.setColour (colours::textFaint);
    g.setFont (Fonts::get (9.0f));
    g.drawText ("dB", juce::Rectangle<float> (40.0f, 12.0f).withCentre (pivot.translated (-radius * 0.55f, -10.0f)),
                juce::Justification::centred, false);
}

void GainReductionMeter::paint (juce::Graphics& g)
{
    // Drawn on a glass panel: no background of its own. The face is cached at the screen's scale.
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
        const auto dir = direction (angleFor (peak));
        g.setColour (colours::reduction);
        g.drawLine (juce::Line<float> (pivot + dir * (radius - 7.0f), pivot + dir * (radius - 1.0f)), 2.0f);
    }

    // The needle, amber as gain reduction always is, with a soft shadow on the face.
    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (face.getSmallestIntegerContainer());
        const auto dir = direction (angleFor (juce::jmax (0.0f, needle.position())));
        const juce::Line<float> line (pivot + dir * 8.0f, pivot + dir * (radius + 2.0f));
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

    g.setColour (peak > 0.05f ? colours::reduction : colours::textFaint);
    g.setFont (Fonts::get (12.5f, Fonts::Weight::semibold));
    g.drawText (peak > 0.05f ? "-" + juce::String (peak, 1) + " dB" : "0.0 dB", readout, juce::Justification::centred, false);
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
