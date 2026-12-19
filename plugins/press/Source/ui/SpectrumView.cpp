// SPDX-License-Identifier: GPL-3.0-or-later
#include "SpectrumView.h"
#include "../Parameters.h"
#include "Meters.h"
#include "tide_dsp/Filters.h"
#include <tide_analysis/tide_analysis.h>

namespace tide::press
{
namespace
{
    constexpr float kTopDb = 6.0f, kBottomDb = -84.0f; // spectrum scale
    constexpr float kResponseRangeDb = 24.0f;          // band response curve: 0 dB line down to the bottom of the clear area
    constexpr float kMinBandRatio = 1.06f;             // edges never cross
    constexpr float kHandleGrab = 7.0f;
    constexpr float kPillRow = 30.0f;                  // room above the plot for the edge labels
    constexpr float kLabelRow = 20.0f;                 // room below the plot for the frequency labels
    constexpr float kNeedleSwing = 40.0f;              // degrees either side of upright

    // Spread like a VU's scale: the first few dB, where most compression lives, get the most room.
    float needleAngle (float db) noexcept
    {
        const float t = std::sqrt (juce::jlimit (0.0f, 1.12f, db / tide::press::NeedleBallistics::kRangeDb));
        return juce::degreesToRadians (-kNeedleSwing + 2.0f * kNeedleSwing * t);
    }
    constexpr float kFilterLane = 64.0f;               // the side-chain filters' response: the bottom of the plot

    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, const char* id)
    {
        auto* p = s.getParameter (id);
        jassert (p != nullptr);
        return *p;
    }
} // namespace

SpectrumView::Edge::Edge (juce::AudioProcessorValueTreeState& s, const char* onId, const char* freqId, const char* slopeId)
    : on (param (s, onId)), freq (param (s, freqId)), slope (param (s, slopeId)), freqAttachment (freq, [] (float) {})
{
}

SpectrumView::SpectrumView (juce::AudioProcessorValueTreeState& s)
    : low (s, ids::lowOn, ids::lowFreq, ids::lowSlope),
      high (s, ids::highOn, ids::highFreq, ids::highSlope),
      makeup (param (s, ids::makeup)),
      mix (param (s, ids::mix)),
      scHpfOn (param (s, ids::scHpfOn)),
      scHpfFreq (param (s, ids::scHpfFreq)),
      scLpfOn (param (s, ids::scLpfOn)),
      scLpfFreq (param (s, ids::scLpfFreq)),
      hpfAttachment (scHpfFreq, [] (float) {}),
      lpfAttachment (scLpfFreq, [] (float) {}),
      output ((size_t) SpectrumAnalyser::kNumPoints, -120.0f),
      sidechain ((size_t) SpectrumAnalyser::kNumPoints, -120.0f),
      sidechainUnfiltered ((size_t) SpectrumAnalyser::kNumPoints, -120.0f)
{
    setOpaque (true);
    setTitle ("Spectrum and band");
    setTooltip ("Drag an edge to set the band, drag inside it to move it. Double-click an edge to switch it on or off. "
                "Violet: the key the detector hears, dashed before the side-chain filters. Drag the HP and LP pills to set "
                "the filters; double-click one to switch it on or off.");
}

void SpectrumView::setFrame (const std::vector<float>& outputLevels, const std::vector<float>& sidechainLevels,
                             const std::vector<float>& sidechainUnfilteredLevels, float gainReductionDb, bool showSidechain)
{
    output = outputLevels;
    sidechain = sidechainLevels;
    sidechainUnfiltered = sidechainUnfilteredLevels;
    gainReduction = gainReductionDb;
    sidechainVisible = showSidechain;
    // Only the clear area moves; repainting all of it would redraw every glass panel too.
    repaint (clear.getSmallestIntegerContainer());
}

void SpectrumView::setClearArea (juce::Rectangle<float> area)
{
    clear = area;
    resized();
    repaint();
}

void SpectrumView::resized()
{
    if (clear.isEmpty())
        clear = getLocalBounds().toFloat();

    // The whole level range fits in the clear area, so nothing live moves behind the glass.
    plot = getLocalBounds().toFloat().withTop (clear.getY() + kPillRow).withBottom (clear.getBottom() - kLabelRow);
    levelBottom = plot.getBottom();
}

