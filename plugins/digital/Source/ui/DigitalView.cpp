// SPDX-License-Identifier: GPL-3.0-or-later
#include "DigitalView.h"

namespace tide::digital
{
namespace
{
    constexpr float kGrab = 7.0f;
    const float kDashes[] = { 5.0f, 4.0f };

    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const char* id)
    {
        auto* p = s.getParameter (id);
        jassert (p != nullptr);
        return *p;
    }

    float follow (float value, float target, float dt, float tau)
    {
        return value + (target - value) * (1.0f - std::exp (-dt / tau));
    }
} // namespace

DigitalView::DigitalView (juce::AudioProcessorValueTreeState& s)
    : bitrate (param (s, ids::bitrate)),
      bitrateAttachment (bitrate, [] (float) {}),
      rate (param (s, ids::rate)),
      rateAttachment (rate, [] (float) {}),
      streamLost ((size_t) kStreamCells, 0), streamFrames ((size_t) kStreamCells, 0), streamShown ((size_t) kStreamCells, 0)
{
    setOpaque (true);
    setTitle ("Digital");
    updateTooltip();
    inDb.fill (kFloorDb);
    outDb.fill (kFloorDb);
    bandAverage.fill (kFloorDb);
    frameIn.fill (kFloorDb);
    frameOut.fill (kFloorDb);
}

void DigitalView::updateTooltip()
{
    switch (tooltipType)
    {
        case dsp::Type::sampler:
            setTooltip ("Pale bars are what goes in; rust bars are what the sampler puts out, aliasing included. The glowing edge is half "
                        "its rate, where the folding starts: drag it to set the rate (Option-click resets).");
            break;
        case dsp::Type::glitch:
            setTooltip ("Pale bars are what goes in; rust bars are what plays. Underneath, the stream: hollow cells are slices that "
                        "skipped, stuttered or dropped out.");
            break;
        case dsp::Type::codec:
            setTooltip ("Pale bars are what goes in; rust bars are what the codec keeps, so the gap is what it threw away. "
                        "The glowing edge is the lowpass the bitrate affords: drag it to set the bitrate (Option-click resets). "
                        "Underneath, the stream: hollow cells are lost frames.");
            break;
    }
}

float DigitalView::edgeHz() const noexcept
{
    switch (params.type)
    {
        case dsp::Type::sampler: return juce::jlimit (dsp::kDisplayLowHz, dsp::kDisplayHighHz, 0.5f * params.rateHz);
        case dsp::Type::glitch: return 0.0f;
        case dsp::Type::codec: break;
    }
    return dsp::lowpassFor (params.bitrate);
}

juce::RangedAudioParameter& DigitalView::edgeParameter() noexcept { return params.type == dsp::Type::sampler ? rate : bitrate; }
juce::ParameterAttachment& DigitalView::edgeAttachment() noexcept { return params.type == dsp::Type::sampler ? rateAttachment : bitrateAttachment; }

void DigitalView::pushFrames (const dsp::FrameView* frames, int count)
{
    for (int i = 0; i < count; ++i)
    {
        const auto& f = frames[i];
        for (int b = 0; b < kBands; ++b)
        {
            frameIn[(size_t) b] = juce::jmax (frameIn[(size_t) b], f.inDb[(size_t) b]);
            frameOut[(size_t) b] = juce::jmax (frameOut[(size_t) b], f.outDb[(size_t) b]);
            // A band with something in it that the codec dropped, under the lowpass (the edge
            // shows what it cuts off): it sparkles as it goes.
            const float hz = dsp::kDisplayLowHz * std::pow (dsp::kDisplayHighHz / dsp::kDisplayLowHz, ((float) b + 1.0f) / (float) kBands);
            if (f.inDb[(size_t) b] > -70.0f && f.outDb[(size_t) b] < f.inDb[(size_t) b] - 20.0f && hz < f.cutoffHz)
                sparkle[(size_t) b] = 1.0f;
        }
        kept += (f.keptShare - kept) * 0.08f;
        cutoffHz = f.cutoffHz;
        lostThisFrame += f.lost ? 1 : 0;
        ++framesThisFrame;
        framesArrived = true;
    }
}

