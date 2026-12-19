// SPDX-License-Identifier: GPL-3.0-or-later
#include "StereoMap.h"

namespace tide::width
{
namespace
{
    constexpr float kGrab = 6.0f;
    constexpr float kMeterWidth = 70.0f;

    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const char* id)
    {
        auto* p = s.getParameter (id);
        jassert (p != nullptr);
        return *p;
    }

    float plain (const juce::RangedAudioParameter& p) { return p.convertFrom0to1 (p.getValue()); }

    /** Position of an output pair (l, r): between the speakers when in phase, past them when not. */
    float positionOf (float l, float r, float sideIfEven) noexcept
    {
        const float ll = l * l, rr = r * r;
        if (ll + rr < 1.0e-9f)
            return 0.0f;
        if (l * r >= 0.0f)
            return (rr - ll) / (ll + rr);
        const float al = std::abs (l), ar = std::abs (r);
        const float side = ar > al * 1.0001f ? 1.0f : (al > ar * 1.0001f ? -1.0f : sideIfEven);
        // The more of the other side comes out inverted, the further past the speaker: a pure
        // side signal (l = -r) reaches the map's edge.
        return side * (1.0f + (StereoMap::kPositionRange - 1.0f) * std::min (al, ar) / std::max (al, ar));
    }
} // namespace

StereoMap::StereoMap (juce::AudioProcessorValueTreeState& s)
{
    auto bind = [&] (Bound& b, const char* id) {
        b.param = &param (s, id);
        b.attachment = std::make_unique<juce::ParameterAttachment> (*b.param, [] (float) {});
    };
    for (int i = 0; i < dsp::kNumCrossovers; ++i)
        bind (crossovers[(size_t) i], ids::crossover[i]);
    for (int b = 0; b < dsp::kMaxBands; ++b)
    {
        bind (widths[(size_t) b], ids::width[b]);
        bind (pans[(size_t) b], ids::pan[b]);
    }
    bind (monoFreq, ids::monoFreq);

    setOpaque (true);
    setTitle ("Stereo map");
    setTooltip ("Left to right: where each sound sits. Bottom to top: its frequency. Red: out of phase, so it "
                "cancels in mono. Drag a band's edges for its width, its middle to move it, and the lines "
                "between bands for the crossovers. Option-click resets.");
    correlations.fill (1.0f);
}

void StereoMap::setFrame (const dsp::EngineParams& p, const StereoAnalyser& analyser, bool monoInput)
{
    params = p;
    monoIn = monoInput;
    for (int b = 0; b < params.numBands; ++b)
    {
        const auto [lo, hi] = bandRange (params, b);
        correlations[(size_t) b] = analyser.correlation (lo, hi);
        bandHasSignal[(size_t) b] = analyser.hasSignal (lo, hi);
    }

    // The field: accent where the energy is, turning to the warning colour where it is out of phase.
    {
        const juce::Image::BitmapData data (field, juce::Image::BitmapData::writeOnly);
        for (int row = 0; row < StereoAnalyser::kRows; ++row)
            for (int c = 0; c < StereoAnalyser::kColumns; ++c)
            {
                const float b = analyser.brightness (row, c);
                const float a = analyser.antiPhase (row, c);
                auto colour = colours::accent.interpolatedWith (colours::warning, a)
                                  .interpolatedWith (juce::Colours::white, 0.45f * b * b)
                                  .withAlpha (std::pow (b, 1.3f));
                data.setPixelColour (c, StereoAnalyser::kRows - 1 - row, colour);
            }
    }

    // Only the clear area moves; repainting all of it would redraw every glass panel too.
    repaint (clear.getSmallestIntegerContainer());
}

void StereoMap::setClearArea (juce::Rectangle<float> area)
{
    clear = area;
    resized();
    repaint();
}

void StereoMap::resized()
{
    if (clear.isEmpty())
        clear = getLocalBounds().toFloat();
    plot = clear.withTrimmedLeft (50.0f).withTrimmedRight (kMeterWidth + 30.0f).withTrimmedTop (12.0f).withTrimmedBottom (24.0f);
}

