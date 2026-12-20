// SPDX-License-Identifier: GPL-3.0-or-later
#include "CarveView.h"

namespace tide::carve
{
namespace
{
    constexpr float kLatheFade = 0.5f; // the lathe stays quiet behind a busy display
    constexpr float kTopDb = 0.0f; // the level scale, dB RMS per band
    constexpr float kBottomDb = -72.0f;
    constexpr float kGrab = 7.0f;
    constexpr int kCurvePoints = 240;

    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const char* id)
    {
        auto* p = s.getParameter (id);
        jassert (p != nullptr);
        return *p;
    }

    float plain (const juce::RangedAudioParameter& p) { return p.convertFrom0to1 (p.getValue()); }

    const float kDashes[] = { 4.0f, 3.0f };

    void strokeDashed (juce::Graphics& g, const juce::Path& path, float width)
    {
        juce::Path dashed;
        juce::PathStrokeType (width).createDashedStroke (dashed, path, kDashes, 2);
        g.fillPath (dashed);
    }
} // namespace

CarveView::CarveView (juce::AudioProcessorValueTreeState& s)
    : threshold (param (s, ids::threshold)), depth (param (s, ids::depth)), low (param (s, ids::low)), high (param (s, ids::high))
{
    int i = 0;
    for (auto* p : { &threshold, &depth, &low, &high })
        attachments[(size_t) i++] = std::make_unique<juce::ParameterAttachment> (*p, [] (float) {});

    setOpaque (true);
    setTitle ("Carve");
    setTooltip ("Violet: the key. Blue: this track, dashed as it comes in and solid as it goes out. Amber: the cut between them. "
                "Drag the violet line for the threshold, the dotted amber line for the depth (the deepest the track can go) "
                "and the edges for the range. Option-click resets.");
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

    sampleBands (key, keyCurve);
    sampleBands (track, inCurve);

    // The track going out: coming in, through the cascade of bells, drawn from their analog
    // prototypes (the matched bells follow them closely).
    std::array<dsp::AnalogSection, dsp::kNumBands> sections {};
    std::array<bool, dsp::kNumBands> cutting {};
    for (int k = 0; k < numActive; ++k)
        if ((cutting[(size_t) k] = bells[(size_t) k] < -0.01f))
            sections[(size_t) k] = dsp::makePrototype (dsp::FilterType::bell, bells[(size_t) k], dsp::Engine::kBellQ, 0).sections[0];
    outCurve.resize (curveFreqs.size());
    for (size_t i = 0; i < curveFreqs.size(); ++i)
    {
        double m = 1.0;
        for (int k = 0; k < numActive; ++k)
            if (cutting[(size_t) k])
                m *= sections[(size_t) k].magnitudeSquared (curveFreqs[i] / dsp::Engine::bandHz (k));
        outCurve[i] = inCurve[i] + (float) (10.0 * std::log10 (std::max (1e-12, m)));
    }

    // The lathe turns at 33 1/3 rpm and cuts the groove under its stylus as deep as the deepest cut now.
    const double now = juce::Time::getMillisecondCounterHiRes() * 0.001;
    const float dt = lastFrameSeconds > 0.0 ? (float) juce::jlimit (0.0, 0.1, now - lastFrameSeconds) : 0.0f;
    lastFrameSeconds = now;
    discTurn = std::fmod (discTurn + juce::MathConstants<float>::twoPi * (100.0f / 3.0f / 60.0f) * dt, juce::MathConstants<float>::twoPi);
    // The head goes where the cut is: its centre of weight in log frequency, from the rim for the
    // lows to the label for the highs. It glides there, and stays put while nothing is cut.
    float deepest = 0.0f, weight = 0.0f, weightedBand = 0.0f;
    for (int k = 0; k < numActive; ++k)
    {
        const float cut = -juce::jmin (0.0f, bells[(size_t) k]);
        deepest = juce::jmax (deepest, cut);
        weight += cut;
        weightedBand += cut * (float) k; // the bands are evenly spaced in log frequency
    }
    const float strength = juce::jlimit (0.0f, 1.0f, deepest / juce::jmax (1.0f, params.depthDb));
    if (weight > 0.05f)
    {
        const float target = juce::jlimit (0.0f, 1.0f, weightedBand / weight / (float) juce::jmax (1, dsp::kNumBands - 1));
        headTravel += (target - headTravel) * (1.0f - std::exp (-dt / 0.08f));
    }
    const int step = grooveStepUnderStylus();
    if (lastGrooveStep < 0)
        lastGrooveStep = step;
    // Fill every step the disc passed under the stylus since the last frame, so the groove has no gaps.
    for (int k = lastGrooveStep; k != step; k = (k + kGrooveSteps - 1) % kGrooveSteps)
    {
        groove[(size_t) k] = strength;
        grooveTravel[(size_t) k] = headTravel;
    }
    groove[(size_t) step] = strength;
    grooveTravel[(size_t) step] = headTravel;
    lastGrooveStep = step;

    // Only the clear area moves; repainting all of it would redraw every glass panel too.
    repaint (clear.getSmallestIntegerContainer());
}

