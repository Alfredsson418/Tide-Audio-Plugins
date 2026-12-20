// Tide Stage — parameter definitions.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace tide::stage
{
/** Parameter IDs. They are saved in sessions and presets: never rename one. */
namespace ids
{
    inline constexpr auto angle = "angle";
    inline constexpr auto distance = "distance";
    inline constexpr auto width = "width";
    inline constexpr auto air = "air";
    inline constexpr auto keepLevel = "keepLevel";
    inline constexpr auto room = "room";
    inline constexpr auto reflections = "reflections";
    inline constexpr auto reverb = "reverb";
    inline constexpr auto output = "output";
    inline constexpr auto place = "place";
    inline constexpr auto howFarIn = "howFarIn";
    inline constexpr auto wall = "wall";
    inline constexpr auto thickness = "thickness";
    inline constexpr auto door = "door";
    inline constexpr auto speaker = "speaker";
    inline constexpr auto rattle = "rattle";
    inline constexpr auto slap = "slap";
} // namespace ids

/** Choice lists, in dsp order. Stored by index: append only. */
inline const juce::StringArray roomNames { "Booth", "Studio", "Club", "Hall" };
inline const juce::StringArray placeNames { "Right Here", "Next Room", "Outside", "Underwater", "Far Away", "Speaker" };
inline const juce::StringArray wallNames { "Drywall", "Wood", "Brick", "Glass" };
inline const juce::StringArray speakerNames { "Phone", "Radio", "Car" };

inline constexpr int kParameterVersion = 1;

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

/** Lock-free view of every parameter, for the audio thread (and the editor). */
class ParameterReader
{
public:
    explicit ParameterReader (juce::AudioProcessorValueTreeState& state);

    /** Reads the current values (relaxed atomic loads only). */
    dsp::EngineParams read() const noexcept;

private:
    static std::atomic<float>* get (juce::AudioProcessorValueTreeState&, const char* id);

    std::atomic<float> *angle, *distance, *width, *air, *keepLevel, *room, *reflections, *reverb, *output;
    std::atomic<float> *place, *howFarIn, *wall, *thickness, *door, *speaker, *rattle, *slap;
};

/** Text formatting shared by parameters and the UI. */
juce::String formatDb (float db);
juce::String formatPercent (float percent);
juce::String formatAngle (float degrees);
juce::String formatMetres (float m);
juce::String formatCm (float cm);

} // namespace tide::stage
