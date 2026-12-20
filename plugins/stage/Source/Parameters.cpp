// SPDX-License-Identifier: GPL-3.0-or-later
#include "Parameters.h"

namespace tide::stage
{
namespace
{
    using Float = juce::AudioParameterFloat;
    using Bool = juce::AudioParameterBool;
    using Choice = juce::AudioParameterChoice;
    using FloatAttributes = juce::AudioParameterFloatAttributes;

    juce::ParameterID pid (const char* id) { return { id, kParameterVersion }; }

    float parseNumber (const juce::String& s)
    {
        return s.replace (juce::CharPointer_UTF8 ("\xe2\x88\x92"), "-").retainCharacters ("-+0123456789.").getFloatValue();
    }

    FloatAttributes format (const char* label, juce::String (*f) (float))
    {
        return FloatAttributes()
            .withLabel (label)
            .withStringFromValueFunction ([f] (float v, int) { return f (v); })
            .withValueFromStringFunction (parseNumber);
    }

    juce::NormalisableRange<float> percent() { return { 0.0f, 100.0f, 1.0f }; }

    /** Distance is heard on a log scale: 1 to 2 m is as big a step as 10 to 20 m. */
    juce::NormalisableRange<float> logRange (float lo, float hi, float step)
    {
        return { lo, hi,
                 [=] (float, float, float v) { return lo * std::pow (hi / lo, v); },
                 [=] (float, float, float x) { return std::log (juce::jlimit (lo, hi, x) / lo) / std::log (hi / lo); },
                 [=] (float, float, float x) { return juce::jlimit (lo, hi, std::round (x / step) * step); } };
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

juce::String formatAngle (float degrees)
{
    const int a = juce::roundToInt (degrees);
    if (a == 0)
        return "Ahead";
    if (std::abs (a) == 180)
        return "Behind";
    return (a < 0 ? "L " : "R ") + juce::String (std::abs (a)) + juce::String (juce::CharPointer_UTF8 ("\xc2\xb0"));
}

juce::String formatMetres (float m) { return (m < 10.0f ? juce::String (m, 1) : juce::String (juce::roundToInt (m))) + " m"; }

juce::String formatCm (float cm) { return juce::String (juce::roundToInt (cm)) + " cm"; }

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout()
{
    juce::AudioProcessorValueTreeState::ParameterLayout layout;

    auto stage = std::make_unique<juce::AudioProcessorParameterGroup> ("stage", "Stage", " | ");
    // All the way round: 0 ahead, 90 to the right, -90 to the left, either end behind.
    stage->addChild (std::make_unique<Float> (pid (ids::angle), "Angle", juce::NormalisableRange<float> (-180.0f, 180.0f, 1.0f), 0.0f,
                                              FloatAttributes()
                                                  .withLabel (juce::CharPointer_UTF8 ("\xc2\xb0"))
                                                  .withStringFromValueFunction ([] (float v, int) { return formatAngle (v); })
                                                  .withValueFromStringFunction ([] (const juce::String& text) {
                                                      const auto s = text.trim();
                                                      if (s.startsWithIgnoreCase ("b"))
                                                          return 180.0f;
                                                      if (s.startsWithIgnoreCase ("a") || s.startsWithIgnoreCase ("c"))
                                                          return 0.0f;
                                                      const float v = std::abs (parseNumber (s));
                                                      return s.startsWithIgnoreCase ("l") ? -v : (s.startsWithIgnoreCase ("r") ? v : parseNumber (s));
                                                  })));
    stage->addChild (std::make_unique<Float> (pid (ids::distance), "Distance", logRange (dsp::kMinDistanceM, dsp::kMaxDistanceM, 0.1f), 2.0f,
                                              format ("m", formatMetres)));
    stage->addChild (std::make_unique<Float> (pid (ids::width), "Width", percent(), 100.0f, format ("%", formatPercent)));
    stage->addChild (std::make_unique<Float> (pid (ids::air), "Air", percent(), 50.0f, format ("%", formatPercent)));
    // On by default, so placing a sound further back doesn't also make the track quieter.
    stage->addChild (std::make_unique<Bool> (pid (ids::keepLevel), "Keep Level", true));

    auto room = std::make_unique<juce::AudioProcessorParameterGroup> ("room", "Room", " | ");
    room->addChild (std::make_unique<Choice> (pid (ids::room), "Room", roomNames, 1));
    room->addChild (std::make_unique<Float> (pid (ids::reflections), "Reflections", percent(), 40.0f, format ("%", formatPercent)));
    room->addChild (std::make_unique<Float> (pid (ids::reverb), "Reverb", percent(), 35.0f, format ("%", formatPercent)));
    room->addChild (std::make_unique<Float> (pid (ids::output), "Output", juce::NormalisableRange<float> (-24.0f, 12.0f, 0.1f), 0.0f,
                                             format ("dB", formatDb)));

    auto heard = std::make_unique<juce::AudioProcessorParameterGroup> ("heard", "Heard From", " | ");
    heard->addChild (std::make_unique<Choice> (pid (ids::place), "Heard From", placeNames, 0));
    heard->addChild (std::make_unique<Float> (pid (ids::howFarIn), "How Far In", percent(), 100.0f, format ("%", formatPercent)));
    heard->addChild (std::make_unique<Choice> (pid (ids::wall), "Wall", wallNames, 0));
    heard->addChild (std::make_unique<Float> (pid (ids::thickness), "Thickness",
                                              logRange (dsp::kMinThicknessCm, dsp::kMaxThicknessCm, 1.0f), 12.0f, format ("cm", formatCm)));
    heard->addChild (std::make_unique<Float> (pid (ids::door), "Door", percent(), 0.0f, format ("%", formatPercent)));
    heard->addChild (std::make_unique<Choice> (pid (ids::speaker), "Speaker", speakerNames, 0));
    heard->addChild (std::make_unique<Float> (pid (ids::rattle), "Rattle", percent(), 50.0f, format ("%", formatPercent)));
    heard->addChild (std::make_unique<Float> (pid (ids::slap), "Slap", percent(), 40.0f, format ("%", formatPercent)));

    layout.add (std::move (stage), std::move (room), std::move (heard));
    return layout;
}

ParameterReader::ParameterReader (juce::AudioProcessorValueTreeState& s)
    : angle (get (s, ids::angle)), distance (get (s, ids::distance)), width (get (s, ids::width)), air (get (s, ids::air)),
      keepLevel (get (s, ids::keepLevel)), room (get (s, ids::room)), reflections (get (s, ids::reflections)), reverb (get (s, ids::reverb)), output (get (s, ids::output)),
      place (get (s, ids::place)), howFarIn (get (s, ids::howFarIn)), wall (get (s, ids::wall)), thickness (get (s, ids::thickness)),
      door (get (s, ids::door)), speaker (get (s, ids::speaker)), rattle (get (s, ids::rattle)), slap (get (s, ids::slap))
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
    auto choice = [&] (const std::atomic<float>* a, int count) { return juce::jlimit (0, count - 1, juce::roundToInt (f (a))); };
    dsp::EngineParams p;
    p.angleDeg = f (angle);
    p.distanceM = f (distance);
    p.width = f (width) * 0.01f;
    p.air = f (air) * 0.01f;
    p.keepLevel = f (keepLevel) >= 0.5f;
    p.room = (dsp::Room) choice (room, dsp::kNumRooms);
    p.reflections = f (reflections) * 0.01f;
    p.reverb = f (reverb) * 0.01f;
    p.outputDb = f (output);
    p.place = (dsp::Place) choice (place, dsp::kNumPlaces);
    p.howFarIn = f (howFarIn) * 0.01f;
    p.wall = (dsp::Wall) choice (wall, dsp::kNumWalls);
    p.thicknessCm = f (thickness);
    p.door = f (door) * 0.01f;
    p.speaker = (dsp::Speaker) choice (speaker, dsp::kNumSpeakers);
    p.rattle = f (rattle) * 0.01f;
    p.slap = f (slap) * 0.01f;
    return p;
}

} // namespace tide::stage