void DigitalView::setFrame (const dsp::EngineParams& p, float dt, float light)
{
    params = p;
    lostLight = light;

    // Bars rise at once and fall back slowly, so a hit can be read.
    for (int b = 0; b < kBands; ++b)
    {
        const float in = framesArrived ? frameIn[(size_t) b] : kFloorDb;
        const float out = framesArrived ? frameOut[(size_t) b] : kFloorDb;
        inDb[(size_t) b] = in > inDb[(size_t) b] ? in : follow (inDb[(size_t) b], in, dt, 0.18f);
        outDb[(size_t) b] = out > outDb[(size_t) b] ? out : follow (outDb[(size_t) b], out, dt, 0.18f);
        sparkle[(size_t) b] = follow (sparkle[(size_t) b], 0.0f, dt, 0.12f);
    }
    if (p.type != tooltipType)
    {
        tooltipType = p.type;
        updateTooltip();
    }

    // The sampler's pads light on hits: several bands jumping at once, on the pad for the band that
    // jumped most, the lows at the bottom left as on a drum pad layout. On a full mix a kick barely
    // moves the total, so each band is judged against its own recent level.
    sinceHit += dt;
    if (framesArrived)
    {
        int rising = 0, at = 0;
        float most = 0.0f;
        for (int b = 0; b < kBands; ++b)
        {
            const float level = frameIn[(size_t) b], rise = level - bandAverage[(size_t) b];
            if (level > -70.0f && rise > 6.0f)
            {
                ++rising;
                if (rise > most)
                    most = rise, at = b;
            }
            bandAverage[(size_t) b] = follow (bandAverage[(size_t) b], level, dt, 0.3f);
        }
        if (rising >= 4 && sinceHit > 0.08f)
        {
            const int idx = juce::jlimit (0, 15, at * 16 / kBands);
            pads[(size_t) (4 * (3 - idx / 4) + idx % 4)] = 1.0f;
            sinceHit = 0.0f;
        }
    }
    for (auto& pad : pads)
        pad = follow (pad, 0.0f, dt, 0.25f);

    frameIn.fill (kFloorDb);
    frameOut.fill (kFloorDb);
    framesArrived = false;

    // Long frames arrive less often than display frames: a display frame with none carries on
    // the last one's state, unless the codec has gone quiet.
    const int previous = (streamWrite + kStreamCells - 1) % kStreamCells;
    framesSilent = framesThisFrame > 0 ? 0.0f : framesSilent + dt;
    const bool carry = framesThisFrame == 0 && framesSilent < 0.1f;
    streamLost[(size_t) streamWrite] = lostThisFrame;
    streamFrames[(size_t) streamWrite] = framesThisFrame;
    streamShown[(size_t) streamWrite] = carry ? streamShown[(size_t) previous] : framesThisFrame == 0 ? 0 : lostThisFrame > 0 ? 2 : 1;
    streamWrite = (streamWrite + 1) % kStreamCells;
    lossFlash = lostThisFrame > 0 ? 1.0f : follow (lossFlash, 0.0f, dt, 0.15f);
    // The MiniDisc turns while the codec makes frames, stops when it goes quiet, and skips back
    // a little at each frame lost.
    if (framesSilent < 0.1f)
        discTurn += juce::MathConstants<float>::pi * 0.5f * dt;
    if (lostThisFrame > 0)
        discTurn -= 0.3f;
    discTurn = std::fmod (discTurn + juce::MathConstants<float>::twoPi, juce::MathConstants<float>::twoPi);
    // The CD spins faster; at each glitch it jumps back, and its laser back towards the centre,
    // where a CD starts.
    if (framesSilent < 0.1f)
    {
        cdTurn += juce::MathConstants<float>::pi * dt;
        cdRead = std::fmod (cdRead + 0.01f * dt, 1.0f);
    }
    if (lostThisFrame > 0)
    {
        cdTurn -= 0.6f;
        cdRead = juce::jmax (0.0f, cdRead - 0.05f);
    }
    cdTurn = std::fmod (cdTurn + juce::MathConstants<float>::twoPi, juce::MathConstants<float>::twoPi);
    lostThisFrame = framesThisFrame = 0;

    repaint (clear.getSmallestIntegerContainer());
}

void DigitalView::setClearArea (juce::Rectangle<float> area)
{
    clear = area;
    resized();
    repaint();
}

juce::String DigitalView::staticKey() const
{
    return juce::String (getWidth()) + "x" + juce::String (getHeight()) + "/" + clear.toString();
}

void DigitalView::resized()
{
    if (clear.isEmpty())
        clear = getLocalBounds().toFloat();
    plot = { clear.getX() + 52.0f, clear.getY() + 34.0f, clear.getWidth() - 76.0f, clear.getHeight() - 92.0f };
    strip = { plot.getX() + 36.0f, clear.getBottom() - 26.0f, plot.getWidth() - 64.0f - 92.0f, 8.0f };
}