float StereoMap::xForPosition (float pos) const noexcept
{
    return plot.getCentreX() + 0.5f * plot.getWidth() * juce::jlimit (-kPositionRange, kPositionRange, pos) / kPositionRange;
}

float StereoMap::yForFreq (float hz) const noexcept
{
    return plot.getBottom() - plot.getHeight() * std::log (juce::jlimit (kMinFreq, kMaxFreq, hz) / kMinFreq) / std::log (kMaxFreq / kMinFreq);
}

float StereoMap::freqForY (float y) const noexcept
{
    return kMinFreq * std::pow (kMaxFreq / kMinFreq, (plot.getBottom() - y) / plot.getHeight());
}

std::pair<float, float> StereoMap::bandRange (const dsp::EngineParams& p, int band) noexcept
{
    const auto f = dsp::Engine::orderedCrossovers (p);
    const float lo = band == 0 ? kMinFreq : f[(size_t) band - 1];
    const float hi = band >= p.numBands - 1 ? kMaxFreq : f[(size_t) band];
    return { lo, hi };
}

std::pair<float, float> StereoMap::bandEdges (const dsp::EngineParams& p, int band) noexcept
{
    const auto m = dsp::Engine::bandMatrix (dsp::Engine::effectiveBand (p, band), p.balance);
    float a = positionOf (m.m00, m.m10, -1.0f); // a hard-left source
    float b = positionOf (m.m01, m.m11, 1.0f);  // a hard-right source
    if (a > b)
        std::swap (a, b);
    return { a, b };
}

juce::String StereoMap::staticKey() const
{
    return juce::String (getWidth()) + "x" + juce::String (getHeight()) + "|" + clear.toString();
}

//==============================================================================
void StereoMap::paint (juce::Graphics& g)
{
    drawStaticLayer (g);
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (clear.getSmallestIntegerContainer());
    paintBandFills (g);
    paintField (g);
    paintMono (g);
    paintBandEdges (g);
    paintCrossovers (g);
    paintCorrelation (g);
}

void StereoMap::drawStaticLayer (juce::Graphics& g)
{
    // The background and grid only change with the size, but the gradients are the most expensive
    // things on screen. Cache them, once per render scale: the screen and the quarter-size
    // backdrop capture both paint this view.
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

void StereoMap::paintBackground (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff08090b), 0.0f, 0.0f, juce::Colours::black, 0.0f, b.getBottom(), false));
    g.fillAll();

    // Ambient light on black for the glass to pick up: the accent from the two speakers' sides,
    // fainter in the middle.
    auto glow = [&] (juce::Point<float> c, float radius, juce::Colour colour)
    {
        g.setGradientFill (juce::ColourGradient (colour, c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true));
        g.fillRect (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c).getIntersection (b));
    };
    glow ({ b.getWidth() * 0.12f, b.getBottom() }, b.getWidth() * 0.4f, colours::accent.withAlpha (0.06f));
    glow ({ b.getWidth() * 0.88f, b.getBottom() }, b.getWidth() * 0.4f, colours::accent.withAlpha (0.06f));
    glow ({ b.getCentreX(), 0.0f }, b.getWidth() * 0.45f, colours::accent.withAlpha (0.035f));
}

