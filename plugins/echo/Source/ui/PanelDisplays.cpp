// SPDX-License-Identifier: GPL-3.0-or-later
#include "PanelDisplays.h"

namespace tide::echo
{
namespace
{
    constexpr float kMinHz = 20.0f, kMaxHz = 20000.0f;
    constexpr float kRangeDb = 36.0f;
    constexpr float kDuckRangeDb = 24.0f;              // the amber curtain reaches the bottom here
    constexpr float kKeyTopDb = 0.0f, kKeyBottomDb = -60.0f; // the threshold's range
} // namespace

void FilterCurve::setParams (const dsp::EngineParams& p)
{
    const auto k = juce::String ((int) p.lowCutOn) + juce::String (p.lowCutHz, 1) + "|" + juce::String ((int) p.highCutOn)
                 + juce::String (p.highCutHz, 1) + "|" + juce::String (p.feedback, 3);
    if (k == key)
        return;
    key = k;
    params = p;
    repaint();
}

float FilterCurve::xForFreq (float hz) const noexcept
{
    return (float) getWidth() * std::log (hz / kMinHz) / std::log (kMaxHz / kMinHz);
}

float FilterCurve::magnitude (float hz, int repeat) const noexcept
{
    // Analog magnitudes: this is a picture, close to the digital filters below ~15 kHz.
    float m = 1.0f;
    if (params.lowCutOn)
        m *= dsp::Svf::highpassMagnitude (hz / params.lowCutHz);
    if (params.highCutOn)
        m *= dsp::Svf::lowpassMagnitude (hz / params.highCutHz);
    return std::pow (m, (float) repeat) * std::pow (juce::jlimit (0.0f, 1.0f, params.feedback), (float) (repeat - 1));
}

void FilterCurve::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    paint::well (g, b, 6.0f);
    const auto plot = b.reduced (1.0f, 4.0f);

    g.setColour (colours::grid);
    for (float f : { 100.0f, 1000.0f, 10000.0f })
        g.fillRect (juce::Rectangle<float> (std::round (xForFreq (f)), plot.getY(), 1.0f, plot.getHeight()));
    for (float db = -12.0f; db > -kRangeDb; db -= 12.0f)
        g.fillRect (juce::Rectangle<float> (plot.getX(), std::round (plot.getY() + plot.getHeight() * -db / kRangeDb), plot.getWidth(), 1.0f));

    const int steps = juce::jmax (32, getWidth() / 3);
    for (int repeat = kRepeatsShown; repeat >= 1; --repeat)
    {
        juce::Path curve;
        for (int i = 0; i <= steps; ++i)
        {
            const float x = plot.getX() + plot.getWidth() * (float) i / (float) steps;
            const float hz = kMinHz * std::pow (kMaxHz / kMinHz, (x - plot.getX()) / plot.getWidth());
            const float db = juce::jmax (-kRangeDb - 2.0f, juce::Decibels::gainToDecibels (magnitude (hz, repeat), -100.0f));
            const float y = plot.getY() + plot.getHeight() * -db / kRangeDb;
            if (i == 0) curve.startNewSubPath (x, y);
            else        curve.lineTo (x, y);
        }
        const float alpha = repeat == 1 ? 1.0f : 0.55f / (float) (repeat - 1);
        if (repeat == 1)
        {
            auto fill = curve;
            fill.lineTo (plot.getRight(), plot.getBottom() + 4.0f);
            fill.lineTo (plot.getX(), plot.getBottom() + 4.0f);
            fill.closeSubPath();
            g.setGradientFill (juce::ColourGradient (colours::accent.withAlpha (0.22f), 0.0f, plot.getY(),
                                                     colours::accent.withAlpha (0.0f), 0.0f, plot.getBottom(), false));
            g.fillPath (fill);
        }
        g.setColour (colours::accent.withAlpha (alpha));
        g.strokePath (curve, juce::PathStrokeType (repeat == 1 ? 1.6f : 1.1f, juce::PathStrokeType::curved));
    }

    g.setFont (Fonts::get (9.5f));
    g.setColour (colours::textFaint);
    g.drawText ("1st", plot.reduced (6.0f, 2.0f), juce::Justification::topRight, false);
    g.drawText (juce::String (kRepeatsShown) + "th", plot.reduced (6.0f, 2.0f), juce::Justification::bottomRight, false);
}

//==============================================================================
DuckHistory::DuckHistory (juce::RangedAudioParameter& t)
    : threshold (t),
      thresholdAttachment (t, [this] (float) { repaint(); }),
      points ((size_t) (kSeconds * kPointsPerSecond))
{
    setTitle ("Ducking history");
    setTooltip ("The key's level over the last seconds, the threshold (drag it, double-click to reset) and, "
                "in amber, how far the repeats are pulled down.");
}