float DigitalView::hzToX (float hz) const noexcept
{
    const float t = std::log (juce::jmax (hz, 1.0f) / dsp::kDisplayLowHz) / std::log (dsp::kDisplayHighHz / dsp::kDisplayLowHz);
    return plot.getX() + plot.getWidth() * juce::jlimit (0.0f, 1.0f, t);
}

float DigitalView::xToHz (float x) const noexcept
{
    const float t = juce::jlimit (0.0f, 1.0f, (x - plot.getX()) / plot.getWidth());
    return dsp::kDisplayLowHz * std::pow (dsp::kDisplayHighHz / dsp::kDisplayLowHz, t);
}

float DigitalView::dbToY (float db) const noexcept
{
    const float t = juce::jlimit (0.0f, 1.0f, db / kFloorDb);
    return plot.getY() + plot.getHeight() * t;
}

juce::Rectangle<float> DigitalView::barArea (int band) const noexcept
{
    const float w = plot.getWidth() / (float) kBands;
    return { plot.getX() + w * (float) band + 1.5f, plot.getY(), w - 3.0f, plot.getHeight() };
}

float DigitalView::bitrateForCutoff (float hz) noexcept
{
    // The lowpass rises with the bitrate, so bisect over log bitrate.
    float lo = std::log (dsp::kMinBitrate), hi = std::log (dsp::kMaxBitrate);
    for (int i = 0; i < 30; ++i)
    {
        const float mid = 0.5f * (lo + hi);
        (dsp::lowpassFor (std::exp (mid)) < hz ? lo : hi) = mid;
    }
    return std::exp (0.5f * (lo + hi));
}

bool DigitalView::overEdge (juce::Point<float> p) const noexcept
{
    const float hz = edgeHz();
    return hz > 0.0f && std::abs (p.x - hzToX (hz)) <= kGrab && p.y >= plot.getY() - 20.0f && p.y <= plot.getBottom();
}

//==============================================================================
void DigitalView::mouseMove (const juce::MouseEvent& e)
{
    const bool over = overEdge (e.position);
    if (over != hover)
    {
        hover = over;
        setMouseCursor (over ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
        repaint (clear.getSmallestIntegerContainer());
    }
}

void DigitalView::mouseDown (const juce::MouseEvent& e)
{
    if (! overEdge (e.position))
        return;
    if (e.mods.isAltDown())
    {
        edgeAttachment().setValueAsCompleteGesture (edgeParameter().convertFrom0to1 (edgeParameter().getDefaultValue()));
        return;
    }
    dragging = true;
    draggingRate = params.type == dsp::Type::sampler;
    edgeAttachment().beginGesture();
    mouseDrag (e);
}

void DigitalView::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;
    if (draggingRate)
    {
        const float hz = juce::jlimit (dsp::kMinRateHz, dsp::kMaxRateHz, 2.0f * xToHz (e.position.x));
        rateAttachment.setValueAsPartOfGesture (rate.convertFrom0to1 (rate.convertTo0to1 (hz)));
        return;
    }
    const float hz = juce::jlimit (dsp::lowpassFor (dsp::kMinBitrate), dsp::lowpassFor (dsp::kMaxBitrate), xToHz (e.position.x));
    bitrateAttachment.setValueAsPartOfGesture (bitrate.convertFrom0to1 (bitrate.convertTo0to1 (bitrateForCutoff (hz))));
}

void DigitalView::mouseUp (const juce::MouseEvent&)
{
    if (dragging)
        (draggingRate ? rateAttachment : bitrateAttachment).endGesture();
    dragging = false;
}

//==============================================================================
void DigitalView::paint (juce::Graphics& g)
{
    drawStaticLayer (g);
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (clear.getSmallestIntegerContainer());
    if constexpr (! tide::kLiteBuild)
    {
        // A character touch, following the type: the lite build leaves it out.
        switch (params.type)
        {
            case dsp::Type::sampler: paintSampler (g); break;
            case dsp::Type::glitch: paintCd (g); break;
            case dsp::Type::codec: paintDisc (g); break;
        }
    }
    paintEdge (g);
    paintBars (g);
    paintStream (g);
    paintReadout (g);
}

void DigitalView::drawStaticLayer (juce::Graphics& g)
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

