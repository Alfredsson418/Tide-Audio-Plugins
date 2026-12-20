// SPDX-License-Identifier: GPL-3.0-or-later
#include "ClipView.h"

namespace tide::clip
{
namespace
{
    constexpr float kGrab = 7.0f;
    constexpr float kCurveRange = 2.0f; // the curve shows input and output up to twice the ceiling
    const float kDashes[] = { 5.0f, 4.0f };

    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const char* id)
    {
        auto* p = s.getParameter (id);
        jassert (p != nullptr);
        return *p;
    }

    float plain (const juce::RangedAudioParameter& p) { return p.convertFrom0to1 (p.getValue()); }

    void dashedLine (juce::Graphics& g, juce::Line<float> line, float width)
    {
        g.drawDashedLine (line, kDashes, 2, width);
    }
} // namespace

ClipView::ClipView (juce::AudioProcessorValueTreeState& s)
    : ceiling (param (s, ids::ceiling)), softness (param (s, ids::softness)),
      ceilingAttachment (ceiling, [] (float) {}), softnessAttachment (softness, [] (float) {}),
      historyIn ((size_t) kHistory, 0.0f), historyOut ((size_t) kHistory, 0.0f)
{
    setOpaque (true);
    setTitle ("Clip");
    setTooltip ("Left: the last three seconds. Amber is what goes in, after the drive; green is what comes out, so the "
                "amber left showing is what was clipped off. Drag the dashed line for the ceiling. "
                "Right: the curve; drag it sideways for the softness. Option-click resets.");
}

void ClipView::pushChunks (const float* in, const float* out, int count)
{
    for (int i = 0; i < count; ++i)
    {
        historyIn[(size_t) historyWrite] = in[i];
        historyOut[(size_t) historyWrite] = out[i];
        historyWrite = (historyWrite + 1) % kHistory;
        lastIn = in[i];
    }
}

void ClipView::setFrame (const dsp::EngineParams& p, float db, float clip, float out)
{
    params = p;
    clipDb = db;
    clipLight = clip;
    outLight = out;
    repaint (clear.getSmallestIntegerContainer()); // the waveform scrolls every frame
}

void ClipView::setClearArea (juce::Rectangle<float> area)
{
    clear = area;
    resized();
    repaint();
}

juce::String ClipView::staticKey() const
{
    return juce::String (getWidth()) + "x" + juce::String (getHeight()) + "/" + clear.toString();
}

void ClipView::resized()
{
    if (clear.isEmpty())
        clear = getLocalBounds().toFloat();
    wavePlot = { clear.getX() + 24.0f, clear.getY() + 34.0f, (float) kHistory, clear.getHeight() - 60.0f };
    const float side = wavePlot.getHeight();
    curvePlot = { clear.getRight() - 24.0f - side, wavePlot.getY(), side, side };
}

float ClipView::levelToHeight (float a) noexcept
{
    return a <= 1.0f ? 0.75f * a : 0.75f + 0.25f * (1.0f - 1.0f / a);
}

float ClipView::heightToLevel (float h) noexcept
{
    return h <= 0.75f ? h / 0.75f : 1.0f / (1.0f - (juce::jmin (h, 0.999f) - 0.75f) / 0.25f);
}

float ClipView::ceilingY (bool upper) const noexcept
{
    const float h = levelToHeight (dsp::dbToGain (params.ceilingDb)) * wavePlot.getHeight() * 0.5f;
    return wavePlot.getCentreY() + (upper ? -h : h);
}

juce::Point<float> ClipView::curvePoint (float in, float out) const noexcept
{
    return { curvePlot.getX() + curvePlot.getWidth() * in / kCurveRange, curvePlot.getBottom() - curvePlot.getHeight() * out / kCurveRange };
}

//==============================================================================
void ClipView::paint (juce::Graphics& g)
{
    drawStaticLayer (g);
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (clear.getSmallestIntegerContainer());
    paintGlow (g);
    paintWaveform (g);
    paintCurve (g);
}

void ClipView::drawStaticLayer (juce::Graphics& g)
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

