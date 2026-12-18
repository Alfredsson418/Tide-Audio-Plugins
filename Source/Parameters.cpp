// SPDX-License-Identifier: GPL-3.0-or-later
#include "Parameters.h"

namespace tide::press
{
namespace
{
    using Float = juce::AudioParameterFloat;
    using Choice = juce::AudioParameterChoice;
    using Bool = juce::AudioParameterBool;
    using FloatAttributes = juce::AudioParameterFloatAttributes;

    juce::ParameterID pid (const char* id) { return { id, kParameterVersion }; }

    /** Range with its centre (skew midpoint) at `centre`. */
    juce::NormalisableRange<float> skewed (float lo, float hi, float centre, float interval = 0.0f)
    {
        juce::NormalisableRange<float> r (lo, hi, interval);
        r.setSkewForCentre (centre);
        return r;
    }

    /** Logarithmic frequency range: equal knob travel per octave. */
    juce::NormalisableRange<float> frequencyRange()
    {
        const float lo = kMinFreq, hi = kMaxFreq;
        return juce::NormalisableRange<float> { lo, hi,
                 [] (float start, float end, float t) { return start * std::pow (end / start, t); },
                 [] (float start, float end, float v) { return std::log (v / start) / std::log (end / start); },
                 [] (float start, float end, float v) { return juce::jlimit (start, end, v); } };
    }

    FloatAttributes withFormat (const char* unit, int decimals)
    {
        return FloatAttributes()
            .withLabel (unit)
            .withStringFromValueFunction ([decimals, unit] (float v, int) {
                return juce::String (v, decimals) + (juce::String (unit).isEmpty() ? "" : " " + juce::String (unit));
            })
            .withValueFromStringFunction ([] (const juce::String& s) { return s.retainCharacters ("-0123456789.").getFloatValue(); });
    }

    FloatAttributes msFormat()
    {
        return FloatAttributes()
            .withLabel ("ms")
            .withStringFromValueFunction ([] (float v, int) {
                if (v >= 1000.0f) return juce::String (v / 1000.0f, 2) + " s";
                return juce::String (v, v < 10.0f ? 2 : (v < 100.0f ? 1 : 0)) + " ms";
            })
            .withValueFromStringFunction ([] (const juce::String& s) {
                const auto v = s.retainCharacters ("0123456789.").getFloatValue();
                return s.containsIgnoreCase ("ms") || ! s.containsChar ('s') ? v : v * 1000.0f;
            });
    }

    FloatAttributes hzFormat()
    {
        return FloatAttributes()
            .withLabel ("Hz")
            .withStringFromValueFunction ([] (float v, int) { return formatFrequency (v); })
            .withValueFromStringFunction ([] (const juce::String& s) {
                const auto v = s.retainCharacters ("0123456789.").getFloatValue();
                return s.containsIgnoreCase ("k") ? v * 1000.0f : v;
            });
    }

    FloatAttributes percentFormat()
    {
        return FloatAttributes()
            .withLabel ("%")
            .withStringFromValueFunction ([] (float v, int) { return juce::String (juce::roundToInt (v)) + " %"; })
            .withValueFromStringFunction ([] (const juce::String& s) { return s.retainCharacters ("0123456789.").getFloatValue(); });
    }

