// SPDX-License-Identifier: GPL-3.0-or-later
#include "Parameters.h"

namespace tide::echo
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
    juce::NormalisableRange<float> frequencyRange (float lo, float hi)
    {
        return juce::NormalisableRange<float> { lo, hi,
                 [] (float start, float end, float t) { return start * std::pow (end / start, t); },
                 [] (float start, float end, float v) { return std::log (v / start) / std::log (end / start); },
                 [] (float start, float end, float v) { return juce::jlimit (start, end, v); } };
    }

    FloatAttributes dbFormat()
    {
        return FloatAttributes()
            .withLabel ("dB")
            .withStringFromValueFunction ([] (float v, int) { return juce::String (v, 1) + " dB"; })
            .withValueFromStringFunction ([] (const juce::String& s) { return s.retainCharacters ("-0123456789.").getFloatValue(); });
    }

    FloatAttributes msFormat()
    {
        return FloatAttributes()
            .withLabel ("ms")
            .withStringFromValueFunction ([] (float v, int) { return formatTime (v); })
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

    FloatAttributes percentFormat (bool signedValue = false)
    {
        return FloatAttributes()
            .withLabel ("%")
            .withStringFromValueFunction ([signedValue] (float v, int) {
                const int rounded = juce::roundToInt (v);
                return (signedValue && rounded > 0 ? "+" : "") + juce::String (rounded) + " %";
            })
            .withValueFromStringFunction ([] (const juce::String& s) { return s.retainCharacters ("-0123456789.").getFloatValue(); });
    }
} // namespace

const juce::StringArray& noteNames()
{
    static const juce::StringArray names { "1/64", "1/32T", "1/32", "1/16T", "1/32D", "1/16",
                                           "1/8T", "1/16D", "1/8", "1/4T", "1/8D", "1/4",
                                           "1/2T", "1/4D", "1/2", "1/1T", "1/2D", "1/1" };
    jassert (names.size() == (int) dsp::kNoteBeats.size());
    return names;
}

juce::String formatFrequency (float hz)
{
    if (hz >= 1000.0f)
        return juce::String (hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + " kHz";
    return juce::String (juce::roundToInt (hz)) + " Hz";
}

juce::String formatTime (float ms)
{
    if (ms >= 1000.0f)
        return juce::String (ms / 1000.0f, 2) + " s";
    return juce::String (ms, ms < 10.0f ? 2 : (ms < 100.0f ? 1 : 0)) + " ms";
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    using dsp::Engine;
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto time = std::make_unique<juce::AudioProcessorParameterGroup> ("time", "Time", " | ");
    time->addChild (std::make_unique<Bool> (pid (ids::sync), "Sync", true));
    time->addChild (std::make_unique<Float> (pid (ids::time), "Time", skewed (Engine::kMinTimeMs, Engine::kMaxTimeMs, 300.0f, 0.01f), 375.0f, msFormat()));
    time->addChild (std::make_unique<Choice> (pid (ids::note), "Note", noteNames(), 10));
    time->addChild (std::make_unique<Float> (pid (ids::offset), "Offset", juce::NormalisableRange<float> (-100.0f * Engine::kMaxOffset, 100.0f * Engine::kMaxOffset, 0.1f), 0.0f, percentFormat (true)));
    time->addChild (std::make_unique<Choice> (pid (ids::mode), "Mode", juce::StringArray { "Stereo", "Ping-Pong" }, 0));

    auto feedback = std::make_unique<juce::AudioProcessorParameterGroup> ("feedback", "Feedback", " | ");
    feedback->addChild (std::make_unique<Float> (pid (ids::feedback), "Feedback", juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 40.0f, percentFormat()));
    feedback->addChild (std::make_unique<Bool> (pid (ids::lowCutOn), "Low Cut", true));
    feedback->addChild (std::make_unique<Float> (pid (ids::lowCut), "Low Cut Freq", frequencyRange (20.0f, 2000.0f), 150.0f, hzFormat()));
    feedback->addChild (std::make_unique<Bool> (pid (ids::highCutOn), "High Cut", true));
    feedback->addChild (std::make_unique<Float> (pid (ids::highCut), "High Cut Freq", frequencyRange (500.0f, 20000.0f), 6000.0f, hzFormat()));

    auto ducking = std::make_unique<juce::AudioProcessorParameterGroup> ("ducking", "Ducking", " | ");
    ducking->addChild (std::make_unique<Float> (pid (ids::duck), "Duck", juce::NormalisableRange<float> (0.0f, Engine::kMaxDuckDb, 0.1f), 0.0f, dbFormat()));
    ducking->addChild (std::make_unique<Float> (pid (ids::duckThreshold), "Duck Threshold", juce::NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -30.0f, dbFormat()));
    ducking->addChild (std::make_unique<Float> (pid (ids::duckRelease), "Duck Release", skewed (20.0f, 2000.0f, 250.0f), 250.0f, msFormat()));
    ducking->addChild (std::make_unique<Choice> (pid (ids::keySource), "Duck Key", juce::StringArray { "Input", "Side Chain" }, 0));

    auto output = std::make_unique<juce::AudioProcessorParameterGroup> ("output", "Output", " | ");
    output->addChild (std::make_unique<Float> (pid (ids::width), "Width", juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 100.0f, percentFormat()));
    output->addChild (std::make_unique<Float> (pid (ids::mix), "Mix", juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 30.0f, percentFormat()));

    layout.add (std::move (time), std::move (feedback), std::move (ducking), std::move (output));
    return layout;
}

ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& s)
{
    sync = get (s, ids::sync);
    time = get (s, ids::time);
    note = get (s, ids::note);
    offset = get (s, ids::offset);
    mode = get (s, ids::mode);
    feedback = get (s, ids::feedback);
    lowCutOn = get (s, ids::lowCutOn);
    lowCut = get (s, ids::lowCut);
    highCutOn = get (s, ids::highCutOn);
    highCut = get (s, ids::highCut);
    keySource = get (s, ids::keySource);
    duck = get (s, ids::duck);
    duckThreshold = get (s, ids::duckThreshold);
    duckRelease = get (s, ids::duckRelease);
    width = get (s, ids::width);
    mix = get (s, ids::mix);
}

std::atomic<float>* ParameterReader::get (juce::AudioProcessorValueTreeState& s, const char* id)
{
    auto* p = s.getRawParameterValue (id);
    jassert (p != nullptr);
    return p;
}

dsp::EngineParams ParameterReader::read (float bpm) const noexcept
{
    auto f = [] (const std::atomic<float>* a) { return a->load (std::memory_order_relaxed); };
    auto b = [&] (const std::atomic<float>* a) { return f (a) >= 0.5f; };
    auto i = [&] (const std::atomic<float>* a) { return (int) std::lround (f (a)); };

    dsp::EngineParams p;
    p.sync = b (sync);
    p.timeMs = f (time);
    p.note = i (note);
    p.bpm = bpm;
    p.offset = f (offset) * 0.01f;
    p.mode = i (mode) == 1 ? dsp::Mode::pingPong : dsp::Mode::stereo;
    p.feedback = f (feedback) * 0.01f;
    p.lowCutOn = b (lowCutOn);
    p.lowCutHz = f (lowCut);
    p.highCutOn = b (highCutOn);
    p.highCutHz = f (highCut);
    p.external = i (keySource) == 1;
    p.duckDb = f (duck);
    p.duckThresholdDb = f (duckThreshold);
    p.duckReleaseMs = f (duckRelease);
    p.width = f (width) * 0.01f;
    p.mix = f (mix) * 0.01f;
    return p;
}

} // namespace tide::echo