void ClipView::paintBackground (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff08090b), 0.0f, 0.0f, juce::Colours::black, 0.0f, b.getBottom(), false));
    g.fillAll();

    // Ambient light for the glass to pick up: amber from the top (what is clipped off), Clip's
    // green from below (what comes out).
    auto glow = [&] (juce::Point<float> c, float radius, juce::Colour colour)
    {
        g.setGradientFill (juce::ColourGradient (colour, c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true));
        g.fillRect (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c).getIntersection (b));
    };
    glow ({ b.getWidth() * 0.4f, 0.0f }, b.getWidth() * 0.45f, colours::reduction.withAlpha (0.045f));
    glow ({ b.getWidth() * 0.55f, b.getBottom() }, b.getWidth() * 0.5f, colours::accent.withAlpha (0.07f));
}

void ClipView::paintGrid (juce::Graphics& g)
{
    // Waveform: a line each second, the centre, and full scale (0 dBFS) faintly.
    const float secondsPx = (float) (1000.0 / dsp::Engine::kChunkMs);
    for (float x = wavePlot.getRight(); x >= wavePlot.getX(); x -= secondsPx)
    {
        g.setColour (colours::grid);
        g.fillRect (juce::Rectangle<float> (std::round (x), wavePlot.getY(), 1.0f, wavePlot.getHeight()));
    }
    g.setColour (colours::gridStrong);
    g.fillRect (juce::Rectangle<float> (wavePlot.getX(), std::round (wavePlot.getCentreY()), wavePlot.getWidth(), 1.0f));
    g.setColour (colours::grid);
    for (bool upper : { true, false })
    {
        const float y = wavePlot.getCentreY() + (upper ? -1.0f : 1.0f) * levelToHeight (1.0f) * wavePlot.getHeight() * 0.5f;
        g.fillRect (juce::Rectangle<float> (wavePlot.getX(), std::round (y), wavePlot.getWidth(), 1.0f));
    }

    // Curve: a frame, a grid at the ceiling's halves, and the straight line it starts out on.
    g.setColour (colours::grid);
    for (int i = 1; i < 4; ++i)
    {
        const float v = kCurveRange * (float) i / 4.0f;
        g.fillRect (juce::Rectangle<float> (std::round (curvePoint (v, 0.0f).x), curvePlot.getY(), 1.0f, curvePlot.getHeight()));
        g.fillRect (juce::Rectangle<float> (curvePlot.getX(), std::round (curvePoint (0.0f, v).y), curvePlot.getWidth(), 1.0f));
    }
    g.setColour (colours::gridStrong);
    g.drawRect (curvePlot, 1.0f);
    g.drawLine (juce::Line<float> (curvePoint (0.0f, 0.0f), curvePoint (kCurveRange, kCurveRange)), 1.0f);

    g.setFont (Fonts::caption());
    g.setColour (colours::textDim);
    g.drawText ("WAVEFORM", juce::Rectangle<float> (wavePlot.getX(), clear.getY() + 12.0f, 200.0f, 14.0f), juce::Justification::centredLeft, false);
    g.drawText ("CURVE", juce::Rectangle<float> (curvePlot.getX(), clear.getY() + 12.0f, 200.0f, 14.0f), juce::Justification::centredLeft, false);
    g.setFont (Fonts::get (10.5f));
    g.setColour (colours::textFaint);
    g.drawText ("in", juce::Rectangle<float> (curvePlot.getRight() - 40.0f, curvePlot.getBottom() + 4.0f, 40.0f, 14.0f), juce::Justification::centredRight, false);
    g.drawText ("out", juce::Rectangle<float> (curvePlot.getX() - 30.0f, curvePlot.getY(), 26.0f, 14.0f), juce::Justification::centredRight, false);
    g.drawText ("now", juce::Rectangle<float> (wavePlot.getRight() - 40.0f, wavePlot.getBottom() + 4.0f, 40.0f, 14.0f), juce::Justification::centredRight, false);
    g.drawText ("3 s ago", juce::Rectangle<float> (wavePlot.getX(), wavePlot.getBottom() + 4.0f, 80.0f, 14.0f), juce::Justification::centredLeft, false);
}

