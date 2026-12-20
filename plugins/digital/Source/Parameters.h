// Tide Digital — parameter definitions.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace tide::digital
{
/** Parameter IDs. They are saved in sessions and presets: never rename one. */
namespace ids
{
    inline constexpr auto bitrate = "bitrate";
    inline constexpr auto frame = "frame";
    inline constexpr auto swirl = "swirl";
    inline constexpr auto collapse = "collapse";
    inline constexpr auto loss = "loss";
    inline constexpr auto mix = "mix";
    inline constexpr auto listen = "listen";
    inline constexpr auto lowCut = "lowCut";
    inline constexpr auto type = "type";
    inline constexpr auto bits = "bits";
    inline constexpr auto rate = "rate";
    inline constexpr auto aliasing = "aliasing";
    inline constexpr auto drive = "drive";
    inline constexpr auto glitchLength = "glitchLength";
    inline constexpr auto skips = "skips";
    inline constexpr auto stutter = "stutter";
} // namespace ids

/** The frame choices, in dsp order (dsp::kHopMs). Stored by index: append only. */
inline const juce::StringArray frameNames { "3 ms", "5 ms", "11 ms", "21 ms" };
/** The types, in dsp order (dsp::Type). Stored by index: append only. */
inline const juce::StringArray typeNames { "Codec", "Sampler", "Glitch" };

inline constexpr int kParameterVersion = 1;
inline constexpr float kMaxLossPercent = 50.0f;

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

    std::atomic<float> *bitrate, *frame, *swirl, *collapse, *loss, *mix, *listen, *lowCut;
    std::atomic<float> *type, *bits, *rate, *aliasing, *drive, *glitchLength, *skips, *stutter;
};

/** Text formatting shared by parameters and the UI. */
juce::String formatBitrate (float kbps);
juce::String formatHz (float hz);
juce::String formatPercent (float percent);
juce::String formatLoss (float percent);
juce::String formatLowCut (float hz);
juce::String formatBits (float bits);
juce::String formatMs (float ms);

} // namespace tide::digital
