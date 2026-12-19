// Tide Width — parameter definitions.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace tide::width
{
/** Parameter IDs. They are saved in sessions and presets: never rename one. */
namespace ids
{
    inline constexpr auto bands = "bands";
    inline constexpr const char* crossover[dsp::kNumCrossovers] = { "xover1", "xover2", "xover3" };
    inline constexpr const char* width[dsp::kMaxBands] = { "width1", "width2", "width3", "width4" };
    inline constexpr const char* pan[dsp::kMaxBands] = { "pan1", "pan2", "pan3", "pan4" };
    inline constexpr auto balance = "balance";
    inline constexpr auto mono = "mono";
    inline constexpr auto monoFreq = "monoFreq";
    inline constexpr auto output = "output";
} // namespace ids

inline constexpr int kParameterVersion = 1;
inline constexpr float kMinFreq = 20.0f, kMaxFreq = 20000.0f;
inline constexpr float kMinMonoFreq = 20.0f, kMaxMonoFreq = 500.0f;
inline constexpr float kMaxWidthPercent = 200.0f;
/** Defaults, which the presets and the display share. */
inline constexpr float kDefaultCrossover[dsp::kNumCrossovers] = { 150.0f, 1500.0f, 6000.0f };
inline constexpr int kDefaultBands = 3;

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

    std::atomic<float>* bands;
    std::array<std::atomic<float>*, dsp::kNumCrossovers> crossover;
    std::array<std::atomic<float>*, dsp::kMaxBands> width, pan;
    std::atomic<float> *balance, *mono, *monoFreq, *output;
};

/** Text formatting shared by parameters and the UI. */
juce::String formatFrequency (float hz);
juce::String formatDb (float db);
juce::String formatPercent (float percent);
juce::String formatPan (float pan); // -100..100
juce::String formatBalance (float balance); // -100..100

} // namespace tide::width
