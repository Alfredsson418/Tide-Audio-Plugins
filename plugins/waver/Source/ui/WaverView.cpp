// SPDX-License-Identifier: GPL-3.0-or-later
#include "WaverView.h"

namespace tide::waver
{
namespace
{
    constexpr float kReadoutRow = 30.0f; // room above the plot for the readout
    constexpr float kLabelRow = 20.0f;   // room below the plot for the time labels
    constexpr float kHalfGap = 6.0f;
    /** The highs, in harmonic mode: the soft white the Band panel draws them in. */
    juce::Colour highsColour() { return colours::text.withAlpha (0.75f); }     // between the halves, so the two floors read as one centre line
} // namespace

WaverView::WaverView()
{
    setOpaque (true);
    setTitle ("Modulation");
    setTooltip ("Two cycles of the gain the plug-in applies, against the beat: the left (or the lows) above the centre line, "
                "the right (or the highs) below it. Phase slides them along the beat. In Harmonic, the right channel's "
                "lows and highs are the dashed lines. The line shows where it is now.");
}

void WaverView::setFrame (const dsp::EngineParams& p, float tempo, float playheadCycles, bool locked, std::array<float, 2> liveGains)
{
    params = p;
    bpm = tempo;
    playhead = playheadCycles;
    lockedToSong = locked;
    live = liveGains;
    // Only the clear area moves; repainting all of it would redraw every glass panel too.
    repaint (clear.getSmallestIntegerContainer());
}

void WaverView::setClearArea (juce::Rectangle<float> area)
{
    clear = area;
    resized();
    repaint();
}

void WaverView::resized()
{
    if (clear.isEmpty())
        clear = getLocalBounds().toFloat();
    plot = clear.withTrimmedTop (kReadoutRow).withTrimmedBottom (kLabelRow).reduced (40.0f, 6.0f);
}

float WaverView::xForCycles (float c) const noexcept { return plot.getX() + plot.getWidth() * c / (float) kCycles; }

float WaverView::gainMax() const noexcept { return params.mode == dsp::Mode::pan ? 1.41421356f : 1.0f; }

float WaverView::yForGain (float g, int half) const noexcept
{
    const float centre = plot.getCentreY();
    const float reach = (plot.getHeight() - kHalfGap) * 0.5f * juce::jlimit (0.0f, 1.0f, g / gainMax());
    return half == 0 ? centre - kHalfGap * 0.5f - reach : centre + kHalfGap * 0.5f + reach;
}

std::array<float, 2> WaverView::curveGains (double c) const noexcept
{
    const double hz = dsp::Engine::rateHz (params, bpm);
    const auto minEdge = (float) std::min (0.25, dsp::Engine::kMinEdgeMs * 0.001 * hz);
    // c is time against the beat; the cycle there has reached c + phase, so Phase slides the curves.
    const double at = c + params.phase;
    const auto left = dsp::Engine::gains (params.mode, params.shape, at, params.smooth, minEdge, params.depth, 0);
    if (params.mode == dsp::Mode::harmonic)
        return left; // lows, highs
    const double offset = params.mode == dsp::Mode::pan ? 0.0 : params.stereo; // pan ignores it, as the engine does
    const auto right = dsp::Engine::gains (params.mode, params.shape, at + offset, params.smooth, minEdge, params.depth, 1);
    return { left[0], right[0] };
}

juce::String WaverView::staticKey() const
{
    // The background and the curves follow the size, the clear area and every setting that shapes the wave.
    return juce::String (getWidth()) + "x" + juce::String (getHeight()) + "|" + clear.toString()
         + "|" + juce::String ((int) params.mode) + juce::String ((int) params.shape) + "|" + juce::String (params.smooth, 3)
         + "|" + juce::String (params.depth, 3) + "|" + juce::String (params.stereo, 3) + "|" + juce::String (params.phase, 3)
         + "|" + (params.sync ? juce::String (params.note) + "@" + juce::String (bpm, 1) : juce::String (params.rateHz, 3));
}

//==============================================================================
void WaverView::paint (juce::Graphics& g)
{
    drawStaticLayer (g);
    if constexpr (! tide::kLiteBuild)
        paintLamps (g); // a character touch: the lite build leaves it out
    paintLive (g);
}

void WaverView::drawStaticLayer (juce::Graphics& g)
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

void WaverView::paintBackground (juce::Graphics& g)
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

void WaverView::paintGrid (juce::Graphics& g)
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

