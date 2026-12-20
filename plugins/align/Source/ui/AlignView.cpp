// SPDX-License-Identifier: GPL-3.0-or-later
#include "AlignView.h"

namespace tide::align
{
namespace
{
    constexpr float kScopeSpanMs = (float) (dsp::Engine::kScopePreMs + dsp::Engine::kScopePostMs);
    constexpr float kSnapPixels = 6.0f;

    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const char* id)
    {
        auto* p = s.getParameter (id);
        jassert (p != nullptr);
        return *p;
    }

    juce::String signedMs (float ms)
    {
        if (ms == 0.0f)
            return "0";
        return (ms > 0.0f ? "+" : juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92"))) + juce::String (juce::roundToInt (std::abs (ms)));
    }
} // namespace

AlignView::AlignView (juce::AudioProcessorValueTreeState& s)
    : delay (param (s, ids::delay)), attachment (delay, [] (float) {})
{
    setOpaque (true);
    setTitle ("Align");
    setTooltip ("Above: the last hit on the key (violet) and this track as it goes out, each scaled to its own peak. "
                "Below: how alike the two are at each delay, from the last Analyse; up is in phase, down turned over. "
                "Drag the line to set the delay; it snaps to the analysed peak. Option-click resets, double-click goes back to the analysed delay.");
}

void AlignView::setFrame (const dsp::EngineParams& p, double sr, bool hasKey)
{
    const bool changed = ! juce::approximatelyEqual (p.delayMs, params.delayMs) || p.invert != params.invert
                         || hasKey != keyRouted || ! juce::approximatelyEqual (sr, sampleRate);
    params = p;
    sampleRate = sr;
    keyRouted = hasKey;
    if (changed)
        repaint (clear.getSmallestIntegerContainer());
}

void AlignView::setScope (const std::vector<float>& track, const std::vector<float>& key, double preMs, double sr)
{
    scopeTrack = track;
    scopeKey = key;
    scopePreMs = preMs;
    scopeRate = sr;
    repaint (scopePlot.expanded (2.0f).getSmallestIntegerContainer());
}

void AlignView::setResult (const dsp::AlignResult& r)
{
    result = r;
    haveResult = true;
    repaint (clear.getSmallestIntegerContainer());
}

void AlignView::setClearArea (juce::Rectangle<float> area)
{
    clear = area;
    resized();
    repaint();
}

juce::String AlignView::staticKey() const
{
    return juce::String (getWidth()) + "x" + juce::String (getHeight()) + "/" + clear.toString();
}

void AlignView::resized()
{
    if (clear.isEmpty())
        clear = getLocalBounds().toFloat();
    scopePlot = { clear.getX() + 56.0f, clear.getY() + 34.0f, clear.getWidth() - 80.0f, 168.0f };
    stripPlot = { scopePlot.getX(), scopePlot.getBottom() + 56.0f, scopePlot.getWidth(), 0.0f };
    stripPlot.setBottom (clear.getBottom() - 28.0f);
}

float AlignView::xForTime (float ms) const noexcept
{
    return scopePlot.getX() + scopePlot.getWidth() * (ms + (float) dsp::Engine::kScopePreMs) / kScopeSpanMs;
}

float AlignView::xForDelay (float ms) const noexcept
{
    return stripPlot.getX() + stripPlot.getWidth() * (ms - dsp::kMinDelayMs) / (dsp::kMaxDelayMs - dsp::kMinDelayMs);
}

float AlignView::delayForX (float x) const noexcept
{
    return juce::jlimit (dsp::kMinDelayMs, dsp::kMaxDelayMs,
                         dsp::kMinDelayMs + (x - stripPlot.getX()) / stripPlot.getWidth() * (dsp::kMaxDelayMs - dsp::kMinDelayMs));
}

//==============================================================================
void AlignView::paint (juce::Graphics& g)
{
    drawStaticLayer (g);
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (clear.getSmallestIntegerContainer());
    paintScope (g);
    if constexpr (! tide::kLiteBuild)
        paintTape (g); // a character touch: the lite build leaves it out
    paintStrip (g);
}

void AlignView::drawStaticLayer (juce::Graphics& g)
{
    // The background and grid change only with the size, but the gradients are the most
    // expensive things on screen. Cache them once per render scale: the screen and the
    // quarter-size backdrop capture both paint this view.
    const float scale = juce::jmax (0.1f, g.getInternalContext().getPhysicalPixelScaleFactor());
    const auto staticId = staticKey();

    auto* layer = std::find_if (std::begin (staticLayers), std::end (staticLayers),
                                [&] (const StaticLayer& l) { return juce::approximatelyEqual (l.scale, scale); });
    if (layer == std::end (staticLayers))
    {
        layer = &staticLayers[nextStaticLayer];
        nextStaticLayer = (nextStaticLayer + 1) % (int) std::size (staticLayers);
        layer->key.clear();
    }

    if (layer->key != staticId || ! layer->image.isValid())
    {
        layer->image = juce::Image (juce::Image::RGB, juce::jmax (1, juce::roundToInt ((float) getWidth() * scale)),
                                    juce::jmax (1, juce::roundToInt ((float) getHeight() * scale)), false);
        juce::Graphics lg (layer->image);
        lg.addTransform (juce::AffineTransform::scale (scale));
        paintBackground (lg);
        paintGrid (lg);
        layer->key = staticId;
        layer->scale = scale;
    }
    g.drawImage (layer->image, getLocalBounds().toFloat());
}

void AlignView::paintBackground (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff08090b), 0.0f, 0.0f, juce::Colours::black, 0.0f, b.getBottom(), false));
    g.fillAll();

    // Ambient light for the glass to pick up: violet under the left, where Analyse listens to the
    // key, and Align's own colour under the right, where the track is set.
    auto glow = [&] (juce::Point<float> c, float radius, juce::Colour colour)
    {
        g.setGradientFill (juce::ColourGradient (colour, c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true));
        g.fillRect (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c).getIntersection (b));
    };
    glow ({ b.getWidth() * 0.18f, b.getBottom() }, b.getWidth() * 0.4f, colours::sidechain.withAlpha (0.07f));
    glow ({ b.getWidth() * 0.7f, b.getBottom() }, b.getWidth() * 0.45f, colours::accent.withAlpha (0.07f));
    glow ({ b.getCentreX(), scopePlot.getCentreY() }, b.getWidth() * 0.5f, colours::accent.withAlpha (0.035f));
}

