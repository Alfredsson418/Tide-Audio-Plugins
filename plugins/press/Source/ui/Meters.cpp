// SPDX-License-Identifier: GPL-3.0-or-later
#include "Meters.h"

namespace tide::press
{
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
} // namespace tide::press
