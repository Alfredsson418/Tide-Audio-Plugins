// SPDX-License-Identifier: GPL-3.0-or-later
#include "FilterSpectrum.h"

#include <tide_analysis/tide_analysis.h>

namespace tide::swell
{
namespace
{
    constexpr float kMinHz = 20.0f, kMaxHz = 20000.0f;
    constexpr float kTopDb = -6.0f, kBottomDb = -78.0f;  // the spectra
    constexpr float kResponseTopDb = 12.0f, kResponseBottomDb = -36.0f; // the filter, room for resonance
} // namespace

FilterSpectrum::FilterSpectrum()
    : input ((size_t) SpectrumAnalyser::kNumPoints, -120.0f),
      output ((size_t) SpectrumAnalyser::kNumPoints, -120.0f)
{
    setTitle ("Filter spectrum");
    setTooltip ("The input's spectrum (grey), the output's (white) and the filter where its shape is now.");
}

void FilterSpectrum::setFrame (const std::vector<float>& in, const std::vector<float>& out,
                               const dsp::EngineParams& p, float filterValue)
{
    input = in;
    output = out;
    params = p;
    cutoffHz = dsp::Engine::cutoffFor (p, filterValue);
    repaint();
}

float FilterSpectrum::xForFreq (float hz) const noexcept
{
    return (float) getWidth() * std::log (hz / kMinHz) / std::log (kMaxHz / kMinHz);
}

float FilterSpectrum::responseDb (float hz) const noexcept
{
    // Second-order low- or high-pass with the engine's Q: |H|^2 = n / ((1 - w^2)^2 + (w / Q)^2).
    const float w = hz / cutoffHz, q = dsp::Engine::qFor (params.resonance);
    const float d = (1.0f - w * w) * (1.0f - w * w) + (w / q) * (w / q);
    const float n = params.filterType == dsp::FilterType::highpass ? w * w * w * w : 1.0f;
    return 10.0f * std::log10 (std::max (1.0e-12f, n / std::max (1.0e-12f, d)));
}

void FilterSpectrum::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    paint::well (g, b, 6.0f);
    const auto plot = b.reduced (1.0f, 4.0f);

    g.setColour (colours::grid);
    for (float f : { 100.0f, 1000.0f, 10000.0f })
        g.fillRect (juce::Rectangle<float> (std::round (xForFreq (f)), plot.getY(), 1.0f, plot.getHeight()));

    auto yFor = [&] (float db, float top, float bottom)
    {
        return juce::jmap (juce::jlimit (bottom, top, db), top, bottom, plot.getY(), plot.getBottom());
    };
    auto spectrumPath = [&] (const std::vector<float>& levels)
    {
        juce::Path p;
        for (int i = 0; i < (int) levels.size(); ++i)
        {
            const float x = xForFreq (SpectrumAnalyser::frequencyAt (i)), y = yFor (levels[(size_t) i], kTopDb, kBottomDb);
            if (i == 0) p.startNewSubPath (x, y);
            else        p.lineTo (x, y);
        }
        return p;
    };

    // The input, filled and faint: what goes in.
    auto in = spectrumPath (input);
    auto inFill = in;
    inFill.lineTo (plot.getRight(), plot.getBottom() + 4.0f);
    inFill.lineTo (plot.getX(), plot.getBottom() + 4.0f);
    inFill.closeSubPath();
    g.setColour (colours::text.withAlpha (0.10f));
    g.fillPath (inFill);
    g.setColour (colours::text.withAlpha (0.28f));
    g.strokePath (in, juce::PathStrokeType (1.0f));

    // The output, a line in the accent: what comes out.
    g.setColour (colours::accent.withAlpha (0.9f));
    g.strokePath (spectrumPath (output), juce::PathStrokeType (1.2f));

    // The filter where its shape is now, with the cutoff marked.
    if (params.filterOn)
    {
        juce::Path response;
        const int steps = juce::jmax (48, getWidth() / 3);
        for (int i = 0; i <= steps; ++i)
        {
            const float x = plot.getX() + plot.getWidth() * (float) i / (float) steps;
            const float hz = kMinHz * std::pow (kMaxHz / kMinHz, (x - plot.getX()) / plot.getWidth());
            const float y = yFor (responseDb (hz), kResponseTopDb, kResponseBottomDb);
            if (i == 0) response.startNewSubPath (x, y);
            else        response.lineTo (x, y);
        }
        juce::Path dashed;
        const float dashes[] = { 4.0f, 3.0f };
        juce::PathStrokeType (1.2f).createDashedStroke (dashed, response, dashes, 2);
        g.setColour (colours::accent.withAlpha (0.75f));
        g.fillPath (dashed);

        const float x = xForFreq (juce::jlimit (kMinHz, kMaxHz, cutoffHz));
        g.setColour (colours::accent.withAlpha (0.35f));
        g.fillRect (juce::Rectangle<float> (x - 0.5f, plot.getY(), 1.0f, plot.getHeight()));
    }

    // Top right: the cutoff now, and a legend to its left.
    g.setFont (Fonts::get (9.5f));
    const auto label = params.filterOn ? (cutoffHz >= 1000.0f ? juce::String (cutoffHz / 1000.0f, 1) + " kHz" : juce::String (juce::roundToInt (cutoffHz)) + " Hz")
                                       : juce::String ("filter off");
    auto row = plot.reduced (6.0f, 2.0f).withHeight (12.0f);
    g.setColour (colours::textFaint);
    g.drawText (label, row.removeFromRight (52.0f), juce::Justification::centredRight, false);
    auto item = [&] (const char* name, juce::Colour c)
    {
        g.setColour (colours::textFaint);
        g.drawText (name, row.removeFromRight (20.0f), juce::Justification::centredLeft, false);
        row.removeFromRight (4.0f);
        g.setColour (c);
        g.fillRect (row.removeFromRight (10.0f).withSizeKeepingCentre (10.0f, 2.0f));
        row.removeFromRight (8.0f);
    };
    item ("out", colours::accent);
    item ("in", colours::text.withAlpha (0.4f));
}
} // namespace tide::swell