void StereoMap::paintGrid (juce::Graphics& g)
{
    // Past the speakers is where only out-of-phase content goes: a little darker.
    g.setColour (juce::Colours::black.withAlpha (0.35f));
    g.fillRect (juce::Rectangle<float>::leftTopRightBottom (plot.getX(), plot.getY(), xForPosition (-1.0f), plot.getBottom()));
    g.fillRect (juce::Rectangle<float>::leftTopRightBottom (xForPosition (1.0f), plot.getY(), plot.getRight(), plot.getBottom()));

    for (float decade : { 10.0f, 100.0f, 1000.0f, 10000.0f })
        for (int m = 1; m <= 9; ++m)
        {
            const float f = decade * (float) m;
            if (f < kMinFreq || f > kMaxFreq)
                continue;
            g.setColour (m == 1 ? colours::gridStrong : colours::grid);
            g.fillRect (juce::Rectangle<float> (plot.getX(), std::round (yForFreq (f)), plot.getWidth(), 1.0f));
        }
    for (float pos : { -1.0f, -0.5f, 0.0f, 0.5f, 1.0f })
    {
        g.setColour (std::abs (pos) == 0.5f ? colours::grid : colours::gridStrong);
        g.fillRect (juce::Rectangle<float> (std::round (xForPosition (pos)), plot.getY(), 1.0f, plot.getHeight()));
    }

    g.setFont (Fonts::get (10.5f));
    g.setColour (colours::textFaint);
    for (float f : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
    {
        const auto text = f >= 1000.0f ? juce::String ((int) (f / 1000.0f)) + "k" : juce::String ((int) f);
        g.drawText (text, juce::Rectangle<float> (clear.getX() + 4.0f, yForFreq (f) - 7.0f, plot.getX() - clear.getX() - 12.0f, 14.0f),
                    juce::Justification::centredRight, false);
    }
    const float labelY = plot.getBottom() + 5.0f;
    for (auto [pos, text] : { std::pair { -1.0f, "L" }, std::pair { 0.0f, "C" }, std::pair { 1.0f, "R" } })
        g.drawText (text, juce::Rectangle<float> (xForPosition (pos) - 20.0f, labelY, 40.0f, 14.0f), juce::Justification::centred, false);
    g.setFont (Fonts::get (9.5f));
    g.drawText ("out of phase", juce::Rectangle<float> (plot.getX(), labelY, xForPosition (-1.0f) - plot.getX() - 14.0f, 14.0f),
                juce::Justification::centred, false);
    g.drawText ("out of phase", juce::Rectangle<float> (xForPosition (1.0f) + 14.0f, labelY, plot.getRight() - xForPosition (1.0f) - 14.0f, 14.0f),
                juce::Justification::centred, false);
    g.drawText ("Correlation", juce::Rectangle<float> (plot.getRight() + 16.0f, labelY, kMeterWidth, 14.0f), juce::Justification::centred, false);
}

void StereoMap::paintBandFills (juce::Graphics& g)
{
    for (int b = 0; b < params.numBands; ++b)
    {
        const auto [lo, hi] = bandRange (params, b);
        const auto [l, r] = bandEdges (params, b);
        const float x0 = xForPosition (l), x1 = juce::jmax (x0 + 2.0f, xForPosition (r));
        const auto area = juce::Rectangle<float>::leftTopRightBottom (x0, yForFreq (hi) + 2.0f, x1, yForFreq (lo) - 2.0f);
        const bool hot = (hover.kind != Kind::none && hover.kind != Kind::crossover && hover.kind != Kind::mono && hover.index == b)
                      || (dragging.kind != Kind::none && dragging.kind != Kind::crossover && dragging.kind != Kind::mono && dragging.index == b);
        g.setColour (colours::accent.withAlpha (hot ? 0.10f : 0.05f));
        g.fillRect (area);
    }
}

void StereoMap::paintField (juce::Graphics& g)
{
    // The analysis covers the speakers' span; past them the bands' brackets show where they reach.
    const auto dest = juce::Rectangle<float>::leftTopRightBottom (xForPosition (-1.0f), plot.getY(), xForPosition (1.0f), plot.getBottom());
    g.setImageResamplingQuality (juce::Graphics::mediumResamplingQuality);
    g.setOpacity (1.0f); // drawImage takes the opacity of the last colour set
    g.drawImage (field, dest);
}

void StereoMap::paintBandEdges (juce::Graphics& g)
{
    for (int b = 0; b < params.numBands; ++b)
    {
        const auto [lo, hi] = bandRange (params, b);
        const auto [l, r] = bandEdges (params, b);
        const float top = yForFreq (hi) + 2.0f, bottom = yForFreq (lo) - 2.0f;
        if (bottom - top < 4.0f)
            continue;
        const float x0 = xForPosition (l), x1 = xForPosition (r);
        auto edge = [&] (float x, Kind kind)
        {
            const bool hot = (hover.kind == kind || dragging.kind == kind) && (hover.index == b || dragging.index == b);
            g.setColour (colours::accent.withAlpha (hot ? 1.0f : 0.65f));
            g.fillRect (juce::Rectangle<float> (x - (hot ? 1.0f : 0.75f), top, hot ? 2.0f : 1.5f, bottom - top));
            const float grip = juce::jmin (22.0f, (bottom - top) * 0.5f);
            g.fillRoundedRectangle (juce::Rectangle<float> (5.0f, grip).withCentre ({ x, 0.5f * (top + bottom) }), 2.5f);
        };
        edge (x0, Kind::leftEdge);
        edge (x1, Kind::rightEdge);

        // A label in the band's top-left corner, when there is room.
        if (bottom - top > 26.0f)
        {
            const auto& s = params.bands[(size_t) b];
            g.setFont (Fonts::get (10.0f, Fonts::Weight::medium));
            g.setColour (colours::textDim);
            const auto text = juce::String (b + 1) + "   " + formatPercent (s.width * 100.0f) + "   " + formatPan (s.pan * 100.0f);
            g.drawText (text, juce::Rectangle<float> (plot.getX() + 6.0f, top + 3.0f, 160.0f, 13.0f), juce::Justification::centredLeft, false);
        }
    }
}

void StereoMap::paintMono (juce::Graphics& g)
{
    const float y = yForFreq (params.monoHz);
    const bool hot = hover.kind == Kind::mono || dragging.kind == Kind::mono;
    if (params.monoOn)
    {
        // Hatched: everything below folds to the centre.
        const auto area = juce::Rectangle<float>::leftTopRightBottom (plot.getX(), y, plot.getRight(), plot.getBottom());
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (area.toNearestInt());
        g.setColour (juce::Colours::black.withAlpha (0.3f));
        g.fillRect (area);
        juce::Path hatch;
        for (float x = area.getX() - area.getHeight(); x < area.getRight(); x += 9.0f)
        {
            hatch.startNewSubPath (x, area.getBottom());
            hatch.lineTo (x + area.getHeight(), area.getY());
        }
        g.setColour (colours::text.withAlpha (0.08f));
        g.strokePath (hatch, juce::PathStrokeType (1.0f));
    }

    juce::Path line, dashed;
    line.startNewSubPath (plot.getX(), y);
    line.lineTo (plot.getRight(), y);
    const float dashes[] = { 4.0f, 4.0f };
    juce::PathStrokeType (hot ? 1.6f : 1.1f).createDashedStroke (dashed, line, dashes, 2);
    g.setColour (colours::text.withAlpha (params.monoOn ? (hot ? 0.9f : 0.6f) : (hot ? 0.6f : 0.22f)));
    g.fillPath (dashed);
    g.setFont (Fonts::get (10.0f, Fonts::Weight::medium));
    g.drawText ((params.monoOn ? "Mono below " : "Bass mono off: ") + formatFrequency (params.monoHz),
                juce::Rectangle<float> (plot.getRight() - 186.0f, y + 2.0f, 180.0f, 13.0f), juce::Justification::centredRight, false);
}

void StereoMap::paintCrossovers (juce::Graphics& g)
{
    const auto f = dsp::Engine::orderedCrossovers (params);
    for (int i = 0; i < params.numBands - 1; ++i)
    {
        const bool hot = (hover.kind == Kind::crossover && hover.index == i) || (dragging.kind == Kind::crossover && dragging.index == i);
        const float y = std::round (yForFreq (f[(size_t) i]));
        g.setColour (colours::accent.withAlpha (hot ? 0.95f : 0.45f));
        g.fillRect (juce::Rectangle<float> (plot.getX(), y - (hot ? 1.0f : 0.5f), plot.getWidth(), hot ? 2.0f : 1.0f));
        if (hot)
        {
            g.setFont (Fonts::get (10.5f, Fonts::Weight::medium));
            g.drawText (formatFrequency (f[(size_t) i]), juce::Rectangle<float> (plot.getCentreX() - 50.0f, y - 15.0f, 100.0f, 13.0f),
                        juce::Justification::centred, false);
        }
    }
}

void StereoMap::paintCorrelation (juce::Graphics& g)
{
    const float x0 = plot.getRight() + 16.0f, x1 = x0 + kMeterWidth;
    for (int b = 0; b < params.numBands; ++b)
    {
        const auto [lo, hi] = bandRange (params, b);
        const float top = yForFreq (hi), bottom = yForFreq (lo);
        const float y = std::round (0.5f * (top + bottom));
        g.setColour (colours::track);
        g.fillRoundedRectangle (juce::Rectangle<float> (x0, y - 1.5f, kMeterWidth, 3.0f), 1.5f);
        g.setColour (colours::gridStrong.withMultipliedAlpha (2.0f));
        g.fillRect (juce::Rectangle<float> (0.5f * (x0 + x1) - 0.5f, y - 4.0f, 1.0f, 8.0f));
        if (! bandHasSignal[(size_t) b])
            continue;

        const float c = correlations[(size_t) b];
        const auto colour = c < 0.0f ? colours::warning : colours::accent;
        const float cx = juce::jmap (c, -1.0f, 1.0f, x0, x1), mid = 0.5f * (x0 + x1);
        g.setColour (colour.withAlpha (0.55f));
        g.fillRect (juce::Rectangle<float>::leftTopRightBottom (juce::jmin (mid, cx), y - 1.5f, juce::jmax (mid, cx), y + 1.5f));
        g.setColour (colour);
        g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ cx, (float) y }));
        if (bottom - top > 30.0f)
        {
            g.setFont (Fonts::get (10.0f, Fonts::Weight::medium));
            g.drawText ((c >= 0.0f ? "+" : "") + juce::String (c, 2), juce::Rectangle<float> (x0, y + 5.0f, kMeterWidth, 13.0f),
                        juce::Justification::centred, false);
        }
    }
}

