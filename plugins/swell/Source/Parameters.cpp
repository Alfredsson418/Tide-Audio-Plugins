// SPDX-License-Identifier: GPL-3.0-or-later
#include "Parameters.h"

namespace tide::swell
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

    std::unique_ptr<juce::AudioProcessorParameterGroup> laneGroup (LaneId lane)
    {
        const int l = (int) lane;
        const juce::String name = lane == LaneId::volume ? "Volume" : "Filter";
        auto g = std::make_unique<juce::AudioProcessorParameterGroup> (lane == LaneId::volume ? "volShape" : "fltShape",
                                                                       name + " Shape", " | ");
        g->addChild (std::make_unique<juce::AudioParameterInt> (pid (ids::points[l]), name + " Points", 1, dsp::kMaxPoints, kDefaultCount[l]));
        for (int i = 0; i < dsp::kMaxPoints; ++i)
        {
            const auto& d = kDefaultPoints[l][i];
            const juce::String n = name + " Point " + juce::String (i + 1);
            g->addChild (std::make_unique<Float> (pid (ids::time[l][i]), n + " Time", juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), d.time, percentFormat()));
            g->addChild (std::make_unique<Float> (pid (ids::value[l][i]), n + " Value", juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), d.value, percentFormat()));
            g->addChild (std::make_unique<Float> (pid (ids::curve[l][i]), n + " Curve", juce::NormalisableRange<float> (-100.0f, 100.0f, 1.0f), d.curve,
                                                  FloatAttributes().withStringFromValueFunction ([] (float v, int) { return juce::String (juce::roundToInt (v)); })
                                                                   .withValueFromStringFunction (parseNumber)));
        }
        return g;
    }
} // namespace

const juce::StringArray& lengthNames()
{
    static const juce::StringArray names { "1/16", "1/8", "1/4", "1/2", "1 Bar", "2 Bars", "4 Bars" };
    jassert (names.size() == (int) dsp::kLengthBeats.size());
    return names;
}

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

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto rhythm = std::make_unique<juce::AudioProcessorParameterGroup> ("rhythm", "Rhythm", " | ");
    rhythm->addChild (std::make_unique<juce::AudioParameterChoice> (pid (ids::length), "Length", lengthNames(), 2));
    rhythm->addChild (std::make_unique<Float> (pid (ids::offset), "Offset", juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 0.0f, percentFormat()));

    auto volume = std::make_unique<juce::AudioProcessorParameterGroup> ("volume", "Volume", " | ");
    volume->addChild (std::make_unique<Float> (pid (ids::depth), "Depth", juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 70.0f, percentFormat()));

    auto filter = std::make_unique<juce::AudioProcessorParameterGroup> ("filter", "Filter", " | ");
    filter->addChild (std::make_unique<juce::AudioParameterBool> (pid (ids::filterOn), "Filter", false));
    // The choice list is stored in sessions: append only.
    filter->addChild (std::make_unique<juce::AudioParameterChoice> (pid (ids::filterType), "Filter Type", juce::StringArray { "Low-pass", "High-pass" }, 0));
    filter->addChild (std::make_unique<Float> (pid (ids::filterLow), "Filter Low", logRange (kMinFreq, kMaxFreq, 0.1f), 300.0f, hzFormat()));
    filter->addChild (std::make_unique<Float> (pid (ids::filterHigh), "Filter High", logRange (kMinFreq, kMaxFreq, 0.1f), 8000.0f, hzFormat()));
    filter->addChild (std::make_unique<Float> (pid (ids::resonance), "Resonance", juce::NormalisableRange<float> (0.0f, 100.0f, 0.1f), 25.0f, percentFormat()));

    auto out = std::make_unique<juce::AudioProcessorParameterGroup> ("out", "Output", " | ");
    out->addChild (std::make_unique<Float> (pid (ids::output), "Output", juce::NormalisableRange<float> (-12.0f, 12.0f, 0.1f), 0.0f, dbFormat()));

    layout.add (std::move (rhythm), std::move (volume), laneGroup (LaneId::volume), std::move (filter), laneGroup (LaneId::filter), std::move (out));
    return layout;
}

ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& s)
    : length (get (s, ids::length)), offset (get (s, ids::offset)), depth (get (s, ids::depth)), filterOn (get (s, ids::filterOn)),
      filterType (get (s, ids::filterType)), filterLow (get (s, ids::filterLow)), filterHigh (get (s, ids::filterHigh)),
      resonance (get (s, ids::resonance)), output (get (s, ids::output))
{
    for (int l = 0; l < 2; ++l)
    {
        auto& lane = lanes[(size_t) l];
        lane.count = get (s, ids::points[l]);
        for (int i = 0; i < dsp::kMaxPoints; ++i)
        {
            lane.time[(size_t) i] = get (s, ids::time[l][i]);
            lane.value[(size_t) i] = get (s, ids::value[l][i]);
            lane.curve[(size_t) i] = get (s, ids::curve[l][i]);
        }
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
    p.length = juce::roundToInt (f (length));
    p.offset = f (offset) * 0.01f;
    p.depth = f (depth) * 0.01f;
    p.filterOn = f (filterOn) > 0.5f;
    p.filterType = juce::roundToInt (f (filterType)) == 1 ? dsp::FilterType::highpass : dsp::FilterType::lowpass;
    p.lowHz = f (filterLow);
    p.highHz = f (filterHigh);
    p.resonance = f (resonance) * 0.01f;
    p.outputDb = f (output);
    for (int l = 0; l < 2; ++l)
    {
        const auto& atoms = lanes[(size_t) l];
        auto& lane = l == 0 ? p.volume : p.filter;
        lane.count = juce::jlimit (1, dsp::kMaxPoints, juce::roundToInt (f (atoms.count)));
        for (int i = 0; i < dsp::kMaxPoints; ++i)
            lane.points[(size_t) i] = { f (atoms.time[(size_t) i]) * 0.01f, f (atoms.value[(size_t) i]) * 0.01f, f (atoms.curve[(size_t) i]) * 0.01f };
    }
    return p;
}

} // namespace tide::swell