void DuckHistory::update (float duckDb, float keyDb, bool isExternal, float dt)
{
    // The readout: instant attack, ~120 ms fall, so it follows the ducker without jitter.
    shown = duckDb >= shown ? duckDb : shown + (duckDb - shown) * (1.0f - std::exp (-dt / 0.12f));
    external = isExternal;

    pending.duck = juce::jmax (pending.duck, duckDb);
    pending.key = juce::jmax (pending.key, keyDb);
    accumulated += dt;
    const float step = 1.0f / kPointsPerSecond;
    if (accumulated < step)
        return;

    // Catch up if a frame was late, so the time axis stays honest.
    for (int n = juce::jmin ((int) points.size(), (int) (accumulated / step)); n > 0; --n)
    {
        points[(size_t) head] = pending;
        head = (head + 1) % (int) points.size();
    }
    accumulated = std::fmod (accumulated, step);
    pending = {};
    repaint();
}

juce::Rectangle<float> DuckHistory::plotArea() const noexcept
{
    return getLocalBounds().toFloat().reduced (1.0f, 4.0f);
}

float DuckHistory::yForKey (float db) const noexcept
{
    const auto a = plotArea();
    return juce::jmap (juce::jlimit (kKeyBottomDb, kKeyTopDb, db), kKeyTopDb, kKeyBottomDb, a.getY(), a.getBottom());
}

float DuckHistory::keyForY (float y) const noexcept
{
    const auto a = plotArea();
    return juce::jlimit (kKeyBottomDb, kKeyTopDb, juce::jmap (y, a.getY(), a.getBottom(), kKeyTopDb, kKeyBottomDb));
}

bool DuckHistory::nearThreshold (float y) const noexcept
{
    return std::abs (y - yForKey (threshold.convertFrom0to1 (threshold.getValue()))) < 6.0f;
}

void DuckHistory::paint (juce::Graphics& g)
{
    const auto b = getLocalBounds().toFloat();
    paint::well (g, b, 6.0f);
    const auto area = plotArea();

    const int n = (int) points.size();
    const float dx = area.getWidth() / (float) (n - 1);
    auto at = [&] (int i) -> const Point& { return points[(size_t) ((head + i) % n)]; }; // 0 = oldest

    // The ducking, hanging from the top, under the key so the key stays readable.
    juce::Path curtain;
    curtain.startNewSubPath (area.getX(), area.getY());
    for (int i = 0; i < n; ++i)
        curtain.lineTo (area.getX() + dx * (float) i, area.getY() + area.getHeight() * juce::jlimit (0.0f, 1.0f, at (i).duck / kDuckRangeDb));
    curtain.lineTo (area.getRight(), area.getY());
    curtain.closeSubPath();
    g.setGradientFill (juce::ColourGradient (colours::reduction.withAlpha (0.42f), 0.0f, area.getY(),
                                             colours::reduction.withAlpha (0.12f), 0.0f, area.getBottom(), false));
    g.fillPath (curtain);

    // The key: violet when it is the side chain, the input's neutral otherwise.
    const auto keyColour = external ? colours::sidechain : colours::textDim;
    juce::Path key;
    for (int i = 0; i < n; ++i)
    {
        const float x = area.getX() + dx * (float) i, y = yForKey (at (i).key);
        if (i == 0) key.startNewSubPath (x, y);
        else        key.lineTo (x, y);
    }
    g.setColour (keyColour.withAlpha (0.9f));
    g.strokePath (key, juce::PathStrokeType (1.2f));

    // The threshold.
    const float thrY = yForKey (threshold.convertFrom0to1 (threshold.getValue()));
    const float dashes[] = { 4.0f, 3.0f };
    g.setColour ((hot || dragging) ? colours::reduction : colours::reduction.withAlpha (0.6f));
    g.drawDashedLine (juce::Line<float> (area.getX(), thrY, area.getRight(), thrY), dashes, 2, (hot || dragging) ? 1.5f : 1.0f);

    g.setFont (Fonts::get (10.5f, Fonts::Weight::medium));
    g.setColour (shown > 0.1f ? colours::reduction : colours::textFaint);
    g.drawText (shown > 0.1f ? juce::String (-shown, 1) + " dB" : juce::String ("0 dB"),
                area.reduced (6.0f, 1.0f), juce::Justification::bottomRight, false);
}

void DuckHistory::mouseMove (const juce::MouseEvent& e)
{
    const bool h = nearThreshold (e.position.y);
    setMouseCursor (h ? juce::MouseCursor::UpDownResizeCursor : juce::MouseCursor::NormalCursor);
    if (h != hot)
    {
        hot = h;
        repaint();
    }
}

void DuckHistory::mouseExit (const juce::MouseEvent&)
{
    hot = false;
    repaint();
}

void DuckHistory::mouseDown (const juce::MouseEvent& e)
{
    if (! nearThreshold (e.position.y))
        return;
    dragging = true;
    thresholdAttachment.beginGesture();
}

void DuckHistory::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging)
        thresholdAttachment.setValueAsPartOfGesture (keyForY (e.position.y));
}

void DuckHistory::mouseUp (const juce::MouseEvent&)
{
    if (! dragging)
        return;
    dragging = false;
    thresholdAttachment.endGesture();
    repaint();
}

void DuckHistory::mouseDoubleClick (const juce::MouseEvent& e)
{
    if (nearThreshold (e.position.y))
        thresholdAttachment.setValueAsCompleteGesture (threshold.convertFrom0to1 (threshold.getDefaultValue()));
}
} // namespace tide::echo
