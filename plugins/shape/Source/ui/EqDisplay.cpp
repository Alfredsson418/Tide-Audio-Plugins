// SPDX-License-Identifier: GPL-3.0-or-later
#include "EqDisplay.h"
#include "../Parameters.h"
#include "Controls.h"
#include <tide_analysis/tide_analysis.h>

namespace tide::shape
{
namespace
{
    constexpr float kSpectrumTopDb = 6.0f, kSpectrumBottomDb = -90.0f;
    constexpr float kNodeRadius = 7.5f, kNodeGrab = 12.0f;
    constexpr float kRanges[] = { 6.0f, 12.0f, 24.0f };

    juce::RangedAudioParameter* param (juce::AudioProcessorValueTreeState& s, const juce::String& id)
    {
        auto* p = s.getParameter (id);
        jassert (p != nullptr);
        return p;
    }
} // namespace

EqDisplay::EqDisplay (juce::AudioProcessorValueTreeState& s)
    : phase (*param (s, ids::phase)),
      channels (*param (s, ids::channels))
{
    using F = ids::Field;
    for (int b = 0; b < dsp::kNumBands; ++b)
    {
        auto& band = bands[(size_t) b];
        band.on = param (s, ids::band (b, F::on));
        band.type = param (s, ids::band (b, F::type));
        band.freq = param (s, ids::band (b, F::freq));
        band.gain = param (s, ids::band (b, F::gain));
        band.q = param (s, ids::band (b, F::q));
        band.slope = param (s, ids::band (b, F::slope));
        band.placement = param (s, ids::band (b, F::placement));
        band.dynamic = param (s, ids::band (b, F::dynamic));
        band.range = param (s, ids::band (b, F::range));
        // The attachments only carry gestures; the display redraws every frame anyway.
        band.freqAttachment = std::make_unique<juce::ParameterAttachment> (*band.freq, [] (float) {});
        band.gainAttachment = std::make_unique<juce::ParameterAttachment> (*band.gain, [] (float) {});
        band.qAttachment = std::make_unique<juce::ParameterAttachment> (*band.q, [] (float) {});
    }

    setOpaque (true);
    setTitle ("EQ curve");
    setTooltip ("Drag a point to set its frequency and gain; scroll over it for Q. Double-click a point to switch "
                "its band on or off, or empty space to add a band. Option-click resets a band. Right-click for its type.");
}

void EqDisplay::setFrame (const std::vector<float>& preLevels, const std::vector<float>& postLevels, double sr, Analyzer mode)
{
    pre = preLevels;
    post = postLevels;
    analyzer = mode;
    if (! juce::approximatelyEqual (sr, sampleRate))
        sampleRate = sr;
    const auto before = cachedCurveKey;
    updateCurves();
    updateLiveCurves (cachedCurveKey != before);
    // Only the clear area moves; repainting all of it would redraw every glass panel too.
    repaint (clear.getSmallestIntegerContainer());
}

void EqDisplay::setClearArea (juce::Rectangle<float> area)
{
    clear = area;
    resized();
    repaint();
}

void EqDisplay::resized()
{
    if (clear.isEmpty())
        clear = getLocalBounds().toFloat();
    plot = clear.withTrimmedLeft (40.0f).withTrimmedRight (34.0f).withTrimmedTop (16.0f).withTrimmedBottom (24.0f);
    cachedCurveKey.clear();
}

void EqDisplay::setSelectedBand (int band)
{
    if (band != selected)
    {
        selected = band;
        repaint (clear.getSmallestIntegerContainer());
    }
}

void EqDisplay::select (int band)
{
    setSelectedBand (band);
    if (onSelectionChange)
        onSelectionChange (band);
}

//==============================================================================
float EqDisplay::rangeDb() const noexcept { return kRanges[juce::jlimit (0, 2, (int) range.getValue())]; }

float EqDisplay::xForFreq (float hz) const noexcept
{
    return plot.getX() + plot.getWidth() * std::log (hz / kMinFreq) / std::log (kMaxFreq / kMinFreq);
}

float EqDisplay::freqForX (float x) const noexcept
{
    return kMinFreq * std::pow (kMaxFreq / kMinFreq, (x - plot.getX()) / plot.getWidth());
}

float EqDisplay::yForDb (float db) const noexcept
{
    return plot.getCentreY() - db / rangeDb() * (plot.getHeight() * 0.5f - 8.0f);
}

float EqDisplay::dbForY (float y) const noexcept
{
    return (plot.getCentreY() - y) / (plot.getHeight() * 0.5f - 8.0f) * rangeDb();
}

float EqDisplay::yForSpectrum (float db) const noexcept
{
    return juce::jmap (db, kSpectrumTopDb, kSpectrumBottomDb, plot.getY(), plot.getBottom());
}

juce::Point<float> EqDisplay::nodePosition (int b) const
{
    const auto& band = bands[(size_t) b];
    const float y = dsp::typeUsesGain (band.filterType()) ? yForDb (band.db()) : yForDb (0.0f);
    return { xForFreq (band.hz()), juce::jlimit (plot.getY(), plot.getBottom(), y) };
}

int EqDisplay::nodeAt (juce::Point<float> p) const
{
    // Nearest node within reach; bands that are on win ties over ones that are off.
    int best = -1;
    float bestDistance = kNodeGrab;
    for (int pass = 0; pass < 2 && best < 0; ++pass)
        for (int b = 0; b < dsp::kNumBands; ++b)
        {
            if (bands[(size_t) b].isOn() != (pass == 0))
                continue;
            const float d = nodePosition (b).getDistanceFrom (p);
            if (d < bestDistance)
            {
                bestDistance = d;
                best = b;
            }
        }
    return best;
}

//==============================================================================
juce::String EqDisplay::curveKey() const
{
    juce::String key;
    key << plot.toString() << "|" << sampleRate << "|" << phase.getValue() << "|" << channels.getValue();
    for (const auto& b : bands)
        key << "|" << (int) b.isOn() << ":" << b.type->getValue() << ":" << b.freq->getValue() << ":" << b.gain->getValue()
            << ":" << b.q->getValue() << ":" << b.slope->getValue() << ":" << b.placement->getValue()
            << ":" << b.dynamic->getValue() << ":" << b.range->getValue();
    return key;
}

dsp::PhaseMode EqDisplay::phaseMode() const { return (dsp::PhaseMode) juce::roundToInt (phase.convertFrom0to1 (phase.getValue())); }

void EqDisplay::computeCurve (const Band& band, float gainDb, std::vector<float>& curve) const
{
    const auto mode = phaseMode();
    const int points = (int) curveFreqs.size();
    curve.assign ((size_t) points, 0.0f);
    const auto type = band.filterType();
    const auto proto = dsp::makePrototype (type, gainDb, band.qValue(), band.slopeIndex());
    const double fc = dsp::clampFrequency (band.hz(), sampleRate);
    if (mode == dsp::PhaseMode::linear)
    {
        for (int i = 0; i < points; ++i)
        {
            const double f = curveFreqs[(size_t) i];
            curve[(size_t) i] = f < 0.5 * sampleRate ? (float) (10.0 * std::log10 (std::max (1e-30, proto.magnitudeSquared (f / fc)))) : 0.0f;
        }
        return;
    }

    std::array<dsp::Coeffs, dsp::kMaxSections> sections;
    const int n = dsp::designBand (proto, type, mode, fc, sampleRate, sections);
    for (int i = 0; i < points; ++i)
    {
        const double omega = 2.0 * dsp::kPi * std::min ((double) curveFreqs[(size_t) i], 0.4999 * sampleRate) / sampleRate;
        double m = 1.0;
        for (int s = 0; s < n; ++s)
            m *= sections[(size_t) s].magnitudeSquared (omega);
        curve[(size_t) i] = (float) (10.0 * std::log10 (std::max (1e-30, m)));
    }
}

void EqDisplay::updateLiveCurves (bool staticChanged)
{
    const auto mode = phaseMode();
    const auto channelMode = (dsp::ChannelMode) juce::roundToInt (channels.convertFrom0to1 (channels.getValue()));
    bool anyLive = false, changed = staticChanged;
    for (int b = 0; b < dsp::kNumBands; ++b)
    {
        const auto& band = bands[(size_t) b];
        const float move = dynamicDb[(size_t) b];
        const bool isLive = band.isOn() && band.isDynamic (mode) && std::abs (move) > 0.05f;
        if (isLive && (staticChanged || ! live[(size_t) b] || std::abs (move - liveCurveDb[(size_t) b]) > 0.05f))
        {
            computeCurve (band, band.db() + move, liveCurves[(size_t) b]);
            liveCurveDb[(size_t) b] = move;
            changed = true;
        }
        changed = changed || isLive != live[(size_t) b];
        live[(size_t) b] = isLive;
        anyLive = anyLive || isLive;
    }
    if (! changed)
        return;

    liveSumFirst = sumFirst;
    liveSumSecond = sumSecond;
    if (! anyLive)
        return;
    for (int b = 0; b < dsp::kNumBands; ++b)
    {
        if (! live[(size_t) b])
            continue;
        const int placement = bands[(size_t) b].placementIndex();
        const bool split = channelMode != dsp::ChannelMode::stereo && placement != 0;
        const auto& from = bandCurves[(size_t) b];
        const auto& to = liveCurves[(size_t) b];
        for (size_t i = 0; i < liveSumFirst.size() && i < to.size(); ++i)
        {
            const float d = to[i] - from[i];
            if (! split || placement == 1) liveSumFirst[i] += d;
            if (! split || placement == 2) liveSumSecond[i] += d;
        }
    }
}

void EqDisplay::updateCurves()
{
    const auto key = curveKey();
    if (key == cachedCurveKey)
        return;
    cachedCurveKey = key;

    const int points = juce::jmax (64, (int) plot.getWidth() / 3);
    curveFreqs.resize ((size_t) points);
    for (int i = 0; i < points; ++i)
        curveFreqs[(size_t) i] = freqForX (plot.getX() + plot.getWidth() * (float) i / (float) (points - 1));

    const auto mode = (dsp::PhaseMode) juce::roundToInt (phase.convertFrom0to1 (phase.getValue()));
    const auto channelMode = (dsp::ChannelMode) juce::roundToInt (channels.convertFrom0to1 (channels.getValue()));
    sumFirst.assign ((size_t) points, 0.0f);
    sumSecond.assign ((size_t) points, 0.0f);
    sumsDiffer = false;

    for (int b = 0; b < dsp::kNumBands; ++b)
    {
        const auto& band = bands[(size_t) b];
        auto& curve = bandCurves[(size_t) b];

        // Each band's own curve is drawn even when it is off (faintly, while it is selected).
        computeCurve (band, band.db(), curve);
        if (band.isDynamic (mode))
            computeCurve (band, band.db() + band.rangeDb(), rangeCurves[(size_t) b]);
        else
            rangeCurves[(size_t) b].clear();

        if (! band.isOn())
            continue;
        const int placement = band.placementIndex();
        const bool split = channelMode != dsp::ChannelMode::stereo && placement != 0;
        sumsDiffer = sumsDiffer || split;
        for (int i = 0; i < points; ++i)
        {
            if (! split || placement == 1) sumFirst[(size_t) i] += curve[(size_t) i];
            if (! split || placement == 2) sumSecond[(size_t) i] += curve[(size_t) i];
        }
    }
}

//==============================================================================
void EqDisplay::paint (juce::Graphics& g)
{
    drawStaticLayer (g);

    {
        juce::Graphics::ScopedSaveState s (g);
        g.reduceClipRegion (plot.toNearestInt());
        if (analyzer == Analyzer::prePost)
            paintSpectrum (g, pre, false);
        if (analyzer != Analyzer::off)
            paintSpectrum (g, post, true);
        paintCurves (g);
    }
    paintNodes (g);

    const int readout = dragging >= 0 ? dragging : hover;
    if (readout >= 0)
        paintReadout (g, readout);
}

void EqDisplay::drawStaticLayer (juce::Graphics& g)
{
    // Background, glow and grid change only with the size and the scale, but large gradients are the
    // most expensive things on screen. Cache them once per render scale: the screen and the
    // quarter-size backdrop capture both paint this view.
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
        layer->key = key;
        layer->scale = scale;
    }
    g.drawImage (layer->image, getLocalBounds().toFloat());
}

