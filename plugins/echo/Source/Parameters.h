// Tide Echo — parameter definitions.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace tide::echo
{
/** Parameter IDs. They are saved in sessions and presets: never rename one. */
namespace ids
{
    inline constexpr auto sync = "sync";
    inline constexpr auto time = "time";
    inline constexpr auto note = "note";
    inline constexpr auto offset = "offset";
    inline constexpr auto mode = "mode";
    inline constexpr auto feedback = "feedback";
    inline constexpr auto lowCutOn = "lowCutOn";
    inline constexpr auto lowCut = "lowCut";
    inline constexpr auto highCutOn = "highCutOn";
    inline constexpr auto highCut = "highCut";
    inline constexpr auto keySource = "keySource";
    inline constexpr auto duck = "duck";
    inline constexpr auto duckThreshold = "duckThreshold";
    inline constexpr auto duckRelease = "duckRelease";
    inline constexpr auto width = "width";
    inline constexpr auto mix = "mix";
} // namespace ids

inline constexpr int kParameterVersion = 1;

/** Labels for dsp::kNoteBeats, in the same order. Saved in sessions: append only. */
const juce::StringArray& noteNames();

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

/** Lock-free view of every parameter, for the audio thread. */
class ParameterReader
{
public:
    explicit ParameterReader (juce::AudioProcessorValueTreeState& state);

    /** Reads the current values (relaxed atomic loads only). The host tempo is not a parameter. */
    dsp::EngineParams read (float bpm) const noexcept;

private:
    std::atomic<float>* get (juce::AudioProcessorValueTreeState&, const char* id);

    std::atomic<float> *sync, *time, *note, *offset, *mode, *feedback, *lowCutOn, *lowCut, *highCutOn, *highCut,
        *keySource, *duck, *duckThreshold, *duckRelease, *width, *mix;
};

/** Text formatting shared by parameters and the UI. */
juce::String formatFrequency (float hz);
juce::String formatTime (float ms);

} // namespace tide::echo
