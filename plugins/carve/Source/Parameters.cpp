// SPDX-License-Identifier: GPL-3.0-or-later
#include "Parameters.h"

namespace tide::carve
{
namespace
{
    using Float = juce::AudioParameterFloat;
    using FloatAttributes = juce::AudioParameterFloatAttributes;

    juce::ParameterID pid (const char* id) { return { id, kParameterVersion }; }

    /** Logarithmic range: equal knob travel per octave (or per doubling of a time). Values are
        rounded to `step`, so a default survives the trip to 0..1 and back exactly, as auval checks. */
    juce::NormalisableRange<float> logRange (float lo, float hi, float step)
    {
        return juce::NormalisableRange<float> { lo, hi,
                 [step] (float start, float end, float t) {
                     return juce::jlimit (start, end, std::round (start * std::pow (end / start, t) / step) * step);
                 },
                 [] (float start, float end, float v) { return std::log (v / start) / std::log (end / start); },
                 [] (float start, float end, float v) { return juce::jlimit (start, end, v); } };
    }

    float parseNumber (const juce::String& s) { return s.retainCharacters ("-+0123456789.").getFloatValue(); }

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

    FloatAttributes dbFormat()
    {
        return FloatAttributes()
            .withLabel ("dB")
            .withStringFromValueFunction ([] (float v, int) { return formatDb (v); })
            .withValueFromStringFunction (parseNumber);
    }

    FloatAttributes msFormat()
    {
        return FloatAttributes()
            .withLabel ("ms")
            .withStringFromValueFunction ([] (float v, int) { return formatTime (v); })
            .withValueFromStringFunction ([] (const juce::String& s) {
                const auto v = s.retainCharacters ("0123456789.").getFloatValue();
                return s.containsIgnoreCase ("ms") || ! s.containsIgnoreCase ("s") ? v : v * 1000.0f;
            });
    }
} // namespace

juce::String formatFrequency (float hz)
{
    if (hz >= 1000.0f)
        return juce::String (hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + " kHz";
    return juce::String (juce::roundToInt (hz)) + " Hz";
}

juce::String formatDb (float db)
{
    const float rounded = std::round (db * 10.0f) / 10.0f;
    return juce::String (rounded == 0.0f ? 0.0f : rounded, 1) + " dB";
}

juce::String formatTime (float ms)
{
    if (ms >= 1000.0f)
        return juce::String (ms / 1000.0f, 2) + " s";
    return juce::String (ms, ms < 10.0f ? 1 : 0) + " ms";
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    using dsp::Engine;
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto key = std::make_unique<juce::AudioProcessorParameterGroup> ("key", "Key", " | ");
    key->addChild (std::make_unique<Float> (pid (ids::threshold), "Threshold",
                                            juce::NormalisableRange<float> (kMinThresholdDb, kMaxThresholdDb, 0.1f), -36.0f, dbFormat()));
    key->addChild (std::make_unique<Float> (pid (ids::attack), "Attack", logRange (1.0f, 100.0f, 0.01f), 10.0f, msFormat()));
    key->addChild (std::make_unique<Float> (pid (ids::release), "Release", logRange (10.0f, 1000.0f, 0.1f), 150.0f, msFormat()));

    auto cut = std::make_unique<juce::AudioProcessorParameterGroup> ("cut", "Cut", " | ");
    cut->addChild (std::make_unique<juce::AudioParameterChoice> (pid (ids::mode), "Mode", modeNames, 0));
    cut->addChild (std::make_unique<Float> (pid (ids::margin), "Margin",
                                            juce::NormalisableRange<float> (Engine::kMinMarginDb, Engine::kMaxMarginDb, 0.1f), 3.0f, dbFormat()));
    cut->addChild (std::make_unique<Float> (pid (ids::depth), "Depth", juce::NormalisableRange<float> (0.0f, Engine::kMaxDepthDb, 0.1f), 6.0f, dbFormat()));
    cut->addChild (std::make_unique<Float> (pid (ids::low), "Low", logRange (kMinFreq, kMaxFreq, 0.1f), 80.0f, hzFormat()));
    cut->addChild (std::make_unique<Float> (pid (ids::high), "High", logRange (kMinFreq, kMaxFreq, 0.1f), 12000.0f, hzFormat()));

    auto out = std::make_unique<juce::AudioProcessorParameterGroup> ("out", "Output", " | ");
    out->addChild (std::make_unique<Float> (pid (ids::output), "Output", juce::NormalisableRange<float> (-12.0f, 12.0f, 0.1f), 0.0f, dbFormat()));

    layout.add (std::move (key), std::move (cut), std::move (out));
    return layout;
}

ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& s)
    : threshold (get (s, ids::threshold)), depth (get (s, ids::depth)), attack (get (s, ids::attack)),
      release (get (s, ids::release)), low (get (s, ids::low)), high (get (s, ids::high)), output (get (s, ids::output)),
      mode (get (s, ids::mode)), margin (get (s, ids::margin))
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
    p.thresholdDb = f (threshold);
    p.depthDb = f (depth);
    p.attackMs = f (attack);
    p.releaseMs = f (release);
    p.lowHz = f (low);
    p.highHz = f (high);
    p.outputDb = f (output);
    p.mode = f (mode) >= 0.5f ? dsp::Mode::unmask : dsp::Mode::key;
    p.marginDb = f (margin);
    return p;
}

} // namespace tide::carve