void AlignView::paintGrid (juce::Graphics& g)
{
    // The hit: a line every millisecond, a stronger one every five, and the hit itself at 0.
    for (int ms = -(int) dsp::Engine::kScopePreMs; ms <= (int) dsp::Engine::kScopePostMs; ++ms)
    {
        g.setColour (ms == 0 ? colours::gridStrong.withMultipliedAlpha (1.6f) : (ms % 5 == 0 ? colours::gridStrong : colours::grid));
        g.fillRect (juce::Rectangle<float> (std::round (xForTime ((float) ms)), scopePlot.getY(), 1.0f, scopePlot.getHeight()));
    }
    g.setColour (colours::gridStrong);
    g.fillRect (juce::Rectangle<float> (scopePlot.getX(), std::round (scopePlot.getCentreY()), scopePlot.getWidth(), 1.0f));

    g.setFont (Fonts::get (10.5f));
    g.setColour (colours::textFaint);
    for (int ms = -5; ms <= 20; ms += 5)
        g.drawText (ms == 0 ? juce::String ("hit") : signedMs ((float) ms) + " ms",
                    juce::Rectangle<float> (xForTime ((float) ms) - 30.0f, scopePlot.getBottom() + 5.0f, 60.0f, 14.0f),
                    juce::Justification::centred, false);

    // The strip: the delay range, a tick every millisecond, the centre line for "no likeness".
    for (int ms = (int) dsp::kMinDelayMs; ms <= (int) dsp::kMaxDelayMs; ++ms)
    {
        g.setColour (ms == 0 ? colours::gridStrong.withMultipliedAlpha (1.6f) : (ms % 5 == 0 ? colours::gridStrong : colours::grid));
        g.fillRect (juce::Rectangle<float> (std::round (xForDelay ((float) ms)), stripPlot.getY(), 1.0f, stripPlot.getHeight()));
    }
    g.setColour (colours::gridStrong);
    g.fillRect (juce::Rectangle<float> (stripPlot.getX(), std::round (stripPlot.getCentreY()), stripPlot.getWidth(), 1.0f));
    g.setColour (colours::textFaint);
    for (int ms = (int) dsp::kMinDelayMs; ms <= (int) dsp::kMaxDelayMs; ms += 5)
        g.drawText (signedMs ((float) ms) + " ms", juce::Rectangle<float> (xForDelay ((float) ms) - 30.0f, stripPlot.getBottom() + 5.0f, 60.0f, 14.0f),
                    juce::Justification::centred, false);
    g.setFont (Fonts::get (10.0f));
    g.drawText ("earlier", juce::Rectangle<float> (stripPlot.getX(), stripPlot.getY() - 16.0f, 80.0f, 12.0f), juce::Justification::centredLeft, false);
    g.drawText ("later", juce::Rectangle<float> (stripPlot.getRight() - 80.0f, stripPlot.getY() - 16.0f, 80.0f, 12.0f), juce::Justification::centredRight, false);

    // Captions, to the left of each plot.
    g.setFont (Fonts::caption());
    g.setColour (colours::textDim);
    g.drawText ("LAST HIT", juce::Rectangle<float> (clear.getX() + 14.0f, scopePlot.getY() - 22.0f, 200.0f, 14.0f), juce::Justification::centredLeft, false);
    g.drawText ("OFFSET", juce::Rectangle<float> (clear.getX() + 14.0f, stripPlot.getY() - 38.0f, 200.0f, 14.0f), juce::Justification::centredLeft, false);
}