juce::String EqDisplay::staticKey() const
{
    return juce::String (getWidth()) + "x" + juce::String (getHeight()) + "|" + clear.toString() + "|" + range.getValue().toString();
}

void EqDisplay::paintBackground (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff0a090b), 0.0f, 0.0f, juce::Colours::black, 0.0f, b.getBottom(), false));
    g.fillAll();

    // Ambient light on black for the glass to pick up: the accent rising from below the curve,
    // and the band colours faintly along the bottom, where the band strip sits.
    auto glow = [&] (juce::Point<float> c, float radius, juce::Colour colour)
    {
        g.setGradientFill (juce::ColourGradient (colour, c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true));
        g.fillRect (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c).getIntersection (b));
    };
    glow ({ b.getCentreX(), clear.getBottom() }, b.getWidth() * 0.45f, colours::accent.withAlpha (0.10f));
    glow ({ b.getRight(), 0.0f }, b.getWidth() * 0.35f, colours::accent.withAlpha (0.05f));
    for (int i = 0; i < dsp::kNumBands; ++i)
        glow ({ b.getWidth() * (0.06f + 0.11f * (float) i), b.getBottom() }, b.getWidth() * 0.12f, bandColour (i).withAlpha (0.06f));
}

void EqDisplay::paintGrid (juce::Graphics& g)
{
    for (float decade : { 10.0f, 100.0f, 1000.0f, 10000.0f })
        for (int m = 1; m <= 9; ++m)
        {
            const float f = decade * (float) m;
            if (f < kMinFreq || f > kMaxFreq)
                continue;
            g.setColour (m == 1 ? colours::gridStrong : colours::grid);
            g.fillRect (juce::Rectangle<float> (std::round (xForFreq (f)), plot.getY(), 1.0f, plot.getHeight()));
        }

    // EQ scale on the left; the 0 dB line stands out.
    const float span = rangeDb();
    const float step = span / 4.0f;
    g.setFont (Fonts::get (10.0f));
    for (float db = -span; db <= span + 0.01f; db += step)
    {
        const float y = std::round (yForDb (db));
        g.setColour (std::abs (db) < 0.01f ? colours::gridStrong.withMultipliedAlpha (1.6f) : colours::grid);
        g.fillRect (juce::Rectangle<float> (plot.getX(), y, plot.getWidth(), 1.0f));
        g.setColour (colours::textFaint);
        const auto label = (db > 0.0f ? "+" : "") + juce::String (juce::roundToInt (db));
        g.drawText (label, juce::Rectangle<float> (clear.getX() + 4.0f, y - 6.0f, plot.getX() - clear.getX() - 9.0f, 12.0f), juce::Justification::centredRight, false);
    }

    // Analyser scale on the right, fainter.
    g.setColour (colours::textFaint.withMultipliedAlpha (0.7f));
    g.setFont (Fonts::get (9.0f));
    for (float db = 0.0f; db >= kSpectrumBottomDb + 1.0f; db -= 18.0f)
        g.drawText (juce::String (juce::roundToInt (db)), juce::Rectangle<float> (plot.getRight() + 5.0f, yForSpectrum (db) - 6.0f, 28.0f, 12.0f),
                    juce::Justification::centredLeft, false);

    g.setFont (Fonts::get (10.5f));
    g.setColour (colours::textFaint);
    for (float f : { 30.0f, 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f, 20000.0f })
    {
        const float x = xForFreq (f);
        const auto text = f >= 1000.0f ? juce::String ((int) (f / 1000.0f)) + "k" : juce::String ((int) f);
        g.drawText (text, juce::Rectangle<float> (x - 20.0f, plot.getBottom() + 5.0f, 40.0f, 14.0f), juce::Justification::centred, false);
    }
}

