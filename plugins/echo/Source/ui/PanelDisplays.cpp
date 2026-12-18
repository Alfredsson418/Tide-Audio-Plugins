// SPDX-License-Identifier: GPL-3.0-or-later
#include "PanelDisplays.h"

namespace tide::echo
{
namespace
{
    constexpr float kMinHz = 20.0f, kMaxHz = 20000.0f;
    constexpr float kRangeDb = 36.0f;
    constexpr float kMeterRangeDb = 24.0f;
} // namespace

void FilterCurve::setParams (const dsp::EngineParams& p)
{
    const auto k = juce::String ((int) p.lowCutOn) + juce::String (p.lowCutHz, 1) + "|" + juce::String ((int) p.highCutOn)
                 + juce::String (p.highCutHz, 1) + "|" + juce::String (p.feedback, 3);
    if (k == key)
        return;
    key = k;
    params = p;
    repaint();
}

float FilterCurve::xForFreq (float hz) const noexcept
{
    return (float) getWidth() * std::log (hz / kMinHz) / std::log (kMaxHz / kMinHz);
}

float FilterCurve::magnitude (float hz, int repeat) const noexcept
{
    // Analog magnitudes: this is a picture, close to the digital filters below ~15 kHz.
    float m = 1.0f;
    if (params.lowCutOn)
        m *= dsp::Svf::highpassMagnitude (hz / params.lowCutHz);
    if (params.highCutOn)
        m *= dsp::Svf::lowpassMagnitude (hz / params.highCutHz);
    return std::pow (m, (float) repeat) * std::pow (juce::jlimit (0.0f, 1.0f, params.feedback), (float) (repeat - 1));
}

void FilterCurve::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    paint::well (g, b, 6.0f);
    const auto plot = b.reduced (1.0f, 4.0f);

    g.setColour (colours::grid);
    for (float f : { 100.0f, 1000.0f, 10000.0f })
        g.fillRect (juce::Rectangle<float> (std::round (xForFreq (f)), plot.getY(), 1.0f, plot.getHeight()));
    for (float db = -12.0f; db > -kRangeDb; db -= 12.0f)
        g.fillRect (juce::Rectangle<float> (plot.getX(), std::round (plot.getY() + plot.getHeight() * -db / kRangeDb), plot.getWidth(), 1.0f));

    const int steps = juce::jmax (32, getWidth() / 3);
    for (int repeat = kRepeatsShown; repeat >= 1; --repeat)
    {
        juce::Path curve;
        for (int i = 0; i <= steps; ++i)
        {
            const float x = plot.getX() + plot.getWidth() * (float) i / (float) steps;
            const float hz = kMinHz * std::pow (kMaxHz / kMinHz, (x - plot.getX()) / plot.getWidth());
            const float db = juce::jmax (-kRangeDb - 2.0f, juce::Decibels::gainToDecibels (magnitude (hz, repeat), -100.0f));
            const float y = plot.getY() + plot.getHeight() * -db / kRangeDb;
            if (i == 0) curve.startNewSubPath (x, y);
            else        curve.lineTo (x, y);
        }
        const float alpha = repeat == 1 ? 1.0f : 0.55f / (float) (repeat - 1);
        if (repeat == 1)
        {
            auto fill = curve;
            fill.lineTo (plot.getRight(), plot.getBottom() + 4.0f);
            fill.lineTo (plot.getX(), plot.getBottom() + 4.0f);
            fill.closeSubPath();
            g.setGradientFill (juce::ColourGradient (colours::accent.withAlpha (0.22f), 0.0f, plot.getY(),
                                                     colours::accent.withAlpha (0.0f), 0.0f, plot.getBottom(), false));
            g.fillPath (fill);
        }
        g.setColour (colours::accent.withAlpha (alpha));
        g.strokePath (curve, juce::PathStrokeType (repeat == 1 ? 1.6f : 1.1f, juce::PathStrokeType::curved));
    }

    g.setFont (Fonts::get (9.5f));
    g.setColour (colours::textFaint);
    g.drawText ("1st", plot.reduced (6.0f, 2.0f), juce::Justification::topRight, false);
    g.drawText (juce::String (kRepeatsShown) + "th", plot.reduced (6.0f, 2.0f), juce::Justification::bottomRight, false);
}

//==============================================================================
void DuckMeter::update (float duckDb, float dt)
{
    // Instant attack, ~120 ms fall, with a 1 s peak hold: follows the ducker without jitter.
    shown = duckDb >= shown ? duckDb : shown + (duckDb - shown) * (1.0f - std::exp (-dt / 0.12f));
    if (duckDb >= peak)
    {
        peak = duckDb;
        peakHold = 1.0f;
    }
    else if ((peakHold -= dt) < 0.0f)
        peak = juce::jmax (shown, peak - 12.0f * dt);
    repaint();
}

void DuckMeter::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    auto text = b.removeFromRight (52.0f);
    const auto track = b.withSizeKeepingCentre (b.getWidth(), 6.0f);
    glass::paintCapsule (g, track, 3.0f, false);

    // The bar grows from the right, the way a gain reduction meter falls from 0 dB.
    const float w = track.getWidth() * juce::jlimit (0.0f, 1.0f, shown / kMeterRangeDb);
    if (w > 0.5f)
    {
        const auto bar = track.withLeft (track.getRight() - w);
        g.setColour (colours::reduction.withAlpha (0.3f));
        g.fillRoundedRectangle (bar.expanded (2.0f), 5.0f);
        g.setColour (colours::reduction);
        g.fillRoundedRectangle (bar, 3.0f);
    }
    if (peak > 0.1f)
    {
        const float x = track.getRight() - track.getWidth() * juce::jlimit (0.0f, 1.0f, peak / kMeterRangeDb);
        g.setColour (colours::reduction.withAlpha (0.8f));
        g.fillRect (juce::Rectangle<float> (x - 0.75f, track.getY() - 2.0f, 1.5f, track.getHeight() + 4.0f));
    }

    g.setFont (Fonts::get (11.0f, Fonts::Weight::medium));
    g.setColour (shown > 0.1f ? colours::reduction : colours::textFaint);
    g.drawText (shown > 0.1f ? juce::String (-shown, 1) + " dB" : juce::String ("0 dB"), text, juce::Justification::centredRight, false);
}
} // namespace tide::echo