void CarveView::sampleBands (const std::array<float, dsp::kNumBands>& db, std::vector<float>& out) const
{
    // The bands sit a third of an octave apart, so their index is linear in log frequency: a
    // Catmull-Rom spline over the index runs smoothly through every band's value. Below the first
    // band the curve holds; past the last one in use it falls away.
    out.resize (curveFreqs.size());
    const int n = juce::jmax (1, numActive);
    auto at = [&] (int k) { return juce::jlimit (kBottomDb, kTopDb, db[(size_t) juce::jlimit (0, n - 1, k)]); };
    for (size_t i = 0; i < curveFreqs.size(); ++i)
    {
        const float u = 3.0f * std::log2 (curveFreqs[i] / (float) dsp::Engine::bandHz (0));
        if (u > (float) (n - 1) + 0.5f)
        {
            out[i] = kBottomDb;
            continue;
        }
        const float uc = juce::jlimit (0.0f, (float) (n - 1), u);
        const int k = juce::jmin ((int) uc, n - 2 < 0 ? 0 : n - 2);
        const float t = uc - (float) k;
        const float p0 = at (k - 1), p1 = at (k), p2 = at (k + 1), p3 = at (k + 2);
        const float v = 0.5f * ((2.0f * p1) + (-p0 + p2) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t * t
                                + (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t * t * t);
        out[i] = juce::jlimit (kBottomDb, kTopDb, v);
    }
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
    plot = clear.withTrimmedLeft (44.0f).withTrimmedRight (24.0f).withTrimmedTop (14.0f).withTrimmedBottom (24.0f);
    curveX.resize (kCurvePoints);
    curveFreqs.resize (kCurvePoints);
    for (int i = 0; i < kCurvePoints; ++i)
    {
        curveX[(size_t) i] = plot.getX() + plot.getWidth() * (float) i / (float) (kCurvePoints - 1);
        curveFreqs[(size_t) i] = freqForX (curveX[(size_t) i]);
    }
    for (auto* c : { &keyCurve, &inCurve, &outCurve })
        c->assign ((size_t) kCurvePoints, kBottomDb);
}

float CarveView::xForFreq (float hz) const noexcept
{
    return plot.getX() + plot.getWidth() * std::log (hz / kMinFreq) / std::log (kMaxFreq / kMinFreq);
}

float CarveView::freqForX (float x) const noexcept
{
    return kMinFreq * std::pow (kMaxFreq / kMinFreq, (x - plot.getX()) / plot.getWidth());
}

float CarveView::yForLevel (float db) const noexcept
{
    return juce::jmap (juce::jlimit (kBottomDb, kTopDb, db), kBottomDb, kTopDb, plot.getBottom(), plot.getY());
}

float CarveView::levelForY (float y) const noexcept { return juce::jmap (y, plot.getBottom(), plot.getY(), kBottomDb, kTopDb); }

float CarveView::curveAt (const std::vector<float>& curve, float x) const noexcept
{
    if (curve.size() < 2)
        return kBottomDb;
    const float pos = juce::jlimit (0.0f, (float) (curve.size() - 1), (x - plot.getX()) / plot.getWidth() * (float) (curve.size() - 1));
    const auto i = juce::jmin ((size_t) pos, curve.size() - 2);
    return juce::jmap (pos - (float) i, curve[i], curve[i + 1]);
}

bool CarveView::inRange (float x) const noexcept
{
    const float f = freqForX (x);
    return f >= params.lowHz && f <= params.highHz;
}

juce::String CarveView::staticKey() const
{
    // The background and grid change with the size, and the range's shading with the range and
    // the bands in use.
    return juce::String (getWidth()) + "x" + juce::String (getHeight()) + "|" + clear.toString()
         + "|" + juce::String (params.lowHz, 1) + "|" + juce::String (params.highHz, 1) + "|" + juce::String (numActive);
}

juce::Path CarveView::linePath (const std::vector<float>& curve) const
{
    juce::Path p;
    for (size_t i = 0; i < curve.size(); ++i)
    {
        const juce::Point<float> pt { curveX[i], yForLevel (curve[i]) };
        if (i == 0)
            p.startNewSubPath (pt);
        else
            p.lineTo (pt);
    }
    return p;
}

juce::Path CarveView::areaPath (const std::vector<float>& curve) const
{
    auto p = linePath (curve);
    if (p.isEmpty())
        return p;
    p.lineTo (curveX.back(), plot.getBottom());
    p.lineTo (curveX.front(), plot.getBottom());
    p.closeSubPath();
    return p;
}

//==============================================================================
void CarveView::paint (juce::Graphics& g)
{
    drawStaticLayer (g);
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (clear.getSmallestIntegerContainer());
    if constexpr (! tide::kLiteBuild)
        paintLathe (g);
    paintKey (g);
    paintTrack (g);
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
        if constexpr (! tide::kLiteBuild)
            paintLacquer (lg); // a character touch: the lite build leaves it out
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

    // Ambient light on black for the glass to pick up, in Carve's three colours: amber from the
    // top (the cut), violet from below (the key), and the blue of the track around the range,
    // where Carve works on it.
    auto glow = [&] (juce::Point<float> c, float radius, juce::Colour colour)
    {
        g.setGradientFill (juce::ColourGradient (colour, c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true));
        g.fillRect (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c).getIntersection (b));
    };
    glow ({ b.getCentreX(), 0.0f }, b.getWidth() * 0.45f, colours::reduction.withAlpha (0.05f));
    glow ({ b.getCentreX(), b.getBottom() }, b.getWidth() * 0.5f, colours::sidechain.withAlpha (0.07f));
    const float rangeCentre = 0.5f * (xForFreq (juce::jlimit (kMinFreq, kMaxFreq, params.lowHz)) + xForFreq (juce::jlimit (kMinFreq, kMaxFreq, params.highHz)));
    glow ({ rangeCentre, clear.getCentreY() + clear.getHeight() * 0.25f }, b.getWidth() * 0.42f, colours::accent.withAlpha (0.07f));
}