float SpectrumView::xForFreq (float hz) const noexcept
{
    return plot.getX() + plot.getWidth() * std::log (hz / SpectrumAnalyser::kMinHz) / std::log (SpectrumAnalyser::kMaxHz / SpectrumAnalyser::kMinHz);
}

float SpectrumView::freqForX (float x) const noexcept
{
    const float t = (x - plot.getX()) / plot.getWidth();
    return SpectrumAnalyser::kMinHz * std::pow (SpectrumAnalyser::kMaxHz / SpectrumAnalyser::kMinHz, t);
}

float SpectrumView::yForLevel (float db) const noexcept
{
    return juce::jmap (db, kTopDb, kBottomDb, plot.getY(), levelBottom);
}

float SpectrumView::bandWeight (float hz) const noexcept
{
    // Magnitude of the mid band of the crossover pair (phase ignored: this is a picture, not a measurement).
    float w = 1.0f;
    if (low.isOn())
        w *= dsp::LinkwitzRiley::highpassMagnitude (hz / low.hz(), low.slopeIndex());
    if (high.isOn())
        w *= dsp::LinkwitzRiley::lowpassMagnitude (hz / high.hz(), high.slopeIndex());
    return w;
}

//==============================================================================
void SpectrumView::paint (juce::Graphics& g)
{
    drawStaticLayer (g);
    paintNeedle (g);
    if (sidechainVisible)
    {
        // The key before the filters, dashed and faint, when a filter takes something away.
        if (scHpfOn.getValue() >= 0.5f || scLpfOn.getValue() >= 0.5f)
        {
            juce::Path line;
            for (int i = 0; i < (int) sidechainUnfiltered.size(); ++i)
            {
                const juce::Point<float> pt { xForFreq (SpectrumAnalyser::frequencyAt (i)),
                                              juce::jlimit (plot.getY(), plot.getBottom(), yForLevel (sidechainUnfiltered[(size_t) i])) };
                if (i == 0) line.startNewSubPath (pt);
                else        line.lineTo (pt);
            }
            juce::Path dashed;
            const float dashes[] = { 3.0f, 3.0f };
            juce::PathStrokeType (1.0f).createDashedStroke (dashed, line, dashes, 2);
            g.setColour (colours::sidechain.withAlpha (0.4f));
            g.fillPath (dashed);
        }
        paintSpectrum (g, sidechain, colours::sidechain, false);
    }
    paintSpectrum (g, output, colours::text, true);
    paintBand (g);
    paintSidechainFilters (g);

    // Frequency labels in their own row under the plot.
    g.setFont (Fonts::get (10.5f));
    g.setColour (colours::textFaint);
    for (float f : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
    {
        const float x = xForFreq (f);
        const auto text = f >= 1000.0f ? juce::String ((int) (f / 1000.0f)) + "k" : juce::String ((int) f);
        g.drawText (text, juce::Rectangle<float> (x - 20.0f, plot.getBottom() + 3.0f, 40.0f, 14.0f), juce::Justification::centred, false);
    }
}

void SpectrumView::drawStaticLayer (juce::Graphics& g)
{
    // Background, glows, grid and band shading only change with the size and the band settings,
    // but they are the most expensive things on screen (large gradients). Cache them, once per
    // render scale: the screen and the quarter-size backdrop capture both paint this view.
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
        paintBandShading (lg);
        paintNeedleScale (lg);
        layer->key = key;
        layer->scale = scale;
    }
    g.drawImage (layer->image, getLocalBounds().toFloat());
}

juce::String SpectrumView::staticKey() const
{
    return juce::String (getWidth()) + "x" + juce::String (getHeight()) + "|" + clear.toString()
         + "|" + juce::String ((int) low.isOn()) + juce::String (low.hz()) + juce::String (low.slopeIndex())
         + "|" + juce::String ((int) high.isOn()) + juce::String (high.hz()) + juce::String (high.slopeIndex());
}

