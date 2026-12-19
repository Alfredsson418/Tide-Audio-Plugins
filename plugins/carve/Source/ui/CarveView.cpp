// SPDX-License-Identifier: GPL-3.0-or-later
#include "CarveView.h"

namespace tide::carve
{
namespace
{
    constexpr float kCutBottomDb = -24.0f;  // the cut scale, from 0 dB at the top
    constexpr float kKeyTopDb = 0.0f;       // the key scale, from the bottom up
    constexpr float kKeyBottomDb = -72.0f;
    constexpr float kGrab = 7.0f;
    constexpr int kCurvePoints = 220;

    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const char* id)
    {
        auto* p = s.getParameter (id);
        jassert (p != nullptr);
        return *p;
    }

    float plain (const juce::RangedAudioParameter& p) { return p.convertFrom0to1 (p.getValue()); }
} // namespace

CarveView::CarveView (juce::AudioProcessorValueTreeState& s)
    : threshold (param (s, ids::threshold)), depth (param (s, ids::depth)), low (param (s, ids::low)), high (param (s, ids::high))
{
    int i = 0;
    for (auto* p : { &threshold, &depth, &low, &high })
        attachments[(size_t) i++] = std::make_unique<juce::ParameterAttachment> (*p, [] (float) {});

    setOpaque (true);
    setTitle ("Carve");
    setTooltip ("Violet: the key's level in each band. White line: this track's level, on the same scale. "
                "Amber: the cut made in this track. Drag the violet line for "
                "the threshold, the amber line for the depth, and the edges for the range. Option-click resets.");
}

void CarveView::setFrame (const dsp::EngineParams& p, const std::array<float, dsp::kNumBands>& keyDb,
                          const std::array<float, dsp::kNumBands>& trackDb, const std::array<float, dsp::kNumBands>& bellDb,
                          int activeBands, double sr)
{
    params = p;
    key = keyDb;
    track = trackDb;
    bells = bellDb;
    numActive = activeBands;
    sampleRate = sr;

    // The cascade of bells, drawn from their analog prototypes (the matched bells follow them closely).
    std::array<dsp::AnalogSection, dsp::kNumBands> sections {};
    std::array<bool, dsp::kNumBands> cutting {};
    for (int k = 0; k < numActive; ++k)
        if ((cutting[(size_t) k] = bells[(size_t) k] < -0.01f))
            sections[(size_t) k] = dsp::makePrototype (dsp::FilterType::bell, bells[(size_t) k], dsp::Engine::kBellQ, 0).sections[0];
    curveDb.assign (curveFreqs.size(), 0.0f);
    for (size_t i = 0; i < curveFreqs.size(); ++i)
    {
        double m = 1.0;
        for (int k = 0; k < numActive; ++k)
            if (cutting[(size_t) k])
                m *= sections[(size_t) k].magnitudeSquared (curveFreqs[i] / dsp::Engine::bandHz (k));
        curveDb[i] = (float) (10.0 * std::log10 (std::max (1e-12, m)));
    }

    // Only the clear area moves; repainting all of it would redraw every glass panel too.
    repaint (clear.getSmallestIntegerContainer());
}

void CarveView::setClearArea (juce::Rectangle<float> area)
{
    clear = area;
    resized();
    repaint();
}

void CarveView::resized()
{
    if (clear.isEmpty())
        clear = getLocalBounds().toFloat();
    plot = clear.withTrimmedLeft (44.0f).withTrimmedRight (40.0f).withTrimmedTop (14.0f).withTrimmedBottom (24.0f);
    curveFreqs.resize (kCurvePoints);
    for (int i = 0; i < kCurvePoints; ++i)
        curveFreqs[(size_t) i] = freqForX (plot.getX() + plot.getWidth() * (float) i / (float) (kCurvePoints - 1));
}

float CarveView::xForFreq (float hz) const noexcept
{
    return plot.getX() + plot.getWidth() * std::log (hz / kMinFreq) / std::log (kMaxFreq / kMinFreq);
}

float CarveView::freqForX (float x) const noexcept
{
    return kMinFreq * std::pow (kMaxFreq / kMinFreq, (x - plot.getX()) / plot.getWidth());
}

float CarveView::yForKey (float db) const noexcept
{
    return juce::jmap (juce::jlimit (kKeyBottomDb, kKeyTopDb, db), kKeyBottomDb, kKeyTopDb, plot.getBottom(), plot.getY());
}

float CarveView::keyForY (float y) const noexcept { return juce::jmap (y, plot.getBottom(), plot.getY(), kKeyBottomDb, kKeyTopDb); }

float CarveView::yForCut (float db) const noexcept
{
    return juce::jmap (juce::jlimit (kCutBottomDb, 0.0f, db), 0.0f, kCutBottomDb, plot.getY(), plot.getBottom());
}