void ClipView::glow (juce::Graphics& g, juce::Rectangle<float> area, juce::Colour colour, float amount)
{
    if (amount < 0.004f)
        return;
    // One small image per colour with a soft falloff and no hard core, drawn with plain opacity:
    // tinting an image as it is drawn costs several times more.
    auto& image = colour == colours::reduction ? amberGlow : greenGlow;
    if (! image.isValid())
    {
        constexpr int size = 96;
        image = juce::Image (juce::Image::ARGB, size, size, true);
        juce::Graphics ig (image);
        juce::ColourGradient grad (colour, size * 0.5f, size * 0.5f, colour.withAlpha (0.0f), size, size * 0.5f, true);
        grad.addColour (0.4, colour.withAlpha (0.5f));
        ig.setGradientFill (grad);
        ig.fillEllipse (0.0f, 0.0f, (float) size, (float) size);
    }
    // Squeezed to stay clear of the clear area's top and bottom: a light cut off at its edge
    // would show as a seam in the gaps between the glass panels.
    const float room = juce::jmin (area.getCentreY() - clear.getY(), clear.getBottom() - area.getCentreY()) - 4.0f;
    if (room <= 4.0f)
        return;
    area = area.withSizeKeepingCentre (area.getWidth(), juce::jmin (area.getHeight(), 2.0f * room));
    g.setOpacity (juce::jlimit (0.0f, 1.0f, amount));
    g.drawImage (image, area, juce::RectanglePlacement::stretchToFit);
    g.setOpacity (1.0f);
}

void ClipView::drawLayer (juce::Graphics& g, GlowLayer& layer, const juce::String& key, juce::Rectangle<float> area, float opacity,
                          const std::function<void (juce::Graphics&)>& paintLights)
{
    if (opacity < 0.004f)
        return;
    const float scale = juce::jmax (0.1f, g.getInternalContext().getPhysicalPixelScaleFactor());
    area = area.getIntersection (clear).getSmallestIntegerContainer().toFloat();
    const auto fullKey = key + "/" + juce::String (scale) + "/" + area.toString();
    if (layer.key != fullKey || ! layer.image.isValid())
    {
        layer.image = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt (area.getWidth() * scale)),
                                   juce::jmax (1, juce::roundToInt (area.getHeight() * scale)), true);
        juce::Graphics lg (layer.image);
        lg.addTransform (juce::AffineTransform::translation (-area.getX(), -area.getY()).scaled (scale));
        paintLights (lg);
        layer.key = fullKey;
        layer.area = area;
    }
    g.setOpacity (juce::jlimit (0.0f, 1.0f, opacity));
    g.drawImage (layer.image, layer.area, juce::RectanglePlacement::stretchToFit); // 1:1 on screen
    g.setOpacity (1.0f);
}

void ClipView::paintGlow (juce::Graphics& g)
{
    // Light that follows what Clip does: amber heat along each ceiling line with how much is
    // clipped off (the output's green light is the one around the curve's dot). Two narrow bands
    // rather than one area spanning both: a layer costs in proportion to the pixels it covers,
    // about 1 ms per million at Retina scale.
    for (bool upper : { true, false })
    {
        const auto area = juce::Rectangle<float> (wavePlot.getWidth() * 1.05f, 90.0f).withCentre ({ wavePlot.getCentreX(), ceilingY (upper) });
        drawLayer (g, upper ? heatTop : heatBottom, juce::String (params.ceilingDb, 2), area, 0.5f * clipLight,
                   [&] (juce::Graphics& lg) { glow (lg, area, colours::reduction, 1.0f); });
    }
}