void SpectrumView::paintBackground (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    g.setGradientFill (juce::ColourGradient (juce::Colour (0xff08090a), 0.0f, 0.0f, juce::Colours::black, 0.0f, b.getBottom(), false));
    g.fillAll();

    // Ambient light on black for the glass to pick up: the accent around the band, violet low down and top right.
    auto glow = [&] (juce::Point<float> c, float radius, juce::Colour colour)
    {
        g.setGradientFill (juce::ColourGradient (colour, c.x, c.y, colour.withAlpha (0.0f), c.x + radius, c.y, true));
        g.fillRect (juce::Rectangle<float> (radius * 2.0f, radius * 2.0f).withCentre (c).getIntersection (b));
    };
    const float bandCentre = 0.5f * (xForFreq (low.isOn() ? low.hz() : kMinFreq) + xForFreq (high.isOn() ? high.hz() : kMaxFreq));
    glow ({ bandCentre, clear.getCentreY() + clear.getHeight() * 0.25f }, b.getWidth() * 0.42f, colours::accent.withAlpha (0.07f));
    glow ({ b.getWidth() * 0.12f, b.getBottom() }, b.getWidth() * 0.45f, colours::sidechain.withAlpha (0.10f));
    glow ({ b.getRight(), 0.0f }, b.getWidth() * 0.4f, colours::sidechain.withAlpha (0.06f));
}

void SpectrumView::paintGrid (juce::Graphics& g)
{
    for (float decade : { 10.0f, 100.0f, 1000.0f, 10000.0f })
        for (int m = 1; m <= 9; ++m)
        {
            const float f = decade * (float) m;
            if (f < SpectrumAnalyser::kMinHz || f > SpectrumAnalyser::kMaxHz)
                continue;
            g.setColour (m == 1 ? colours::gridStrong : colours::grid);
            g.fillRect (juce::Rectangle<float> (std::round (xForFreq (f)), plot.getY(), 1.0f, plot.getHeight()));
        }

    g.setFont (Fonts::get (10.0f));
    for (float db = 0.0f; db > kBottomDb; db -= 12.0f)
    {
        const float y = std::round (yForLevel (db));
        if (y > plot.getBottom() - 12.0f)
            break;
        g.setColour (colours::grid);
        g.fillRect (juce::Rectangle<float> (plot.getX(), y, plot.getWidth(), 1.0f));
        g.setColour (colours::textFaint);
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (plot.getRight() - 34.0f, y + 1.0f, 26.0f, 12.0f), juce::Justification::centredRight, false);
    }
}

void SpectrumView::paintSpectrum (juce::Graphics& g, const std::vector<float>& levels, juce::Colour colour, bool filled)
{
    const float bottom = plot.getBottom();
    juce::Path line;
    for (int i = 0; i < (int) levels.size(); ++i)
    {
        const float x = xForFreq (SpectrumAnalyser::frequencyAt (i));
        const float y = juce::jlimit (plot.getY(), bottom, yForLevel (levels[(size_t) i]));
        if (i == 0) line.startNewSubPath (x, y);
        else        line.lineTo (x, y);
    }

    if (filled)
    {
        // A coloured body under the line, ending at the bottom of the plot.
        auto area = line;
        area.lineTo (plot.getRight(), bottom);
        area.lineTo (plot.getX(), bottom);
        area.closeSubPath();
        g.setColour (colours::accent.withMultipliedSaturation (0.5f).withAlpha (0.20f));
        g.fillPath (area);
    }

    g.setColour (colour.withAlpha (filled ? 0.85f : 0.6f));
    g.strokePath (line, juce::PathStrokeType (filled ? 1.4f : 1.0f, juce::PathStrokeType::curved));
}

void SpectrumView::paintBandShading (juce::Graphics& g)
{
    // Band shading, fading with the crossover slopes. It runs the full height, so the top bar
    // and the panels below pick up the band's colour through the glass.
    juce::ColourGradient shade (colours::accent.withAlpha (0.0f), plot.getX(), 0.0f, colours::accent.withAlpha (0.0f), plot.getRight(), 0.0f, false);
    constexpr int stops = 96;
    for (int i = 1; i < stops; ++i)
    {
        const float t = (float) i / (float) stops;
        const float w = bandWeight (freqForX (plot.getX() + t * plot.getWidth()));
        shade.addColour (t, colours::accent.withAlpha (0.08f * w));
    }
    g.setGradientFill (shade);
    g.fillRect (plot.withY (0.0f).withBottom ((float) getHeight()));
}

