// SPDX-License-Identifier: GPL-3.0-or-later
#include "Controls.h"

namespace tide::align
{
namespace
{
    const juce::String dot { juce::CharPointer_UTF8 (" \xc2\xb7 ") };
}

AnalyseButton::AnalyseButton() : juce::Button ("Analyse")
{
    setTitle ("Analyse");
    setTooltip ("Measures how far this track is from the key, and whether it is turned over, from the last 1.5 s "
                "where both sound, and sets the delay and the polarity. Play both tracks, then press it.");
}

void AnalyseButton::setFill (float newFill, bool isReady)
{
    newFill = juce::jlimit (0.0f, 1.0f, newFill);
    if (std::abs (newFill - fill) < 0.005f && isReady == ready)
        return;
    fill = newFill;
    ready = isReady;
    repaint();
}

void AnalyseButton::setBusy (bool isBusy)
{
    if (isBusy != busy)
    {
        busy = isBusy;
        repaint();
    }
}

void AnalyseButton::paintButton (juce::Graphics& g, bool isHighlighted, bool isDown)
{
    const auto b = getLocalBounds().toFloat().reduced (1.0f);
    const float radius = b.getHeight() * 0.5f;
    const float strength = ! ready ? 0.12f : (isDown ? 0.5f : (isHighlighted ? 0.38f : 0.3f));
    g.setColour (colours::accent.withAlpha (strength));
    g.fillRoundedRectangle (b, radius);
    g.setColour (colours::accent.withAlpha (ready ? 0.9f : 0.35f));
    g.drawRoundedRectangle (b.reduced (0.5f), radius, 1.2f);

    // How much it has heard, as a thin bar inside the bottom edge.
    if (ready)
    {
        const auto bar = b.reduced (radius, 0.0f).removeFromBottom (5.0f).withTrimmedBottom (2.0f);
        g.setColour (colours::text.withAlpha (0.12f));
        g.fillRoundedRectangle (bar, 1.5f);
        g.setColour (colours::text.withAlpha (0.7f));
        g.fillRoundedRectangle (bar.withWidth (bar.getWidth() * fill), 1.5f);
    }

    g.setColour (ready ? colours::text : colours::textFaint);
    g.setFont (Fonts::get (15.0f, Fonts::Weight::semibold));
    g.drawText (busy ? "Analysing" : "Analyse", b.withTrimmedBottom (3.0f), juce::Justification::centred, false);
}

//==============================================================================
void ResultView::setResult (const dsp::AlignResult* r, double sr, bool hasKey)
{
    haveResult = r != nullptr;
    if (r != nullptr)
        result = *r;
    sampleRate = sr;
    keyRouted = hasKey;
    repaint();
}

void ResultView::paint (juce::Graphics& g)
{
    auto area = getLocalBounds().toFloat();
    auto line = [&] (const juce::String& text, float size, juce::Colour colour, Fonts::Weight weight = Fonts::Weight::regular)
    {
        g.setFont (Fonts::get (size, weight));
        g.setColour (colour);
        g.drawFittedText (text, area.removeFromTop (size + 7.0f).toNearestInt(), juce::Justification::centredLeft, 1, 0.9f);
    };

    if (! haveResult)
    {
        line (keyRouted ? "Play both tracks together," : "Route the other mic to the", 13.0f, colours::textDim);
        line (keyRouted ? "then press Analyse." : "side chain, then play both.", 13.0f, colours::textDim);
        area.removeFromTop (4.0f);
        line ("It listens to the last 1.5 s where both sound.", 11.0f, colours::textFaint);
        return;
    }
    if (! result.valid)
    {
        line ("Not enough sound yet", 15.0f, colours::warning, Fonts::Weight::medium);
        line ("Play both tracks for a moment, then try again.", 11.5f, colours::textDim);
        line ("Heard " + juce::String (result.seconds, 1) + " s of both together.", 11.0f, colours::textFaint);
        return;
    }
    if (result.outOfRange)
    {
        // The delay is clamped to the end of the range it would have needed to pass.
        const bool late = result.delayMs <= dsp::kMinDelayMs;
        line ("Out of reach", 15.0f, colours::warning, Fonts::Weight::medium);
        line (late ? "This track is more than 10 ms late." : "This track is more than 20 ms early.", 11.5f, colours::textDim);
        line ("Nothing was changed.", 11.0f, colours::textFaint);
        return;
    }

    const float ms = result.delayMs;
    const auto amount = juce::String (std::abs (ms), 2) + " ms";
    line (std::abs (ms) < 0.005f ? juce::String ("Already in time") : (ms < 0.0f ? "Moved " + amount + " earlier" : "Moved " + amount + " later"),
          15.0f, colours::text, Fonts::Weight::medium);
    line (formatDelayDetail (ms, sampleRate), 11.5f, colours::textDim);
    const auto match = "match " + juce::String (juce::roundToInt (result.match * 100.0f)) + " %";
    line ((result.invert ? "Turned over" : "Same polarity") + dot + match, 11.5f, colours::textDim);
    if (result.match < 0.2f)
        line ("A weak match: check it by ear.", 11.0f, colours::warning);
}

//==============================================================================
MatchMeter::MatchMeter()
{
    setTooltip ("How alike this track, as it goes out, and the key are now: +1 in phase, 0 unrelated, "
                "below 0 working against each other. Two mics on one source rarely reach 1: higher is better.");
}

void MatchMeter::setMatch (float match, bool isValid)
{
    if (std::abs (match - value) < 0.004f && isValid == valid)
        return;
    value = juce::jlimit (-1.0f, 1.0f, match);
    valid = isValid;
    repaint();
}

void MatchMeter::paint (juce::Graphics& g)
{
    auto b = getLocalBounds().toFloat();
    auto barArea = b.removeFromLeft (16.0f).reduced (2.0f, 4.0f);
    const float mid = barArea.getCentreY();

    g.setColour (colours::text.withAlpha (0.08f));
    g.fillRoundedRectangle (barArea, 3.0f);
    g.setColour (colours::gridStrong);
    g.fillRect (barArea.getX() - 3.0f, std::round (mid), barArea.getWidth() + 6.0f, 1.0f);
    if (valid)
    {
        const float h = barArea.getHeight() * 0.5f * std::abs (value);
        const auto fillArea = value >= 0.0f ? juce::Rectangle<float> (barArea.getX(), mid - h, barArea.getWidth(), h)
                                            : juce::Rectangle<float> (barArea.getX(), mid, barArea.getWidth(), h);
        g.setColour (value >= 0.0f ? colours::accent : colours::warning);
        g.fillRoundedRectangle (fillArea, 2.0f);
    }

    g.setFont (Fonts::get (10.0f));
    g.setColour (colours::textFaint);
    const auto labels = b.removeFromLeft (22.0f).reduced (0.0f, 4.0f);
    g.drawText ("+1", labels.withHeight (12.0f), juce::Justification::centred, false);
    g.drawText ("0", labels.withSizeKeepingCentre (labels.getWidth(), 12.0f), juce::Justification::centred, false);
    g.drawText (juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92")) + "1", labels.withTrimmedTop (labels.getHeight() - 12.0f),
                juce::Justification::centred, false);

    b.removeFromLeft (4.0f);
    auto text = b.withSizeKeepingCentre (b.getWidth(), 50.0f);
    g.setFont (Fonts::get (22.0f, Fonts::Weight::medium));
    g.setColour (valid ? (value < 0.0f ? colours::warning : colours::text) : colours::textFaint);
    const auto number = valid ? (value < 0.0f ? juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92")) : juce::String ("+"))
                                    + juce::String (std::abs (value), 2)
                              : juce::String (juce::CharPointer_UTF8 ("\xe2\x80\x94"));
    g.drawText (number, text.removeFromTop (28.0f), juce::Justification::centredLeft, false);
    g.setFont (Fonts::get (11.0f));
    g.setColour (colours::textDim);
    const auto word = ! valid ? juce::String ("Silent") : value < 0.0f ? juce::String ("Against") : value < 0.3f ? juce::String ("Loose") : juce::String ("In phase");
    g.drawText (word, text, juce::Justification::centredLeft, false);
}
} // namespace tide::align