//==============================================================================
StereoMap::Target StereoMap::targetAt (juce::Point<float> p) const
{
    if (! plot.expanded (4.0f).contains (p))
        return {};

    // Lines first: they are thin, and the bands fill everything around them.
    const auto f = dsp::Engine::orderedCrossovers (params);
    int nearest = -1;
    float best = kGrab;
    for (int i = 0; i < params.numBands - 1; ++i)
        if (const float d = std::abs (p.y - yForFreq (f[(size_t) i])); d < best)
        {
            best = d;
            nearest = i;
        }
    if (nearest >= 0)
        return { Kind::crossover, nearest };
    if (std::abs (p.y - yForFreq (params.monoHz)) < kGrab)
        return { Kind::mono, 0 };

    const float hz = freqForY (p.y);
    for (int b = 0; b < params.numBands; ++b)
    {
        const auto [lo, hi] = bandRange (params, b);
        if (hz < lo || hz > hi)
            continue;
        const auto [l, r] = bandEdges (params, b);
        const float x0 = xForPosition (l), x1 = xForPosition (r);
        // A band shrunk to a line can still be widened: the right edge wins on its right side.
        if (std::abs (p.x - x1) < kGrab && (p.x >= x1 || std::abs (p.x - x1) <= std::abs (p.x - x0)))
            return { Kind::rightEdge, b };
        if (std::abs (p.x - x0) < kGrab)
            return { Kind::leftEdge, b };
        return { Kind::body, b };
    }
    return {};
}