void DigitalView::paintBackground (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff09090a), 0.0f, 0.0f, juce::Colours::black, 0.0f, b.getBottom(), false));
    g.fillAll();

    // Ambient rust from below, for the glass to pick up.
    auto glow = [&] (juce::Point<float> c, float radius, juce::Colour colour)
    {
        g.setGradientFill (juce::ColourGradient (colour, c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true));
        g.fillRect (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c).getIntersection (b));
    };
    glow ({ b.getWidth() * 0.5f, b.getBottom() }, b.getWidth() * 0.55f, colours::accent.withAlpha (0.08f));
    glow ({ b.getWidth() * 0.85f, 0.0f }, b.getWidth() * 0.35f, colours::accent.withAlpha (0.035f));
}

void DigitalView::paintGrid (juce::Graphics& g)
{
    g.setColour (colours::grid);
    for (float db = -20.0f; db > kFloorDb; db -= 20.0f)
        g.fillRect (juce::Rectangle<float> (plot.getX(), std::round (dbToY (db)), plot.getWidth(), 1.0f));
    g.setColour (colours::gridStrong);
    g.fillRect (juce::Rectangle<float> (plot.getX(), std::round (plot.getBottom()), plot.getWidth(), 1.0f));

    g.setFont (Fonts::get (10.5f));
    g.setColour (colours::textFaint);
    for (float hz : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f, 20000.0f })
    {
        const float x = hzToX (hz);
        g.setColour (colours::grid);
        g.fillRect (juce::Rectangle<float> (std::round (x), plot.getY(), 1.0f, plot.getHeight()));
        g.setColour (colours::textFaint);
        const auto text = hz >= 1000.0f ? juce::String (juce::roundToInt (hz / 1000.0f)) + "k" : juce::String (juce::roundToInt (hz));
        g.drawText (text, juce::Rectangle<float> (x - 20.0f, plot.getBottom() + 4.0f, 40.0f, 14.0f),
                    hz >= 20000.0f ? juce::Justification::centredRight : juce::Justification::centred, false);
    }
    for (float db = -20.0f; db > kFloorDb; db -= 20.0f)
        g.drawText (juce::String (juce::roundToInt (db)), juce::Rectangle<float> (plot.getX() - 40.0f, dbToY (db) - 7.0f, 34.0f, 14.0f),
                    juce::Justification::centredRight, false);

    g.setFont (Fonts::caption());
    g.setColour (colours::textDim);
    g.drawText ("SPECTRUM", juce::Rectangle<float> (clear.getX() + 24.0f, clear.getY() + 12.0f, 200.0f, 14.0f), juce::Justification::centredLeft, false);
    g.drawText ("STREAM", juce::Rectangle<float> (clear.getX() + 24.0f, strip.getY() - 3.0f, 70.0f, 14.0f), juce::Justification::centredLeft, false);
}

void DigitalView::drawLayer (juce::Graphics& g, GlowLayer& layer, const juce::String& key, juce::Rectangle<float> area, float opacity,
                           const std::function<void (juce::Graphics&)>& paintLight)
{
    if (opacity < 0.004f)
        return;
    const float scale = juce::jmax (0.1f, g.getInternalContext().getPhysicalPixelScaleFactor());
    area = area.getIntersection (clear).getSmallestIntegerContainer().toFloat();
    if (area.isEmpty())
        return;
    const auto fullKey = key + "/" + juce::String (scale) + "/" + area.toString();
    if (layer.key != fullKey || ! layer.image.isValid())
    {
        layer.image = juce::Image (juce::Image::ARGB, juce::jmax (1, juce::roundToInt (area.getWidth() * scale)),
                                   juce::jmax (1, juce::roundToInt (area.getHeight() * scale)), true);
        juce::Graphics lg (layer.image);
        lg.addTransform (juce::AffineTransform::translation (-area.getX(), -area.getY()).scaled (scale));
        paintLight (lg);
        layer.key = fullKey;
        layer.area = area;
    }
    g.setOpacity (juce::jlimit (0.0f, 1.0f, opacity));
    g.drawImage (layer.image, layer.area, juce::RectanglePlacement::stretchToFit); // 1:1 on screen
    g.setOpacity (1.0f);
}

