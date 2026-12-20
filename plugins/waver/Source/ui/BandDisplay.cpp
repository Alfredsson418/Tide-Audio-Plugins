// SPDX-License-Identifier: GPL-3.0-or-later
#include "BandDisplay.h"

namespace tide::waver
{
void BandDisplay::setParams (const dsp::EngineParams& p)
{
    const auto k = juce::String ((int) p.lowEdgeOn) + juce::String (p.lowEdgeHz, 1) + "|" + juce::String ((int) p.highEdgeOn)
                 + juce::String (p.highEdgeHz, 1) + "|" + juce::String ((int) p.mode) + juce::String (p.splitHz, 1);
    if (k == key)
        return;
    key = k;
    params = p;
    repaint();
}

float BandDisplay::xForFreq (float hz) const noexcept
{
    return (float) getWidth() * std::log (hz / kMinFreq) / std::log (kMaxFreq / kMinFreq);
}

float BandDisplay::bandWeight (float hz) const noexcept
{
    // Magnitude of the band (phase ignored: this is a picture, not a measurement).
    using dsp::LinkwitzRiley;
    float w = 1.0f;
    if (params.lowEdgeOn)
        w *= LinkwitzRiley::highpassMagnitude (hz / params.lowEdgeHz, dsp::Engine::kEdgeSlope);
    if (params.highEdgeOn)
        w *= LinkwitzRiley::lowpassMagnitude (hz / params.highEdgeHz, dsp::Engine::kEdgeSlope);
    return w;
}

void BandDisplay::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    paint::well (g, b, 6.0f);
    const auto plot = b.reduced (1.0f, 5.0f);

    g.setColour (colours::grid);
    for (float f : { 100.0f, 1000.0f, 10000.0f })
        g.fillRect (juce::Rectangle<float> (std::round (xForFreq (f)), plot.getY(), 1.0f, plot.getHeight()));

    // The band as a filled curve; in harmonic mode the part above the split in the second colour.
    const bool harmonic = params.mode == dsp::Mode::harmonic;
    const int steps = juce::jmax (48, getWidth() / 2);
    auto curveFor = [&] (int part) // 0: whole band or lows, 1: highs
    {
        juce::Path p;
        for (int i = 0; i <= steps; ++i)
        {
            const float x = plot.getX() + plot.getWidth() * (float) i / (float) steps;
            const float hz = kMinFreq * std::pow (kMaxFreq / kMinFreq, (x - plot.getX()) / plot.getWidth());
            float w = bandWeight (hz);
            if (harmonic)
            {
                const float r = hz / params.splitHz;
                w *= part == 0 ? dsp::LinkwitzRiley::lowpassMagnitude (r, dsp::Engine::kSplitSlope)
                               : dsp::LinkwitzRiley::highpassMagnitude (r, dsp::Engine::kSplitSlope);
            }
            const float y = plot.getBottom() - plot.getHeight() * 0.85f * w;
            if (i == 0) p.startNewSubPath (x, y);
            else        p.lineTo (x, y);
        }
        return p;
    };
    auto fillAndStroke = [&] (const juce::Path& line, juce::Colour colour)
    {
        auto fill = line;
        fill.lineTo (plot.getRight(), plot.getBottom());
        fill.lineTo (plot.getX(), plot.getBottom());
        fill.closeSubPath();
        g.setGradientFill (juce::ColourGradient (colour.withAlpha (0.28f), 0.0f, plot.getY(), colour.withAlpha (0.03f), 0.0f, plot.getBottom(), false));
        g.fillPath (fill);
        g.setColour (colour);
        g.strokePath (line, juce::PathStrokeType (1.5f, juce::PathStrokeType::curved));
    };

    fillAndStroke (curveFor (0), colours::accent);
    g.setFont (Fonts::get (9.5f));
    if (harmonic)
    {
        fillAndStroke (curveFor (1), colours::text.withAlpha (0.75f));
        const float x = xForFreq (params.splitHz);
        const float dashes[] = { 3.0f, 3.0f };
        g.setColour (colours::textDim);
        g.drawDashedLine (juce::Line<float> (x, plot.getY(), x, plot.getBottom()), dashes, 2, 1.0f);
        g.setColour (colours::textFaint);
        g.drawText ("lows", juce::Rectangle<float> (x - 46.0f, plot.getY(), 40.0f, 12.0f), juce::Justification::centredRight, false);
        g.drawText ("highs", juce::Rectangle<float> (x + 6.0f, plot.getY(), 40.0f, 12.0f), juce::Justification::centredLeft, false);
    }
    else if (! params.lowEdgeOn && ! params.highEdgeOn)
    {
        g.setColour (colours::textFaint);
        g.drawText ("full range", plot.reduced (8.0f, 2.0f), juce::Justification::bottomRight, false);
    }
}
} // namespace tide::waver
