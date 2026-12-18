// SPDX-License-Identifier: GPL-3.0-or-later
#include "SpectrumView.h"
#include "../Parameters.h"
#include "../dsp/Filters.h"
#include "SpectrumAnalyser.h"

namespace tide::press
{
namespace
{
    constexpr float kTopDb = 6.0f, kBottomDb = -84.0f;     // spectrum scale
    constexpr float kResponseRangeDb = 30.0f;              // band response curve: 0 dB line to the bottom
    constexpr float kMinBandRatio = 1.06f;                 // edges never cross
    constexpr float kHandleGrab = 7.0f;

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
    repaint();
}

void SpectrumView::resized()
{
    plot = getLocalBounds().toFloat().reduced (1.0f).withTrimmedTop (22.0f).withTrimmedBottom (18.0f);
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
    return juce::jmap (db, kTopDb, kBottomDb, plot.getY(), plot.getBottom());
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
    g.fillAll (colours::window);
    paint::well (g, getLocalBounds().toFloat(), 6.0f);

    {
        juce::Graphics::ScopedSaveState clip (g);
        g.reduceClipRegion (plot.toNearestInt().withTop (getLocalBounds().getY()));
        paintGrid (g);
        if (sidechainVisible)
            paintSpectrum (g, sidechain, colours::sidechain, false);
        paintSpectrum (g, output, colours::text, true);
        paintBand (g);
        paintSidechainFilters (g);
    }

    // Frequency labels.
    g.setFont (Fonts::get (10.5f));
    g.setColour (colours::textFaint);
    for (float f : { 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f })
    {
        const float x = xForFreq (f);
        const auto text = f >= 1000.0f ? juce::String ((int) (f / 1000.0f)) + "k" : juce::String ((int) f);
        g.drawText (text, juce::Rectangle<float> (x - 20.0f, plot.getBottom() + 2.0f, 40.0f, 14.0f), juce::Justification::centred, false);
    }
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
        g.setColour (colours::grid);
        g.fillRect (juce::Rectangle<float> (plot.getX(), y, plot.getWidth(), 1.0f));
        g.setColour (colours::textFaint);
        g.drawText (juce::String ((int) db), juce::Rectangle<float> (plot.getRight() - 30.0f, y + 1.0f, 26.0f, 12.0f), juce::Justification::centredRight, false);
    }
}

void SpectrumView::paintSpectrum (juce::Graphics& g, const std::vector<float>& levels, juce::Colour colour, bool filled)
{
    juce::Path line;
    for (int i = 0; i < (int) levels.size(); ++i)
    {
        const float x = xForFreq (SpectrumAnalyser::frequencyAt (i));
        const float y = juce::jlimit (plot.getY() - 2.0f, plot.getBottom() + 2.0f, yForLevel (levels[(size_t) i]));
        if (i == 0) line.startNewSubPath (x, y);
        else        line.lineTo (x, y);
    }

    if (filled)
    {
        auto area = line;
        area.lineTo (plot.getRight(), plot.getBottom() + 2.0f);
        area.lineTo (plot.getX(), plot.getBottom() + 2.0f);
        area.closeSubPath();
        g.setGradientFill (juce::ColourGradient (colour.withAlpha (0.16f), 0.0f, plot.getY(), colour.withAlpha (0.03f), 0.0f, plot.getBottom(), false));
        g.fillPath (area);
    }

    g.setColour (colour.withAlpha (filled ? 0.75f : 0.55f));
    g.strokePath (line, juce::PathStrokeType (filled ? 1.3f : 1.0f, juce::PathStrokeType::curved));
}