void EqDisplay::paintSpectrum (juce::Graphics& g, const std::vector<float>& levels, bool filled)
{
    if (levels.empty())
        return;
    juce::Path line;
    for (int i = 0; i < (int) levels.size(); ++i)
    {
        const float x = xForFreq (SpectrumAnalyser::frequencyAt (i));
        const float y = juce::jlimit (plot.getY(), plot.getBottom() + 2.0f, yForSpectrum (levels[(size_t) i]));
        if (i == 0) line.startNewSubPath (x, y);
        else        line.lineTo (x, y);
    }

    if (filled)
    {
        auto area = line;
        area.lineTo (plot.getRight(), plot.getBottom() + 2.0f);
        area.lineTo (plot.getX(), plot.getBottom() + 2.0f);
        area.closeSubPath();
        // A flat fill: a gradient clipped to this path cost as much as all the glass together.
        g.setColour (colours::text.withAlpha (0.055f));
        g.fillPath (area);
        g.setColour (colours::text.withAlpha (0.28f));
        g.strokePath (line, juce::PathStrokeType (1.0f));
    }
    else
    {
        g.setColour (colours::accent.withAlpha (0.35f));
        g.strokePath (line, juce::PathStrokeType (1.0f));
    }
}

void EqDisplay::paintCurves (juce::Graphics& g)
{
    if (curveFreqs.empty())
        return;
    const float zeroY = yForDb (0.0f);
    const float lo = plot.getY() - 4.0f, hi = plot.getBottom() + 4.0f;

    auto pathFor = [&] (const std::vector<float>& db)
    {
        juce::Path p;
        for (size_t i = 0; i < curveFreqs.size(); ++i)
        {
            const float x = xForFreq (curveFreqs[i]);
            const float y = juce::jlimit (lo, hi, yForDb (db[i]));
            if (i == 0) p.startNewSubPath (x, y);
            else        p.lineTo (x, y);
        }
        return p;
    };

    // Each band in its colour, filled towards 0 dB, as in Logic's Channel EQ.
    for (int b = 0; b < dsp::kNumBands; ++b)
    {
        const bool on = bands[(size_t) b].isOn();
        const bool focus = b == selected || b == hover || b == dragging;
        if (! on && ! focus)
            continue;
        const auto colour = bandColour (b);
        const auto curve = pathFor (bandCurves[(size_t) b]);
        if (on)
        {
            auto fill = curve;
            fill.lineTo (plot.getRight(), zeroY);
            fill.lineTo (plot.getX(), zeroY);
            fill.closeSubPath();
            // The fill brightens with what the band is working on.
            g.setColour (colour.withAlpha ((focus ? 0.20f : 0.11f) + 0.21f * bandEnergy[(size_t) b]));
            g.fillPath (fill);
        }
        g.setColour (colour.withAlpha (on ? (focus ? 0.95f : 0.55f) : 0.35f));
        if (on)
            g.strokePath (curve, juce::PathStrokeType (focus ? 1.6f : 1.1f));

        // A dynamic band: dashed where its range ends (while in focus), and where its gain is now,
        // with the stretch between filled amber while it cuts and in its colour while it boosts.
        if (on && focus && ! rangeCurves[(size_t) b].empty())
        {
            juce::Path dashed;
            const float dashes[] = { 2.0f, 3.0f };
            juce::PathStrokeType (1.0f).createDashedStroke (dashed, pathFor (rangeCurves[(size_t) b]), dashes, 2);
            g.setColour (colour.withAlpha (0.6f));
            g.fillPath (dashed);
        }
        if (live[(size_t) b])
        {
            const auto& from = bandCurves[(size_t) b];
            const auto& to = liveCurves[(size_t) b];
            auto between = pathFor (to);
            for (size_t i = from.size(); i-- > 0;)
                between.lineTo (xForFreq (curveFreqs[i]), juce::jlimit (lo, hi, yForDb (from[i])));
            between.closeSubPath();
            const bool cutting = liveCurveDb[(size_t) b] < 0.0f;
            g.setColour ((cutting ? colours::reduction : colour).withAlpha (0.38f));
            g.fillPath (between);
            g.setColour ((cutting ? colours::reduction : colour).withAlpha (0.9f));
            g.strokePath (pathFor (to), juce::PathStrokeType (1.3f));
        }
        else
        {
            juce::Path dashed;
            const float dashes[] = { 4.0f, 4.0f };
            juce::PathStrokeType (1.0f).createDashedStroke (dashed, curve, dashes, 2);
            g.fillPath (dashed);
        }
    }

    // The summed curve: what the signal actually gets. With bands split between channels, the
    // second channel's sum is dashed.
    auto drawSum = [&] (const std::vector<float>& sum, bool dashedLine)
    {
        const auto p = pathFor (sum);
        // The glow breathes with the output level.
        g.setColour (colours::accent.withAlpha (0.20f + 0.20f * outputEnergy));
        g.strokePath (p, juce::PathStrokeType (5.5f + 3.0f * outputEnergy, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
        g.setColour (juce::Colours::white.withAlpha (0.92f));
        if (dashedLine)
        {
            juce::Path dashed;
            const float dashes[] = { 7.0f, 5.0f };
            juce::PathStrokeType (2.0f).createDashedStroke (dashed, p, dashes, 2);
            g.fillPath (dashed);
        }
        else
            g.strokePath (p, juce::PathStrokeType (2.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
    };
    const bool anyLive = std::any_of (live.begin(), live.end(), [] (bool l) { return l; });
    if (sumsDiffer)
        drawSum (anyLive ? liveSumSecond : sumSecond, true);
    drawSum (anyLive ? liveSumFirst : sumFirst, false);

    if (sumsDiffer)
    {
        const bool ms = juce::roundToInt (channels.convertFrom0to1 (channels.getValue())) == 2;
        g.setFont (Fonts::get (10.5f, Fonts::Weight::medium));
        g.setColour (colours::textDim);
        g.drawText (ms ? juce::String ("Mid ") + juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x94")) + "   Side - -"
                       : juce::String ("Left ") + juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x94")) + "   Right - -",
                    plot.withHeight (16.0f).translated (-8.0f, 4.0f), juce::Justification::topRight, false);
    }
}

void EqDisplay::paintNodes (juce::Graphics& g)
{
    // Off bands first, so the live ones sit on top.
    for (int pass = 0; pass < 2; ++pass)
        for (int b = 0; b < dsp::kNumBands; ++b)
        {
            const auto& band = bands[(size_t) b];
            if (band.isOn() != (pass == 1))
                continue;
            const auto c = nodePosition (b);
            const bool focus = b == hover || b == dragging;
            // Live nodes pulse in size with their band's energy.
            const float energy = band.isOn() ? bandEnergy[(size_t) b] : 0.0f;
            const float r = kNodeRadius + (focus ? 1.5f : 0.0f) + 1.2f * energy;
            const auto circle = juce::Rectangle<float> (r * 2.0f, r * 2.0f).withCentre (c);
            const auto colour = bandColour (b);

            if (band.isOn())
            {
                // A halo that swells and fades with the music around the band's frequency.
                if (energy > 0.01f)
                {
                    const float haloRadius = r + 7.0f + 24.0f * energy;
                    juce::ColourGradient halo (colour.withAlpha (0.7f * energy), c.x, c.y,
                                               colour.withAlpha (0.0f), c.x + haloRadius, c.y, true);
                    halo.addColour (r / haloRadius, colour.withAlpha (0.6f * energy));
                    halo.addColour (0.6, colour.withAlpha (0.16f * energy));
                    g.setGradientFill (halo);
                    g.fillEllipse (juce::Rectangle<float> (haloRadius * 2.0f, haloRadius * 2.0f).withCentre (c));
                }
                g.setColour (colour.withAlpha (0.30f));
                g.fillEllipse (circle.expanded (3.0f));
                g.setColour (colour);
                g.fillEllipse (circle);
                g.setColour (juce::Colours::white.withAlpha (0.55f));
                g.drawEllipse (circle.reduced (0.5f), 1.0f);
                g.setColour (juce::Colour (0xff121214));
            }
            else
            {
                g.setColour (juce::Colours::black.withAlpha (0.55f));
                g.fillEllipse (circle);
                g.setColour (colour.withAlpha (focus ? 0.9f : 0.5f));
                g.drawEllipse (circle.reduced (0.75f), 1.5f);
            }
            g.setFont (Fonts::get (10.0f, Fonts::Weight::semibold));
            g.drawText (juce::String (b + 1), circle, juce::Justification::centred, false);

            if (b == selected)
            {
                g.setColour (colour.withAlpha (0.85f));
                g.drawEllipse (circle.expanded (4.0f), 1.2f);
            }

            // Where a dynamic band's gain has gone: a line from its node to a small dot.
            if (live[(size_t) b])
            {
                const float y = juce::jlimit (plot.getY(), plot.getBottom(), yForDb (band.db() + liveCurveDb[(size_t) b]));
                const auto tone = liveCurveDb[(size_t) b] < 0.0f ? colours::reduction : colour;
                const float edge = y > c.y ? circle.getBottom() + 2.0f : circle.getY() - 2.0f;
                if (std::abs (y - c.y) > r + 3.0f)
                {
                    g.setColour (tone.withAlpha (0.7f));
                    g.drawLine (c.x, edge, c.x, y, 1.5f);
                }
                g.setColour (tone);
                g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ c.x, y }));
            }
        }
}

void EqDisplay::paintReadout (juce::Graphics& g, int b)
{
    const auto& band = bands[(size_t) b];
    const auto type = band.filterType();
    juce::String text = formatFrequency (band.hz());
    if (dsp::typeUsesGain (type))
        text << "   " << formatGain (band.db());
    text << "   Q " << formatQ (band.qValue());

    const auto font = Fonts::get (11.0f, Fonts::Weight::medium);
    const float w = juce::GlyphArrangement::getStringWidth (font, text) + 22.0f;
    const auto c = nodePosition (b);
    auto pill = juce::Rectangle<float> (w, 20.0f).withCentre ({ c.x, c.y - 24.0f });
    if (pill.getY() < clear.getY() + 2.0f)
        pill.setY (c.y + 16.0f);
    pill = pill.withX (juce::jlimit (clear.getX() + 4.0f, clear.getRight() - w - 4.0f, pill.getX()));

    g.setColour (juce::Colours::black.withAlpha (0.65f));
    g.fillRoundedRectangle (pill, 10.0f);
    glass::paintCapsule (g, pill, 10.0f, true);
    g.setColour (bandColour (b));
    g.fillEllipse (juce::Rectangle<float> (6.0f, 6.0f).withCentre ({ pill.getX() + 11.0f, pill.getCentreY() }));
    g.setColour (colours::text);
    g.setFont (font);
    g.drawText (text, pill.withTrimmedLeft (12.0f), juce::Justification::centred, false);
}

//==============================================================================
void EqDisplay::mouseMove (const juce::MouseEvent& e)
{
    const int n = clear.contains (e.position) ? nodeAt (e.position) : -1;
    if (n != hover)
    {
        hover = n;
        setMouseCursor (n >= 0 ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
        repaint (clear.getSmallestIntegerContainer());
    }
}

void EqDisplay::mouseExit (const juce::MouseEvent&)
{
    hover = -1;
    repaint (clear.getSmallestIntegerContainer());
}

void EqDisplay::mouseDown (const juce::MouseEvent& e)
{
    // A click on the dB scale cycles the display range.
    if (e.position.x < plot.getX() && clear.contains (e.position) && e.position.y < plot.getBottom())
    {
        range = ((int) range.getValue() + 1) % 3;
        cachedCurveKey.clear();
        repaint();
        return;
    }

    const int n = clear.contains (e.position) ? nodeAt (e.position) : -1;
    if (n < 0)
        return;
    select (n);

    if (e.mods.isPopupMenu())
    {
        showBandMenu (n);
        return;
    }

    auto& band = bands[(size_t) n];
    if (e.mods.isAltDown())
    {
        // Back to where the band started; type and on/off stay.
        for (auto* p : { band.freq, band.gain, band.q })
        {
            p->beginChangeGesture();
            p->setValueNotifyingHost (p->getDefaultValue());
            p->endChangeGesture();
        }
        return;
    }

    dragging = n;
    dragTurnedOn = false;
    dragAnchor = e.position;
    dragAnchorNode = nodePosition (n);
    band.freqAttachment->beginGesture();
    if (dsp::typeUsesGain (band.filterType()))
        band.gainAttachment->beginGesture();
}

void EqDisplay::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging < 0)
        return;
    auto& band = bands[(size_t) dragging];

    // Dragging a band that is off switches it on, as in Logic.
    if (! band.isOn() && ! dragTurnedOn && e.getDistanceFromDragStart() > 2)
    {
        band.on->beginChangeGesture();
        band.on->setValueNotifyingHost (1.0f);
        band.on->endChangeGesture();
        dragTurnedOn = true;
    }

    const float speed = e.mods.isCommandDown() ? 0.15f : 1.0f;
    auto delta = (e.position - dragAnchor) * speed;
    if (e.mods.isShiftDown()) // constrain to the larger movement
        (std::abs (delta.x) > std::abs (delta.y) ? delta.y : delta.x) = 0.0f;
    const auto pos = dragAnchorNode + delta;

    band.freqAttachment->setValueAsPartOfGesture (juce::jlimit (kMinFreq, kMaxFreq, freqForX (pos.x)));
    if (dsp::typeUsesGain (band.filterType()))
        band.gainAttachment->setValueAsPartOfGesture (juce::jlimit (-kMaxGainDb, kMaxGainDb, dbForY (pos.y)));
    repaint (clear.getSmallestIntegerContainer());
}

