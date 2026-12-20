// SPDX-License-Identifier: GPL-3.0-or-later
#include "Parameters.h"

namespace tide::digital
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

    FloatAttributes percentFormat()
    {
        return FloatAttributes()
            .withLabel ("%")
            .withStringFromValueFunction ([] (float v, int) { return formatPercent (v); })
            .withValueFromStringFunction (parseNumber);
    }

    /** Bitrates feel even on a log scale: 8 to 16 kbps is as big a step as 128 to 256. */
    juce::NormalisableRange<float> bitrateRange()
    {
        const float lo = dsp::kMinBitrate, hi = dsp::kMaxBitrate;
        return { lo, hi,
                 [=] (float, float, float v) { return lo * std::pow (hi / lo, v); },
                 [=] (float, float, float x) { return std::log (juce::jlimit (lo, hi, x) / lo) / std::log (hi / lo); },
                 [=] (float, float, float x) { return juce::jlimit (lo, hi, x < 20.0f ? std::round (x * 2.0f) * 0.5f : std::round (x)); } };
    }
    /** A phone line starts at about 300 Hz: the middle of the knob sits at 150 Hz, so the lows,
        where a cut is heard most, get most of the travel. */
    juce::NormalisableRange<float> lowCutRange()
    {
        juce::NormalisableRange<float> range (0.0f, dsp::kMaxLowCutHz, 1.0f);
        range.setSkewForCentre (150.0f);
        return range;
    }

    /** A real call loses 1 to 5 % and is barely usable past 10 %, so the first half of the knob
        covers 0 to 10 %; the rest is there for streams broken on purpose. */
    /** Rates feel even on a log scale, as bitrates do. */
    juce::NormalisableRange<float> logRange (float lo, float hi, float step)
    {
        return { lo, hi,
                 [=] (float, float, float v) { return lo * std::pow (hi / lo, v); },
                 [=] (float, float, float x) { return std::log (juce::jlimit (lo, hi, x) / lo) / std::log (hi / lo); },
                 [=] (float, float, float x) { return juce::jlimit (lo, hi, std::round (x / step) * step); } };
    }

    juce::NormalisableRange<float> lossRange()
    {
        juce::NormalisableRange<float> range (0.0f, kMaxLossPercent, 0.1f);
        range.setSkewForCentre (10.0f);
        return range;
    }
} // namespace

juce::String formatBitrate (float kbps)
{
    if (kbps >= 20.0f)
        return juce::String (juce::roundToInt (kbps)) + " kbps";
    const int halves = juce::roundToInt (kbps * 2.0f); // half steps down where they matter
    return (halves % 2 == 0 ? juce::String (halves / 2) : juce::String ((float) halves * 0.5f, 1)) + " kbps";
}

juce::String formatHz (float hz)
{
    return hz >= 1000.0f ? juce::String (hz / 1000.0f, hz >= 10000.0f ? 1 : 2) + " kHz" : juce::String (juce::roundToInt (hz)) + " Hz";
}

juce::String formatBits (float bits)
{
    const float rounded = std::round (bits * 10.0f) / 10.0f;
    return (std::abs (rounded - std::round (rounded)) < 0.05f ? juce::String (juce::roundToInt (rounded)) : juce::String (rounded, 1)) + "-bit";
}

juce::String formatMs (float ms) { return juce::String (juce::roundToInt (ms)) + " ms"; }

juce::String formatPercent (float percent) { return juce::String (juce::roundToInt (percent)) + " %"; }

juce::String formatLowCut (float hz) { return hz < 1.0f ? juce::String ("Off") : formatHz (hz); }

