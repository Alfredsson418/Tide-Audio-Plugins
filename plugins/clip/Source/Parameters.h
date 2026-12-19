// Tide Clip — parameter definitions.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace tide::clip
{
/** Parameter IDs. They are saved in sessions and presets: never rename one. */
namespace ids
{
    inline constexpr auto drive = "drive";
    inline constexpr auto ceiling = "ceiling";
    inline constexpr auto softness = "softness";
    inline constexpr auto oversampling = "oversampling";
    inline constexpr auto hardCeiling = "hardCeiling";
    inline constexpr auto output = "output";
    inline constexpr auto match = "match";
    inline constexpr auto mix = "mix";
    inline constexpr auto listen = "listen";
} // namespace ids

/** The oversampling choices, in dsp order (1x .. 16x). Stored by index: append only. */
inline const juce::StringArray oversamplingNames { "Off", "2x", "4x", "8x", "16x" };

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

    std::atomic<float> *drive, *ceiling, *softness, *oversampling, *hardCeiling, *output, *match, *mix, *listen;
};

/** Text formatting shared by parameters and the UI. */
juce::String formatDb (float db);
juce::String formatPercent (float percent);

} // namespace tide::clip