float CarveView::cutForY (float y) const noexcept { return juce::jmap (y, plot.getY(), plot.getBottom(), 0.0f, kCutBottomDb); }

juce::String CarveView::staticKey() const
{
    // The background and grid change with the size and the range (the shading outside it).
    return juce::String (getWidth()) + "x" + juce::String (getHeight()) + "|" + clear.toString()
         + "|" + juce::String (params.lowHz, 1) + "|" + juce::String (params.highHz, 1);
}

//==============================================================================
void CarveView::paint (juce::Graphics& g)
{
    drawStaticLayer (g);
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (clear.getSmallestIntegerContainer());
    paintKey (g);
    paintTrack (g);
    paintCut (g);
    paintHandles (g);
}

void CarveView::drawStaticLayer (juce::Graphics& g)
{
    // The background and grid only change with the size and the range, but the gradients are the
    // most expensive things on screen. Cache them, once per render scale: the screen and the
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

void CarveView::paintBackground (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff08090b), 0.0f, 0.0f, juce::Colours::black, 0.0f, b.getBottom(), false));
    g.fillAll();

    // Ambient light on black for the glass to pick up: amber from the top, violet from below,
    // the two colours Carve works in, and the accent faintly between.
    auto glow = [&] (juce::Point<float> c, float radius, juce::Colour colour)
    {
        g.setGradientFill (juce::ColourGradient (colour, c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true));
        g.fillRect (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c).getIntersection (b));
    };
    glow ({ b.getCentreX(), 0.0f }, b.getWidth() * 0.45f, colours::reduction.withAlpha (0.05f));
    glow ({ b.getCentreX(), b.getBottom() }, b.getWidth() * 0.5f, colours::sidechain.withAlpha (0.07f));
    glow ({ b.getWidth() * 0.15f, clear.getCentreY() }, b.getWidth() * 0.3f, colours::accent.withAlpha (0.05f));
}

void CarveView::paintGrid (juce::Graphics& g)
{
    // Outside the range nothing is cut: those parts of the spectrum step back.
    const float lowX = xForFreq (juce::jlimit (kMinFreq, kMaxFreq, params.lowHz));
    const float highX = xForFreq (juce::jlimit (kMinFreq, kMaxFreq, params.highHz));
    g.setColour (juce::Colours::black.withAlpha (0.45f));
    g.fillRect (juce::Rectangle<float>::leftTopRightBottom (plot.getX(), plot.getY(), juce::jmax (plot.getX(), lowX), plot.getBottom()));
    g.fillRect (juce::Rectangle<float>::leftTopRightBottom (juce::jmin (plot.getRight(), highX), plot.getY(), plot.getRight(), plot.getBottom()));

    for (float decade : { 10.0f, 100.0f, 1000.0f, 10000.0f })
        for (int m = 1; m <= 9; ++m)
        {
            const float f = decade * (float) m;
            if (f < kMinFreq || f > kMaxFreq)
                continue;
            g.setColour (m == 1 ? colours::gridStrong : colours::grid);
            g.fillRect (juce::Rectangle<float> (std::round (xForFreq (f)), plot.getY(), 1.0f, plot.getHeight()));
        }

    // The cut scale on the left, in amber; the key scale on the right, in violet.
    g.setFont (Fonts::get (10.0f));
    for (float db = 0.0f; db >= kCutBottomDb - 0.01f; db -= 6.0f)
    {
        const float y = std::round (yForCut (db));
        g.setColour (db == 0.0f ? colours::gridStrong.withMultipliedAlpha (1.6f) : colours::grid);
        g.fillRect (juce::Rectangle<float> (plot.getX(), y, plot.getWidth(), 1.0f));
        g.setColour (colours::reduction.withAlpha (0.55f));
        g.drawText (juce::String (juce::roundToInt (db)), juce::Rectangle<float> (clear.getX() + 4.0f, y - 6.0f, plot.getX() - clear.getX() - 10.0f, 12.0f),
                    juce::Justification::centredRight, false);
    }
    g.setColour (colours::sidechain.withAlpha (0.55f));
    for (float db = 0.0f; db >= kKeyBottomDb + 0.01f; db -= 18.0f)
        g.drawText (juce::String (juce::roundToInt (db)), juce::Rectangle<float> (plot.getRight() + 6.0f, yForKey (db) - 6.0f, 30.0f, 12.0f),
                    juce::Justification::centredLeft, false);

    g.setFont (Fonts::get (10.5f));
    g.setColour (colours::textFaint);
    for (float f : { 30.0f, 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f, 20000.0f })
    {
        const auto text = f >= 1000.0f ? juce::String ((int) (f / 1000.0f)) + "k" : juce::String ((int) f);
        g.drawText (text, juce::Rectangle<float> (xForFreq (f) - 20.0f, plot.getBottom() + 5.0f, 40.0f, 14.0f), juce::Justification::centred, false);
    }
}

