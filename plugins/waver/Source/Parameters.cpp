// SPDX-License-Identifier: GPL-3.0-or-later
#include "Parameters.h"

namespace tide::waver
{
namespace
{
    using Float = juce::AudioParameterFloat;
    using Choice = juce::AudioParameterChoice;
    using Bool = juce::AudioParameterBool;
    using FloatAttributes = juce::AudioParameterFloatAttributes;

    juce::ParameterID pid (const char* id) { return { id, kParameterVersion }; }

    /** Logarithmic range: equal knob travel per octave. */
    juce::NormalisableRange<float> logRange (float lo, float hi)
    {
        return juce::NormalisableRange<float> { lo, hi,
                 [] (float start, float end, float t) { return start * std::pow (end / start, t); },
                 [] (float start, float end, float v) { return std::log (v / start) / std::log (end / start); },
                 [] (float start, float end, float v) { return juce::jlimit (start, end, v); } };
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

    FloatAttributes rateFormat()
    {
        return FloatAttributes()
            .withLabel ("Hz")
            .withStringFromValueFunction ([] (float v, int) { return juce::String (v, v < 1.0f ? 3 : 2) + " Hz"; })
            .withValueFromStringFunction ([] (const juce::String& s) { return s.retainCharacters ("0123456789.").getFloatValue(); });
    }

    FloatAttributes percentFormat()
    {
        return FloatAttributes()
            .withLabel ("%")
            .withStringFromValueFunction ([] (float v, int) { return juce::String (juce::roundToInt (v)) + " %"; })
            .withValueFromStringFunction ([] (const juce::String& s) { return s.retainCharacters ("0123456789.").getFloatValue(); });
    }

    FloatAttributes degreesFormat()
    {
        return FloatAttributes()
            .withLabel (juce::CharPointer_UTF8 ("\xc2\xb0"))
            .withStringFromValueFunction ([] (float v, int) { return juce::String (juce::roundToInt (v)) + juce::String (juce::CharPointer_UTF8 ("\xc2\xb0")); })
            .withValueFromStringFunction ([] (const juce::String& s) { return s.retainCharacters ("0123456789.").getFloatValue(); });
    }
} // namespace

const juce::StringArray& noteNames()
{
    static const juce::StringArray names { "1/32", "1/16T", "1/16", "1/8T", "1/16D", "1/8",
                                           "1/4T", "1/8D", "1/4", "1/2T", "1/4D", "1/2",
                                           "1/1T", "1/2D", "1/1", "2 bars", "4 bars" };
    jassert (names.size() == (int) dsp::kNoteBeats.size());
    return names;
}

const juce::StringArray& shapeNames()
{
    static const juce::StringArray names { "Sine", "Triangle", "Square", "Ramp Up", "Ramp Down" };
    return names;
}

const juce::StringArray& modeNames()
{
    static const juce::StringArray names { "Tremolo", "Pan", "Harmonic" };
    return names;
}

juce::String formatFrequency (float hz)
{
    if (hz >= 1000.0f)
        return juce::String (hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + " kHz";
    return juce::String (juce::roundToInt (hz)) + " Hz";
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    using dsp::Engine;
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto rate = std::make_unique<juce::AudioProcessorParameterGroup> ("rate", "Rate", " | ");
    rate->addChild (std::make_unique<Bool> (pid (ids::sync), "Sync", true));
    rate->addChild (std::make_unique<Float> (pid (ids::rate), "Rate", logRange (Engine::kMinRateHz, Engine::kMaxRateHz), 4.0f, rateFormat()));
    rate->addChild (std::make_unique<Choice> (pid (ids::note), "Note", noteNames(), 5));
    rate->addChild (std::make_unique<Float> (pid (ids::phase), "Phase", juce::NormalisableRange<float> (0.0f, 360.0f, 1.0f), 0.0f, degreesFormat()));
    rate->addChild (std::make_unique<Float> (pid (ids::stereo), "Stereo Phase", juce::NormalisableRange<float> (0.0f, 180.0f, 1.0f), 0.0f, degreesFormat()));

    auto shape = std::make_unique<juce::AudioProcessorParameterGroup> ("shape", "Shape", " | ");
    shape->addChild (std::make_unique<Choice> (pid (ids::mode), "Mode", modeNames(), 0));
    shape->addChild (std::make_unique<Choice> (pid (ids::shape), "Shape", shapeNames(), 0));
    shape->addChild (std::make_unique<Float> (pid (ids::depth), "Depth", juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 50.0f, percentFormat()));
    shape->addChild (std::make_unique<Float> (pid (ids::smooth), "Smooth", juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 0.0f, percentFormat()));

    auto band = std::make_unique<juce::AudioProcessorParameterGroup> ("band", "Band", " | ");
    band->addChild (std::make_unique<Bool> (pid (ids::lowOn), "Low Edge", false));
    band->addChild (std::make_unique<Float> (pid (ids::lowFreq), "Low Edge Freq", logRange (kMinFreq, kMaxFreq), 200.0f, hzFormat()));
    band->addChild (std::make_unique<Bool> (pid (ids::highOn), "High Edge", false));
    band->addChild (std::make_unique<Float> (pid (ids::highFreq), "High Edge Freq", logRange (kMinFreq, kMaxFreq), 5000.0f, hzFormat()));
    band->addChild (std::make_unique<Float> (pid (ids::split), "Harmonic Split", logRange (kMinFreq, kMaxFreq), 800.0f, hzFormat()));

    layout.add (std::move (rate), std::move (shape), std::move (band));
    return layout;
}

ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& s)
{
    sync = get (s, ids::sync);
    rate = get (s, ids::rate);
    note = get (s, ids::note);
    shape = get (s, ids::shape);
    smooth = get (s, ids::smooth);
    depth = get (s, ids::depth);
    phase = get (s, ids::phase);
    stereo = get (s, ids::stereo);
    mode = get (s, ids::mode);
    lowOn = get (s, ids::lowOn);
    lowFreq = get (s, ids::lowFreq);
    highOn = get (s, ids::highOn);
    highFreq = get (s, ids::highFreq);
    split = get (s, ids::split);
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
    p.sync = b (sync);
    p.rateHz = f (rate);
    p.note = i (note);
    p.shape = (dsp::Shape) std::clamp (i (shape), 0, 4);
    p.smooth = f (smooth) * 0.01f;
    p.depth = f (depth) * 0.01f;
    p.phase = f (phase) / 360.0f;
    p.stereo = f (stereo) / 360.0f;
    p.mode = (dsp::Mode) std::clamp (i (mode), 0, 2);
    p.lowEdgeOn = b (lowOn);
    p.lowEdgeHz = f (lowFreq);
    p.highEdgeOn = b (highOn);
    p.highEdgeHz = f (highFreq);
    p.splitHz = f (split);
    return p;
}

} // namespace tide::waver