void CarveView::paintGrid (juce::Graphics& g)
{
    // The range, shaded faintly in blue by how far a cut can reach: even across the range, then
    // fading along the bells' skirts past its edges, where a full cut spills over. That is each
    // in-range band's bell (weighted as the engine weights it, Engine::rangeWeight) summed. It runs
    // the full height, so the header and the panels below pick up its colour through the glass.
    {
        constexpr int stops = 96;
        std::array<float, stops + 1> reach {};
        float most = 0.0f;
        const auto unit = dsp::makePrototype (dsp::FilterType::bell, -1.0, dsp::Engine::kBellQ, 0).sections[0];
        for (int i = 0; i <= stops; ++i)
        {
            const double f = freqForX (plot.getX() + plot.getWidth() * (float) i / (float) stops);
            double sum = 0.0;
            for (int k = 0; k < numActive; ++k)
                if (const double w = dsp::Engine::rangeWeight (k, params.lowHz, params.highHz); w > 0.0)
                    sum -= w * 10.0 * std::log10 (unit.magnitudeSquared (f / dsp::Engine::bandHz (k)));
            reach[(size_t) i] = (float) sum;
            most = std::max (most, (float) sum);
        }
        juce::ColourGradient shade (colours::accent.withAlpha (0.0f), plot.getX(), 0.0f, colours::accent.withAlpha (0.0f), plot.getRight(), 0.0f, false);
        for (int i = 1; i < stops; ++i)
        {
            // The overlapping bells ripple a little inside the range: the top of the sum reads as even.
            const float v = most > 0.0f ? juce::jmin (1.0f, reach[(size_t) i] / (0.8f * most)) : 0.0f;
            shade.addColour ((double) i / stops, colours::accent.withAlpha (0.08f * v));
        }
        g.setGradientFill (shade);
        g.fillRect (plot.withY (0.0f).withBottom ((float) getHeight()));
    }

    for (float decade : { 10.0f, 100.0f, 1000.0f, 10000.0f })
        for (int m = 1; m <= 9; ++m)
        {
            const float f = decade * (float) m;
            if (f < kMinFreq || f > kMaxFreq)
                continue;
            g.setColour (m == 1 ? colours::gridStrong : colours::grid);
            g.fillRect (juce::Rectangle<float> (std::round (xForFreq (f)), plot.getY(), 1.0f, plot.getHeight()));
        }

    // One level scale for the key and the track alike.
    g.setFont (Fonts::get (10.0f));
    for (int step = 0; step <= 6; ++step)
    {
        const float db = kTopDb - 12.0f * (float) step;
        const float y = std::round (yForLevel (db));
        g.setColour (step == 0 ? colours::gridStrong : colours::grid);
        g.fillRect (juce::Rectangle<float> (plot.getX(), y, plot.getWidth(), 1.0f));
        g.setColour (colours::textFaint);
        g.drawText (juce::String (juce::roundToInt (db)), juce::Rectangle<float> (clear.getX() + 4.0f, y - 6.0f, plot.getX() - clear.getX() - 10.0f, 12.0f),
                    juce::Justification::centredRight, false);
    }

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
    const auto area = areaPath (keyCurve);
    g.setColour (colours::sidechain.withAlpha (0.16f));
    g.fillPath (area);
    {
        // Brighter where the key is over the threshold inside the range: the part that cuts.
        juce::Graphics::ScopedSaveState s (g);
        const float lowX = xForFreq (juce::jlimit (kMinFreq, kMaxFreq, params.lowHz));
        const float highX = xForFreq (juce::jlimit (kMinFreq, kMaxFreq, params.highHz));
        g.reduceClipRegion (juce::Rectangle<float>::leftTopRightBottom (lowX, plot.getY(), highX, yForLevel (params.thresholdDb)).toNearestInt());
        g.setColour (colours::sidechain.withAlpha (0.42f));
        g.fillPath (area);
    }
    g.setColour (colours::sidechain.withAlpha (0.8f));
    g.strokePath (linePath (keyCurve), juce::PathStrokeType (1.4f));
}

