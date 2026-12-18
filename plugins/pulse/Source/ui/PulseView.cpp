// SPDX-License-Identifier: GPL-3.0-or-later
#include "PulseView.h"

namespace tide::pulse
{
namespace
{
    constexpr float kReadoutRow = 30.0f; // room above the plot for the readout
    constexpr float kLabelRow = 20.0f;   // room below the plot for the time labels

    /** The second curve (right channel, or the highs): the accent's partner, a soft white. */
    juce::Colour secondColour() { return colours::text.withAlpha (0.75f); }
} // namespace

PulseView::PulseView()
{
    setOpaque (true);
    setTitle ("Modulation");
    setTooltip ("Two cycles of the gain the plug-in applies, against the beat. The line shows where it is now.");
}

void PulseView::setFrame (const dsp::EngineParams& p, float tempo, float playheadCycles, bool locked, std::array<float, 2> liveGains)
{
    params = p;
    bpm = tempo;
    playhead = playheadCycles;
    lockedToSong = locked;
    live = liveGains;
    // Only the clear area moves; repainting all of it would redraw every glass panel too.
    repaint (clear.getSmallestIntegerContainer());
}

void PulseView::setClearArea (juce::Rectangle<float> area)
{
    clear = area;
    resized();
    repaint();
}

void PulseView::resized()
{
    if (clear.isEmpty())
        clear = getLocalBounds().toFloat();
    plot = clear.withTrimmedTop (kReadoutRow).withTrimmedBottom (kLabelRow).reduced (40.0f, 6.0f);
}

float PulseView::xForCycles (float c) const noexcept { return plot.getX() + plot.getWidth() * c / (float) kCycles; }

float PulseView::gainMax() const noexcept { return params.mode == dsp::Mode::pan ? 1.41421356f : 1.0f; }

float PulseView::yForGain (float g) const noexcept
{
    return plot.getBottom() - plot.getHeight() * juce::jlimit (0.0f, 1.0f, g / gainMax());
}

bool PulseView::showsSecondCurve() const noexcept
{
    return params.mode != dsp::Mode::tremolo || params.stereo > 0.001f;
}

std::array<float, 2> PulseView::curveGains (double c) const noexcept
{
    const double hz = dsp::Engine::rateHz (params, bpm);
    const auto minEdge = (float) std::min (0.25, dsp::Engine::kMinEdgeMs * 0.001 * hz);
    const auto left = dsp::Engine::gains (params.mode, params.shape, c, params.smooth, minEdge, params.depth, 0);
    if (params.mode == dsp::Mode::harmonic)
        return left; // lows, highs
    const auto right = dsp::Engine::gains (params.mode, params.shape, c + params.stereo, params.smooth, minEdge, params.depth, 1);
    return { left[0], right[0] };
}

juce::String PulseView::staticKey() const
{
    // The background and the curves follow the size, the clear area and every setting that shapes the wave.
    return juce::String (getWidth()) + "x" + juce::String (getHeight()) + "|" + clear.toString()
         + "|" + juce::String ((int) params.mode) + juce::String ((int) params.shape) + "|" + juce::String (params.smooth, 3)
         + "|" + juce::String (params.depth, 3) + "|" + juce::String (params.stereo, 3)
         + "|" + (params.sync ? juce::String (params.note) + "@" + juce::String (bpm, 1) : juce::String (params.rateHz, 3));
}

//==============================================================================
void PulseView::paint (juce::Graphics& g)
{
    drawStaticLayer (g);
    paintLive (g);
}

void PulseView::drawStaticLayer (juce::Graphics& g)
{
    // The background, grid and curves only change with the size and the settings, but the
    // gradients are the most expensive things on screen. Cache them, once per render scale: the
    // screen and the quarter-size backdrop capture both paint this view.
    const float scale = juce::jmax (0.1f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto key = staticKey();

    auto* layer = std::find_if (std::begin (staticLayers), std::end (staticLayers),
                                [&] (const StaticLayer& l) { return juce::approximatelyEqual (l.scale, scale); });
    if (layer == std::end (staticLayers))
    {
        layer = &staticLayers[nextStaticLayer];
        nextStaticLayer = (nextStaticLayer + 1) % (int) std::size (staticLayers);
        layer->key.clear();
    }

    if (layer->key != key || ! layer->image.isValid())
    {
        layer->image = juce::Image (juce::Image::RGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * scale)),
                                    juce::jmax (1, juce::roundToInt ((float) getHeight() * scale)), false);
        juce::Graphics lg (layer->image);
        lg.addTransform (juce::AffineTransform::scale (scale));
        paintBackground (lg);
        paintGrid (lg);
        paintCurves (lg);
        layer->key = key;
        layer->scale = scale;
    }
    g.drawImage (layer->image, getLocalBounds().toFloat());
}

