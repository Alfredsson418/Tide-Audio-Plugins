// Align's own controls on the glass: the Analyse button, what it found, and the match meter.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../Parameters.h"
#include "../dsp/Analysis.h"

#include <juce_gui_basics/juce_gui_basics.h>
#include <tide_style/tide_style.h>

namespace tide::align
{
/** A wide button in Align's colour. Along its bottom, how much of the last 1.5 s of both tracks
    sounding it has heard: full, Analyse has all it can use. */
class AnalyseButton : public juce::Button
{
public:
    AnalyseButton();
    /** 0..1; `ready` is false when there is no key. */
    void setFill (float fill, bool ready);
    void setBusy (bool busy);
    void paintButton (juce::Graphics&, bool isHighlighted, bool isDown) override;

private:
    float fill = 0.0f;
    bool ready = false, busy = false;
};

/** What the last Analyse found, in words. */
class ResultView : public juce::Component
{
public:
    void setResult (const dsp::AlignResult*, double sampleRate, bool hasKey);
    void paint (juce::Graphics&) override;

private:
    dsp::AlignResult result;
    bool haveResult = false, keyRouted = false;
    double sampleRate = 48000.0;
};

/** How alike the track going out and the key are, now: -1 (turned over) to +1 (in phase). */
class MatchMeter : public juce::Component,
                   public juce::SettableTooltipClient
{
public:
    MatchMeter();
    void setMatch (float match, bool valid);
    void paint (juce::Graphics&) override;

private:
    float value = 0.0f;
    bool valid = false;
};
} // namespace tide::align