void ClipView::paintWaveform (juce::Graphics& g)
{
    // Envelopes, mirrored about the centre: in (amber) under out (green).
    const float mid = wavePlot.getCentreY(), half = wavePlot.getHeight() * 0.5f;
    auto envelope = [&] (const std::vector<float>& ring) -> juce::Path
    {
        juce::Path p;
        p.startNewSubPath (wavePlot.getX(), mid);
        for (int i = 0; i < kHistory; ++i)
        {
            const float v = ring[(size_t) ((historyWrite + i) % kHistory)];
            p.lineTo (wavePlot.getX() + (float) i, mid - half * levelToHeight (v));
        }
        for (int i = kHistory - 1; i >= 0; --i)
        {
            const float v = ring[(size_t) ((historyWrite + i) % kHistory)];
            p.lineTo (wavePlot.getX() + (float) i, mid + half * levelToHeight (v));
        }
        p.closeSubPath();
        return p;
    };
    g.setColour (colours::reduction.withAlpha (0.75f));
    g.fillPath (envelope (historyIn));
    const auto out = envelope (historyOut);
    g.setColour (colours::accent.withAlpha (0.55f));
    g.fillPath (out);
    g.setColour (colours::accent);
    g.strokePath (out, juce::PathStrokeType (1.0f));

    // The ceiling, both ways, dashed amber: what passes it is taken off.
    const bool lit = hover == Handle::ceiling || dragging == Handle::ceiling;
    g.setColour (colours::reduction.withAlpha (lit ? 1.0f : 0.85f));
    for (bool upper : { true, false })
        dashedLine (g, { wavePlot.getX(), ceilingY (upper), wavePlot.getRight(), ceilingY (upper) }, lit ? 2.0f : 1.4f);
    {
        // On a dark tag of its own, so it reads over a loud waveform.
        const auto text = "Ceiling " + formatDb (params.ceilingDb);
        g.setFont (Fonts::get (11.0f, Fonts::Weight::medium));
        const float w = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 14.0f;
        const auto tag = juce::Rectangle<float> (wavePlot.getX() + 6.0f, ceilingY (true) - 9.0f, w, 18.0f);
        g.setColour (juce::Colours::black.withAlpha (0.8f));
        g.fillRoundedRectangle (tag, 9.0f);
        g.setColour (colours::reduction.withAlpha (lit ? 1.0f : 0.85f));
        g.drawRoundedRectangle (tag.reduced (0.5f), 9.0f, 1.0f);
        g.drawText (text, tag, juce::Justification::centred, false);
    }

    // How much is clipped off now, top right.
    const auto readout = juce::Rectangle<float> (wavePlot.getRight() - 220.0f, clear.getY() + 10.0f, 220.0f, 18.0f);
    if (clipDb > 0.05f)
    {
        g.setColour (colours::reduction);
        g.setFont (Fonts::get (13.0f, Fonts::Weight::semibold));
        g.drawText ("Clipping " + juce::String (clipDb, 1) + " dB", readout, juce::Justification::centredRight, false);
    }
    else
    {
        g.setColour (colours::textFaint);
        g.setFont (Fonts::get (12.0f));
        g.drawText ("Not clipping", readout, juce::Justification::centredRight, false);
    }
}

