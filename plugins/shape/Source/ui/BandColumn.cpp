// SPDX-License-Identifier: GPL-3.0-or-later
#include "BandColumn.h"
#include "../Parameters.h"

namespace tide::shape
{
namespace
{
    juce::RangedAudioParameter& param (juce::AudioProcessorValueTreeState& s, int band, ids::Field field)
    {
        auto* p = s.getParameter (ids::band (band, field));
        jassert (p != nullptr);
        return *p;
    }

    juce::StringArray shortSlopes()
    {
        juce::StringArray names;
        for (int s = 0; s < dsp::kNumSlopes; ++s)
            names.add (juce::String (dsp::slopeDbPerOct (s)) + " dB/oct");
        return names;
    }
} // namespace

BandColumn::BandColumn (juce::AudioProcessorValueTreeState& s, int b)
    : band (b),
      colour (bandColour (b)),
      onParam (param (s, b, ids::Field::on)),
      typeParam (param (s, b, ids::Field::type)),
      dynamicParam (param (s, b, ids::Field::dynamic)),
      power (onParam, juce::String (b + 1), colour),
      type (typeParam, typeNames(), colour),
      freq (param (s, b, ids::Field::freq), "Freq", colour),
      gain (param (s, b, ids::Field::gain), "Gain", colour),
      q (param (s, b, ids::Field::q), "Q", colour),
      slope (param (s, b, ids::Field::slope), shortSlopes(), colour),
      placeLeftRight (param (s, b, ids::Field::placement), { "L+R", "L", "R" }, colour),
      placeMidSide (param (s, b, ids::Field::placement), { "M+S", "M", "S" }, colour),
      dynamic (dynamicParam, { "Static", "Dynamic" }, colour),
      threshold (param (s, b, ids::Field::threshold), "Thresh", colour),
      range (param (s, b, ids::Field::range), "Range", colour),
      ratio (param (s, b, ids::Field::ratio), "Ratio", colour),
      attack (param (s, b, ids::Field::attack), "Attack", colour),
      release (param (s, b, ids::Field::release), "Release", colour),
      key (param (s, b, ids::Field::key), { "Input", "Side" }, colours::sidechain)
{
    setTitle ("Band " + juce::String (b + 1));
    for (juce::Component* c : { (juce::Component*) &power, (juce::Component*) &type, (juce::Component*) &freq, (juce::Component*) &gain,
                                (juce::Component*) &q, (juce::Component*) &slope, (juce::Component*) &placeLeftRight, (juce::Component*) &placeMidSide })
        addAndMakeVisible (c);
    placeLeftRight.setVisible (false);
    placeMidSide.setVisible (false);
    for (auto* c : dynamicControls())
        addChildComponent (c);
    for (auto* f : { &threshold, &range, &ratio, &attack, &release })
        f->setInline (true);
    dynamic.setTooltip ("Dynamic: the band's gain moves with the level in its band, for bells and shelves in Minimum "
                        "or Matched phase");
    threshold.setTooltip ("Threshold: the band level, in dB RMS, above which the gain starts to move");
    range.setTooltip ("Range: how far the gain can move from its setting. Negative cuts as the band gets loud, positive boosts");
    ratio.setTooltip ("Ratio: how quickly the gain moves as the level rises above the threshold");
    attack.setTooltip ("Attack: how fast the gain moves away from its setting");
    release.setTooltip ("Release: how fast it comes back");
    key.setTooltip ("Key: the band listens to its own input, or to the same band of the side chain");
    type.paintIcon = [] (juce::Graphics& g, juce::Rectangle<float> area, int index, juce::Colour c) { paintTypeIcon (g, area, index, c); };
    type.onChange = [this] { type.setTooltip ("Type: " + typeNames()[type.getIndex()]); };
    type.setTooltip ("Type: " + typeNames()[type.getIndex()]);
    slope.setTooltip ("Slope: how steeply pass, shelf, band-pass and all-pass filters turn");
    placeLeftRight.setTooltip ("Which channel this band works on");
    placeMidSide.setTooltip ("Which channel this band works on");
}

std::array<juce::Component*, 6> BandColumn::eqControls()
{
    return { &freq, &gain, &q, &slope, &placeLeftRight, &placeMidSide };
}

std::array<juce::Component*, 7> BandColumn::dynamicControls()
{
    return { &dynamic, &threshold, &range, &ratio, &attack, &release, &key };
}

void BandColumn::update (Page newPage, int channelMode, bool linearPhase, bool isSelected)
{
    const bool on = onParam.getValue() >= 0.5f;
    const bool dyn = dynamicParam.getValue() >= 0.5f;
    const int t = juce::roundToInt (typeParam.convertFrom0to1 (typeParam.getValue()));
    if (newPage == page && on == wasOn && dyn == wasDynamic && linearPhase == wasLinear && t == lastType
        && channelMode == lastChannelMode && isSelected == selected && lastType >= 0)
        return;

    page = newPage;
    wasOn = on;
    wasDynamic = dyn;
    wasLinear = linearPhase;
    lastType = t;
    lastChannelMode = channelMode;
    selected = isSelected;

    const auto filterType = (dsp::FilterType) t;
    gain.setActive (dsp::typeUsesGain (filterType));
    slope.setActive (dsp::typeUsesSlope (filterType));

    const bool eqPage = page == Page::eq;
    for (auto* c : eqControls())
        c->setVisible (eqPage);
    placeLeftRight.setVisible (eqPage && channelMode == 1);
    placeMidSide.setVisible (eqPage && channelMode == 2);
    for (auto* c : dynamicControls())
        c->setVisible (! eqPage);

    // Dynamics need a gain to move and filters that can move it: bells and shelves, not linear phase.
    const bool canBeDynamic = dsp::typeUsesGain (filterType) && ! linearPhase;
    dynamic.setEnabled (canBeDynamic);
    dynamic.setAlpha (canBeDynamic ? 1.0f : 0.35f);
    for (auto* f : { &threshold, &range, &ratio, &attack, &release })
        f->setActive (canBeDynamic && dyn);
    key.setEnabled (canBeDynamic && dyn);
    key.setAlpha (canBeDynamic && dyn ? 1.0f : 0.35f);

    // A band that is off stays readable but steps back.
    for (juce::Component* c : { (juce::Component*) &type, (juce::Component*) &freq, (juce::Component*) &gain, (juce::Component*) &q,
                                (juce::Component*) &slope, (juce::Component*) &placeLeftRight, (juce::Component*) &placeMidSide,
                                (juce::Component*) &threshold, (juce::Component*) &range, (juce::Component*) &ratio,
                                (juce::Component*) &attack, (juce::Component*) &release })
        c->setAlpha (on ? 1.0f : 0.55f);
    if (! on)
    {
        dynamic.setAlpha (dynamic.getAlpha() * 0.55f);
        key.setAlpha (key.getAlpha() * 0.55f);
    }
    repaint();
}

void BandColumn::paint (juce::Graphics& g)
{
    const auto r = getLocalBounds().toFloat().reduced (1.0f);
    if (selected)
    {
        g.setColour (colour.withAlpha (0.09f));
        g.fillRoundedRectangle (r, 10.0f);
        g.setColour (colour.withAlpha (0.35f));
        g.drawRoundedRectangle (r.reduced (0.5f), 10.0f, 1.0f);
    }
    // A short bar in the band's colour along the top: the link to its node and curve.
    g.setColour (colour.withAlpha (wasOn ? 0.9f : 0.3f));
    g.fillRoundedRectangle (r.withHeight (3.0f).reduced (14.0f, 0.0f).translated (0.0f, 2.0f), 1.5f);
}

void BandColumn::resized()
{
    auto r = getLocalBounds().reduced (5, 8);
    auto header = r.removeFromTop (22);
    power.setBounds (header.removeFromLeft (34));
    header.removeFromLeft (6);
    type.setBounds (header);

    r.removeFromTop (4);
    const auto bottom = r.removeFromBottom (20);
    placeLeftRight.setBounds (bottom);
    placeMidSide.setBounds (bottom);
    r.removeFromBottom (4);
    slope.setBounds (r.removeFromBottom (20));
    r.removeFromBottom (2);

    const int h = r.getHeight() / 3;
    freq.setBounds (r.removeFromTop (h));
    gain.setBounds (r.removeFromTop (h));
    q.setBounds (r);

    // The dynamics page: the switch under the header, the key at the bottom, the numbers between.
    auto d = getLocalBounds().reduced (5, 8);
    d.removeFromTop (26);
    dynamic.setBounds (d.removeFromTop (20));
    d.removeFromTop (3);
    key.setBounds (d.removeFromBottom (20));
    d.removeFromBottom (3);
    const int row = d.getHeight() / 5;
    for (auto* f : { &threshold, &range, &ratio, &attack })
        f->setBounds (d.removeFromTop (row));
    release.setBounds (d);
}

void BandColumn::mouseDown (const juce::MouseEvent&)
{
    if (onSelect)
        onSelect (band);
}
} // namespace tide::shape
