// Tide Pulse — parameter definitions.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace tide::pulse
{
/** Parameter IDs. They are saved in sessions and presets: never rename one. */
namespace ids
{
    inline constexpr auto sync = "sync";
    inline constexpr auto rate = "rate";
    inline constexpr auto note = "note";
    inline constexpr auto shape = "shape";
    inline constexpr auto smooth = "smooth";
    inline constexpr auto depth = "depth";
    inline constexpr auto phase = "phase";
    inline constexpr auto stereo = "stereo";
    inline constexpr auto mode = "mode";
    inline constexpr auto lowOn = "lowOn";
    inline constexpr auto lowFreq = "lowFreq";
    inline constexpr auto highOn = "highOn";
    inline constexpr auto highFreq = "highFreq";
    inline constexpr auto split = "split";
} // namespace ids

inline constexpr int kParameterVersion = 1;
inline constexpr float kMinFreq = 20.0f, kMaxFreq = 20000.0f;

/** Labels for dsp::kNoteBeats, in the same order. Saved in sessions: append only. */
const juce::StringArray& noteNames();
/** Labels for dsp::Shape and dsp::Mode, in their order. Saved in sessions: append only. */
const juce::StringArray& shapeNames();
const juce::StringArray& modeNames();

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

/** Lock-free view of every parameter, for the audio thread (and the editor). */
class ParameterReader
{
public:
    explicit ParameterReader (juce::AudioProcessorValueTreeState& state);

    /** Reads the current values (relaxed atomic loads only). */
    dsp::EngineParams read() const noexcept;

private:
    std::atomic<float>* get (juce::AudioProcessorValueTreeState&, const char* id);

    std::atomic<float> *sync, *rate, *note, *shape, *smooth, *depth, *phase, *stereo, *mode,
        *lowOn, *lowFreq, *highOn, *highFreq, *split;
};

/** Text formatting shared by parameters and the UI. */
juce::String formatFrequency (float hz);

} // namespace tide::pulse