void DigitalView::paintEdge (juce::Graphics& g)
{
    const float edge = edgeHz();
    if (edge <= 0.0f)
    {
        // No edge: only the low cut.
        if (params.lowCutHz >= 1.0f)
        {
            const float lowX = std::round (hzToX (params.lowCutHz));
            g.setColour (juce::Colours::black.withAlpha (0.45f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (plot.getX(), plot.getY(), lowX, plot.getBottom()));
            g.setColour (colours::accent.withAlpha (0.5f));
            g.drawDashedLine (juce::Line<float> (lowX + 0.5f, plot.getY(), lowX + 0.5f, plot.getBottom()), kDashes, 2, 1.0f);
        }
        return;
    }
    const float x = std::round (hzToX (edge));
    const auto column = juce::Rectangle<float> (x - 70.0f, plot.getY(), 140.0f, plot.getHeight());

    // What lies past the lowpass, or under the low cut, is gone: darken it.
    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.fillRect (juce::Rectangle<float>::leftTopRightBottom (x, plot.getY(), plot.getRight(), plot.getBottom()));
    if (params.lowCutHz >= 1.0f)
    {
        const float lowX = std::round (hzToX (params.lowCutHz));
        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (plot.getX(), plot.getY(), lowX, plot.getBottom()));
        g.setColour (colours::accent.withAlpha (0.5f));
        g.drawDashedLine (juce::Line<float> (lowX + 0.5f, plot.getY(), lowX + 0.5f, plot.getBottom()), kDashes, 2, 1.0f);
    }

    // The edge glows with how much is being thrown away. A narrow cached column, drawn 1:1:
    // a layer costs in proportion to the pixels it covers.
    drawLayer (g, edgeLayer, juce::String (x), column, 0.25f + 0.75f * lostLight, [&] (juce::Graphics& lg)
    {
        for (bool left : { true, false })
        {
            const float to = left ? column.getX() : column.getRight();
            juce::ColourGradient grad (colours::accent.withAlpha (0.55f), x, 0.0f, colours::accent.withAlpha (0.0f), to, 0.0f, false);
            grad.addColour (0.3, colours::accent.withAlpha (0.2f));
            lg.setGradientFill (grad);
            lg.fillRect (left ? column.withRight (x) : column.withLeft (x));
        }
    });

    const bool lit = hover || dragging;
    g.setColour (colours::accent.withAlpha (lit ? 1.0f : 0.8f));
    g.drawDashedLine (juce::Line<float> (x + 0.5f, plot.getY(), x + 0.5f, plot.getBottom()), kDashes, 2, lit ? 2.0f : 1.4f);

    // The tag: where the lowpass is and the bitrate that puts it there, or the sampler's rate and bits.
    const auto label = params.type == dsp::Type::sampler ? formatHz (params.rateHz) + "  " + formatBits (params.bits)
                                                         : formatHz (edge) + "  " + formatBitrate (params.bitrate);
    g.setFont (Fonts::get (11.5f));
    const float w = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), label) + 16.0f;
    auto tag = juce::Rectangle<float> (w, 20.0f).withCentre ({ x, plot.getY() + 14.0f });
    tag = tag.withX (juce::jlimit (plot.getX(), plot.getRight() - w, tag.getX()));
    g.setColour (juce::Colour (0xe6101012));
    g.fillRoundedRectangle (tag, 10.0f);
    g.setColour (colours::accent.withAlpha (lit ? 0.9f : 0.55f));
    g.drawRoundedRectangle (tag.reduced (0.5f), 10.0f, 1.0f);
    g.setColour (colours::text);
    g.drawText (label, tag, juce::Justification::centred, false);
}