void SpectrumView::paintBand (juce::Graphics& g)
{
    // 1. Band shading, fading with the crossover slopes.
    {
        juce::ColourGradient shade (colours::accent.withAlpha (0.0f), plot.getX(), 0.0f, colours::accent.withAlpha (0.0f), plot.getRight(), 0.0f, false);
        constexpr int stops = 96;
        for (int i = 1; i < stops; ++i)
        {
            const float t = (float) i / (float) stops;
            const float w = bandWeight (freqForX (plot.getX() + t * plot.getWidth()));
            shade.addColour (t, colours::accent.withAlpha (0.13f * w));
        }
        g.setGradientFill (shade);
        g.fillRect (plot);
    }

    // 2. Response: how the band is being pressed right now (gain reduction, makeup and mix included).
    const float mixAmount = mix.convertFrom0to1 (mix.getValue()) * 0.01f;
    const float makeupGain = juce::Decibels::decibelsToGain (makeup.convertFrom0to1 (makeup.getValue()));
    const float bandGain = 1.0f + mixAmount * (juce::Decibels::decibelsToGain (-gainReduction) * makeupGain - 1.0f);
    const float zeroY = plot.getY() + plot.getHeight() * 0.22f;
    const float pxPerDb = (plot.getBottom() - zeroY) / kResponseRangeDb;

    juce::Path response;
    const int steps = juce::jmax (64, (int) plot.getWidth() / 3);
    for (int i = 0; i <= steps; ++i)
    {
        const float x = plot.getX() + plot.getWidth() * (float) i / (float) steps;
        const float gain = 1.0f + (bandGain - 1.0f) * bandWeight (freqForX (x));
        const float y = zeroY - juce::Decibels::gainToDecibels (gain, -60.0f) * pxPerDb;
        if (i == 0) response.startNewSubPath (x, y);
        else        response.lineTo (x, y);
    }
    auto fill = response;
    fill.lineTo (plot.getRight(), zeroY);
    fill.lineTo (plot.getX(), zeroY);
    fill.closeSubPath();
    g.setColour (colours::reduction.withAlpha (0.20f));
    g.fillPath (fill);
    g.setColour (colours::reduction.withAlpha (0.9f));
    g.strokePath (response, juce::PathStrokeType (1.6f, juce::PathStrokeType::curved, juce::PathStrokeType::rounded));

    // 3. Edges and their handles.
    auto drawEdge = [&] (Edge& e, Target which, float x)
    {
        const bool on = e.isOn();
        const bool hot = hover == which || dragging == which;
        const auto colour = on ? colours::accent : colours::textFaint;

        g.setColour (colour.withAlpha (hot ? 0.95f : 0.6f));
        if (on)
            g.fillRect (juce::Rectangle<float> (x - 0.5f, plot.getY(), 1.0f + (hot ? 1.0f : 0.0f), plot.getHeight()));
        else
        {
            const float dashes[] = { 3.0f, 4.0f };
            g.drawDashedLine (juce::Line<float> (x, plot.getY(), x, plot.getBottom()), dashes, 2, 1.0f);
        }

        const auto label = on ? formatFrequency (e.hz()) + "  " + juce::String (dsp::dbPerOctaveForSlope (e.slopeIndex())) : "off";
        const auto font = Fonts::get (11.0f, Fonts::Weight::medium);
        const float w = juce::GlyphArrangement::getStringWidth (font, label) + 16.0f;
        auto pill = juce::Rectangle<float> (w, 17.0f).withCentre ({ x, plot.getY() - 11.0f });
        pill = pill.withX (juce::jlimit (2.0f, (float) getWidth() - w - 2.0f, pill.getX()));
        g.setColour (hot ? colour : colour.withAlpha (on ? 0.8f : 0.5f));
        g.fillRoundedRectangle (pill, 8.5f);
        g.setColour (on ? juce::Colours::black.withAlpha (0.85f) : colours::text);
        g.setFont (font);
        g.drawText (label, pill, juce::Justification::centred, false);
    };

    // Edges are drawn at their own position even when off (dimmed), so they stay grabbable.
    juce::Graphics::ScopedSaveState s (g);
    g.reduceClipRegion (getLocalBounds());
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
        const float y = plot.getBottom() - 2.0f;
        juce::Path tri;
        tri.addTriangle (x, y - 9.0f, x - 5.0f, y, x + 5.0f, y);
        g.setColour (colours::sidechain.withAlpha (0.9f));
        g.fillPath (tri);
        // Shade what the detector cannot hear.
        const auto deaf = isHighPass ? plot.withRight (x) : plot.withLeft (x);
        g.setColour (colours::sidechain.withAlpha (0.05f));
        g.fillRect (deaf.withTop (plot.getBottom() - 26.0f));
    };
    marker (scHpfOn, scHpfFreq, true);
    marker (scLpfOn, scLpfFreq, false);
}

//==============================================================================
SpectrumView::Target SpectrumView::targetAt (juce::Point<float> p) const
{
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