juce::ParameterAttachment* StereoMap::attachmentFor (Target t) const
{
    switch (t.kind)
    {
        case Kind::crossover: return crossovers[(size_t) t.index].attachment.get();
        case Kind::mono:      return monoFreq.attachment.get();
        case Kind::body:      return pans[(size_t) t.index].attachment.get();
        case Kind::leftEdge:
        case Kind::rightEdge: return widths[(size_t) t.index].attachment.get();
        case Kind::none:      break;
    }
    return nullptr;
}

juce::RangedAudioParameter* StereoMap::paramFor (Target t) const
{
    switch (t.kind)
    {
        case Kind::crossover: return crossovers[(size_t) t.index].param;
        case Kind::mono:      return monoFreq.param;
        case Kind::body:      return pans[(size_t) t.index].param;
        case Kind::leftEdge:
        case Kind::rightEdge: return widths[(size_t) t.index].param;
        case Kind::none:      break;
    }
    return nullptr;
}

void StereoMap::setFromMouse (const juce::MouseEvent& e)
{
    auto* attachment = attachmentFor (dragging);
    if (attachment == nullptr)
        return;
    // Width and pan follow the mouse by how far it moved: one speaker's distance is 100 %.
    const float perUnit = xForPosition (1.0f) - xForPosition (0.0f);
    const float moved = 100.0f * (e.position.x - dragStartX) / perUnit;
    float value = 0.0f;
    switch (dragging.kind)
    {
        case Kind::crossover:
        {
            // Keep the crossovers in order: each stays between its neighbours in use.
            const int i = dragging.index;
            const float below = i > 0 ? plain (*crossovers[(size_t) i - 1].param) : kMinFreq;
            const float above = i < params.numBands - 2 ? plain (*crossovers[(size_t) i + 1].param) : kMaxFreq;
            value = juce::jlimit (below, above, freqForY (e.position.y));
            break;
        }
        case Kind::mono:      value = juce::jlimit (kMinMonoFreq, kMaxMonoFreq, freqForY (e.position.y)); break;
        case Kind::body:      value = juce::jlimit (-100.0f, 100.0f, dragStartValue + moved); break;
        case Kind::rightEdge: value = juce::jlimit (0.0f, kMaxWidthPercent, dragStartValue + moved); break;
        case Kind::leftEdge:  value = juce::jlimit (0.0f, kMaxWidthPercent, dragStartValue - moved); break;
        case Kind::none:      return;
    }
    attachment->setValueAsPartOfGesture (value);
}

