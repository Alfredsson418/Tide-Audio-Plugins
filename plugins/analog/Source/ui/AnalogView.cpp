// SPDX-License-Identifier: GPL-3.0-or-later
#include "AnalogView.h"

#include <complex>

namespace tide::analog
{
namespace
{
    constexpr float kGrab = 9.0f;
    const float kDashes[] = { 4.0f, 4.0f };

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

    float centsToPercent (float cents) { return 100.0f * (std::pow (2.0f, cents / 1200.0f) - 1.0f); }
} // namespace

AnalogView::AnalogView (juce::AudioProcessorValueTreeState& s)
    : wear (param (s, ids::wear)),
      wearAttachment (wear, [] (float) {}),
      history ((size_t) kHistory)
{
    setOpaque (true);
    setTitle ("Analog");
    setTooltip ("Left: the tape's speed, in cents off pitch, scrolling past the head; dimmed where a dropout thinned the oxide. "
                "Right: the high end Wear leaves, over the hiss. Drag the knee of the curve to set Wear (Option-click resets). "
                "Both show the controls as Memory has aged them.");
}

void AnalogView::pushChunks (const Chunk* chunks, int count)
{
    float deepest = 0.0f, cents = 0.0f;
    int pops = 0;
    for (int i = 0; i < count; ++i)
    {
        history[(size_t) write] = chunks[i];
        write = (write + 1) % kHistory;
        ++chunksSeen;
        deepest = juce::jmin (deepest, chunks[i].dropoutDb);
        cents = chunks[i].cents;
        pops += chunks[i].pops;
    }
    popFlash = juce::jmax (popFlash, juce::jmin (1.0f, (float) pops / 3.0f));
    centsNow = cents;
    if (count > 0)
    {
        silentFor = 0.0f;
        wobbleNow = juce::jlimit (0.0f, 1.0f, std::abs (cents) / kCentsRange);
        dropoutNow = juce::jmax (dropoutNow, 1.0f - std::pow (10.0f, deepest / 20.0f));
    }
}

void AnalogView::setFrame (const dsp::EngineParams& p, float dt, bool audio)
{
    params = p;
    medium = p.medium;
    effective = dsp::Effective::of (p);
    silentFor += dt;
    running = audio && silentFor < 0.1f;
    if (! running)
        wobbleNow = follow (wobbleNow, 0.0f, dt, 0.2f);
    dropoutNow = follow (dropoutNow, 0.0f, dt, 0.12f);
    popFlash = follow (popFlash, 0.0f, dt, 0.06f);

    // The reels run with the tape: they spin up and run down like a motor, drag and shiver with
    // the speed (exaggerated, or 1 % would not show), and hitch at a dropout.
    transport = follow (transport, running ? 1.0f : 0.0f, dt, running ? 0.25f : 0.6f);
    const float speed = transport * (1.0f + 18.0f * (std::pow (2.0f, centsNow / 1200.0f) - 1.0f)) * (1.0f - 0.6f * dropoutNow);
    for (int r = 0; r < 2; ++r)
    {
        // The same tape speed turns a smaller pack faster.
        reelAngle[r] -= dt * speed * 1.1f / reelPack (r);
        reelAngle[r] = std::fmod (reelAngle[r], juce::MathConstants<float>::twoPi);
    }
    // A record turns at its own speed (33 1/3 or 78), not exaggerated: the warp shows in the trace.
    discAngle += dt * transport * juce::MathConstants<float>::twoPi * dsp::character (medium).rotationHz * (1.0f - 0.6f * dropoutNow);
    discAngle = std::fmod (discAngle, juce::MathConstants<float>::twoPi);
    repaint (clear.getSmallestIntegerContainer());
}

void AnalogView::setLabel (const juce::String& name)
{
    if (name != label)
    {
        label = name;
        repaint (clear.getSmallestIntegerContainer());
    }
}

void AnalogView::setClearArea (juce::Rectangle<float> area)
{
    clear = area;
    resized();
    repaint();
}

juce::String AnalogView::staticKey() const
{
    return juce::String (getWidth()) + "x" + juce::String (getHeight()) + "/" + clear.toString() + "/" + juce::String ((int) medium);
}

void AnalogView::resized()
{
    if (clear.isEmpty())
        clear = getLocalBounds().toFloat();
    const float top = clear.getY() + 40.0f, bottom = clear.getBottom() - 30.0f;
    speedPlot = juce::Rectangle<float>::leftTopRightBottom (clear.getX() + 64.0f, top, clear.getX() + 612.0f, bottom);
    tonePlot = juce::Rectangle<float>::leftTopRightBottom (clear.getX() + 690.0f, top, clear.getRight() - 30.0f, bottom);
}

float AnalogView::centsToY (float cents) const noexcept
{
    const float t = juce::jlimit (-1.0f, 1.0f, cents / kCentsRange);
    return speedPlot.getCentreY() - 0.5f * speedPlot.getHeight() * t;
}

float AnalogView::hzToX (float hz) const noexcept
{
    const float t = std::log (juce::jmax (hz, 1.0f) / kLowHz) / std::log (kHighHz / kLowHz);
    return tonePlot.getX() + tonePlot.getWidth() * juce::jlimit (0.0f, 1.0f, t);
}

float AnalogView::xToHz (float x) const noexcept
{
    const float t = juce::jlimit (0.0f, 1.0f, (x - tonePlot.getX()) / tonePlot.getWidth());
    return kLowHz * std::pow (kHighHz / kLowHz, t);
}

float AnalogView::dbToY (float db) const noexcept
{
    const float t = juce::jlimit (0.0f, 1.0f, (kTopDb - db) / (kTopDb - kFloorDb));
    return tonePlot.getY() + tonePlot.getHeight() * t;
}

float AnalogView::wearDb (float hz, float w) noexcept
{
    const float r = hz / dsp::wearCutoffHz (w);
    const std::complex<float> lowpass = 1.0f / std::complex<float> (1.0f - r * r, r / 0.6f);
    const float blend = juce::jmin (1.0f, 8.0f * w);
    return 20.0f * std::log10 (std::abs (1.0f + (lowpass - 1.0f) * blend) + 1.0e-9f);
}

juce::Point<float> AnalogView::knee() const noexcept
{
    const float hz = dsp::wearCutoffHz (effective.wear);
    return { hzToX (hz), dbToY (wearDb (hz, effective.wear)) };
}

bool AnalogView::overKnee (juce::Point<float> p) const noexcept
{
    return p.getDistanceFrom (knee()) <= kGrab || (std::abs (p.x - knee().x) <= kGrab * 0.6f && tonePlot.contains (p));
}

//==============================================================================
void AnalogView::mouseMove (const juce::MouseEvent& e)
{
    const bool over = overKnee (e.position);
    if (over != hover)
    {
        hover = over;
        setMouseCursor (over ? juce::MouseCursor::LeftRightResizeCursor : juce::MouseCursor::NormalCursor);
        repaint (clear.getSmallestIntegerContainer());
    }
}

void AnalogView::mouseExit (const juce::MouseEvent&)
{
    if (hover && ! dragging)
    {
        hover = false;
        repaint (clear.getSmallestIntegerContainer());
    }
}

void AnalogView::mouseDown (const juce::MouseEvent& e)
{
    if (! overKnee (e.position))
        return;
    if (e.mods.isAltDown())
    {
        wearAttachment.setValueAsCompleteGesture (wear.convertFrom0to1 (wear.getDefaultValue()));
        return;
    }
    dragging = true;
    wearAttachment.beginGesture();
    mouseDrag (e);
}

void AnalogView::mouseDrag (const juce::MouseEvent& e)
{
    if (! dragging)
        return;
    // The knee sits where Wear and Memory together put it: find the Wear that puts it under the mouse.
    const float hz = juce::jlimit (dsp::kWearToHz, dsp::kWearFromHz, xToHz (e.position.x));
    const float aged = std::log (hz / dsp::kWearFromHz) / std::log (dsp::kWearToHz / dsp::kWearFromHz);
    const float pull = 1.0f - params.memory * dsp::MemoryWeights::wear;
    const float own = juce::jlimit (0.0f, 1.0f, 1.0f - (1.0f - aged) / pull);
    wearAttachment.setValueAsPartOfGesture (wear.convertFrom0to1 (wear.convertTo0to1 (100.0f * own)));
}

void AnalogView::mouseUp (const juce::MouseEvent&)
{
    if (dragging)
        wearAttachment.endGesture();
    dragging = false;
}

//==============================================================================
void AnalogView::paint (juce::Graphics& g)
{
    drawStaticLayer (g);
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (clear.getSmallestIntegerContainer());
    if constexpr (! tide::kLiteBuild)
        paintObject (g); // a character touch: the lite build leaves it out
    paintTrace (g);
    paintDust (g);
    if constexpr (! tide::kLiteBuild)
        if (! dsp::isDisc (medium))
            paintLabel (g); // the tape's label: a character touch too (a record's is on the record)
    paintTone (g);
    paintReadouts (g);
}

void AnalogView::drawStaticLayer (juce::Graphics& g)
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
        if constexpr (! tide::kLiteBuild)
            paintObjectBody (lg);
        paintGrid (lg);
        layer->key = staticId;
        layer->scale = scale;
    }
    g.drawImage (layer->image, getLocalBounds().toFloat());
}

