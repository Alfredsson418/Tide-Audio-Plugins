// SPDX-License-Identifier: GPL-3.0-or-later
#include "Parameters.h"

namespace tide::width
{
namespace
{
    using Float = juce::AudioParameterFloat;
    using FloatAttributes = juce::AudioParameterFloatAttributes;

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

    FloatAttributes percentFormat()
    {
        return FloatAttributes()
            .withLabel ("%")
            .withStringFromValueFunction ([] (float v, int) { return formatPercent (v); })
            .withValueFromStringFunction (parseNumber);
    }

    /** "30 L", "C", "30 R"; typing "-30", "30L" or "30 r" works too. */
    float parsePan (const juce::String& s)
    {
        const auto v = std::abs (parseNumber (s));
        return s.containsIgnoreCase ("l") || s.trim().startsWithChar ('-') ? -v : v;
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

juce::String formatPercent (float percent) { return juce::String (juce::roundToInt (percent)) + " %"; }

juce::String formatPan (float pan)
{
    const int v = juce::roundToInt (pan);
    return v == 0 ? juce::String ("C") : juce::String (std::abs (v)) + (v < 0 ? " L" : " R");
}

juce::String formatBalance (float balance)
{
    const int v = juce::roundToInt (balance);
    return v == 0 ? juce::String ("Even") : juce::String (std::abs (v)) + (v < 0 ? " Mid" : " Side");
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto bandsGroup = std::make_unique<juce::AudioProcessorParameterGroup> ("split", "Bands", " | ");
    // The choice list is stored in sessions: append only.
    bandsGroup->addChild (std::make_unique<juce::AudioParameterChoice> (pid (ids::bands), "Bands", juce::StringArray { "1", "2", "3", "4" },
                                                                        kDefaultBands - 1));
    for (int i = 0; i < dsp::kNumCrossovers; ++i)
        bandsGroup->addChild (std::make_unique<Float> (pid (ids::crossover[i]), "Crossover " + juce::String (i + 1),
                                                       logRange (kMinFreq, kMaxFreq, 0.1f), kDefaultCrossover[i], hzFormat()));

    std::vector<std::unique_ptr<juce::AudioProcessorParameterGroup>> perBand;
    for (int b = 0; b < dsp::kMaxBands; ++b)
    {
        const juce::String n (b + 1);
        auto g = std::make_unique<juce::AudioProcessorParameterGroup> ("band" + n, "Band " + n, " | ");
        g->addChild (std::make_unique<Float> (pid (ids::width[b]), "Band " + n + " Width",
                                              juce::NormalisableRange<float> (0.0f, kMaxWidthPercent, 1.0f), 100.0f, percentFormat()));
        g->addChild (std::make_unique<Float> (pid (ids::pan[b]), "Band " + n + " Pan", juce::NormalisableRange<float> (-100.0f, 100.0f, 1.0f), 0.0f,
                                              FloatAttributes()
                                                  .withStringFromValueFunction ([] (float v, int) { return formatPan (v); })
                                                  .withValueFromStringFunction ([] (const juce::String& s) { return parsePan (s); })));
        perBand.push_back (std::move (g));
    }

    auto global = std::make_unique<juce::AudioProcessorParameterGroup> ("stereo", "Stereo", " | ");
    global->addChild (std::make_unique<Float> (pid (ids::balance), "Mid/Side Balance", juce::NormalisableRange<float> (-100.0f, 100.0f, 1.0f), 0.0f,
                                               FloatAttributes()
                                                   .withStringFromValueFunction ([] (float v, int) { return formatBalance (v); })
                                                   .withValueFromStringFunction ([] (const juce::String& s) {
                                                       const auto v = std::abs (parseNumber (s));
                                                       return s.containsIgnoreCase ("m") || s.trim().startsWithChar ('-') ? -v : v;
                                                   })));
    global->addChild (std::make_unique<juce::AudioParameterBool> (pid (ids::mono), "Bass Mono", false));
    global->addChild (std::make_unique<Float> (pid (ids::monoFreq), "Mono Below", logRange (kMinMonoFreq, kMaxMonoFreq, 0.1f), 120.0f, hzFormat()));
    global->addChild (std::make_unique<Float> (pid (ids::output), "Output", juce::NormalisableRange<float> (-12.0f, 12.0f, 0.1f), 0.0f, dbFormat()));

    layout.add (std::move (bandsGroup));
    for (auto& g : perBand)
        layout.add (std::move (g));
    layout.add (std::move (global));
    return layout;
}

ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& s)
    : bands (get (s, ids::bands)), balance (get (s, ids::balance)), mono (get (s, ids::mono)),
      monoFreq (get (s, ids::monoFreq)), output (get (s, ids::output))
{
    for (int i = 0; i < dsp::kNumCrossovers; ++i)
        crossover[(size_t) i] = get (s, ids::crossover[i]);
    for (int b = 0; b < dsp::kMaxBands; ++b)
    {
        width[(size_t) b] = get (s, ids::width[b]);
        pan[(size_t) b] = get (s, ids::pan[b]);
    }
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
    p.numBands = juce::jlimit (1, dsp::kMaxBands, juce::roundToInt (f (bands)) + 1);
    for (int i = 0; i < dsp::kNumCrossovers; ++i)
        p.crossoverHz[(size_t) i] = f (crossover[(size_t) i]);
    for (int b = 0; b < dsp::kMaxBands; ++b)
    {
        p.bands[(size_t) b].width = f (width[(size_t) b]) * 0.01f;
        p.bands[(size_t) b].pan = f (pan[(size_t) b]) * 0.01f;
    }
    p.balance = f (balance) * 0.01f;
    p.monoOn = f (mono) > 0.5f;
    p.monoHz = f (monoFreq);
    p.outputDb = f (output);
    return p;
}

} // namespace tide::width
