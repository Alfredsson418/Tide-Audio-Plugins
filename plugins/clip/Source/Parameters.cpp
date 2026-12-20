// SPDX-License-Identifier: GPL-3.0-or-later
#include "Parameters.h"

namespace tide::clip
{
namespace
{
    using Float = juce::AudioParameterFloat;
    using Bool = juce::AudioParameterBool;
    using FloatAttributes = juce::AudioParameterFloatAttributes;

    juce::ParameterID pid (const char* id) { return { id, kParameterVersion }; }

    float parseNumber (const juce::String& s)
    {
        return s.replace (juce::CharPointer_UTF8 ("\xe2\x88\x92"), "-").retainCharacters ("-+0123456789.").getFloatValue();
    }

    FloatAttributes dbFormat()
    {
        return FloatAttributes()
            .withLabel ("dB")
            .withStringFromValueFunction ([] (float v, int) { return formatDb (v); })
            .withValueFromStringFunction (parseNumber);
    }

    FloatAttributes percentFormat()
    {
        return FloatAttributes()
            .withLabel ("%")
            .withStringFromValueFunction ([] (float v, int) { return formatPercent (v); })
            .withValueFromStringFunction (parseNumber);
    }
} // namespace

juce::String formatDb (float db)
{
    const float rounded = std::round (db * 10.0f) / 10.0f;
    if (rounded == 0.0f)
        return "0.0 dB";
    return (rounded < 0.0f ? juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92")) : juce::String ("+")) + juce::String (std::abs (rounded), 1) + " dB";
}

juce::String formatPercent (float percent) { return juce::String (juce::roundToInt (percent)) + " %"; }

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto clip = std::make_unique<juce::AudioProcessorParameterGroup> ("clip", "Clip", " | ");
    clip->addChild (std::make_unique<Float> (pid (ids::drive), "Drive", juce::NormalisableRange<float> (0.0f, dsp::kMaxDriveDb, 0.1f), 0.0f, dbFormat()));
    clip->addChild (std::make_unique<Float> (pid (ids::ceiling), "Ceiling",
                                             juce::NormalisableRange<float> (dsp::kMinCeilingDb, dsp::kMaxCeilingDb, 0.1f), -0.3f, dbFormat()));
    clip->addChild (std::make_unique<Float> (pid (ids::softness), "Softness", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 30.0f, percentFormat()));
    clip->addChild (std::make_unique<juce::AudioParameterChoice> (pid (ids::oversampling), "Oversampling", oversamplingNames, 2));
    clip->addChild (std::make_unique<Bool> (pid (ids::hardCeiling), "Hard Ceiling", false));

    auto out = std::make_unique<juce::AudioProcessorParameterGroup> ("out", "Output", " | ");
    out->addChild (std::make_unique<Float> (pid (ids::output), "Output", juce::NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f, dbFormat()));
    out->addChild (std::make_unique<Bool> (pid (ids::match), "Match", false));
    out->addChild (std::make_unique<Float> (pid (ids::mix), "Mix", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 100.0f, percentFormat()));
    out->addChild (std::make_unique<Bool> (pid (ids::listen), "Listen to Clipped", false));

    layout.add (std::move (clip), std::move (out));
    return layout;
}

ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& s)
    : drive (get (s, ids::drive)), ceiling (get (s, ids::ceiling)), softness (get (s, ids::softness)),
      oversampling (get (s, ids::oversampling)), hardCeiling (get (s, ids::hardCeiling)), output (get (s, ids::output)),
      match (get (s, ids::match)), mix (get (s, ids::mix)), listen (get (s, ids::listen))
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
    p.driveDb = f (drive);
    p.ceilingDb = f (ceiling);
    p.softness = f (softness) * 0.01f;
    p.oversampling = juce::jlimit (0, dsp::kNumOversampling - 1, juce::roundToInt (f (oversampling)));
    p.hardCeiling = f (hardCeiling) >= 0.5f;
    p.outputDb = f (output);
    p.match = f (match) >= 0.5f;
    p.mix = f (mix) * 0.01f;
    p.listenClipped = f (listen) >= 0.5f;
    return p;
}

} // namespace tide::clip
