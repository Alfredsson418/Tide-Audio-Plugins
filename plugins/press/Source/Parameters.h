// Tide Press — parameter definitions.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace tide::press
{
/** Parameter IDs. They are saved in sessions and presets: never rename one. */
namespace ids
{
    inline constexpr auto threshold = "threshold";
    inline constexpr auto ratio = "ratio";
    inline constexpr auto knee = "knee";
    inline constexpr auto attack = "attack";
    inline constexpr auto release = "release";
    inline constexpr auto makeup = "makeup";
    inline constexpr auto lookahead = "lookahead";
    inline constexpr auto mix = "mix";
    inline constexpr auto link = "link";
    inline constexpr auto detection = "detection";
    inline constexpr auto scSource = "scSource";
    inline constexpr auto lowOn = "lowOn";
    inline constexpr auto lowFreq = "lowFreq";
    inline constexpr auto lowSlope = "lowSlope";
    inline constexpr auto highOn = "highOn";
    inline constexpr auto highFreq = "highFreq";
    inline constexpr auto highSlope = "highSlope";
    inline constexpr auto scHpfOn = "scHpfOn";
    inline constexpr auto scHpfFreq = "scHpfFreq";
    inline constexpr auto scLpfOn = "scLpfOn";
    inline constexpr auto scLpfFreq = "scLpfFreq";
    inline constexpr auto listen = "listen";
} // namespace ids

inline constexpr int kParameterVersion = 1;
inline constexpr float kMinFreq = 20.0f, kMaxFreq = 20000.0f;

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

/** Lock-free view of every parameter, for the audio thread. */
class ParameterReader
{
public:
    explicit ParameterReader (juce::AudioProcessorValueTreeState& state);

    /** Reads the current values (relaxed atomic loads only). */
    dsp::EngineParams read() const noexcept;

private:
    std::atomic<float>* get (juce::AudioProcessorValueTreeState&, const char* id);

    std::atomic<float> *threshold, *ratio, *knee, *attack, *release, *makeup, *lookahead, *mix, *link,
        *detection, *scSource, *lowOn, *lowFreq, *lowSlope, *highOn, *highFreq, *highSlope,
        *scHpfOn, *scHpfFreq, *scLpfOn, *scLpfFreq, *listen;
};

/** Text formatting shared by parameters and the UI. */
juce::String formatFrequency (float hz);

} // namespace tide::press