void DigitalView::paintBars (juce::Graphics& g)
{
    if (! sparkleImage.isValid())
    {
        constexpr int size = 32;
        sparkleImage = juce::Image (juce::Image::ARGB, size, size, true);
        juce::Graphics ig (sparkleImage);
        const auto c = colours::accent.interpolatedWith (juce::Colours::white, 0.55f);
        juce::ColourGradient grad (c, size * 0.5f, size * 0.5f, c.withAlpha (0.0f), size, size * 0.5f, true);
        grad.addColour (0.25, c.withAlpha (0.7f));
        ig.setGradientFill (grad);
        ig.fillEllipse (0.0f, 0.0f, (float) size, (float) size);
    }

    const float bottom = plot.getBottom();
    for (int b = 0; b < kBands; ++b)
    {
        const auto bar = barArea (b);
        // A codec only takes away; a sampler can add, as aliasing, so its bar may rise past the ghost.
        const float shownOut = params.type == dsp::Type::codec ? juce::jmin (outDb[(size_t) b], inDb[(size_t) b]) : outDb[(size_t) b];
        const float inY = dbToY (inDb[(size_t) b]), outY = dbToY (shownOut);
        if (inY < bottom - 0.5f)
        {
            // The ghost: what went in. Its top line marks how far the bar was worn down.
            g.setColour (juce::Colours::white.withAlpha (0.07f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (bar.getX(), inY, bar.getRight(), bottom));
            g.setColour (juce::Colours::white.withAlpha (0.28f));
            g.fillRect (juce::Rectangle<float> (bar.getX(), inY, bar.getWidth(), 1.0f));
        }
        if (outY < bottom - 0.5f)
        {
            g.setColour (colours::accent.withAlpha (0.78f));
            g.fillRect (juce::Rectangle<float>::leftTopRightBottom (bar.getX(), outY, bar.getRight(), bottom));
            g.setColour (colours::accent.interpolatedWith (juce::Colours::white, 0.3f));
            g.fillRect (juce::Rectangle<float> (bar.getX(), outY, bar.getWidth(), 1.5f));
        }
        if (const float s = sparkle[(size_t) b]; s > 0.02f)
        {
            const float size = 10.0f + 18.0f * s;
            g.setOpacity (s);
            g.drawImage (sparkleImage, juce::Rectangle<float> (size, size).withCentre ({ bar.getCentreX(), inY }), juce::RectanglePlacement::stretchToFit);
            g.setOpacity (1.0f);
        }
    }
}

void DigitalView::paintStream (juce::Graphics& g)
{
    const float w = strip.getWidth() / (float) kStreamCells;
    int lost = 0, frames = 0;
    for (int i = 0; i < kStreamCells; ++i)
    {
        // Oldest on the left.
        const int at = (streamWrite + i) % kStreamCells;
        lost += streamLost[(size_t) at];
        frames += streamFrames[(size_t) at];
        const int shown = streamShown[(size_t) at];
        const auto cell = juce::Rectangle<float> (strip.getX() + w * (float) i, strip.getY(), juce::jmax (1.0f, w - 1.5f), strip.getHeight());
        if (shown == 0)
        {
            g.setColour (colours::grid);
            g.fillRect (cell);
        }
        else if (shown == 2)
        {
            g.setColour (colours::accent.withAlpha (0.65f));
            g.drawRect (cell, 1.0f);
        }
        else
        {
            g.setColour (colours::accent.withAlpha (0.55f));
            g.fillRect (cell);
        }
    }
    g.setFont (Fonts::get (11.0f));
    g.setColour (lost > 0 ? colours::text : colours::textDim);
    const auto text = frames == 0 ? juce::String ("no audio")
                      : params.type == dsp::Type::sampler ? juce::String()
                      : formatPercent (100.0f * (float) lost / (float) frames) + (params.type == dsp::Type::glitch ? " glitched" : " lost");
    g.drawText (text, juce::Rectangle<float> (strip.getRight() + 8.0f, strip.getY() - 4.0f, plot.getRight() - strip.getRight() - 8.0f, 16.0f),
                juce::Justification::centredRight, false);
}

void DigitalView::paintDisc (juce::Graphics& g)
{
    // Character: a MiniDisc, the lossy format, half in view from the top, at the right, behind the bars the
    // codec drops. It spins while frames arrive, stops when the codec goes quiet, and skips back
    // at each lost frame, its laser flashing rust. Its large metal hub plate is what sets it apart
    // from a CD. Faint, inside the plot.
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (plot.getSmallestIntegerContainer());
    const float r = plot.getHeight() * 0.5f;
    const juce::Point<float> c (plot.getRight() - r * 1.1f, plot.getY());
    auto circle = [&] (float radius) { return juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c); };
    auto at = [&] (float angle, float radius) { return c + juce::Point<float> (std::sin (angle) * radius, -std::cos (angle) * radius); };

    // The disc and its data area.
    g.setColour (juce::Colour (0xff0d0e10).withAlpha (0.7f));
    g.fillEllipse (circle (r));
    g.setColour (colours::text.withAlpha (0.10f));
    g.drawEllipse (circle (r).reduced (0.5f), 1.0f);
    for (float t = 0.42f; t < 0.97f; t += 0.045f)
    {
        g.setColour (colours::text.withAlpha (0.03f));
        g.drawEllipse (circle (r * t), 1.0f);
    }
    // A sheen across the data area, turning with the disc, so it is seen to spin.
    for (float side : { 0.0f, juce::MathConstants<float>::pi })
    {
        juce::Path sheen;
        sheen.addPieSegment (circle (r * 0.95f), discTurn + side - 0.25f, discTurn + side + 0.25f, 0.45f);
        g.setColour (colours::text.withAlpha (0.035f));
        g.fillPath (sheen);
    }

    // The metal hub plate, with its spindle hole and the drive's notch.
    g.setColour (colours::text.withAlpha (0.07f));
    g.fillEllipse (circle (r * 0.30f));
    g.setColour (colours::text.withAlpha (0.14f));
    g.drawEllipse (circle (r * 0.30f), 1.0f);
    g.setColour (juce::Colour (0xff08090b));
    g.fillEllipse (circle (r * 0.07f));
    g.setColour (colours::text.withAlpha (0.18f));
    g.fillRect (juce::Rectangle<float> (3.0f, 3.0f).withCentre (at (discTurn, r * 0.18f)));

    // The laser pickup on its rail, reading the data area; it flashes rust at a lost frame.
    const float readR = r * 0.7f, railAngle = juce::MathConstants<float>::pi + 0.6f;
    g.setColour (colours::text.withAlpha (0.06f));
    g.drawLine ({ at (railAngle, r * 0.36f), at (railAngle, r * 1.05f) }, 4.0f);
    const auto spot = at (railAngle, readR);
    const auto sled = juce::Rectangle<float> (16.0f, 10.0f).withCentre (spot);
    g.setColour (juce::Colour (0xff15171a).withAlpha (0.9f));
    g.fillRoundedRectangle (sled, 2.0f);
    g.setColour (colours::text.withAlpha (0.16f));
    g.drawRoundedRectangle (sled.reduced (0.5f), 2.0f, 1.0f);
    g.setColour (colours::accent.withAlpha (0.25f + 0.7f * lossFlash));
    g.fillEllipse (juce::Rectangle<float> (4.0f + 3.0f * lossFlash, 4.0f + 3.0f * lossFlash).withCentre (spot));
}