void CarveView::paintKey (juce::Graphics& g)
{
    // One bar per band, as wide as a third of an octave less a gap. Bright above the threshold.
    const float bandWidth = plot.getWidth() * (float) (std::log (std::exp2 (1.0 / 3.0)) / std::log (kMaxFreq / kMinFreq));
    const float floorY = plot.getBottom();
    const float thresholdY = yForKey (params.thresholdDb);
    for (int k = 0; k < numActive; ++k)
    {
        const float level = key[(size_t) k];
        if (level <= kKeyBottomDb)
            continue;
        const float x = xForFreq ((float) dsp::Engine::bandHz (k));
        const float top = yForKey (level);
        auto bar = juce::Rectangle<float>::leftTopRightBottom (x - bandWidth * 0.36f, top, x + bandWidth * 0.36f, floorY);
        const bool inRange = dsp::Engine::rangeWeight (k, params.lowHz, params.highHz) > 0.5;
        g.setColour (colours::sidechain.withAlpha (inRange ? 0.30f : 0.12f));
        g.fillRoundedRectangle (bar, 2.0f);
        if (top < thresholdY && inRange)
        {
            g.setColour (colours::sidechain.withAlpha (0.85f));
            g.fillRoundedRectangle (bar.withBottom (thresholdY), 2.0f);
        }
    }
}