void EqDisplay::mouseUp (const juce::MouseEvent&)
{
    if (dragging < 0)
        return;
    auto& band = bands[(size_t) dragging];
    band.freqAttachment->endGesture();
    if (dsp::typeUsesGain (band.filterType()))
        band.gainAttachment->endGesture();
    dragging = -1;
}

void EqDisplay::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (! plot.contains (e.position))
        return;
    if (const int n = nodeAt (e.position); n >= 0)
        toggle (n);
    else
        addBandAt (e.position);
}

void EqDisplay::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& wheel)
{
    // Q of the band under the pointer, or of the selected band.
    const int n = clear.contains (e.position) && nodeAt (e.position) >= 0 ? nodeAt (e.position) : selected;
    if (n < 0)
        return;
    auto& band = bands[(size_t) n];
    const float delta = (wheel.isReversed ? -wheel.deltaY : wheel.deltaY) * (e.mods.isCommandDown() ? 0.4f : 2.0f);
    band.qAttachment->setValueAsCompleteGesture (juce::jlimit (kMinQ, kMaxQ, band.qValue() * std::exp (delta)));
    hover = n;
    repaint (clear.getSmallestIntegerContainer());
}

void EqDisplay::toggle (int b)
{
    auto* p = bands[(size_t) b].on;
    p->beginChangeGesture();
    p->setValueNotifyingHost (p->getValue() >= 0.5f ? 0.0f : 1.0f);
    p->endChangeGesture();
    select (b);
}

