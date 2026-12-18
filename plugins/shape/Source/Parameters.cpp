// SPDX-License-Identifier: GPL-3.0-or-later
#include "Parameters.h"

namespace tide::shape
{
namespace
{
    using Float = juce::AudioParameterFloat;
    using Choice = juce::AudioParameterChoice;
    using Bool = juce::AudioParameterBool;
    using FloatAttributes = juce::AudioParameterFloatAttributes;

    juce::ParameterID pid (const juce::String& id) { return { id, kParameterVersion }; }

    /** Logarithmic range: equal travel per octave (frequency) or per doubling (Q). Values are rounded
        to `step`, so a value survives the trip to 0..1 and back exactly: auval checks that a
        parameter set to its default reads back as its default (500 Hz came back as 499.99997). */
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
            .withStringFromValueFunction ([] (float v, int) { return formatGain (v); })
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

    FloatAttributes qFormat()
    {
        return FloatAttributes()
            .withStringFromValueFunction ([] (float v, int) { return formatQ (v); })
            .withValueFromStringFunction ([] (const juce::String& s) { return s.retainCharacters ("0123456789.").getFloatValue(); });
    }

    const BandDefaults defaults[dsp::kNumBands] = {
        { dsp::FilterType::highPass, 30.0f, 0.71f, 3 },
        { dsp::FilterType::lowShelf, 80.0f, 0.71f, 1 },
        { dsp::FilterType::bell, 200.0f, 1.0f, 1 },
        { dsp::FilterType::bell, 500.0f, 1.0f, 1 },
        { dsp::FilterType::bell, 1200.0f, 1.0f, 1 },
        { dsp::FilterType::bell, 3000.0f, 1.0f, 1 },
        { dsp::FilterType::highShelf, 10000.0f, 0.71f, 1 },
        { dsp::FilterType::lowPass, 18000.0f, 0.71f, 3 },
    };
} // namespace

juce::String ids::band (int index, Field field)
{
    return "b" + juce::String (index + 1) + "_" + bandFields[(int) field];
}

const juce::StringArray& typeNames()
{
    static const juce::StringArray names { "Low Pass", "High Pass", "Low Shelf", "High Shelf", "Bell", "Notch", "Band Pass", "All Pass" };
    return names;
}

const juce::StringArray& slopeNames()
{
    static const juce::StringArray names { "6 dB/oct", "12 dB/oct", "18 dB/oct", "24 dB/oct", "36 dB/oct", "48 dB/oct", "72 dB/oct", "96 dB/oct" };
    return names;
}

const juce::StringArray& phaseNames()
{
    static const juce::StringArray names { "Minimum Phase", "Matched", "Linear Phase" };
    return names;
}

const juce::StringArray& channelNames()
{
    static const juce::StringArray names { "Stereo", "Left/Right", "Mid/Side" };
    return names;
}

const juce::StringArray& placementNames()
{
    static const juce::StringArray names { "Both", "Left/Mid", "Right/Side" };
    return names;
}

const juce::StringArray& keyNames()
{
    static const juce::StringArray names { "Input", "Side Chain" };
    return names;
}

const BandDefaults& bandDefaults (int band) { return defaults[juce::jlimit (0, dsp::kNumBands - 1, band)]; }

juce::String formatFrequency (float hz)
{
    if (hz >= 1000.0f)
        return juce::String (hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + " kHz";
    return juce::String (hz, hz < 100.0f ? 1 : 0) + " Hz";
}

juce::String formatGain (float db)
{
    const float rounded = std::round (db * 10.0f) / 10.0f;
    return (rounded > 0.0f ? "+" : "") + juce::String (rounded == 0.0f ? 0.0f : rounded, 1) + " dB";
}

juce::String formatQ (float q) { return juce::String (q, q < 10.0f ? 2 : 1); }

juce::String formatTime (float ms)
{
    if (ms >= 1000.0f)
        return juce::String (ms / 1000.0f, 2) + " s";
    return juce::String (ms, ms < 10.0f ? 1 : 0) + " ms";
}

juce::String formatRatio (float ratio) { return juce::String (ratio, ratio < 10.0f ? 1 : 0) + ":1"; }

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto global = std::make_unique<juce::AudioProcessorParameterGroup> ("global", "Global", " | ");
    global->addChild (std::make_unique<Choice> (pid (ids::phase), "Phase Mode", phaseNames(), 0));
    global->addChild (std::make_unique<Choice> (pid (ids::channels), "Channels", channelNames(), 0));
    global->addChild (std::make_unique<Float> (pid (ids::output), "Output", juce::NormalisableRange<float> (-24.0f, 24.0f, 0.1f), 0.0f, dbFormat()));
    layout.add (std::move (global));

    using F = ids::Field;
    for (int b = 0; b < dsp::kNumBands; ++b)
    {
        const auto& d = defaults[b];
        const auto prefix = "Band " + juce::String (b + 1) + " ";
        auto group = std::make_unique<juce::AudioProcessorParameterGroup> ("band" + juce::String (b + 1), "Band " + juce::String (b + 1), " | ");
        group->addChild (std::make_unique<Bool> (pid (ids::band (b, F::on)), prefix + "On", false));
        group->addChild (std::make_unique<Choice> (pid (ids::band (b, F::type)), prefix + "Type", typeNames(), (int) d.type));
        group->addChild (std::make_unique<Float> (pid (ids::band (b, F::freq)), prefix + "Frequency", logRange (kMinFreq, kMaxFreq, 0.01f), d.freq, hzFormat()));
        group->addChild (std::make_unique<Float> (pid (ids::band (b, F::gain)), prefix + "Gain", juce::NormalisableRange<float> (-kMaxGainDb, kMaxGainDb, 0.0f), 0.0f, dbFormat()));
        group->addChild (std::make_unique<Float> (pid (ids::band (b, F::q)), prefix + "Q", logRange (kMinQ, kMaxQ, 0.0001f), d.q, qFormat()));
        group->addChild (std::make_unique<Choice> (pid (ids::band (b, F::slope)), prefix + "Slope", slopeNames(), d.slope));
        group->addChild (std::make_unique<Choice> (pid (ids::band (b, F::placement)), prefix + "Channel", placementNames(), 0));
        group->addChild (std::make_unique<Bool> (pid (ids::band (b, F::dynamic)), prefix + "Dynamic", false));
        group->addChild (std::make_unique<Float> (pid (ids::band (b, F::threshold)), prefix + "Threshold",
                                                  juce::NormalisableRange<float> (-60.0f, 0.0f, 0.1f), -30.0f, dbFormat()));
        group->addChild (std::make_unique<Float> (pid (ids::band (b, F::range)), prefix + "Range",
                                                  juce::NormalisableRange<float> (-dsp::Engine::kMaxRangeDb, dsp::Engine::kMaxRangeDb, 0.1f), -6.0f, dbFormat()));
        group->addChild (std::make_unique<Float> (pid (ids::band (b, F::ratio)), prefix + "Ratio", logRange (1.0f, 20.0f, 0.01f), 4.0f,
                                                  FloatAttributes().withStringFromValueFunction ([] (float v, int) { return formatRatio (v); })
                                                                   .withValueFromStringFunction (parseNumber)));
        group->addChild (std::make_unique<Float> (pid (ids::band (b, F::attack)), prefix + "Attack", logRange (0.5f, 200.0f, 0.01f), 10.0f, msFormat()));
        group->addChild (std::make_unique<Float> (pid (ids::band (b, F::release)), prefix + "Release", logRange (5.0f, 2000.0f, 0.1f), 150.0f, msFormat()));
        group->addChild (std::make_unique<Choice> (pid (ids::band (b, F::key)), prefix + "Key", keyNames(), 0));
        layout.add (std::move (group));
    }
    return layout;
}

ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& s)
{
    auto get = [&] (const juce::String& id)
    {
        auto* p = s.getRawParameterValue (id);
        jassert (p != nullptr);
        return p;
    };
    using F = ids::Field;
    for (int b = 0; b < dsp::kNumBands; ++b)
        bands[(size_t) b] = { get (ids::band (b, F::on)), get (ids::band (b, F::type)), get (ids::band (b, F::freq)),
                              get (ids::band (b, F::gain)), get (ids::band (b, F::q)), get (ids::band (b, F::slope)),
                              get (ids::band (b, F::placement)),
                              get (ids::band (b, F::dynamic)), get (ids::band (b, F::threshold)), get (ids::band (b, F::range)),
                              get (ids::band (b, F::ratio)), get (ids::band (b, F::attack)), get (ids::band (b, F::release)),
                              get (ids::band (b, F::key)) };
    phase = get (ids::phase);
    channels = get (ids::channels);
    output = get (ids::output);
}