    // Horizontal: full level in each half (the centre line goes over the curves, in paintCurves).
    const bool harmonic = params.mode == dsp::Mode::harmonic;
    g.setFont (Fonts::get (10.0f));
    for (int half = 0; half < 2; ++half)
    {
        const float y = std::round (yForGain (1.0f, half));
        g.setColour (colours::gridStrong);
        g.fillRect (juce::Rectangle<float> (plot.getX(), y, plot.getWidth(), 1.0f));
        g.setColour (colours::textFaint);
        g.drawText ("0 dB", juce::Rectangle<float> (plot.getX() - 40.0f, y - 7.0f, 34.0f, 14.0f), juce::Justification::centredRight, false);
        // Which part each half is, next to the centre line.
        const auto name = harmonic ? (half == 0 ? "Lows" : "Highs") : (half == 0 ? "L" : "R");
        const float cy = plot.getCentreY() + (half == 0 ? -12.0f : 12.0f);
        g.drawText (name, juce::Rectangle<float> (plot.getX() - 40.0f, cy - 7.0f, 34.0f, 14.0f), juce::Justification::centredRight, false);
    }
}

void WaverView::paintCurves (juce::Graphics& g)
{
    const int steps = juce::jmax (200, (int) plot.getWidth());
    std::array<juce::Path, 2> curves;
    for (int i = 0; i <= steps; ++i)
    {
        const float c = (float) kCycles * (float) i / (float) steps;
        const auto gains = curveGains (c);
        const float x = xForCycles (c);
        for (int half = 0; half < 2; ++half)
        {
            if (i == 0) curves[(size_t) half].startNewSubPath (x, yForGain (gains[(size_t) half], half));
            else        curves[(size_t) half].lineTo (x, yForGain (gains[(size_t) half], half));
        }
    }

    for (int half = 0; half < 2; ++half)
    {
        // Each curve gets a body that fades towards the centre line.
        const auto& curve = curves[(size_t) half];
        const auto colour = half == 1 && params.mode == dsp::Mode::harmonic ? highsColour() : colours::accent;
        const float floorY = yForGain (0.0f, half), fullY = yForGain (1.0f, half);
        auto body = curve;
        body.lineTo (plot.getRight(), floorY);
        body.lineTo (plot.getX(), floorY);
        body.closeSubPath();
        g.setGradientFill (juce::ColourGradient (colour.withAlpha (0.22f), 0.0f, fullY, colour.withAlpha (0.02f), 0.0f, floorY, false));
        g.fillPath (body);

        g.setColour (colour.withAlpha (0.3f));
        g.strokePath (curve, juce::PathStrokeType (5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded)); // glow
        g.setColour (colour);
        g.strokePath (curve, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    }

    if (params.mode == dsp::Mode::harmonic && params.stereo > 0.001f)
    {
        // The right channel's lows and highs, running the stereo offset ahead: fainter lines over
        // the left's, so the offset shows even though each half is one band.
        const double hz = dsp::Engine::rateHz (params, bpm);
        const auto minEdge = (float) std::min (0.25, dsp::Engine::kMinEdgeMs * 0.001 * hz);
        std::array<juce::Path, 2> right;
        for (int i = 0; i <= steps; ++i)
        {
            const float c = (float) kCycles * (float) i / (float) steps;
            const auto gains = dsp::Engine::gains (params.mode, params.shape, c + params.phase + params.stereo, params.smooth, minEdge, params.depth, 1);
            const float x = xForCycles (c);
            for (int half = 0; half < 2; ++half)
            {
                if (i == 0) right[(size_t) half].startNewSubPath (x, yForGain (gains[(size_t) half], half));
                else        right[(size_t) half].lineTo (x, yForGain (gains[(size_t) half], half));
            }
        }
        const float dashes[] = { 5.0f, 4.0f };
        for (int half = 0; half < 2; ++half)
        {
            juce::Path dashed;
            juce::PathStrokeType (1.2f).createDashedStroke (dashed, right[(size_t) half], dashes, 2);
            g.setColour ((half == 1 ? highsColour() : colours::accent).withAlpha (0.55f));
            g.fillPath (dashed);
        }
    }

    // The centre line both halves start from, over the bodies so it always reads: a dark gap
    // between the halves with a clear line along it.
    const float cy = plot.getCentreY();
    g.setColour (juce::Colours::black.withAlpha (0.55f));
    g.fillRect (juce::Rectangle<float> (plot.getX(), cy - kHalfGap * 0.5f, plot.getWidth(), kHalfGap));
    g.setColour (colours::text.withAlpha (0.5f));
    g.fillRect (juce::Rectangle<float> (plot.getX(), cy - 0.75f, plot.getWidth(), 1.5f));
}

void WaverView::paintLamps (juce::Graphics& g)
{
    // Character: the lamps of an optical tremolo, where a bulb's flicker on a light cell turns the
    // level up and down. One per channel, where its curve is: the left's (or the lows') hangs from
    // the top, the right's (or the highs') stands on the bottom. Each glows with the gain the engine
    // applies to its channel now. Faint, over the cached curves, inside the plot.
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (plot.getSmallestIntegerContainer());

    const float h = plot.getHeight();
    const float neckHalf = h * 0.045f, baseHeight = h * 0.07f;
    const float bulbRadius = h * 0.13f, bulbCentre = h * 0.27f; // up from the base
    const float joint = 2.5f; // where the neck meets the glass, in radians either side of the top

    // One lamp drawn upright, base at the origin and glass above, then placed by the transform.
    // White, like a real bulb, so the lamps stand apart from the accent curves behind them.
    const auto colour = colours::text;
    const float lineAlpha = 0.24f;
    auto lamp = [&] (const juce::AffineTransform& place, float gain)
    {
        const float level = juce::square (juce::jlimit (0.0f, 1.0f, gain / gainMax())); // a bulb's light rises faster than its current

        // The glow around the filament, first, so the glass sits over it.
        const auto filament = juce::Point<float> (0.0f, -bulbCentre).transformedBy (place);
        const float halo = bulbRadius * (1.1f + 0.5f * level);
        juce::ColourGradient glow (colour.withAlpha (0.22f * level), filament.x, filament.y,
                                   colour.withAlpha (0.0f), filament.x + halo, filament.y, true);
        g.setGradientFill (glow);
        g.fillEllipse (juce::Rectangle<float> (halo * 2.0f, halo * 2.0f).withCentre (filament));

        // The glass: a pear, the neck flaring into the bulb.
        juce::Path glass;
        glass.startNewSubPath (-neckHalf, -baseHeight);
        glass.quadraticTo (-neckHalf, -baseHeight - h * 0.05f, -bulbRadius * std::sin (joint), -bulbCentre - bulbRadius * std::cos (joint));
        glass.addCentredArc (0.0f, -bulbCentre, bulbRadius, bulbRadius, 0.0f, -joint, joint, false);
        glass.quadraticTo (neckHalf, -baseHeight - h * 0.05f, neckHalf, -baseHeight);
        glass.closeSubPath();
        glass.applyTransform (place);
        g.setColour (colour.withAlpha (0.025f + 0.07f * level));
        g.fillPath (glass);
        g.setColour (colours::text.withAlpha (lineAlpha));
        g.strokePath (glass, juce::PathStrokeType (1.1f));

        // A highlight on the glass, upper left.
        juce::Path shine;
        shine.addCentredArc (0.0f, -bulbCentre, bulbRadius * 0.78f, bulbRadius * 0.78f, 0.0f, -1.5f, -0.5f, true);
        shine.applyTransform (place);
        g.setColour (colours::text.withAlpha (lineAlpha * 0.8f));
        g.strokePath (shine, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

        // The screw base: a short collar with its threads.
        juce::Path base;
        base.addRoundedRectangle (-neckHalf, -baseHeight, neckHalf * 2.0f, baseHeight, 2.0f);
        for (int i = 1; i <= 3; ++i)
        {
            const float y = -baseHeight * (float) i / 4.0f;
            base.startNewSubPath (-neckHalf, y);
            base.lineTo (neckHalf, y + 2.0f);
        }
        base.applyTransform (place);
        g.setColour (colours::text.withAlpha (lineAlpha * 0.85f));
        g.strokePath (base, juce::PathStrokeType (1.0f));

        // The filament: two support wires and the coil between them, glowing with the gain.
        juce::Path wire;
        const float coilHalf = bulbRadius * 0.42f, coilY = -bulbCentre;
        wire.startNewSubPath (-neckHalf * 0.35f, -baseHeight - 2.0f);
        wire.lineTo (-coilHalf, coilY);
        wire.startNewSubPath (neckHalf * 0.35f, -baseHeight - 2.0f);
        wire.lineTo (coilHalf, coilY);
        wire.applyTransform (place);
        g.setColour (colours::text.withAlpha (lineAlpha * 0.85f));
        g.strokePath (wire, juce::PathStrokeType (1.0f));

        juce::Path coil;
        constexpr int turns = 7;
        coil.startNewSubPath (-coilHalf, coilY);
        for (int i = 1; i <= turns * 2; ++i)
            coil.lineTo (-coilHalf + 2.0f * coilHalf * (float) i / (float) (turns * 2), coilY + ((i % 2) != 0 ? -3.5f : 3.5f) * (i == turns * 2 ? 0.0f : 1.0f));
        coil.applyTransform (place);
        g.setColour (colour.interpolatedWith (juce::Colours::white, 0.35f).withAlpha (0.18f + 0.75f * level));
        g.strokePath (coil, juce::PathStrokeType (1.3f, juce::PathStrokeType::mitered, juce::PathStrokeType::rounded));
    };

    const float cx = plot.getCentreX();
    lamp (juce::AffineTransform::scale (1.0f, -1.0f).translated (cx, plot.getY()), live[0]);
    lamp (juce::AffineTransform::translation (cx, plot.getBottom()), live[1]);
}

void WaverView::paintLive (juce::Graphics& g)
{
    // Playhead, and a dot on each curve at the gain the engine applies right now.
    // The engine reports the cycle's phase, Phase included; the curves are drawn against the beat,
    // so take it off again to put the playhead at the song's position.
    const float atBeat = playhead - params.phase;
    const float x = xForCycles (atBeat - (float) kCycles * std::floor (atBeat / (float) kCycles));
    g.setGradientFill (juce::ColourGradient (colours::accent.withAlpha (0.0f), x - 24.0f, 0.0f, colours::accent.withAlpha (0.10f), x, 0.0f, false));
    g.fillRect (juce::Rectangle<float> (x - 24.0f, plot.getY(), 24.0f, plot.getHeight()));
    g.setColour (colours::text.withAlpha (0.55f));
    g.fillRect (juce::Rectangle<float> (x - 0.5f, plot.getY(), 1.0f, plot.getHeight()));

    for (int half = 0; half < 2; ++half)
    {
        const auto c = juce::Point<float> (x, yForGain (live[(size_t) half], half));
        const auto colour = half == 1 && params.mode == dsp::Mode::harmonic ? colours::text : colours::accent;
        g.setColour (colour.withAlpha (0.3f));
        g.fillEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (c));
        g.setColour (colour);
        g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre (c));
    }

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
} // namespace tide::waver