void StereoMap::mouseMove (const juce::MouseEvent& e)
{
    const auto t = targetAt (e.position);
    if (t == hover)
        return;
    hover = t;
    setMouseCursor (t.kind == Kind::crossover || t.kind == Kind::mono                  ? juce::MouseCursor::UpDownResizeCursor
                    : t.kind == Kind::leftEdge || t.kind == Kind::rightEdge            ? juce::MouseCursor::LeftRightResizeCursor
                    : t.kind == Kind::body                                              ? juce::MouseCursor::DraggingHandCursor
                                                                                        : juce::MouseCursor::NormalCursor);
    repaint (clear.getSmallestIntegerContainer());
}

void StereoMap::mouseExit (const juce::MouseEvent&)
{
    hover = {};
    repaint (clear.getSmallestIntegerContainer());
}

void StereoMap::mouseDown (const juce::MouseEvent& e)
{
    const auto t = targetAt (e.position);
    auto* attachment = attachmentFor (t);
    auto* p = paramFor (t);
    if (attachment == nullptr || p == nullptr)
        return;
    if (e.mods.isAltDown())
    {
        attachment->setValueAsCompleteGesture (p->convertFrom0to1 (p->getDefaultValue()));
        return;
    }
    dragging = t;
    dragStartValue = plain (*p);
    dragStartX = e.position.x;
    attachment->beginGesture();
}

void StereoMap::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging.kind != Kind::none)
        setFromMouse (e);
}

void StereoMap::mouseUp (const juce::MouseEvent&)
{
    if (auto* attachment = attachmentFor (dragging))
        attachment->endGesture();
    dragging = {};
    repaint (clear.getSmallestIntegerContainer());
}
} // namespace tide::width
