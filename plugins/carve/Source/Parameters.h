// Tide Carve — parameter definitions.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace tide::carve
{
/** Parameter IDs. They are saved in sessions and presets: never rename one. */
namespace ids
{
    inline constexpr auto threshold = "threshold";
    inline constexpr auto depth = "depth";
    inline constexpr auto attack = "attack";
    inline constexpr auto release = "release";
    inline constexpr auto low = "low";
    inline constexpr auto high = "high";
    inline constexpr auto output = "output";
    inline constexpr auto mode = "mode";
    inline constexpr auto margin = "margin";
} // namespace ids

/** The mode's choices, in dsp::Mode order. Stored by index: append only. */
inline const juce::StringArray modeNames { "Key", "Unmask" };

inline constexpr int kParameterVersion = 1;
inline constexpr float kMinFreq = 20.0f, kMaxFreq = 20000.0f;
inline constexpr float kMinThresholdDb = -72.0f, kMaxThresholdDb = 0.0f;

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

    std::atomic<float> *threshold, *depth, *attack, *release, *low, *high, *output, *mode, *margin;
};

/** Text formatting shared by parameters and the UI. */
juce::String formatFrequency (float hz);
juce::String formatDb (float db);
juce::String formatTime (float ms);

} // namespace tide::carve
