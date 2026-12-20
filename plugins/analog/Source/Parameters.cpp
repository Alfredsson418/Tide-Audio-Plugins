// SPDX-License-Identifier: GPL-3.0-or-later
#include "Parameters.h"

namespace tide::analog
{
namespace
{
    using Float = juce::AudioParameterFloat;
    using FloatAttributes = juce::AudioParameterFloatAttributes;
    using Bool = juce::AudioParameterBool;

    juce::ParameterID pid (const char* id) { return { id, kParameterVersion }; }

    float parseNumber (const juce::String& s)
    {
        return s.replace (juce::CharPointer_UTF8 ("\xe2\x88\x92"), "-").retainCharacters ("-+0123456789.").getFloatValue();
    }

    std::unique_ptr<Float> percent (const char* id, const char* name, float defaultValue)
    {
        return std::make_unique<Float> (pid (id), name, juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), defaultValue,
                                        FloatAttributes()
                                            .withLabel ("%")
                                            .withStringFromValueFunction ([] (float v, int) { return formatPercent (v); })
                                            .withValueFromStringFunction (parseNumber));
    }
} // namespace

const juce::StringArray& mediumNames()
{
    static const juce::StringArray names { "Cassette", "Reel Tape", "Vinyl", "Shellac", "VHS" };
    return names;
}

juce::String formatPercent (float percent) { return juce::String (juce::roundToInt (percent)) + " %"; }

juce::String formatDb (float db)
{
    const float r = std::round (db * 10.0f) / 10.0f;
    if (std::abs (r) < 0.05f)
        return "0.0 dB";
    return (r > 0.0f ? "+" : juce::String (juce::CharPointer_UTF8 ("\xe2\x88\x92"))) + juce::String (std::abs (r), 1) + " dB";
}

juce::String formatHz (float hz)
{
    return hz >= 1000.0f ? juce::String (hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + " kHz" : juce::String (juce::roundToInt (hz)) + " Hz";
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;
    const dsp::EngineParams d;

    auto medium = std::make_unique<juce::AudioProcessorParameterGroup> ("medium", "Medium", " | ");
    medium->addChild (std::make_unique<juce::AudioParameterChoice> (pid (ids::medium), "Medium", mediumNames(), (int) d.medium));

    auto age = std::make_unique<juce::AudioProcessorParameterGroup> ("age", "Age", " | ");
    age->addChild (percent (ids::memory, "Memory", 100.0f * d.memory));
    age->addChild (percent (ids::artefacts, "Artefacts", 100.0f * d.artefacts));
    age->addChild (std::make_unique<Bool> (pid (ids::crinkles), "Crinkles", d.crinkles));
    age->addChild (std::make_unique<Bool> (pid (ids::azimuth), "Azimuth Drift", d.azimuth));
    age->addChild (std::make_unique<Bool> (pid (ids::crackle), "Crackle", d.crackle));
    age->addChild (std::make_unique<Bool> (pid (ids::scratch), "Scratch", d.scratch));

    auto motion = std::make_unique<juce::AudioProcessorParameterGroup> ("motion", "Motion", " | ");
    motion->addChild (percent (ids::wow, "Wow", 100.0f * d.wow));
    motion->addChild (percent (ids::flutter, "Flutter", 100.0f * d.flutter));
    motion->addChild (percent (ids::dropouts, "Dropouts", 100.0f * d.dropouts));
    motion->addChild (std::make_unique<Bool> (pid (ids::dropoutsOn), "Dropouts On", d.dropoutsOn));
    motion->addChild (percent (ids::warp, "Warp", 100.0f * d.warp));
    motion->addChild (percent (ids::rumble, "Rumble", 100.0f * d.rumble));

    auto tone = std::make_unique<juce::AudioProcessorParameterGroup> ("tone", "Tone", " | ");
    tone->addChild (percent (ids::saturation, "Saturation", 100.0f * d.saturation));
    tone->addChild (percent (ids::wear, "Wear", 100.0f * d.wear));
    tone->addChild (percent (ids::hiss, "Hiss", 100.0f * d.hiss));
    tone->addChild (percent (ids::surface, "Surface Noise", 100.0f * d.surface));

    auto out = std::make_unique<juce::AudioProcessorParameterGroup> ("out", "Output", " | ");
    out->addChild (std::make_unique<Float> (pid (ids::output), "Output", juce::NormalisableRange<float> (kMinOutputDb, kMaxOutputDb, 0.1f), 0.0f,
                                            FloatAttributes()
                                                .withLabel ("dB")
                                                .withStringFromValueFunction ([] (float v, int) { return formatDb (v); })
                                                .withValueFromStringFunction (parseNumber)));
    out->addChild (percent (ids::mix, "Mix", 100.0f));

    layout.add (std::move (medium), std::move (age), std::move (motion), std::move (tone), std::move (out));
    return layout;
}

ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& s)
    : memory (get (s, ids::memory)), wow (get (s, ids::wow)), flutter (get (s, ids::flutter)), saturation (get (s, ids::saturation)),
      hiss (get (s, ids::hiss)), wear (get (s, ids::wear)), dropouts (get (s, ids::dropouts)), output (get (s, ids::output)), mix (get (s, ids::mix)),
      artefacts (get (s, ids::artefacts)), dropoutsOn (get (s, ids::dropoutsOn)), crinkles (get (s, ids::crinkles)),
      azimuth (get (s, ids::azimuth)), crackle (get (s, ids::crackle)),
      medium (get (s, ids::medium)), warp (get (s, ids::warp)), rumble (get (s, ids::rumble)), surface (get (s, ids::surface)),
      scratch (get (s, ids::scratch))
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
    auto share = [&] (const std::atomic<float>* a) { return juce::jlimit (0.0f, 1.0f, f (a) * 0.01f); };
    dsp::EngineParams p;
    p.memory = share (memory);
    p.wow = share (wow);
    p.flutter = share (flutter);
    p.saturation = share (saturation);
    p.hiss = share (hiss);
    p.wear = share (wear);
    p.dropouts = share (dropouts);
    p.outputDb = juce::jlimit (kMinOutputDb, kMaxOutputDb, f (output));
    p.mix = share (mix);
    p.artefacts = share (artefacts);
    p.dropoutsOn = f (dropoutsOn) >= 0.5f;
    p.crinkles = f (crinkles) >= 0.5f;
    p.azimuth = f (azimuth) >= 0.5f;
    p.crackle = f (crackle) >= 0.5f;
    p.medium = (dsp::Medium) juce::jlimit (0, dsp::kMediumCount - 1, juce::roundToInt (f (medium)));
    p.warp = share (warp);
    p.rumble = share (rumble);
    p.surface = share (surface);
    p.scratch = f (scratch) >= 0.5f;
    return p;
}

} // namespace tide::analog