void AnalogView::paintBackground (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff0a0a09), 0.0f, 0.0f, juce::Colours::black, 0.0f, b.getBottom(), false));
    g.fillAll();

    // A faint warm haze, low and to the left, for the glass to pick up.
    auto glow = [&] (juce::Point<float> c, float radius, juce::Colour colour)
    {
        g.setGradientFill (juce::ColourGradient (colour, c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true));
        g.fillRect (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c).getIntersection (b));
    };
    glow ({ b.getWidth() * 0.32f, b.getBottom() }, b.getWidth() * 0.6f, colours::accent.withAlpha (0.07f));
    glow ({ b.getWidth() * 0.9f, 0.0f }, b.getWidth() * 0.3f, colours::accent.withAlpha (0.03f));
}

void AnalogView::paintGrid (juce::Graphics& g)
{
    g.setFont (Fonts::get (10.5f));

    // Speed: cents either way of true pitch.
    for (float c : { -20.0f, -10.0f, 10.0f, 20.0f })
    {
        const float y = std::round (centsToY (c));
        g.setColour (colours::grid);
        g.fillRect (juce::Rectangle<float> (speedPlot.getX(), y, speedPlot.getWidth(), 1.0f));
        g.setColour (colours::textFaint);
        g.drawText ((c > 0.0f ? "+" : juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92"))) + juce::String (juce::roundToInt (std::abs (c))),
                    juce::Rectangle<float> (speedPlot.getX() - 44.0f, y - 7.0f, 36.0f, 14.0f), juce::Justification::centredRight, false);
    }
    g.setColour (colours::gridStrong);
    g.fillRect (juce::Rectangle<float> (speedPlot.getX(), std::round (centsToY (0.0f)), speedPlot.getWidth(), 1.0f));
    g.setColour (colours::textFaint);
    g.drawText ("0 ct", juce::Rectangle<float> (speedPlot.getX() - 44.0f, centsToY (0.0f) - 7.0f, 36.0f, 14.0f), juce::Justification::centredRight, false);
    for (int s = 1; s < 4; ++s)
    {
        const float x = std::round (speedPlot.getX() + speedPlot.getWidth() * (float) s / 4.0f);
        g.setColour (colours::grid);
        g.fillRect (juce::Rectangle<float> (x, speedPlot.getY(), 1.0f, speedPlot.getHeight()));
        g.setColour (colours::textFaint);
        g.drawText (juce::String (s - 4) + " s", juce::Rectangle<float> (x - 20.0f, speedPlot.getBottom() + 4.0f, 40.0f, 14.0f), juce::Justification::centred, false);
    }
    g.drawText ("now", juce::Rectangle<float> (speedPlot.getRight() - 40.0f, speedPlot.getBottom() + 4.0f, 40.0f, 14.0f), juce::Justification::centredRight, false);

    // Tone: the high end and the hiss.
    for (float db = 0.0f; db > kFloorDb; db -= 24.0f)
    {
        const float y = std::round (dbToY (db));
        g.setColour (db == 0.0f ? colours::gridStrong : colours::grid);
        g.fillRect (juce::Rectangle<float> (tonePlot.getX(), y, tonePlot.getWidth(), 1.0f));
        g.setColour (colours::textFaint);
        g.drawText (juce::String (juce::roundToInt (db)), juce::Rectangle<float> (tonePlot.getX() - 40.0f, y - 7.0f, 34.0f, 14.0f),
                    juce::Justification::centredRight, false);
    }
    for (float hz : { 100.0f, 1000.0f, 10000.0f })
    {
        const float x = std::round (hzToX (hz));
        g.setColour (colours::grid);
        g.fillRect (juce::Rectangle<float> (x, tonePlot.getY(), 1.0f, tonePlot.getHeight()));
        g.setColour (colours::textFaint);
        g.drawText (hz >= 1000.0f ? juce::String (juce::roundToInt (hz / 1000.0f)) + "k" : juce::String (juce::roundToInt (hz)),
                    juce::Rectangle<float> (x - 20.0f, tonePlot.getBottom() + 4.0f, 40.0f, 14.0f), juce::Justification::centred, false);
    }
    g.setColour (colours::gridStrong);
    g.fillRect (juce::Rectangle<float> (tonePlot.getX(), std::round (tonePlot.getBottom()), tonePlot.getWidth(), 1.0f));

    g.setFont (Fonts::caption());
    g.setColour (colours::textDim);
    g.drawText (dsp::isDisc (medium) ? "RECORD SPEED" : "TAPE SPEED", juce::Rectangle<float> (clear.getX() + 24.0f, clear.getY() + 12.0f, 200.0f, 14.0f), juce::Justification::centredLeft, false);
    g.drawText ("TONE", juce::Rectangle<float> (tonePlot.getX() - 40.0f, clear.getY() + 12.0f, 200.0f, 14.0f), juce::Justification::centredLeft, false);
}

void AnalogView::paintLabel (juce::Graphics& g)
{
    // A cassette's paper label, reduced to its ruled line: side A, and the preset written on it.
    const float lineY = std::round (clear.getY() + 27.0f);
    const float left = clear.getX() + 140.0f, right = speedPlot.getRight() - 200.0f;
    const auto badge = juce::Rectangle<float> (left, lineY - 15.0f, 17.0f, 17.0f);
    g.setColour (colours::accent.withAlpha (0.7f));
    g.drawRoundedRectangle (badge.reduced (0.5f), 3.0f, 1.0f);
    g.setFont (Fonts::get (medium == dsp::Medium::vhs ? 9.0f : 11.0f, Fonts::Weight::semibold));
    g.drawText (medium == dsp::Medium::vhs ? "SP" : medium == dsp::Medium::reel ? "1" : "A", badge, juce::Justification::centred, false);

    g.setColour (colours::gridStrong);
    g.fillRect (juce::Rectangle<float> (badge.getRight() + 8.0f, lineY + 2.0f, right - badge.getRight() - 8.0f, 1.0f));
    g.setColour (colours::grid);
    g.fillRect (juce::Rectangle<float> (badge.getRight() + 8.0f, lineY + 6.0f, right - badge.getRight() - 8.0f, 1.0f));

    g.setFont (Fonts::get (15.0f).italicised());
    g.setColour (colours::accent.interpolatedWith (colours::text, 0.35f));
    g.drawText (label, juce::Rectangle<float> (badge.getRight() + 14.0f, lineY - 18.0f, right - badge.getRight() - 14.0f, 20.0f),
                juce::Justification::centredLeft, true);
}

float AnalogView::reelPack (int reel) noexcept { return reel == 0 ? 0.62f : 0.84f; } // left takes up, right still full

juce::Point<float> AnalogView::reelCentre (int reel) const noexcept { return reelCentreFor (medium, reel); }

float AnalogView::reelRadiusFor (dsp::Medium m) const noexcept
{
    // A reel-to-reel's open reels are the largest; a video cassette's sit small inside its shell.
    return speedPlot.getHeight() * (m == dsp::Medium::reel ? 0.46f : m == dsp::Medium::vhs ? 0.2f : 0.36f);
}

juce::Point<float> AnalogView::reelCentreFor (dsp::Medium m, int reel) const noexcept
{
    const float r = reelRadiusFor (m);
    if (m == dsp::Medium::vhs)
    {
        const auto shell = vhsShell();
        return { shell.getCentreX() + (reel == 0 ? -1.0f : 1.0f) * shell.getWidth() * 0.25f, shell.getCentreY() - shell.getHeight() * 0.06f };
    }
    return { reel == 0 ? speedPlot.getX() + r + 4.0f : speedPlot.getRight() - r - 4.0f, speedPlot.getCentreY() };
}

juce::Rectangle<float> AnalogView::vhsShell() const noexcept
{
    return speedPlot.withSizeKeepingCentre (speedPlot.getWidth() * 0.86f, speedPlot.getHeight() * 0.74f);
}

void AnalogView::paintObjectBody (juce::Graphics& g)
{
    using dsp::Medium;
    if (! dsp::isDisc (medium))
    {
        if (medium == Medium::vhs)
        {
            // The video cassette's shell and the window over its reels.
            const auto shell = vhsShell();
            g.setColour (juce::Colour (0xff090908));
            g.fillRoundedRectangle (shell, 10.0f);
            g.setColour (juce::Colours::white.withAlpha (0.06f));
            g.drawRoundedRectangle (shell.reduced (0.5f), 10.0f, 1.0f);
            const auto window = shell.withSizeKeepingCentre (shell.getWidth() * 0.74f, shell.getHeight() * 0.5f).translated (0.0f, -shell.getHeight() * 0.06f);
            g.setColour (juce::Colour (0xff0d0c0a));
            g.fillRoundedRectangle (window, 6.0f);
            g.setColour (colours::accent.withAlpha (0.12f));
            g.drawRoundedRectangle (window.reduced (0.5f), 6.0f, 1.0f);
        }
        paintReelBodies (g);
        return;
    }

    // A record on its platter: the vinyl, its grooves and the label's ground. Shellac is thicker,
    // browner and coarser grooved, with a larger label.
    const bool shellac = medium == Medium::shellac;
    const float r = recordRadius();
    const auto c = recordCentre();
    const auto disc = [&] (float radius) { return juce::Rectangle<float> (2.0f * radius, 2.0f * radius).withCentre (c); };
    g.setColour (juce::Colour (0xff0e0e0d));
    g.fillEllipse (disc (r * 1.04f)); // the platter's rim
    g.setColour (shellac ? juce::Colour (0xff120e0a) : juce::Colour (0xff0a0a0a));
    g.fillEllipse (disc (r));
    g.setColour (juce::Colours::white.withAlpha (0.05f));
    g.drawEllipse (disc (r), 1.0f);
    const float labelRadius = r * (shellac ? 0.38f : 0.33f);
    const int grooves = shellac ? 9 : 16;
    for (int i = 0; i < grooves; ++i)
    {
        const float rr = labelRadius * 1.12f + (r * 0.97f - labelRadius * 1.12f) * (float) i / (float) (grooves - 1);
        g.setColour (juce::Colours::white.withAlpha (i % 4 == 0 ? 0.035f : 0.02f));
        g.drawEllipse (disc (rr), 1.0f);
    }
    g.setColour (colours::accent.withAlpha (shellac ? 0.16f : 0.12f));
    g.fillEllipse (disc (labelRadius));
    g.setColour (colours::accent.withAlpha (0.35f));
    g.drawEllipse (disc (labelRadius), 1.0f);
    g.setColour (juce::Colour (0xff050505));
    g.fillEllipse (disc (3.0f)); // the spindle hole
}

void AnalogView::paintObject (juce::Graphics& g)
{
    if (! dsp::isDisc (medium))
    {
        paintReels (g);
        return;
    }

    const bool shellac = medium == dsp::Medium::shellac;
    const float r = recordRadius();
    const auto c = recordCentre();
    const float labelRadius = r * (shellac ? 0.38f : 0.33f);

    // Light catching the grooves: two faint wedges that turn with the record.
    juce::Path sheen;
    for (int s = 0; s < 2; ++s)
    {
        const float a = discAngle + (float) s * juce::MathConstants<float>::pi;
        sheen.addPieSegment (juce::Rectangle<float> (2.0f * r * 0.97f, 2.0f * r * 0.97f).withCentre (c), a, a + 0.35f, labelRadius * 1.1f / (r * 0.97f));
    }
    g.setColour (juce::Colours::white.withAlpha (0.025f));
    g.fillPath (sheen);

    // The preset, printed on the label, turning with it.
    {
        juce::Graphics::ScopedSaveState s (g);
        g.addTransform (juce::AffineTransform::rotation (discAngle, c.x, c.y));
        g.setFont (Fonts::get (shellac ? 12.0f : 11.0f).italicised());
        g.setColour (colours::accent.interpolatedWith (colours::text, 0.35f));
        g.drawFittedText (this->label, juce::Rectangle<float> (labelRadius * 1.7f, 16.0f).withCentre (c.translated (0.0f, -labelRadius * 0.45f)).toNearestInt(),
                          juce::Justification::centred, 1, 0.8f);
        g.setColour (colours::accent.withAlpha (0.4f));
        g.drawLine (c.x - labelRadius * 0.55f, c.y + labelRadius * 0.3f, c.x + labelRadius * 0.55f, c.y + labelRadius * 0.3f, 1.0f);
    }

    // The tone arm: pivoted beyond the record's top right, its stylus on the record, further in
    // the more Wear has dulled the top, as a record's last grooves sound duller.
    const juce::Point<float> pivot (c.x + r * 1.12f, c.y - r * 0.92f);
    const float inner = labelRadius * 1.2f, outer = r * 0.95f;
    const float groove = outer + (inner - outer) * juce::jlimit (0.0f, 1.0f, effective.wear);
    // The stylus sits where the circle of that groove meets the arm's swing, on the side towards the pivot.
    const float armLength = pivot.getDistanceFrom (c) * 0.92f;
    const float d = pivot.getDistanceFrom (c);
    const float along = (d * d + groove * groove - armLength * armLength) / (2.0f * d);
    const float across = std::sqrt (juce::jmax (0.0f, groove * groove - along * along));
    const auto toPivot = (pivot - c) / d;
    const juce::Point<float> side (-toPivot.y, toPivot.x);
    const auto stylus = c + toPivot * along + side * across;
    g.setColour (juce::Colours::white.withAlpha (0.07f));
    g.fillEllipse (juce::Rectangle<float> (22.0f, 22.0f).withCentre (pivot));
    g.setColour (juce::Colours::white.withAlpha (0.22f));
    g.drawLine (juce::Line<float> (pivot, stylus), 2.0f);
    const auto head = stylus + (stylus - pivot) / armLength * 10.0f;
    g.setColour (colours::accent.withAlpha (0.6f));
    g.drawLine (juce::Line<float> (stylus, head), 4.0f);
}

void AnalogView::paintReelBodies (juce::Graphics& g)
{
    // What does not turn: the flange, the wound tape (dark oxide) and its rim. In the cached
    // layer, since these are the largest soft shapes on screen.
    const float r = reelRadius();
    for (int reel = 0; reel < 2; ++reel)
    {
        const auto c = reelCentre (reel);
        const auto disc = [&] (float radius) { return juce::Rectangle<float> (2.0f * radius, 2.0f * radius).withCentre (c); };
        g.setColour (juce::Colour (0xff0b0b0a));
        g.fillEllipse (disc (r));
        g.setColour (juce::Colours::white.withAlpha (0.05f));
        g.drawEllipse (disc (r), 1.0f);
        const float pack = r * reelPack (reel);
        g.setColour (juce::Colour (0xff17130e));
        g.fillEllipse (disc (pack));
        g.setColour (colours::accent.withAlpha (0.10f));
        g.drawEllipse (disc (pack), 1.0f);
        g.setColour (juce::Colour (0xff121210));
        g.fillEllipse (disc (r * 0.27f));
        g.setColour (colours::accent.withAlpha (0.35f));
        g.drawEllipse (disc (r * 0.27f), 1.2f);
    }
}

void AnalogView::paintReels (juce::Graphics& g)
{
    // What turns: three spokes and the hub's six teeth, as plain lines and quads so a frame stays cheap.
    const float r = reelRadius();
    for (int reel = 0; reel < 2; ++reel)
    {
        const auto c = reelCentre (reel);
        const float a = reelAngle[reel], hub = r * 0.27f, pack = r * reelPack (reel), half = r * 0.07f;
        juce::Path spokes;
        for (int s = 0; s < 3; ++s)
        {
            const float angle = a + (float) s * juce::MathConstants<float>::twoPi / 3.0f;
            const juce::Point<float> dir (std::cos (angle), std::sin (angle)), side (-dir.y, dir.x);
            const auto from = c + dir * (hub + 6.0f), to = c + dir * (pack - 8.0f);
            spokes.addQuadrilateral (from.x + side.x * half, from.y + side.y * half, to.x + side.x * half, to.y + side.y * half,
                                     to.x - side.x * half, to.y - side.y * half, from.x - side.x * half, from.y - side.y * half);
        }
        g.setColour (juce::Colours::white.withAlpha (0.03f));
        g.fillPath (spokes);
        g.setColour (colours::accent.withAlpha (0.35f));
        for (int t = 0; t < 6; ++t)
        {
            const float angle = a + (float) t * juce::MathConstants<float>::twoPi / 6.0f;
            const juce::Point<float> dir (std::cos (angle), std::sin (angle));
            g.drawLine (juce::Line<float> (c + dir * (hub * 0.45f), c + dir * (hub * 0.78f)), 2.0f);
        }
    }
}

void AnalogView::paintTrace (juce::Graphics& g)
{
    const float step = speedPlot.getWidth() / (float) (kHistory - 1);

    juce::Path trace;
    for (int i = 0; i < kHistory; ++i)
    {
        const auto& c = history[(size_t) ((write + i) % kHistory)];
        const float x = speedPlot.getX() + step * (float) i, y = centsToY (c.cents);
        if (i == 0)
            trace.startNewSubPath (x, y);
        else
            trace.lineTo (x, y);
    }
    const float alpha = running ? 1.0f : 0.55f;
    g.setColour (colours::accent.withAlpha (0.12f * alpha));
    g.strokePath (trace, juce::PathStrokeType (7.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (colours::accent.withAlpha (0.9f * alpha));
    g.strokePath (trace, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // Where the oxide thinned: darken the trace and everything around it, by how far it dipped.
    for (int i = 0; i < kHistory;)
    {
        const float db = history[(size_t) ((write + i) % kHistory)].dropoutDb;
        if (db > -0.5f)
        {
            ++i;
            continue;
        }
        int j = i;
        float deepest = 0.0f;
        while (j < kHistory && history[(size_t) ((write + j) % kHistory)].dropoutDb <= -0.5f)
            deepest = juce::jmin (deepest, history[(size_t) ((write + j++) % kHistory)].dropoutDb);
        const auto band = juce::Rectangle<float>::leftTopRightBottom (speedPlot.getX() + step * (float) i - step * 0.5f, speedPlot.getY(),
                                                                       speedPlot.getX() + step * (float) (j - 1) + step * 0.5f, speedPlot.getBottom());
        const float depth = 1.0f - std::pow (10.0f, deepest / 20.0f);
        g.setColour (juce::Colours::black.withAlpha (0.35f + 0.45f * depth));
        g.fillRect (band);
        g.setColour (colours::accent.withAlpha (0.07f));
        g.fillRect (band);
        g.setColour (colours::accent.withAlpha (0.55f));
        g.fillRect (band.withWidth (1.0f));
        g.fillRect (band.withX (band.getRight() - 1.0f).withWidth (1.0f));
        // How deep it went, where there is room to say.
        if (band.getWidth() > 34.0f)
        {
            g.setFont (Fonts::get (10.5f));
            g.setColour (colours::textDim);
            g.drawText (juce::String (juce::roundToInt (deepest)).replace ("-", juce::CharPointer_UTF8 ("\xe2\x88\x92")) + " dB",
                        band.withHeight (16.0f).translated (0.0f, 4.0f), juce::Justification::centred, false);
        }
        i = j;
    }

    // The head: where the tape is being read now.
    if (! headImage.isValid())
    {
        constexpr int size = 48;
        headImage = juce::Image (juce::Image::ARGB, size, size, true);
        juce::Graphics ig (headImage);
        const auto c = colours::accent.interpolatedWith (juce::Colours::white, 0.35f);
        juce::ColourGradient grad (c, size * 0.5f, size * 0.5f, c.withAlpha (0.0f), size, size * 0.5f, true);
        grad.addColour (0.18, c.withAlpha (0.85f));
        grad.addColour (0.4, c.withAlpha (0.25f));
        ig.setGradientFill (grad);
        ig.fillEllipse (0.0f, 0.0f, (float) size, (float) size);
    }
    const auto& now = history[(size_t) ((write + kHistory - 1) % kHistory)];
    const float level = juce::jlimit (0.0f, 1.0f, (20.0f * std::log10 (now.peak + 1.0e-6f) + 48.0f) / 48.0f);
    const float size = 18.0f + 22.0f * (running ? level : 0.0f);
    g.setOpacity (alpha * (1.0f - 0.7f * dropoutNow));
    g.drawImage (headImage, juce::Rectangle<float> (size, size).withCentre ({ speedPlot.getRight(), centsToY (now.cents) }),
                 juce::RectanglePlacement::stretchToFit);
    g.setOpacity (1.0f);
}

void AnalogView::paintDust (juce::Graphics& g)
{
    // Crackle as dust on the tape: a speck for each pop, scattered across the strip where it
    // passed the head, and scrolling with the trace. Placed by a hash of its place on the tape,
    // so a speck stays put as it scrolls.
    const float step = speedPlot.getWidth() / (float) (kHistory - 1);
    for (int i = 0; i < kHistory; ++i)
    {
        const int at = (write + i) % kHistory;
        const int n = juce::jmin (history[(size_t) at].pops, 4);
        for (int k = 0; k < n; ++k)
        {
            auto hash = (uint32_t) ((serial (i) * 2654435761u) ^ (uint32_t) (k * 40503));
            hash ^= hash >> 15;
            hash *= 2246822519u;
            hash ^= hash >> 13;
            const float y = speedPlot.getY() + 6.0f + (speedPlot.getHeight() - 12.0f) * (float) (hash & 0xffff) / 65535.0f;
            const float size = 1.5f + 1.5f * (float) ((hash >> 16) & 0xff) / 255.0f;
            g.setColour (juce::Colours::white.withAlpha (0.25f + 0.35f * (float) ((hash >> 24) & 0xff) / 255.0f));
            g.fillEllipse (juce::Rectangle<float> (size, size).withCentre ({ speedPlot.getX() + step * (float) i, y }));
        }
    }
}

void AnalogView::paintTone (juce::Graphics& g)
{
    constexpr int points = 120;
    auto x = [&] (int i) { return tonePlot.getX() + tonePlot.getWidth() * (float) i / (float) (points - 1); };

    // The hiss: bright as tape's (rising to 800 Hz), and under the same wear as the music.
    if (effective.hiss > 0.0f)
    {
        juce::Path floor;
        floor.startNewSubPath (tonePlot.getX(), tonePlot.getBottom());
        const float level = dsp::hissDb (effective.hiss);
        for (int i = 0; i < points; ++i)
        {
            const float hz = xToHz (x (i)), r = hz / 800.0f;
            const float db = level + 20.0f * std::log10 (r / std::sqrt (1.0f + r * r)) + wearDb (hz, effective.wear);
            floor.lineTo (x (i), dbToY (db));
        }
        floor.lineTo (tonePlot.getRight(), tonePlot.getBottom());
        floor.closeSubPath();
        g.setColour (juce::Colours::white.withAlpha (0.10f));
        g.fillPath (floor);
        g.setColour (juce::Colours::white.withAlpha (0.3f));
        g.strokePath (floor, juce::PathStrokeType (1.0f));
    }

    juce::Path curve;
    for (int i = 0; i < points; ++i)
    {
        const float y = dbToY (wearDb (xToHz (x (i)), effective.wear));
        if (i == 0)
            curve.startNewSubPath (x (i), y);
        else
            curve.lineTo (x (i), y);
    }
    juce::Path fill (curve);
    fill.lineTo (tonePlot.getRight(), tonePlot.getBottom());
    fill.lineTo (tonePlot.getX(), tonePlot.getBottom());
    fill.closeSubPath();
    g.setGradientFill (juce::ColourGradient (colours::accent.withAlpha (0.16f), 0.0f, tonePlot.getY(), colours::accent.withAlpha (0.0f), 0.0f,
                                             tonePlot.getBottom(), false));
    g.fillPath (fill);
    const bool lit = hover || dragging;
    g.setColour (colours::accent.withAlpha (lit ? 1.0f : 0.85f));
    g.strokePath (curve, juce::PathStrokeType (lit ? 2.2f : 1.6f));

    const auto k = knee();
    g.setColour (colours::accent.withAlpha (0.4f));
    g.drawDashedLine (juce::Line<float> (k.x + 0.5f, k.y + 6.0f, k.x + 0.5f, tonePlot.getBottom()), kDashes, 2, 1.0f);
    g.setColour (juce::Colour (0xff101010));
    g.fillEllipse (juce::Rectangle<float> (11.0f, 11.0f).withCentre (k));
    g.setColour (colours::accent);
    g.drawEllipse (juce::Rectangle<float> (11.0f, 11.0f).withCentre (k), lit ? 2.0f : 1.5f);
}

void AnalogView::paintReadouts (juce::Graphics& g)
{
    // The deepest swing on the trace, and the tone in words.
    // The wow and flutter's swing: a crinkle's chirp runs off the scale and is not the tape's speed.
    float swing = 0.0f;
    for (const auto& c : history)
        if (std::abs (c.cents) <= kCentsRange)
            swing = juce::jmax (swing, std::abs (c.cents));
    g.setFont (Fonts::get (13.0f, Fonts::Weight::semibold));
    g.setColour (colours::text);
    const auto speed = juce::String (juce::CharPointer_UTF8 ("\xc2\xb1")) + juce::String (centsToPercent (swing), 2) + " %  ("
                       + juce::String (juce::roundToInt (swing)) + " ct)";
    g.drawText (speed, juce::Rectangle<float> (speedPlot.getRight() - 300.0f, clear.getY() + 9.0f, 300.0f, 20.0f), juce::Justification::centredRight, false);

    const bool dull = effective.wear > 0.0f;
    const auto hissText = juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92")) + juce::String (juce::roundToInt (-dsp::hissDb (effective.hiss))) + " dB";
    const auto tone = (dull ? "Top " + formatHz (dsp::wearCutoffHz (effective.wear)) : juce::String ("Open top"))
                      + (effective.hiss > 0.0f ? juce::String (juce::CharPointer_UTF8 ("  \xc2\xb7  hiss ")) + hissText : juce::String());
    g.drawText (tone, juce::Rectangle<float> (tonePlot.getRight() - 240.0f, clear.getY() + 9.0f, 240.0f, 20.0f), juce::Justification::centredRight, false);
}
} // namespace tide::analog
