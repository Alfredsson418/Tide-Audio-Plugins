// SPDX-License-Identifier: GPL-3.0-or-later
#include "SpectrumView.h"
#include "../Parameters.h"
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
      output ((size_t) SpectrumAnalyser::kNumPoints, -120.0f),
      sidechain ((size_t) SpectrumAnalyser::kNumPoints, -120.0f)
{
    setOpaque (true);
    setTitle ("Spectrum and band");
    setTooltip ("Drag an edge to set the band, drag inside it to move it. Double-click an edge to switch it on or off.");
}

void SpectrumView::setFrame (const std::vector<float>& outputLevels, const std::vector<float>& sidechainLevels,
                             float gainReductionDb, bool showSidechain)
{
    output = outputLevels;
    sidechain = sidechainLevels;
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
    if (sidechainVisible)
        paintSpectrum (g, sidechain, colours::sidechain, false);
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
    glow ({ bandCentre, clear.getCentreY() + clear.getHeight() * 0.25f }, b.getWidth() * 0.42f, colours::accent.withAlpha (0.13f));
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
        shade.addColour (t, colours::accent.withAlpha (0.15f * w));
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

void SpectrumView::paintSidechainFilters (juce::Graphics& g)
{
    auto marker = [&] (juce::RangedAudioParameter& on, juce::RangedAudioParameter& freq, bool isHighPass)
    {
        if (on.getValue() < 0.5f)
            return;
        const float x = xForFreq (freq.convertFrom0to1 (freq.getValue()));
        const float y = plot.getBottom();
        juce::Path tri;
        tri.addTriangle (x, y - 9.0f, x - 5.0f, y, x + 5.0f, y);
        g.setColour (colours::sidechain.withAlpha (0.9f));
        g.fillPath (tri);
        // Shade what the detector cannot hear.
        const auto deaf = (isHighPass ? plot.withRight (x) : plot.withLeft (x)).withTop (y - 18.0f).withBottom (y);
        g.setGradientFill (juce::ColourGradient (colours::sidechain.withAlpha (0.0f), 0.0f, deaf.getY(),
                                                 colours::sidechain.withAlpha (0.16f), 0.0f, deaf.getBottom(), false));
        g.fillRect (deaf);
    };
    marker (scHpfOn, scHpfFreq, true);
    marker (scLpfOn, scLpfFreq, false);
}

//==============================================================================
SpectrumView::Target SpectrumView::targetAt (juce::Point<float> p) const
{
    if (! clear.contains (p))
        return Target::none; // under the glass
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
        case Target::none:
            break;
    }
    repaint();
}

void SpectrumView::mouseUp (const juce::MouseEvent&)
{
    if (dragging == Target::low || dragging == Target::band)  low.freqAttachment.endGesture();
    if (dragging == Target::high || dragging == Target::band) high.freqAttachment.endGesture();
    dragging = Target::none;
}

void SpectrumView::mouseDoubleClick (const juce::MouseEvent& e)
{
    switch (targetAt (e.position))
    {
        case Target::low:  toggle (low.on); break;
        case Target::high: toggle (high.on); break;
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
} // namespace tide::press