    const juce::StringArray slopeNames { "12 dB/oct", "24 dB/oct", "48 dB/oct" };
} // namespace

juce::String formatFrequency (float hz)
{
    if (hz >= 1000.0f)
        return juce::String (hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + " kHz";
    return juce::String (juce::roundToInt (hz)) + " Hz";
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto dynamics = std::make_unique<juce::AudioProcessorParameterGroup> ("dynamics", "Dynamics", " | ");
    dynamics->addChild (std::make_unique<Float> (pid (ids::threshold), "Threshold", juce::NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -20.0f, withFormat ("dB", 1)));
    dynamics->addChild (std::make_unique<Float> (pid (ids::ratio), "Ratio", skewed (1.0f, 20.0f, 4.0f, 0.01f), 4.0f,
                                                 FloatAttributes().withLabel (":1").withStringFromValueFunction ([] (float v, int) {
                                                     return juce::String (v, v < 10.0f ? 1 : 0) + ":1";
                                                 }).withValueFromStringFunction ([] (const juce::String& s) { return s.upToFirstOccurrenceOf (":", false, false).getFloatValue(); })));
    dynamics->addChild (std::make_unique<Float> (pid (ids::knee), "Knee", juce::NormalisableRange<float> (0.0f, 24.0f, 0.1f), 6.0f, withFormat ("dB", 1)));
    dynamics->addChild (std::make_unique<Float> (pid (ids::attack), "Attack", skewed (0.05f, 200.0f, 10.0f), 10.0f, msFormat()));
    dynamics->addChild (std::make_unique<Float> (pid (ids::release), "Release", skewed (5.0f, 2000.0f, 150.0f), 150.0f, msFormat()));
    dynamics->addChild (std::make_unique<Float> (pid (ids::makeup), "Makeup", juce::NormalisableRange<float> (-12.0f, 24.0f, 0.1f), 0.0f, withFormat ("dB", 1)));
    dynamics->addChild (std::make_unique<Float> (pid (ids::lookahead), "Lookahead", juce::NormalisableRange<float> (0.0f, dsp::Engine::kMaxLookaheadMs, 0.01f), 0.0f, msFormat()));
    dynamics->addChild (std::make_unique<Float> (pid (ids::mix), "Mix", juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f, percentFormat()));
    dynamics->addChild (std::make_unique<Choice> (pid (ids::detection), "Detection", juce::StringArray { "Peak", "RMS" }, 0));

    auto band = std::make_unique<juce::AudioProcessorParameterGroup> ("band", "Band", " | ");
    band->addChild (std::make_unique<Bool> (pid (ids::lowOn), "Low Edge", true));
    band->addChild (std::make_unique<Float> (pid (ids::lowFreq), "Low Edge Freq", frequencyRange(), 100.0f, hzFormat()));
    band->addChild (std::make_unique<Choice> (pid (ids::lowSlope), "Low Edge Slope", slopeNames, 1));
    band->addChild (std::make_unique<Bool> (pid (ids::highOn), "High Edge", true));
    band->addChild (std::make_unique<Float> (pid (ids::highFreq), "High Edge Freq", frequencyRange(), 1000.0f, hzFormat()));
    band->addChild (std::make_unique<Choice> (pid (ids::highSlope), "High Edge Slope", slopeNames, 1));

    auto sidechain = std::make_unique<juce::AudioProcessorParameterGroup> ("sidechain", "Side Chain", " | ");
    sidechain->addChild (std::make_unique<Choice> (pid (ids::scSource), "Side Chain", juce::StringArray { "Internal", "External" }, 0));
    sidechain->addChild (std::make_unique<Bool> (pid (ids::scHpfOn), "SC High-Pass", false));
    sidechain->addChild (std::make_unique<Float> (pid (ids::scHpfFreq), "SC High-Pass Freq", frequencyRange(), 40.0f, hzFormat()));
    sidechain->addChild (std::make_unique<Bool> (pid (ids::scLpfOn), "SC Low-Pass", false));
    sidechain->addChild (std::make_unique<Float> (pid (ids::scLpfFreq), "SC Low-Pass Freq", frequencyRange(), 200.0f, hzFormat()));
    sidechain->addChild (std::make_unique<Float> (pid (ids::link), "Stereo Link", juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f, percentFormat()));
    sidechain->addChild (std::make_unique<Bool> (pid (ids::listen), "SC Listen", false));

    layout.add (std::move (dynamics), std::move (band), std::move (sidechain));
    return layout;
}

ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& s)
{
    threshold = get (s, ids::threshold);
    ratio = get (s, ids::ratio);
    knee = get (s, ids::knee);
    attack = get (s, ids::attack);
    release = get (s, ids::release);
    makeup = get (s, ids::makeup);
    lookahead = get (s, ids::lookahead);
    mix = get (s, ids::mix);
    link = get (s, ids::link);
    detection = get (s, ids::detection);
    scSource = get (s, ids::scSource);
    lowOn = get (s, ids::lowOn);
    lowFreq = get (s, ids::lowFreq);
    lowSlope = get (s, ids::lowSlope);
    highOn = get (s, ids::highOn);
    highFreq = get (s, ids::highFreq);
    highSlope = get (s, ids::highSlope);
    scHpfOn = get (s, ids::scHpfOn);
    scHpfFreq = get (s, ids::scHpfFreq);
    scLpfOn = get (s, ids::scLpfOn);
    scLpfFreq = get (s, ids::scLpfFreq);
    listen = get (s, ids::listen);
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
    auto b = [&] (const std::atomic<float>* a) { return f (a) >= 0.5f; };
    auto i = [&] (const std::atomic<float>* a) { return (int) std::lround (f (a)); };

    dsp::EngineParams p;
    p.thresholdDb = f (threshold);
    p.ratio = f (ratio);
    p.kneeDb = f (knee);
    p.attackMs = f (attack);
    p.releaseMs = f (release);
    p.makeupDb = f (makeup);
    p.lookaheadMs = f (lookahead);
    p.mix = f (mix) * 0.01f;
    p.link = f (link) * 0.01f;
    p.rms = i (detection) == 1;
    p.external = i (scSource) == 1;
    p.lowEdgeOn = b (lowOn);
    p.lowEdgeHz = f (lowFreq);
    p.lowSlope = i (lowSlope);
    p.highEdgeOn = b (highOn);
    p.highEdgeHz = f (highFreq);
    p.highSlope = i (highSlope);
    p.scHpfOn = b (scHpfOn);
    p.scHpfHz = f (scHpfFreq);
    p.scLpfOn = b (scLpfOn);
    p.scLpfHz = f (scLpfFreq);
    p.listen = b (listen);
    return p;
}

} // namespace tide::press