void DigitalView::paintSampler (juce::Graphics& g)
{
    // Character: an old sampler seen from above, its top in the plot's top right, behind the bars:
    // a backlit screen with its bits and rate, and a four by four grid of pads that light on hits.
    // Faint, inside the plot, white and rust only.
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (plot.getSmallestIntegerContainer());
    constexpr float pad = 34.0f, gap = 9.0f, inset = 18.0f;
    const float gridW = 4.0f * pad + 3.0f * gap;
    const float w = gridW + 2.0f * inset;
    auto body = juce::Rectangle<float> (plot.getRight() - w - 24.0f, plot.getY() - 20.0f, w, 0.0f);
    // Below the edge's tag, which runs along the plot's top.
    const auto screen = juce::Rectangle<float> (body.getX() + inset, plot.getY() + 34.0f, gridW, 36.0f);
    const auto grid = juce::Rectangle<float> (screen.getX(), screen.getBottom() + 12.0f, gridW, gridW);
    body = body.withBottom (grid.getBottom() + inset);

    g.setColour (juce::Colour (0xff0d0e10).withAlpha (0.7f));
    g.fillRoundedRectangle (body, 10.0f);
    g.setColour (colours::text.withAlpha (0.10f));
    g.drawRoundedRectangle (body.reduced (0.5f), 10.0f, 1.0f);

    // The screen, lit from behind, with what the sampler is set to.
    g.setColour (colours::accent.withAlpha (0.07f));
    g.fillRoundedRectangle (screen, 4.0f);
    g.setColour (colours::text.withAlpha (0.12f));
    g.drawRoundedRectangle (screen.reduced (0.5f), 4.0f, 1.0f);
    g.setFont (Fonts::get (13.0f, Fonts::Weight::semibold));
    g.setColour (colours::accent.withAlpha (0.55f));
    g.drawText (formatBits (params.bits).toUpperCase() + "   " + formatHz (params.rateHz).toUpperCase(), screen.reduced (10.0f, 0.0f),
                juce::Justification::centredLeft, false);

    for (int i = 0; i < 16; ++i)
    {
        const auto r = juce::Rectangle<float> (grid.getX() + (float) (i % 4) * (pad + gap), grid.getY() + (float) (i / 4) * (pad + gap), pad, pad);
        const float lit = pads[(size_t) i];
        g.setColour (colours::text.withAlpha (0.04f));
        g.fillRoundedRectangle (r, 4.0f);
        if (lit > 0.01f)
        {
            g.setColour (colours::accent.withAlpha (0.55f * lit));
            g.fillRoundedRectangle (r, 4.0f);
        }
        g.setColour (colours::text.withAlpha (0.11f));
        g.drawRoundedRectangle (r.reduced (0.5f), 4.0f, 1.0f);
    }
}

