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