void PulseView::paintBackground (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff08090a), 0.0f, 0.0f, juce::Colours::black, 0.0f, b.getBottom(), false));
    g.fillAll();

    // Ambient light on black for the glass to pick up: the accent low across the middle.
    auto glow = [&] (juce::Point<float> c, float radius, juce::Colour colour)
    {
        g.setGradientFill (juce::ColourGradient (colour, c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true));
        g.fillRect (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c).getIntersection (b));
    };
    glow ({ b.getWidth() * 0.5f, plot.getBottom() }, b.getWidth() * 0.5f, colours::accent.withAlpha (0.08f));
}

void PulseView::paintGrid (juce::Graphics& g)
{
    // Quarter cycles, labelled in ms (fractions of a beat read badly); when synced, the beats
    // themselves are brighter lines in the accent.
    const double cycleMs = 1000.0 / dsp::Engine::rateHz (params, bpm);
    g.setFont (Fonts::get (10.5f));
    for (int i = 0; i <= 4 * kCycles; ++i)
    {
        const float c = 0.25f * (float) i;
        const float x = std::round (xForCycles (c));
        g.setColour (i % 4 == 0 ? colours::gridStrong : colours::grid);
        g.fillRect (juce::Rectangle<float> (x, plot.getY(), 1.0f, plot.getHeight()));

        const double ms = c * cycleMs;
        const auto label = ms >= 1000.0 ? juce::String (ms / 1000.0, 2) + " s" : juce::String (juce::roundToInt (ms)) + " ms";
        g.setColour (colours::textFaint);
        g.drawText (label, juce::Rectangle<float> (x - 30.0f, plot.getBottom() + 5.0f, 60.0f, 14.0f), juce::Justification::centred, false);
    }

    if (params.sync)
    {
        const float cycleBeats = dsp::Engine::cycleBeats (params);
        const int beats = (int) std::floor (cycleBeats * (float) kCycles + 1.0e-4f);
        if (beats <= 32) // a 4-bar cycle would draw a comb
            for (int b = 0; b <= beats; ++b)
            {
                const float x = std::round (xForCycles ((float) b / cycleBeats));
                g.setColour (colours::accent.withAlpha (b == 0 ? 0.0f : 0.22f));
                g.fillRect (juce::Rectangle<float> (x, plot.getY(), 1.0f, plot.getHeight()));
            }
    }

    // Horizontal: full level, and the floor the depth reaches.
    g.setColour (colours::gridStrong);
    g.fillRect (juce::Rectangle<float> (plot.getX(), std::round (yForGain (1.0f)), plot.getWidth(), 1.0f));
    g.setColour (colours::grid);
    g.fillRect (juce::Rectangle<float> (plot.getX(), std::round (yForGain (0.0f)), plot.getWidth(), 1.0f));
    g.setColour (colours::textFaint);
    g.setFont (Fonts::get (10.0f));
    g.drawText ("0 dB", juce::Rectangle<float> (plot.getX() - 40.0f, yForGain (1.0f) - 7.0f, 34.0f, 14.0f), juce::Justification::centredRight, false);
}