void ClipView::paintCurve (juce::Graphics& g)
{
    const float k = juce::jlimit (0.0f, 1.0f, params.softness);
    // The knee, shaded amber: from where the curve leaves the straight line to where it meets the ceiling.
    if (k > 0.001f)
    {
        const float x0 = curvePoint (1.0f - k, 0.0f).x, x1 = curvePoint (juce::jmin (kCurveRange, 1.0f + k), 0.0f).x;
        g.setColour (colours::reduction.withAlpha (0.08f));
        g.fillRect (juce::Rectangle<float> (x0, curvePlot.getY(), x1 - x0, curvePlot.getHeight()));
    }
    g.setColour (colours::reduction.withAlpha (0.85f));
    dashedLine (g, { curvePlot.getX(), curvePoint (0.0f, 1.0f).y, curvePlot.getRight(), curvePoint (0.0f, 1.0f).y }, 1.2f);

    juce::Path curve;
    constexpr int points = 160;
    for (int i = 0; i <= points; ++i)
    {
        const float in = kCurveRange * (float) i / (float) points;
        const auto p = curvePoint (in, dsp::clipCurve (in, k));
        if (i == 0)
            curve.startNewSubPath (p);
        else
            curve.lineTo (p);
    }
    const bool lit = hover == Handle::softness || dragging == Handle::softness;
    g.setColour (colours::accent);
    g.strokePath (curve, juce::PathStrokeType (lit ? 3.0f : 2.2f, juce::PathStrokeType::curved));

    // Where the newest peak sits on it: amber once it is past the start of the knee.
    const float c = dsp::dbToGain (params.ceilingDb);
    const float in = juce::jlimit (0.0f, kCurveRange, lastIn / c);
    if (lastIn > 1.0e-4f)
    {
        const auto p = curvePoint (in, dsp::clipCurve (in, k));
        const auto colour = in > 1.0f - k ? colours::reduction : colours::accent;
        const float size = 110.0f + 60.0f * outLight; // grows with the level going out
        glow (g, juce::Rectangle<float> (size, size).withCentre (p), colour, 0.25f + 0.5f * juce::jmax (clipLight, outLight));
        g.setColour (colour.withAlpha (0.35f));
        g.fillEllipse (juce::Rectangle<float> (16.0f, 16.0f).withCentre (p));
        g.setColour (colour);
        g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre (p));
    }

    g.setColour (colours::textDim);
    g.setFont (Fonts::get (11.0f));
    g.drawText ("Softness " + formatPercent (params.softness * 100.0f), curvePlot.reduced (8.0f, 6.0f).removeFromBottom (14.0f),
                juce::Justification::centredRight, false);
}

//==============================================================================
ClipView::Handle ClipView::handleAt (juce::Point<float> p) const noexcept
{
    if (wavePlot.expanded (0.0f, kGrab).contains (p)
        && (std::abs (p.y - ceilingY (true)) < kGrab || std::abs (p.y - ceilingY (false)) < kGrab))
        return Handle::ceiling;
    if (curvePlot.contains (p))
        return Handle::softness;
    return Handle::none;
}

void ClipView::mouseMove (const juce::MouseEvent& e)
{
    const auto h = handleAt (e.position);
    setMouseCursor (h == Handle::ceiling ? juce::MouseCursor::UpDownResizeCursor
                    : h == Handle::softness ? juce::MouseCursor::LeftRightResizeCursor
                                            : juce::MouseCursor::NormalCursor);
    if (h != hover)
    {
        hover = h;
        repaint (clear.getSmallestIntegerContainer());
    }
}

void ClipView::mouseDown (const juce::MouseEvent& e)
{
    const auto h = handleAt (e.position);
    if (h == Handle::none)
        return;
    auto& p = h == Handle::ceiling ? ceiling : softness;
    auto& attachment = h == Handle::ceiling ? ceilingAttachment : softnessAttachment;
    if (e.mods.isAltDown())
    {
        attachment.setValueAsCompleteGesture (p.convertFrom0to1 (p.getDefaultValue()));
        return;
    }
    dragging = h;
    dragStartSoftness = plain (softness);
    dragStartX = e.position.x;
    attachment.beginGesture();
    mouseDrag (e);
}

void ClipView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging == Handle::ceiling)
    {
        const float h = std::abs (e.position.y - wavePlot.getCentreY()) / (wavePlot.getHeight() * 0.5f);
        const float db = 20.0f * std::log10 (juce::jmax (1.0e-4f, heightToLevel (h)));
        ceilingAttachment.setValueAsPartOfGesture (juce::jlimit (dsp::kMinCeilingDb, dsp::kMaxCeilingDb, db));
    }
    else if (dragging == Handle::softness)
    {
        // The whole width of the curve is the whole range; Command for fine.
        const float perPixel = 100.0f / curvePlot.getWidth() * (e.mods.isCommandDown() ? 0.2f : 1.0f);
        softnessAttachment.setValueAsPartOfGesture (juce::jlimit (0.0f, 100.0f, dragStartSoftness + (e.position.x - dragStartX) * perPixel));
    }
}

void ClipView::mouseUp (const juce::MouseEvent&)
{
    if (dragging == Handle::ceiling)
        ceilingAttachment.endGesture();
    else if (dragging == Handle::softness)
        softnessAttachment.endGesture();
    dragging = Handle::none;
}
} // namespace tide::clip