void AlignView::paintScope (juce::Graphics& g)
{
    // Legend, top right of the hit.
    {
        auto legend = juce::Rectangle<float> (scopePlot.getRight() - 220.0f, scopePlot.getY() - 22.0f, 220.0f, 14.0f);
        g.setFont (Fonts::get (11.0f));
        auto item = [&] (const juce::String& text, juce::Colour colour)
        {
            const float w = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 20.0f;
            auto r = legend.removeFromRight (w);
            legend.removeFromRight (12.0f);
            g.setColour (colour);
            g.fillRoundedRectangle (r.removeFromLeft (12.0f).withSizeKeepingCentre (12.0f, 3.0f), 1.5f);
            g.setColour (colours::textDim);
            g.drawText (text, r.withTrimmedLeft (6.0f), juce::Justification::centredLeft, false);
        };
        item ("Track, as it goes out", colours::accent);
        item ("Key", colours::sidechain);
    }

    if (scopeKey.empty())
    {
        g.setFont (Fonts::get (13.0f));
        g.setColour (colours::textFaint);
        g.drawText (keyRouted ? "Waiting for a hit on the key" : "Route the other mic to the side chain",
                    scopePlot, juce::Justification::centred, false);
        return;
    }

    const float mid = scopePlot.getCentreY(), half = scopePlot.getHeight() * 0.46f;
    auto trace = [&] (const std::vector<float>& x, bool fill) -> juce::Path
    {
        float peak = 0.0f;
        for (float v : x)
            peak = std::max (peak, std::abs (v));
        juce::Path p;
        if (peak < 1.0e-5f)
            return p;
        const float msPerSample = (float) (1000.0 / scopeRate);
        const float start = (float) -scopePreMs;
        for (size_t i = 0; i < x.size(); ++i)
        {
            const float px = xForTime (start + (float) i * msPerSample);
            const float py = mid - half * x[i] / peak;
            if (i == 0)
                p.startNewSubPath (px, fill ? mid : py);
            if (fill || i > 0)
                p.lineTo (px, py);
        }
        if (fill)
        {
            p.lineTo (xForTime (start + (float) (x.size() - 1) * msPerSample), mid);
            p.closeSubPath();
        }
        return p;
    };
    g.setColour (colours::sidechain.withAlpha (0.12f));
    g.fillPath (trace (scopeKey, true));
    g.setColour (colours::sidechain.withAlpha (0.9f));
    g.strokePath (trace (scopeKey, false), juce::PathStrokeType (1.4f, juce::PathStrokeType::curved));
    g.setColour (colours::accent);
    g.strokePath (trace (scopeTrack, false), juce::PathStrokeType (2.0f, juce::PathStrokeType::curved));
}