void CarveView::paintTrack (juce::Graphics& g)
{
    // A line through the band centres on the key's scale, so where it rises over a violet bar the
    // track covers the key: that gap is what Unmask cuts.
    juce::Path line;
    bool started = false;
    for (int k = 0; k < numActive; ++k)
    {
        const float x = xForFreq ((float) dsp::Engine::bandHz (k));
        if (x < plot.getX() || x > plot.getRight())
            continue;
        const float y = yForKey (track[(size_t) k]);
        if (! started)
            line.startNewSubPath (x, y), started = true;
        else
            line.lineTo (x, y);
    }
    if (! started)
        return;
    auto fill = line;
    fill.lineTo (fill.getCurrentPosition().x, plot.getBottom());
    fill.lineTo (xForFreq ((float) dsp::Engine::bandHz (0)), plot.getBottom());
    fill.closeSubPath();
    g.setColour (colours::text.withAlpha (0.05f));
    g.fillPath (fill);
    g.setColour (colours::text.withAlpha (0.6f));
    g.strokePath (line, juce::PathStrokeType (1.4f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void CarveView::paintCut (juce::Graphics& g)
{
    if (curveDb.empty())
        return;
    juce::Path line;
    for (size_t i = 0; i < curveFreqs.size(); ++i)
    {
        const float x = xForFreq (curveFreqs[i]);
        const float y = yForCut (curveDb[i]);
        if (i == 0) line.startNewSubPath (x, y);
        else        line.lineTo (x, y);
    }
    auto fill = line;
    fill.lineTo (plot.getRight(), plot.getY());
    fill.lineTo (plot.getX(), plot.getY());
    fill.closeSubPath();
    g.setColour (colours::reduction.withAlpha (0.30f));
    g.fillPath (fill);
    g.setColour (colours::reduction.withAlpha (0.25f));
    g.strokePath (line, juce::PathStrokeType (5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    g.setColour (colours::reduction);
    g.strokePath (line, juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

void CarveView::paintHandles (juce::Graphics& g)
{
    auto labelled = [&] (Handle h, float y, juce::Colour colour, const juce::String& text, bool alongTop)
    {
        const bool hot = hover == h || dragging == h;
        juce::Path dashed;
        juce::Path line;
        line.startNewSubPath (plot.getX(), y);
        line.lineTo (plot.getRight(), y);
        const float dashes[] = { 5.0f, 4.0f };
        juce::PathStrokeType (hot ? 1.6f : 1.1f).createDashedStroke (dashed, line, dashes, 2);
        g.setColour (colour.withAlpha (hot ? 1.0f : 0.7f));
        g.fillPath (dashed);
        g.setFont (Fonts::get (10.5f, Fonts::Weight::medium));
        g.drawText (text, juce::Rectangle<float> (plot.getRight() - 170.0f, alongTop ? y + 3.0f : y - 16.0f, 164.0f, 13.0f),
                    juce::Justification::centredRight, false);
    };
    // The threshold's label sits above its line and the depth's below; when the two lines come
    // close those would overlap, so each moves to the far side of its line.
    const float thresholdY = yForKey (params.thresholdDb), depthY = yForCut (-params.depthDb);
    const bool close = std::abs (thresholdY - depthY) < 20.0f;
    const bool thresholdBelow = close && thresholdY >= depthY;
    labelled (Handle::threshold, thresholdY, colours::sidechain, "Threshold " + formatDb (params.thresholdDb), thresholdBelow);
    labelled (Handle::depth, depthY, colours::reduction, "Depth " + formatDb (params.depthDb), ! thresholdBelow);

    for (auto [h, hz] : { std::pair { Handle::low, params.lowHz }, std::pair { Handle::high, params.highHz } })
    {
        const bool hot = hover == h || dragging == h;
        const float x = xForFreq (juce::jlimit (kMinFreq, kMaxFreq, hz));
        g.setColour (colours::accent.withAlpha (hot ? 1.0f : 0.75f));
        g.fillRect (juce::Rectangle<float> (x - (hot ? 1.0f : 0.5f), plot.getY(), hot ? 2.0f : 1.0f, plot.getHeight()));
        const auto grip = juce::Rectangle<float> (8.0f, 26.0f).withCentre ({ x, plot.getCentreY() });
        g.fillRoundedRectangle (grip, 4.0f);
        if (hot)
        {
            g.setFont (Fonts::get (10.5f, Fonts::Weight::medium));
            g.drawText (formatFrequency (hz), juce::Rectangle<float> (x - 50.0f, plot.getY() + 2.0f, 100.0f, 13.0f), juce::Justification::centred, false);
        }
    }
}

//==============================================================================
CarveView::Handle CarveView::handleAt (juce::Point<float> p) const
{
    if (! plot.expanded (4.0f).contains (p))
        return Handle::none;
    // The range edges win near their grips; the lines anywhere along them.
    for (auto [h, hz] : { std::pair { Handle::low, params.lowHz }, std::pair { Handle::high, params.highHz } })
        if (std::abs (p.x - xForFreq (juce::jlimit (kMinFreq, kMaxFreq, hz))) < kGrab)
            return h;
    const float dThreshold = std::abs (p.y - yForKey (params.thresholdDb));
    const float dDepth = std::abs (p.y - yForCut (-params.depthDb));
    if (dThreshold < kGrab && dThreshold <= dDepth)
        return Handle::threshold;
    if (dDepth < kGrab)
        return Handle::depth;
    return Handle::none;
}

juce::RangedAudioParameter* CarveView::paramFor (Handle h) const
{
    switch (h)
    {
        case Handle::threshold: return &threshold;
        case Handle::depth:     return &depth;
        case Handle::low:       return &low;
        case Handle::high:      return &high;
        case Handle::none:      break;
    }
    return nullptr;
}

void CarveView::setFromMouse (Handle h, juce::Point<float> p)
{
    float value = 0.0f;
    switch (h)
    {
        case Handle::threshold: value = keyForY (p.y); break;
        case Handle::depth:     value = -cutForY (p.y); break;
        case Handle::low:       value = juce::jmin (freqForX (p.x), plain (high)); break;
        case Handle::high:      value = juce::jmax (freqForX (p.x), plain (low)); break;
        case Handle::none:      return;
    }
    attachments[(size_t) ((int) h - 1)]->setValueAsPartOfGesture (value);
}

void CarveView::mouseMove (const juce::MouseEvent& e)
{
    const auto h = handleAt (e.position);
    if (h != hover)
    {
        hover = h;
        setMouseCursor (h == Handle::low || h == Handle::high ? juce::MouseCursor::LeftRightResizeCursor
                        : h == Handle::none                   ? juce::MouseCursor::NormalCursor
                                                              : juce::MouseCursor::UpDownResizeCursor);
        repaint (clear.getSmallestIntegerContainer());
    }
}

void CarveView::mouseExit (const juce::MouseEvent&)
{
    hover = Handle::none;
    repaint (clear.getSmallestIntegerContainer());
}

void CarveView::mouseDown (const juce::MouseEvent& e)
{
    const auto h = handleAt (e.position);
    auto* p = paramFor (h);
    if (p == nullptr)
        return;
    auto& attachment = *attachments[(size_t) ((int) h - 1)];
    if (e.mods.isAltDown())
    {
        attachment.setValueAsCompleteGesture (p->convertFrom0to1 (p->getDefaultValue()));
        return;
    }
    dragging = h;
    attachment.beginGesture();
    setFromMouse (h, e.position);
}

void CarveView::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging != Handle::none)
        setFromMouse (dragging, e.position);
}

void CarveView::mouseUp (const juce::MouseEvent&)
{
    if (dragging == Handle::none)
        return;
    attachments[(size_t) ((int) dragging - 1)]->endGesture();
    dragging = Handle::none;
}
} // namespace tide::carve