dsp::EngineParams ParameterReader::read() const noexcept
{
    auto f = [] (const std::atomic<float>* a) { return a->load (std::memory_order_relaxed); };
    auto i = [&] (const std::atomic<float>* a) { return (int) std::lround (f (a)); };

    dsp::EngineParams p;
    for (int b = 0; b < dsp::kNumBands; ++b)
    {
        const auto& src = bands[(size_t) b];
        auto& dst = p.bands[(size_t) b];
        dst.on = f (src.on) >= 0.5f;
        dst.type = (dsp::FilterType) juce::jlimit (0, dsp::kNumFilterTypes - 1, i (src.type));
        dst.freq = f (src.freq);
        dst.gainDb = f (src.gain);
        dst.q = f (src.q);
        dst.slope = juce::jlimit (0, dsp::kNumSlopes - 1, i (src.slope));
        dst.placement = (dsp::Placement) juce::jlimit (0, 2, i (src.placement));
        dst.dynamic = f (src.dynamic) >= 0.5f;
        dst.thresholdDb = f (src.threshold);
        dst.rangeDb = f (src.range);
        dst.ratio = f (src.ratio);
        dst.attackMs = f (src.attack);
        dst.releaseMs = f (src.release);
        dst.external = i (src.key) == 1;
    }
    p.phase = (dsp::PhaseMode) juce::jlimit (0, 2, i (phase));
    p.channels = (dsp::ChannelMode) juce::jlimit (0, 2, i (channels));
    p.outputDb = f (output);
    return p;
}

} // namespace tide::shape