void AlignView::paintTape (juce::Graphics& g)
{
    // Character: a tape measure along the foot of the offset strip, the distance between the two
    // mics. Its case sits at 0 ms and its blade runs out to the delay, marked every 10 cm of sound
    // (`kSpeedOfSound`) on the strip's own scale, with the hook on the delay line. Neutral, under
    // the curve and the delay line, so magenta and violet keep their meaning.
    const float x0 = xForDelay (0.0f), x1 = xForDelay (params.delayMs);
    const float bladeH = 9.0f, bladeY = stripPlot.getBottom() - bladeH - 2.0f;
    const float left = std::min (x0, x1), right = std::max (x0, x1);
    const float dir = x1 >= x0 ? 1.0f : -1.0f;

    if (right - left > 1.0f)
    {
        const auto blade = juce::Rectangle<float> (left, bladeY, right - left, bladeH);
        g.setColour (juce::Colour (0xffd8d2c4).withAlpha (0.16f));
        g.fillRect (blade);
        g.setColour (juce::Colour (0xffd8d2c4).withAlpha (0.22f));
        g.fillRect (blade.withHeight (1.0f));
        g.fillRect (blade.withTop (blade.getBottom() - 1.0f));

        // Marks every 10 cm from the case, longer every 50 cm and at each metre.
        const float pxPerCm = std::abs (xForDelay (10.0f) - x0) / (float) (10.0 * 0.001 * dsp::kSpeedOfSound * 100.0);
        const float cm = std::abs (params.delayMs) * 0.001f * (float) dsp::kSpeedOfSound * 100.0f;
        for (int k = 10; (float) k < cm; k += 10)
        {
            const float x = std::round (x0 + dir * (float) k * pxPerCm);
            const bool metre = k % 100 == 0, half = k % 50 == 0;
            g.setColour (juce::Colour (0xffd8d2c4).withAlpha (metre ? 0.6f : half ? 0.45f : 0.3f));
            g.fillRect (juce::Rectangle<float> (x - 0.5f, bladeY + 1.0f, 1.0f, metre ? bladeH - 2.0f : half ? 5.0f : 3.0f));
        }

        // The hook, bent down over the end of the blade.
        g.setColour (juce::Colour (0xffd8d2c4).withAlpha (0.5f));
        g.fillRect (juce::Rectangle<float> (x1 - (dir > 0.0f ? 2.0f : 0.0f), bladeY - 3.0f, 2.0f, bladeH + 5.0f));
    }

    // The case: a rounded box with its winding hub, sitting on the strip's floor at 0 ms.
    const auto box = juce::Rectangle<float> (26.0f, 22.0f).withCentre ({ x0 - dir * 13.0f, stripPlot.getBottom() - 12.0f });
    g.setColour (juce::Colour (0xff1b1d20).withAlpha (0.95f));
    g.fillRoundedRectangle (box, 5.0f);
    g.setColour (colours::text.withAlpha (0.18f));
    g.drawRoundedRectangle (box.reduced (0.5f), 5.0f, 1.0f);
    g.setColour (colours::text.withAlpha (0.12f));
    g.drawEllipse (juce::Rectangle<float> (12.0f, 12.0f).withCentre (box.getCentre()), 1.0f);
    g.fillEllipse (juce::Rectangle<float> (3.0f, 3.0f).withCentre (box.getCentre()));
}