void EqDisplay::addBandAt (juce::Point<float> pos)
{
    // Use a free band whose type suits the spot: the bells first, then whatever is left.
    for (int b : { 2, 3, 4, 5, 1, 6, 0, 7 })
    {
        auto& band = bands[(size_t) b];
        if (band.isOn())
            continue;
        band.freqAttachment->setValueAsCompleteGesture (juce::jlimit (kMinFreq, kMaxFreq, freqForX (pos.x)));
        if (dsp::typeUsesGain (band.filterType()))
            band.gainAttachment->setValueAsCompleteGesture (juce::jlimit (-kMaxGainDb, kMaxGainDb, dbForY (pos.y)));
        toggle (b);
        return;
    }
}

void EqDisplay::showBandMenu (int b)
{
    auto& band = bands[(size_t) b];
    juce::PopupMenu menu;
    menu.addSectionHeader ("Band " + juce::String (b + 1));
    menu.addItem (1, "On", true, band.isOn());
    menu.addSeparator();
    const int current = (int) band.filterType();
    for (int t = 0; t < typeNames().size(); ++t)
        menu.addItem (100 + t, typeNames()[t], true, t == current);
    if (dsp::typeUsesSlope (band.filterType()))
    {
        juce::PopupMenu slopes;
        for (int s = 0; s < slopeNames().size(); ++s)
            slopes.addItem (200 + s, slopeNames()[s], true, s == band.slopeIndex());
        menu.addSubMenu ("Slope", slopes);
    }

    menu.showMenuAsync (juce::PopupMenu::Options().withMousePosition(),
                        [this, b, safe = juce::Component::SafePointer<EqDisplay> (this)] (int result) {
                            if (safe == nullptr || result <= 0)
                                return;
                            auto& bnd = bands[(size_t) b];
                            auto set = [] (juce::RangedAudioParameter* p, float plainValue)
                            {
                                p->beginChangeGesture();
                                p->setValueNotifyingHost (p->convertTo0to1 (plainValue));
                                p->endChangeGesture();
                            };
                            if (result == 1)
                                toggle (b);
                            else if (result >= 200)
                                set (bnd.slope, (float) (result - 200));
                            else if (result >= 100)
                                set (bnd.type, (float) (result - 100));
                        });
}
} // namespace tide::shape
