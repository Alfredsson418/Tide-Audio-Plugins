// SPDX-License-Identifier: GPL-3.0-or-later
#include "Parameters.h"

namespace tide::align
{
namespace
{
    using Float = juce::AudioParameterFloat;
    using Bool = juce::AudioParameterBool;

    juce::ParameterID pid (const char* id) { return { id, kParameterVersion }; }

    /** Logarithmic range: equal knob travel per octave. Values are rounded to `step`, so a default
        survives the trip to 0..1 and back exactly, as auval checks. */
    juce::NormalisableRange<float> logRange (float lo, float hi, float step)
    {
        return juce::NormalisableRange<float> { lo, hi,
                 [step] (float start, float end, float t) {
                     return juce::jlimit (start, end, std::round (start * std::pow (end / start, t) / step) * step);
                 },
                 [] (float start, float end, float v) { return std::log (v / start) / std::log (end / start); },
                 [] (float start, float end, float v) { return juce::jlimit (start, end, v); } };
    }
} // namespace

juce::String formatDelay (float ms)
{
    const float rounded = std::round (ms * 100.0f) / 100.0f;
    if (rounded == 0.0f)
        return "0.00 ms";
    return (rounded > 0.0f ? "+" : juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92"))) + juce::String (std::abs (rounded), 2) + " ms";
}

juce::String formatFrequency (float hz)
{
    if (hz >= 1000.0f)
        return juce::String (hz / 1000.0f, 2) + " kHz";
    return juce::String (juce::roundToInt (hz)) + " Hz";
}

juce::String formatDelayDetail (float ms, double sampleRate)
{
    const double samples = ms * 0.001 * sampleRate;
    const double cm = std::abs (ms) * 0.001 * dsp::kSpeedOfSound * 100.0;
    const auto samplesText = juce::String (std::abs (samples), std::abs (samples) < 100.0 ? 1 : 0);
    const auto distance = cm >= 100.0 ? juce::String (cm / 100.0, 2) + " m" : juce::String (juce::roundToInt (cm)) + " cm";
    return samplesText + " samples " + juce::String (juce::CharPointer_UTF8 ("\xc2\xb7")) + " " + distance;
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto time = std::make_unique<juce::AudioProcessorParameterGroup> ("time", "Time", " | ");
    time->addChild (std::make_unique<Float> (
        pid (ids::delay), "Delay", juce::NormalisableRange<float> (dsp::kMinDelayMs, dsp::kMaxDelayMs, 0.001f), 0.0f,
        juce::AudioParameterFloatAttributes()
            .withLabel ("ms")
            .withStringFromValueFunction ([] (float v, int) { return formatDelay (v); })
            .withValueFromStringFunction ([] (const juce::String& s) {
                const auto t = s.replace (juce::CharPointer_UTF8 ("\xe2\x88\x92"), "-");
                return t.retainCharacters ("-+0123456789.").getFloatValue();
            })));
    time->addChild (std::make_unique<Bool> (pid (ids::invert), "Invert", false));

    auto phase = std::make_unique<juce::AudioProcessorParameterGroup> ("phase", "Phase", " | ");
    phase->addChild (std::make_unique<Bool> (pid (ids::phase), "Phase", false));
    phase->addChild (std::make_unique<Float> (
        pid (ids::phaseFreq), "Phase Frequency", logRange (dsp::kMinPhaseHz, dsp::kMaxPhaseHz, 0.1f), 200.0f,
        juce::AudioParameterFloatAttributes()
            .withLabel ("Hz")
            .withStringFromValueFunction ([] (float v, int) { return formatFrequency (v); })
            .withValueFromStringFunction ([] (const juce::String& s) {
                const auto v = s.retainCharacters ("0123456789.").getFloatValue();
                return s.containsIgnoreCase ("k") ? v * 1000.0f : v;
            })));

    layout.add (std::move (time), std::move (phase));
    return layout;
}

ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& s)
    : delay (get (s, ids::delay)), invert (get (s, ids::invert)), phase (get (s, ids::phase)), phaseFreq (get (s, ids::phaseFreq))
{
}

std::atomic<float>* ParameterReader::get (juce::AudioProcessorValueTreeState& s, const char* id)
{
    auto* p = s.getRawParameterValue (id);
    jassert (p != nullptr);
    return p;
}

dsp::EngineParams ParameterReader::read() const noexcept
{
    auto f = [] (const std::atomic<float>* a) { return a->load (std::memory_order_relaxed); };
    dsp::EngineParams p;
    p.delayMs = f (delay);
    p.invert = f (invert) >= 0.5f;
    p.phase = f (phase) >= 0.5f;
    p.phaseHz = f (phaseFreq);
    return p;
}

} // namespace tide::align