void CarveView::paintTrack (juce::Graphics& g)
{
    if (inCurve.empty())
        return;

    // The cut: the area between the track coming in and going out. Both lines share the sample
    // points, so the area meets them exactly.
    juce::Path gap;
    gap.startNewSubPath (curveX.front(), yForLevel (inCurve.front()));
    for (size_t i = 1; i < inCurve.size(); ++i)
        gap.lineTo (curveX[i], yForLevel (inCurve[i]));
    for (size_t i = outCurve.size(); i-- > 0;)
        gap.lineTo (curveX[i], yForLevel (outCurve[i]));
    gap.closeSubPath();
    g.setColour (colours::reduction.withAlpha (0.5f));
    g.fillPath (gap);

    g.setColour (colours::accent.withAlpha (0.06f));
    g.fillPath (areaPath (outCurve));
    g.setColour (colours::accent.withAlpha (0.7f));
    strokeDashed (g, linePath (inCurve), 1.2f);
    g.setColour (colours::accent.brighter (0.3f));
    g.strokePath (linePath (outCurve), juce::PathStrokeType (1.8f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));
}

//==============================================================================
// Character: a record-cutting lathe. A lacquer disc turns behind the spectrum at 33 1/3 rpm. The
// cutting head rides a carriage across the disc to where Carve cuts, the rim for the lows and the
// label for the highs, and its stylus cuts the groove in amber, as deep as Carve's deepest cut.
// The groove behind it holds the last revolution: how much was cut, and where. The disc is in the
// cached layer; only the groove and the head are drawn each frame, inside the plot.

namespace
{
    constexpr float kStylusAngle = 0.55f;     // where the stylus sits on the disc, clockwise from the top
    constexpr float kRimRadius = 0.94f, kLabelRadius = 0.32f; // the head's travel, of the disc's radius
}

juce::Point<float> CarveView::discCentre() const noexcept { return { plot.getCentreX(), plot.getCentreY() + plot.getHeight() * 0.04f }; }
float CarveView::discRadius() const noexcept { return plot.getHeight() * 0.47f; }

int CarveView::grooveStepUnderStylus() const noexcept
{
    // The disc turns clockwise; the step under the stylus is the stylus's angle in the disc's frame.
    const float a = std::fmod (kStylusAngle - discTurn + 2.0f * juce::MathConstants<float>::twoPi, juce::MathConstants<float>::twoPi);
    return juce::jlimit (0, kGrooveSteps - 1, (int) (a / juce::MathConstants<float>::twoPi * (float) kGrooveSteps));
}