void DigitalView::paintCd (juce::Graphics& g)
{
    // Character: a CD in a player's open tray, half in view from the top at the right, where the
    // MiniDisc hangs for the codec. It spins while audio plays; at each glitch it jumps back, and its
    // laser jumps back towards the centre and flashes rust. Its clear hub ring, with no metal plate,
    // is what sets it apart from the MiniDisc. Faint, inside the plot.
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (plot.getSmallestIntegerContainer());
    const float r = plot.getHeight() * 0.5f;
    const juce::Point<float> c (plot.getRight() - r * 1.1f, plot.getY());
    auto circle = [&] (float radius) { return juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c); };
    auto at = [&] (float angle, float radius) { return c + juce::Point<float> (std::sin (angle) * radius, -std::cos (angle) * radius); };

    // The tray, a recess a little wider than the disc.
    const auto tray = juce::Rectangle<float>::leftTopRightBottom (c.x - r * 1.1f, plot.getY() - 20.0f, c.x + r * 1.1f, c.y + r * 1.08f);
    g.setColour (juce::Colour (0xff08090a).withAlpha (0.6f));
    g.fillRoundedRectangle (tray, 16.0f);
    g.setColour (colours::text.withAlpha (0.07f));
    g.drawRoundedRectangle (tray.reduced (0.5f), 16.0f, 1.0f);

    // The disc, its data area and a sheen that turns with it.
    g.setColour (juce::Colour (0xff111215).withAlpha (0.75f));
    g.fillEllipse (circle (r));
    g.setColour (colours::text.withAlpha (0.12f));
    g.drawEllipse (circle (r).reduced (0.5f), 1.0f);
    for (float t = 0.36f; t < 0.97f; t += 0.06f)
    {
        g.setColour (colours::text.withAlpha (0.025f));
        g.drawEllipse (circle (r * t), 1.0f);
    }
    for (float side : { 0.0f, juce::MathConstants<float>::pi })
    {
        juce::Path sheen;
        sheen.addPieSegment (circle (r * 0.96f), cdTurn + side - 0.18f, cdTurn + side + 0.18f, 0.34f);
        g.setColour (colours::text.withAlpha (0.045f));
        g.fillPath (sheen);
    }

    // The clear hub ring and the spindle hole.
    g.setColour (juce::Colour (0xff08090b).withAlpha (0.8f));
    g.fillEllipse (circle (r * 0.31f));
    g.setColour (colours::text.withAlpha (0.09f));
    g.drawEllipse (circle (r * 0.31f), 1.0f);
    g.drawEllipse (circle (r * 0.17f), 1.0f);
    g.setColour (juce::Colours::black);
    g.fillEllipse (circle (r * 0.075f));
    g.setColour (colours::text.withAlpha (0.16f));
    g.fillRect (juce::Rectangle<float> (2.5f, 2.5f).withCentre (at (cdTurn, r * 0.24f)));

    // The laser on its rail, reading from the inside out.
    const float railAngle = juce::MathConstants<float>::pi + 0.6f;
    const float readR = r * (0.36f + 0.58f * cdRead);
    g.setColour (colours::text.withAlpha (0.06f));
    g.drawLine ({ at (railAngle, r * 0.33f), at (railAngle, r * 1.05f) }, 4.0f);
    const auto spot = at (railAngle, readR);
    const auto sled = juce::Rectangle<float> (16.0f, 10.0f).withCentre (spot);
    g.setColour (juce::Colour (0xff15171a).withAlpha (0.9f));
    g.fillRoundedRectangle (sled, 2.0f);
    g.setColour (colours::text.withAlpha (0.16f));
    g.drawRoundedRectangle (sled.reduced (0.5f), 2.0f, 1.0f);
    g.setColour (colours::accent.withAlpha (0.25f + 0.7f * lossFlash));
    g.fillEllipse (juce::Rectangle<float> (4.0f + 3.0f * lossFlash, 4.0f + 3.0f * lossFlash).withCentre (spot));
}

void DigitalView::paintReadout (juce::Graphics& g)
{
    const auto area = juce::Rectangle<float> (plot.getRight() - 360.0f, clear.getY() + 9.0f, 360.0f, 20.0f);
    g.setFont (Fonts::get (13.0f, Fonts::Weight::semibold));
    if (params.listenLost)
    {
        g.setColour (colours::accent);
        g.drawText ("Listening to what is lost", area, juce::Justification::centredRight, false);
        return;
    }
    g.setColour (colours::text);
    g.drawText ("Keeping " + formatPercent (100.0f * kept) + " of the energy", area, juce::Justification::centredRight, false);
}
} // namespace tide::digital