juce::String formatLoss (float percent)
{
    // Tenths where most of the knob is: 2.5 % and 3 % of frames lost sound different.
    return percent < 0.05f || percent >= 9.95f ? formatPercent (percent) : juce::String (percent, 1) + " %";
}

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto codec = std::make_unique<juce::AudioProcessorParameterGroup> ("codec", "Codec", " | ");
    codec->addChild (std::make_unique<Float> (pid (ids::bitrate), "Bitrate", bitrateRange(), 64.0f,
                                              FloatAttributes()
                                                  .withLabel ("kbps")
                                                  .withStringFromValueFunction ([] (float v, int) { return formatBitrate (v); })
                                                  .withValueFromStringFunction (parseNumber)));
    codec->addChild (std::make_unique<juce::AudioParameterChoice> (pid (ids::frame), "Frame", frameNames, dsp::kNumFrames - 1));
    codec->addChild (std::make_unique<Float> (pid (ids::lowCut), "Low Cut", lowCutRange(), 0.0f,
                                              FloatAttributes()
                                                  .withLabel ("Hz")
                                                  .withStringFromValueFunction ([] (float v, int) { return formatLowCut (v); })
                                                  .withValueFromStringFunction ([] (const juce::String& s) {
                                                      return s.trim().equalsIgnoreCase ("off") ? 0.0f : parseNumber (s);
                                                  })));

    auto damage = std::make_unique<juce::AudioProcessorParameterGroup> ("damage", "Damage", " | ");
    damage->addChild (std::make_unique<Float> (pid (ids::swirl), "Swirl", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 0.0f, percentFormat()));
    damage->addChild (std::make_unique<Float> (pid (ids::collapse), "Stereo Collapse", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 0.0f, percentFormat()));
    damage->addChild (std::make_unique<Float> (pid (ids::loss), "Packet Loss", lossRange(), 0.0f,
                                               FloatAttributes()
                                                   .withLabel ("%")
                                                   .withStringFromValueFunction ([] (float v, int) { return formatLoss (v); })
                                                   .withValueFromStringFunction (parseNumber)));

    auto kind = std::make_unique<juce::AudioProcessorParameterGroup> ("kind", "Type", " | ");
    kind->addChild (std::make_unique<juce::AudioParameterChoice> (pid (ids::type), "Type", typeNames, 0));

    auto sampler = std::make_unique<juce::AudioProcessorParameterGroup> ("sampler", "Sampler", " | ");
    sampler->addChild (std::make_unique<Float> (pid (ids::bits), "Bits", juce::NormalisableRange<float> (dsp::kMinBits, dsp::kMaxBits, 0.1f), 12.0f,
                                                FloatAttributes()
                                                    .withLabel ("bit")
                                                    .withStringFromValueFunction ([] (float v, int) { return formatBits (v); })
                                                    .withValueFromStringFunction (parseNumber)));
    sampler->addChild (std::make_unique<Float> (pid (ids::rate), "Sample Rate", logRange (dsp::kMinRateHz, dsp::kMaxRateHz, 10.0f), 26000.0f,
                                                FloatAttributes()
                                                    .withLabel ("Hz")
                                                    .withStringFromValueFunction ([] (float v, int) { return formatHz (v); })
                                                    .withValueFromStringFunction ([] (const juce::String& s) {
                                                        const float v = parseNumber (s);
                                                        return s.containsIgnoreCase ("k") ? v * 1000.0f : v;
                                                    })));
    sampler->addChild (std::make_unique<Float> (pid (ids::drive), "Drive", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 20.0f, percentFormat()));
    sampler->addChild (std::make_unique<Float> (pid (ids::aliasing), "Aliasing", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 60.0f, percentFormat()));

    auto glitch = std::make_unique<juce::AudioProcessorParameterGroup> ("glitch", "Glitch", " | ");
    glitch->addChild (std::make_unique<Float> (pid (ids::glitchLength), "Glitch Length", logRange (dsp::kMinGlitchMs, dsp::kMaxGlitchMs, 1.0f), 60.0f,
                                               FloatAttributes()
                                                   .withLabel ("ms")
                                                   .withStringFromValueFunction ([] (float v, int) { return formatMs (v); })
                                                   .withValueFromStringFunction (parseNumber)));
    glitch->addChild (std::make_unique<Float> (pid (ids::skips), "Skips", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 30.0f, percentFormat()));
    glitch->addChild (std::make_unique<Float> (pid (ids::stutter), "Stutter", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 20.0f, percentFormat()));

    auto out = std::make_unique<juce::AudioProcessorParameterGroup> ("out", "Output", " | ");
    out->addChild (std::make_unique<Float> (pid (ids::mix), "Mix", juce::NormalisableRange<float> (0.0f, 100.0f, 1.0f), 100.0f, percentFormat()));
    out->addChild (std::make_unique<Bool> (pid (ids::listen), "Listen to Lost", false));

    layout.add (std::move (codec), std::move (damage), std::move (out), std::move (kind), std::move (sampler), std::move (glitch));
    return layout;
}

ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& s)
    : bitrate (get (s, ids::bitrate)), frame (get (s, ids::frame)), swirl (get (s, ids::swirl)), collapse (get (s, ids::collapse)),
      loss (get (s, ids::loss)), mix (get (s, ids::mix)), listen (get (s, ids::listen)), lowCut (get (s, ids::lowCut)),
      type (get (s, ids::type)), bits (get (s, ids::bits)), rate (get (s, ids::rate)), aliasing (get (s, ids::aliasing)),
      drive (get (s, ids::drive)), glitchLength (get (s, ids::glitchLength)), skips (get (s, ids::skips)), stutter (get (s, ids::stutter))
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
    p.bitrate = juce::jlimit (dsp::kMinBitrate, dsp::kMaxBitrate, f (bitrate));
    p.frame = juce::jlimit (0, dsp::kNumFrames - 1, juce::roundToInt (f (frame)));
    p.swirl = f (swirl) * 0.01f;
    p.collapse = f (collapse) * 0.01f;
    p.loss = f (loss) * 0.01f;
    p.mix = f (mix) * 0.01f;
    p.listenLost = f (listen) >= 0.5f;
    p.lowCutHz = f (lowCut);
    p.type = (dsp::Type) juce::jlimit (0, dsp::kNumTypes - 1, juce::roundToInt (f (type)));
    p.bits = f (bits);
    p.rateHz = f (rate);
    p.aliasing = f (aliasing) * 0.01f;
    p.drive = f (drive) * 0.01f;
    p.glitchMs = f (glitchLength);
    p.skips = f (skips) * 0.01f;
    p.stutter = f (stutter) * 0.01f;
    return p;
}

} // namespace tide::digital
