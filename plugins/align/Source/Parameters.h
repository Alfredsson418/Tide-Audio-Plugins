// Tide Align — parameter definitions.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace tide::align
{
/** Parameter IDs. They are saved in sessions and presets: never rename one. */
namespace ids
{
    inline constexpr auto delay = "delay";
    inline constexpr auto invert = "invert";
    inline constexpr auto phase = "phase";
    inline constexpr auto phaseFreq = "phaseFreq";
} // namespace ids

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

    std::atomic<float> *delay, *invert, *phase, *phaseFreq;
};

/** Text formatting shared by parameters and the UI. */
juce::String formatDelay (float ms);      // "+1.37 ms"
juce::String formatFrequency (float hz);
/** What a delay means in samples and in distance travelled by sound: "66 samples · 47 cm". */
juce::String formatDelayDetail (float ms, double sampleRate);

} // namespace tide::align