void CarveView::paintLacquer (juce::Graphics& g)
{
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (plot.getSmallestIntegerContainer());
    const auto c = discCentre();
    const float r = discRadius();
    auto circle = [&] (float radius) { return juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c); };

    g.setColour (juce::Colour (0xff0c0d10).withAlpha (kLatheFade * 0.75f));
    g.fillEllipse (circle (r));
    g.setColour (colours::text.withAlpha (kLatheFade * 0.12f));
    g.drawEllipse (circle (r).reduced (0.5f), 1.0f);
    // Faint grooves across the span the head travels, as on a cut record.
    for (float t = 0.30f; t < 0.975f; t += 0.03f)
    {
        g.setColour (colours::text.withAlpha (kLatheFade * 0.035f));
        g.drawEllipse (circle (r * t), 1.0f);
    }
    // The label and the spindle.
    g.setColour (colours::text.withAlpha (kLatheFade * 0.06f));
    g.fillEllipse (circle (r * 0.26f));
    g.setColour (colours::text.withAlpha (kLatheFade * 0.12f));
    g.drawEllipse (circle (r * 0.26f), 1.0f);
    g.fillEllipse (circle (3.0f));
}

void CarveView::paintLathe (juce::Graphics& g)
{
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (plot.getSmallestIntegerContainer());
    const auto c = discCentre();
    const float r = discRadius();
    auto radiusFor = [&] (float travel) { return r * (kRimRadius + (kLabelRadius - kRimRadius) * travel); };
    const float twoPi = juce::MathConstants<float>::twoPi;
    auto at = [&] (float angle, float radius) { return c + juce::Point<float> (std::sin (angle) * radius, -std::cos (angle) * radius); };

    // A mark on the label, so the disc is seen to turn.
    g.setColour (colours::text.withAlpha (kLatheFade * 0.16f));
    g.drawLine ({ at (discTurn, r * 0.08f), at (discTurn, r * 0.22f) }, 1.2f);

    // The carriage: the rail the head rides across the disc.
    g.setColour (colours::text.withAlpha (kLatheFade * 0.07f));
    g.drawLine ({ at (kStylusAngle, r * 1.25f), at (kStylusAngle, r * (kLabelRadius - 0.04f)) }, 5.0f);

    // The groove, each step at the radius it was cut, fading the further back it was cut and
    // faint where nothing was. The newest step joins the stylus.
    const int stylusStep = grooveStepUnderStylus();
    const float stepAngle = twoPi / (float) kGrooveSteps;
    for (int k = 0; k < kGrooveSteps; ++k)
    {
        const int age = (k - stylusStep + kGrooveSteps) % kGrooveSteps; // steps since the stylus passed: the disc turns clockwise
        if (age == kGrooveSteps - 1)
            continue; // the oldest step meets the newest: no segment between them
        const int next = (k + 1) % kGrooveSteps; // cut a step earlier
        const float fresh = 1.0f - (float) age / (float) kGrooveSteps;
        const float v = groove[(size_t) k];
        const auto from = at ((float) k * stepAngle + discTurn, radiusFor (grooveTravel[(size_t) k]));
        const auto to = at ((float) next * stepAngle + discTurn, radiusFor (grooveTravel[(size_t) next]));
        if (v > 0.01f)
        {
            g.setColour (colours::reduction.withAlpha (kLatheFade * (0.12f + 0.55f * v) * fresh));
            g.drawLine ({ from, to }, 1.0f + 2.5f * v);
        }
        else
        {
            g.setColour (colours::text.withAlpha (kLatheFade * 0.06f * fresh));
            g.drawLine ({ from, to }, 1.0f);
        }
    }

    // The cutting head: an arm in from beyond the disc, its body and the stylus on the groove.
    const float tipR = radiusFor (headTravel);
    const auto tip = at (kStylusAngle, tipR);
    const auto outward = (at (kStylusAngle, tipR + 1.0f) - tip);
    const juce::Point<float> along (outward.y, -outward.x); // the head sits across the rail
    juce::Path body;
    const juce::Point<float> n (-along.y, along.x);
    body.startNewSubPath (tip + along * 6.0f - n * 8.0f);
    body.lineTo (tip + along * 30.0f - n * 10.0f);
    body.lineTo (tip + along * 30.0f + n * 10.0f);
    body.lineTo (tip + along * 6.0f + n * 8.0f);
    body.closeSubPath();
    g.setColour (juce::Colour (0xff1a1c20).withAlpha (kLatheFade * 0.9f));
    g.fillPath (body);
    g.setColour (colours::text.withAlpha (kLatheFade * 0.2f));
    g.strokePath (body, juce::PathStrokeType (1.0f));
    const float now = groove[(size_t) stylusStep];
    g.drawLine ({ tip + along * 6.0f, tip }, 1.2f);
    g.setColour (now > 0.01f ? colours::reduction.withAlpha (kLatheFade * 0.4f + 0.6f * now) : colours::text.withAlpha (kLatheFade * 0.3f));
    g.fillEllipse (juce::Rectangle<float> (4.0f + 2.0f * now, 4.0f + 2.0f * now).withCentre (tip));
}