void AlignView::paintStrip (juce::Graphics& g)
{
    const float mid = stripPlot.getCentreY(), half = stripPlot.getHeight() * 0.46f;
    const bool showCurve = haveResult && result.valid && (int) result.curve.size() == dsp::kCurvePoints;

    if (showCurve)
    {
        juce::Path area;
        area.startNewSubPath (xForDelay (dsp::kMinDelayMs), mid);
        for (int p = 0; p < dsp::kCurvePoints; ++p)
        {
            const float ms = dsp::kMinDelayMs + (dsp::kMaxDelayMs - dsp::kMinDelayMs) * (float) p / (float) (dsp::kCurvePoints - 1);
            area.lineTo (xForDelay (ms), mid - half * result.curve[(size_t) p]);
        }
        area.lineTo (xForDelay (dsp::kMaxDelayMs), mid);
        area.closeSubPath();
        g.setColour (colours::text.withAlpha (0.16f));
        g.fillPath (area);
        g.setColour (colours::text.withAlpha (0.45f));
        g.strokePath (area, juce::PathStrokeType (1.0f));

        if (! result.outOfRange)
        {
            // The analysed answer: a mark at the peak, up or down as its polarity.
            const float x = xForDelay (result.delayMs);
            const float y = result.invert ? mid + half : mid - half;
            g.setColour (colours::text.withAlpha (0.85f));
            g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ x, y }));
        }
    }
    else
    {
        g.setFont (Fonts::get (12.5f));
        g.setColour (colours::textFaint);
        g.drawText (! keyRouted ? juce::String ("Analyse needs a key on the side chain") : juce::String ("Play both tracks, then press Analyse"),
                    stripPlot.withTrimmedBottom (stripPlot.getHeight() * 0.5f + 6.0f), juce::Justification::centredBottom, false);
    }

    // The delay now: a line in Align's colour, its value in a pill above.
    const float x = std::round (xForDelay (params.delayMs));
    g.setColour (colours::accent.withAlpha (dragging ? 1.0f : 0.9f));
    g.fillRect (juce::Rectangle<float> (x - 1.0f, stripPlot.getY(), 2.0f, stripPlot.getHeight()));

    auto text = formatDelay (params.delayMs);
    if (params.invert)
        text << "  " << juce::String (juce::CharPointer_UTF8 ("\xc2\xb7")) << "  inverted";
    g.setFont (Fonts::get (11.5f, Fonts::Weight::medium));
    const float w = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 18.0f;
    auto pill = juce::Rectangle<float> (w, 18.0f).withCentre ({ x, stripPlot.getY() - 10.0f });
    pill = pill.withX (juce::jlimit (stripPlot.getX() + 40.0f, stripPlot.getRight() - 40.0f - w, pill.getX()));
    g.setColour (juce::Colours::black.withAlpha (0.7f));
    g.fillRoundedRectangle (pill, 9.0f);
    g.setColour (colours::accent.withAlpha (0.25f));
    g.fillRoundedRectangle (pill, 9.0f);
    g.setColour (colours::accent);
    g.drawRoundedRectangle (pill.reduced (0.5f), 9.0f, 1.0f);
    g.setColour (colours::text);
    g.drawText (text, pill, juce::Justification::centred, false);
}

//==============================================================================
bool AlignView::overStrip (juce::Point<float> p) const noexcept
{
    return stripPlot.withTrimmedTop (-22.0f).withTrimmedBottom (-6.0f).contains (p);
}

void AlignView::mouseMove (const juce::MouseEvent& e)
{
    setMouseCursor (overStrip (e.position) ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
}

void AlignView::setDelayFromMouse (const juce::MouseEvent& e)
{
    float ms = delayForX (e.position.x);
    // Snap to the analysed peak, unless Command is held for a free hand.
    if (haveResult && result.valid && ! result.outOfRange && ! e.mods.isCommandDown()
        && std::abs (e.position.x - xForDelay (result.delayMs)) < kSnapPixels)
        ms = result.delayMs;
    attachment.setValueAsPartOfGesture (ms);
}

void AlignView::mouseDown (const juce::MouseEvent& e)
{
    if (! overStrip (e.position))
        return;
    if (e.mods.isAltDown())
    {
        attachment.setValueAsCompleteGesture (delay.convertFrom0to1 (delay.getDefaultValue()));
        return;
    }
    dragging = true;
    attachment.beginGesture();
    setDelayFromMouse (e);
}

void AlignView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging)
        setDelayFromMouse (e);
}

void AlignView::mouseUp (const juce::MouseEvent&)
{
    if (! dragging)
        return;
    attachment.endGesture();
    dragging = false;
    repaint (clear.getSmallestIntegerContainer());
}

void AlignView::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (overStrip (e.position) && haveResult && result.valid && ! result.outOfRange)
        attachment.setValueAsCompleteGesture (result.delayMs);
}
} // namespace tide::align