void PulseView::paintCurves (juce::Graphics& g)
{
    const int steps = juce::jmax (200, (int) plot.getWidth());
    juce::Path first, second;
    for (int i = 0; i <= steps; ++i)
    {
        const float c = (float) kCycles * (float) i / (float) steps;
        const auto gains = curveGains (c);
        const float x = xForCycles (c);
        if (i == 0)
        {
            first.startNewSubPath (x, yForGain (gains[0]));
            second.startNewSubPath (x, yForGain (gains[1]));
        }
        else
        {
            first.lineTo (x, yForGain (gains[0]));
            second.lineTo (x, yForGain (gains[1]));
        }
    }

    // The first curve gets a body that fades down to the floor.
    auto body = first;
    body.lineTo (plot.getRight(), plot.getBottom());
    body.lineTo (plot.getX(), plot.getBottom());
    body.closeSubPath();
    g.setGradientFill (juce::ColourGradient (colours::accent.withAlpha (0.22f), 0.0f, plot.getY(), colours::accent.withAlpha (0.02f), 0.0f, plot.getBottom(), false));
    g.fillPath (body);

    if (showsSecondCurve())
    {
        g.setColour (secondColour());
        const float dashes[] = { 5.0f, 4.0f };
        juce::Path dashed;
        juce::PathStrokeType (1.4f).createDashedStroke (dashed, second, dashes, 2);
        g.fillPath (dashed);
    }
    g.setColour (colours::accent.withAlpha (0.3f));
    g.strokePath (first, juce::PathStrokeType (5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded)); // glow
    g.setColour (colours::accent);
    g.strokePath (first, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Legend, top left of the plot.
    if (showsSecondCurve())
    {
        const bool harmonic = params.mode == dsp::Mode::harmonic;
        auto legend = juce::Rectangle<float> (plot.getX() + 8.0f, plot.getY() + 6.0f, 200.0f, 14.0f);
        g.setFont (Fonts::get (10.5f, Fonts::Weight::medium));
        g.setColour (colours::accent);
        g.fillRect (legend.removeFromLeft (14.0f).withSizeKeepingCentre (14.0f, 2.0f));
        legend.removeFromLeft (6.0f);
        g.drawText (harmonic ? "lows" : "left", legend.removeFromLeft (40.0f), juce::Justification::centredLeft, false);
        g.setColour (secondColour());
        g.fillRect (legend.removeFromLeft (14.0f).withSizeKeepingCentre (14.0f, 2.0f));
        legend.removeFromLeft (6.0f);
        g.drawText (harmonic ? "highs" : "right", legend, juce::Justification::centredLeft, false);
    }
}

void PulseView::paintLive (juce::Graphics& g)
{
    // Playhead, and a dot on each curve at the gain the engine applies right now.
    const float x = xForCycles (juce::jlimit (0.0f, (float) kCycles, playhead));
    g.setGradientFill (juce::ColourGradient (colours::accent.withAlpha (0.0f), x - 24.0f, 0.0f, colours::accent.withAlpha (0.10f), x, 0.0f, false));
    g.fillRect (juce::Rectangle<float> (x - 24.0f, plot.getY(), 24.0f, plot.getHeight()));
    g.setColour (colours::text.withAlpha (0.55f));
    g.fillRect (juce::Rectangle<float> (x - 0.5f, plot.getY(), 1.0f, plot.getHeight()));

    auto dot = [&] (float gain, juce::Colour colour)
    {
        const auto c = juce::Point<float> (x, yForGain (gain));
        g.setColour (colour.withAlpha (0.3f));
        g.fillEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (c));
        g.setColour (colour);
        g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (c));
    };
    if (showsSecondCurve())
        dot (live[1], colours::text);
    dot (live[0], colours::accent);

    // Readout: what the cycle is, and what it follows.
    const auto row = clear.withHeight (kReadoutRow).reduced (plot.getX() - clear.getX(), 6.0f);
    const double hz = dsp::Engine::rateHz (params, bpm);
    juce::String text = params.sync ? noteNames()[juce::jlimit (0, noteNames().size() - 1, params.note)] + "   " : juce::String();
    text << juce::String (hz, hz < 1.0 ? 3 : 2) << " Hz   " << modeNames()[(int) params.mode] << "   " << shapeNames()[(int) params.shape];
    g.setFont (Fonts::get (12.0f, Fonts::Weight::medium));
    g.setColour (colours::text);
    g.drawText (text, row, juce::Justification::centredLeft, false);
    g.setColour (colours::textDim);
    const auto tempo = juce::String (bpm, std::abs (bpm - std::round (bpm)) < 0.05f ? 0 : 1) + " BPM";
    g.drawText (! params.sync ? juce::String ("Free running")
                              : tempo + (lockedToSong ? "   ·   locked to the song   ·   beats in colour" : "   ·   beats in colour"),
                row, juce::Justification::centredRight, false);
}
} // namespace tide::pulse