void CarveView::paintHandles (juce::Graphics& g)
{
    g.setFont (Fonts::get (10.5f, Fonts::Weight::medium));

    // The threshold, on the level scale.
    {
        const bool hot = hover == Handle::threshold || dragging == Handle::threshold;
        const float y = yForLevel (params.thresholdDb);
        juce::Path line;
        line.startNewSubPath (plot.getX(), y);
        line.lineTo (plot.getRight(), y);
        g.setColour (colours::sidechain.withAlpha (hot ? 1.0f : 0.7f));
        strokeDashed (g, line, hot ? 1.6f : 1.1f);
        g.drawText ("Threshold " + formatDb (params.thresholdDb), juce::Rectangle<float> (plot.getRight() - 170.0f, y - 16.0f, 164.0f, 13.0f),
                    juce::Justification::centredRight, false);
    }

    // The depth, as the floor the track can be cut down to: the track coming in, less the depth,
    // inside the range.
    {
        const bool hot = hover == Handle::depth || dragging == Handle::depth;
        juce::Path floor;
        bool drawing = false;
        float labelX = 0.0f, labelY = 0.0f;
        for (size_t i = 0; i < inCurve.size(); ++i)
        {
            const float level = inCurve[i] - params.depthDb;
            if (! inRange (curveX[i]) || inCurve[i] <= kBottomDb + 0.5f)
            {
                drawing = false;
                continue;
            }
            const juce::Point<float> pt { curveX[i], yForLevel (level) };
            if (! drawing)
                floor.startNewSubPath (pt), drawing = true;
            else
                floor.lineTo (pt);
            if (pt.y > labelY)
                labelX = pt.x, labelY = pt.y;
        }
        if (! floor.isEmpty())
        {
            juce::Path dotted;
            const float dots[] = { 1.5f, 3.0f };
            juce::PathStrokeType (hot ? 1.8f : 1.3f).createDashedStroke (dotted, floor, dots, 2);
            g.setColour (colours::reduction.withAlpha (hot ? 1.0f : 0.65f));
            g.fillPath (dotted);
            if (hot)
                g.drawText ("Depth " + formatDb (params.depthDb), juce::Rectangle<float> (labelX - 60.0f, labelY + 4.0f, 120.0f, 13.0f),
                            juce::Justification::centred, false);
        }
    }

    // The range edges: neutral, so the blue only ever means the track.
    for (auto [h, hz] : { std::pair { Handle::low, params.lowHz }, std::pair { Handle::high, params.highHz } })
    {
        const bool hot = hover == h || dragging == h;
        const float x = xForFreq (juce::jlimit (kMinFreq, kMaxFreq, hz));
        g.setColour (colours::text.withAlpha (hot ? 0.8f : 0.35f));
        g.fillRect (juce::Rectangle<float> (x - (hot ? 1.0f : 0.5f), plot.getY(), hot ? 2.0f : 1.0f, plot.getHeight()));
        const auto grip = juce::Rectangle<float> (8.0f, 26.0f).withCentre ({ x, plot.getCentreY() });
        g.setColour (colours::text.withAlpha (hot ? 0.95f : 0.6f));
        g.fillRoundedRectangle (grip, 4.0f);
        if (hot)
            g.drawText (formatFrequency (hz), juce::Rectangle<float> (x - 50.0f, plot.getY() + 2.0f, 100.0f, 13.0f), juce::Justification::centred, false);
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
    const float dThreshold = std::abs (p.y - yForLevel (params.thresholdDb));
    const float in = curveAt (inCurve, p.x);
    const float dDepth = inRange (p.x) && in > kBottomDb + 0.5f ? std::abs (p.y - yForLevel (in - params.depthDb)) : 1.0e9f;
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
        case Handle::threshold: value = levelForY (p.y); break;
        // How far under the track coming in, where the mouse is.
        case Handle::depth:     value = curveAt (inCurve, p.x) - levelForY (p.y); break;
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