void SpectrumView::paintBand (juce::Graphics& g)
{
    // 2. Response: how the band is being pressed right now (gain reduction, makeup and mix included).
    const float mixAmount = mix.convertFrom0to1 (mix.getValue()) * 0.01f;
    const float makeupGain = juce::Decibels::decibelsToGain (makeup.convertFrom0to1 (makeup.getValue()));
    const float bandGain = 1.0f + mixAmount * (juce::Decibels::decibelsToGain (-gainReduction) * makeupGain - 1.0f);
    const float zeroY = plot.getY() + plot.getHeight() * 0.14f;
    const float pxPerDb = (plot.getBottom() - 6.0f - zeroY) / kResponseRangeDb;

    juce::Path response;
    const int steps = juce::jmax (64, (int) plot.getWidth() / 3);
    for (int i = 0; i <= steps; ++i)
    {
        const float x = plot.getX() + plot.getWidth() * (float) i / (float) steps;
        const float gain = 1.0f + (bandGain - 1.0f) * bandWeight (freqForX (x));
        const float y = zeroY - juce::jmax (-kResponseRangeDb, juce::Decibels::gainToDecibels (gain, -60.0f)) * pxPerDb;
        if (i == 0) response.startNewSubPath (x, y);
        else        response.lineTo (x, y);
    }
    auto fill = response;
    fill.lineTo (plot.getRight(), zeroY);
    fill.lineTo (plot.getX(), zeroY);
    fill.closeSubPath();
    g.setColour (colours::reduction.withAlpha (0.22f));
    g.fillPath (fill);
    g.setColour (colours::reduction.withAlpha (0.25f));
    g.strokePath (response, juce::PathStrokeType (5.0f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded)); // glow
    g.setColour (colours::reduction.withAlpha (0.95f));
    g.strokePath (response, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // 3. Edges and their label pills (drawn at their own position even when off, so they stay grabbable).
    auto drawEdge = [&] (Edge& e, Target which, float x)
    {
        const bool on = e.isOn();
        const bool hot = hover == which || dragging == which;
        const auto colour = on ? colours::accent : colours::textFaint;
        const float top = plot.getY(), bottom = plot.getBottom();

        g.setColour (colour.withAlpha (hot ? 0.95f : 0.6f));
        if (on)
            g.fillRect (juce::Rectangle<float> (x - 0.5f, top, 1.0f + (hot ? 1.0f : 0.0f), bottom - top));
        else
        {
            const float dashes[] = { 3.0f, 4.0f };
            g.drawDashedLine (juce::Line<float> (x, top, x, bottom), dashes, 2, 1.0f);
        }

        const auto label = on ? formatFrequency (e.hz()) + "  " + juce::String (dsp::dbPerOctaveForSlope (e.slopeIndex())) : juce::String ("off");
        const auto font = Fonts::get (11.0f, Fonts::Weight::medium);
        const float w = juce::GlyphArrangement::getStringWidth (font, label) + 18.0f;
        auto pill = juce::Rectangle<float> (w, 19.0f).withCentre ({ x, plot.getY() - 13.0f });
        pill = pill.withX (juce::jlimit (4.0f, (float) getWidth() - w - 4.0f, pill.getX()));
        glass::paintCapsule (g, pill, pill.getHeight() * 0.5f, true, hot);
        if (on)
        {
            g.setColour (colours::accent.withAlpha (hot ? 0.45f : 0.30f));
            g.fillRoundedRectangle (pill.reduced (1.0f), pill.getHeight() * 0.5f - 1.0f);
        }
        g.setColour (on ? colours::text : colours::textDim);
        g.setFont (font);
        g.drawText (label, pill, juce::Justification::centred, false);
    };

    drawEdge (low, Target::low, xForFreq (low.hz()));
    drawEdge (high, Target::high, xForFreq (high.hz()));
}

float SpectrumView::keyFilterWeight (float hz) const noexcept
{
    // The side-chain filters are fourth-order Butterworths: |H| = 1 / sqrt (1 + (f / fc)^8).
    float w = 1.0f;
    if (scHpfOn.getValue() >= 0.5f)
        w /= std::sqrt (1.0f + std::pow (scHpfFreq.convertFrom0to1 (scHpfFreq.getValue()) / hz, 8.0f));
    if (scLpfOn.getValue() >= 0.5f)
        w /= std::sqrt (1.0f + std::pow (hz / scLpfFreq.convertFrom0to1 (scLpfFreq.getValue()), 8.0f));
    return w;
}

juce::Rectangle<float> SpectrumView::filterPill (bool highPass) const
{
    // Along the top of the filters' lane, at each filter's frequency; the low-pass steps aside
    // when the two would overlap.
    constexpr float w = 74.0f, h = 18.0f;
    const auto& freq = highPass ? scHpfFreq : scLpfFreq;
    const float y = plot.getBottom() - kFilterLane - h - 4.0f;
    auto pill = juce::Rectangle<float> (w, h).withCentre ({ xForFreq (freq.convertFrom0to1 (freq.getValue())), y + h * 0.5f });
    if (! highPass)
    {
        const auto hp = filterPill (true);
        if (pill.intersects (hp.expanded (2.0f, 0.0f)))
            pill.setX (hp.getRight() + 4.0f);
    }
    return pill.withX (juce::jlimit (plot.getX() + 2.0f, plot.getRight() - w - 2.0f, pill.getX()));
}

void SpectrumView::paintSidechainFilters (juce::Graphics& g)
{
    const bool hpOn = scHpfOn.getValue() >= 0.5f, lpOn = scLpfOn.getValue() >= 0.5f;
    if (hpOn || lpOn)
    {
        // The filters' response along the bottom of the plot: the violet line is how much of the
        // key the detector hears; the shaded part above it is what the filters take away.
        const float bottom = plot.getBottom(), top = bottom - kFilterLane;
        juce::Path curve, deaf;
        constexpr int steps = 160;
        for (int i = 0; i <= steps; ++i)
        {
            const float x = plot.getX() + plot.getWidth() * (float) i / (float) steps;
            const float y = bottom - kFilterLane * keyFilterWeight (freqForX (x));
            if (i == 0)
            {
                curve.startNewSubPath (x, y);
                deaf.startNewSubPath (x, top);
                deaf.lineTo (x, y);
            }
            else
            {
                curve.lineTo (x, y);
                deaf.lineTo (x, y);
            }
        }
        deaf.lineTo (plot.getRight(), top);
        deaf.closeSubPath();
        g.setGradientFill (juce::ColourGradient (colours::sidechain.withAlpha (0.05f), 0.0f, top,
                                                 colours::sidechain.withAlpha (0.22f), 0.0f, bottom, false));
        g.fillPath (deaf);
        g.setColour (colours::sidechain.withAlpha (0.85f));
        g.strokePath (curve, juce::PathStrokeType (1.4f));
    }

    // A pill per filter, draggable, dimmed while off.
    for (bool highPass : { true, false })
    {
        const bool on = highPass ? hpOn : lpOn;
        const auto t = highPass ? Target::hpf : Target::lpf;
        const bool hot = hover == t || dragging == t;
        const auto& freq = highPass ? scHpfFreq : scLpfFreq;
        const auto pill = filterPill (highPass);
        glass::paintCapsule (g, pill, pill.getHeight() * 0.5f, true, hot);
        if (on)
        {
            g.setColour (colours::sidechain.withAlpha (hot ? 0.45f : 0.30f));
            g.fillRoundedRectangle (pill.reduced (1.0f), pill.getHeight() * 0.5f - 1.0f);
        }
        g.setColour (on ? colours::text : colours::textFaint);
        g.setFont (Fonts::get (10.5f, Fonts::Weight::medium));
        const auto hz = juce::roundToInt (freq.convertFrom0to1 (freq.getValue()));
        const auto value = hz >= 1000 ? juce::String ((float) hz / 1000.0f, 1) + "k" : juce::String (hz);
        g.drawText ((highPass ? "HP " : "LP ") + (on ? value : juce::String ("off")), pill, juce::Justification::centred, false);
    }
}

//==============================================================================
SpectrumView::Target SpectrumView::targetAt (juce::Point<float> p) const
{
    if (! clear.contains (p))
        return Target::none; // under the glass
    if (filterPill (true).expanded (3.0f).contains (p))
        return Target::hpf;
    if (filterPill (false).expanded (3.0f).contains (p))
        return Target::lpf;
    const float xl = xForFreq (low.hz()), xh = xForFreq (high.hz());
    const float dl = std::abs (p.x - xl), dh = std::abs (p.x - xh);
    // The line itself, or the label pill above the plot.
    const float grab = p.y < plot.getY() ? 36.0f : kHandleGrab;
    if (juce::jmin (dl, dh) <= grab)
        return dl <= dh ? Target::low : Target::high;
    if (p.x > xl && p.x < xh)
        return Target::band;
    return Target::none;
}

void SpectrumView::mouseMove (const juce::MouseEvent& e)
{
    const auto t = targetAt (e.position);
    if (t != hover)
    {
        hover = t;
        setMouseCursor (t == Target::band ? juce::MouseCursor::DraggingHandCursor
                                          : (t == Target::none ? juce::MouseCursor::NormalCursor : juce::MouseCursor::LeftRightResizeCursor));
        repaint();
    }
}

void SpectrumView::mouseExit (const juce::MouseEvent&)
{
    hover = Target::none;
    repaint();
}

void SpectrumView::mouseDown (const juce::MouseEvent& e)
{
    dragging = targetAt (e.position);
    dragStartLow = low.hz();
    dragStartHigh = high.hz();
    dragStartX = e.position.x;
    if (dragging == Target::hpf || dragging == Target::lpf)
    {
        auto& freq = dragging == Target::hpf ? scHpfFreq : scLpfFreq;
        dragStartFilter = freq.convertFrom0to1 (freq.getValue());
        (dragging == Target::hpf ? hpfAttachment : lpfAttachment).beginGesture();
    }
    if (dragging == Target::low || dragging == Target::band)  low.freqAttachment.beginGesture();
    if (dragging == Target::high || dragging == Target::band) high.freqAttachment.beginGesture();
}

void SpectrumView::mouseDrag (const juce::MouseEvent& e)
{
    // Fine adjustment with Cmd/Ctrl/Alt, like the knobs.
    const float speed = e.mods.isCommandDown() || e.mods.isAltDown() ? 0.15f : 1.0f;
    const float x = dragStartX + (e.position.x - dragStartX) * speed;
    const float ratio = freqForX (x) / freqForX (dragStartX);

    switch (dragging)
    {
        case Target::low:
        {
            const float limit = high.isOn() ? high.hz() / kMinBandRatio : kMaxFreq;
            low.freqAttachment.setValueAsPartOfGesture (juce::jlimit (kMinFreq, limit, dragStartLow * ratio));
            break;
        }
        case Target::high:
        {
            const float limit = low.isOn() ? low.hz() * kMinBandRatio : kMinFreq;
            high.freqAttachment.setValueAsPartOfGesture (juce::jlimit (limit, kMaxFreq, dragStartHigh * ratio));
            break;
        }
        case Target::band:
        {
            // Move both edges, keeping the band's width in octaves.
            const float r = juce::jlimit (kMinFreq / dragStartLow, kMaxFreq / dragStartHigh, ratio);
            low.freqAttachment.setValueAsPartOfGesture (dragStartLow * r);
            high.freqAttachment.setValueAsPartOfGesture (dragStartHigh * r);
            break;
        }
        case Target::hpf:
        case Target::lpf:
            (dragging == Target::hpf ? hpfAttachment : lpfAttachment).setValueAsPartOfGesture (juce::jlimit (kMinFreq, kMaxFreq, dragStartFilter * ratio));
            break;
        case Target::none:
            break;
    }
    repaint();
}

void SpectrumView::mouseUp (const juce::MouseEvent&)
{
    if (dragging == Target::low || dragging == Target::band)  low.freqAttachment.endGesture();
    if (dragging == Target::high || dragging == Target::band) high.freqAttachment.endGesture();
    if (dragging == Target::hpf) hpfAttachment.endGesture();
    if (dragging == Target::lpf) lpfAttachment.endGesture();
    dragging = Target::none;
}

void SpectrumView::mouseDoubleClick (const juce::MouseEvent& e)
{
    switch (targetAt (e.position))
    {
        case Target::low:  toggle (low.on); break;
        case Target::high: toggle (high.on); break;
        case Target::hpf:  toggle (scHpfOn); break;
        case Target::lpf:  toggle (scLpfOn); break;
        case Target::band:
        case Target::none: break;
    }
}

void SpectrumView::toggle (juce::RangedAudioParameter& p)
{
    p.beginChangeGesture();
    p.setValueNotifyingHost (p.getValue() >= 0.5f ? 0.0f : 1.0f);
    p.endChangeGesture();
    repaint();
}
//==============================================================================
// The gain-reduction meter behind the spectrum: a faint moving-coil scale in the static layer,
// and a muted needle drawn under the curves, both kept inside the plot so nothing live sits under the glass.

juce::Point<float> SpectrumView::needlePivot() const noexcept
{
    return { plot.getCentreX(), plot.getBottom() + plot.getHeight() * 0.9f };
}

float SpectrumView::needleRadius() const noexcept
{
    return plot.getHeight() * 1.72f; // the arc's top a little under the plot's
}

void SpectrumView::paintNeedleScale (juce::Graphics& g)
{
    const auto c = needlePivot();
    const float r = needleRadius();
    const float range = NeedleBallistics::kRangeDb;

    juce::Path arc;
    arc.addCentredArc (c.x, c.y, r, r, 0.0f, needleAngle (0.0f), needleAngle (range), true);
    g.setColour (colours::text.withAlpha (0.10f));
    g.strokePath (arc, juce::PathStrokeType (1.0f));

    g.setFont (Fonts::get (10.0f));
    for (float db : { 0.0f, 1.0f, 2.0f, 3.0f, 4.0f, 5.0f, 6.0f, 8.0f, 10.0f, 15.0f, 20.0f })
    {
        const bool major = db == 0.0f || db == 3.0f || db == 6.0f || db == 10.0f || db == 20.0f;
        const float a = needleAngle (db);
        const juce::Point<float> dir (std::sin (a), -std::cos (a));
        g.setColour (colours::text.withAlpha (major ? 0.16f : 0.09f));
        g.drawLine (juce::Line<float> (c + dir * r, c + dir * (r + (major ? 7.0f : 4.0f))), 1.0f);
        if (major)
        {
            g.setColour (colours::text.withAlpha (0.20f));
            g.drawText (juce::String (juce::roundToInt (db)), juce::Rectangle<float> (24.0f, 12.0f).withCentre (c + dir * (r + 15.0f)),
                        juce::Justification::centred, false);
        }
    }
    g.setFont (Fonts::caption (9.5f));
    g.setColour (colours::reduction.withAlpha (0.22f));
    const auto under = c + juce::Point<float> (0.0f, -r * 0.8f);
    g.drawText ("GR dB", juce::Rectangle<float> (60.0f, 12.0f).withCentre (under), juce::Justification::centred, false);
}

void SpectrumView::paintNeedle (juce::Graphics& g)
{
    juce::Graphics::ScopedSaveState clip (g);
    g.reduceClipRegion (plot.getSmallestIntegerContainer());
    const auto c = needlePivot();
    const float a = needleAngle (juce::jmax (0.0f, needleDb));
    const juce::Point<float> dir (std::sin (a), -std::cos (a));
    const juce::Line<float> needle (c, c + dir * (needleRadius() + 5.0f));
    // Amber, as gain reduction always is, but greyed and faint, so the spectrum stays on top.
    const auto muted = colours::reduction.withMultipliedSaturation (0.45f);
    g.setColour (muted.withAlpha (0.08f));
    g.drawLine (needle, 6.0f);
    g.setColour (muted.withAlpha (0.42f));
    g.drawLine (needle, 1.5f);
}

} // namespace tide::press
