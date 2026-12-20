// Tide Analog — parameter definitions.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace tide::analog
{
/** Parameter IDs. They are saved in sessions and presets: never rename one. */
namespace ids
{
    inline constexpr auto memory = "memory";
    inline constexpr auto wow = "wow";
    inline constexpr auto flutter = "flutter";
    inline constexpr auto saturation = "saturation";
    inline constexpr auto hiss = "hiss";
    inline constexpr auto wear = "wear";
    inline constexpr auto dropouts = "dropouts";
    inline constexpr auto output = "output";
    inline constexpr auto mix = "mix";
    inline constexpr auto artefacts = "artefacts";
    inline constexpr auto dropoutsOn = "dropoutsOn";
    inline constexpr auto crinkles = "crinkles";
    inline constexpr auto azimuth = "azimuth";
    inline constexpr auto crackle = "crackle";
    // Added with the media: tape's controls above, the discs' here.
    inline constexpr auto medium = "medium";
    inline constexpr auto warp = "warp";
    inline constexpr auto rumble = "rumble";
    inline constexpr auto surface = "surface";
    inline constexpr auto scratch = "scratch";
} // namespace ids

/** The media, stored by index in sessions (dsp::Medium): append only. */
const juce::StringArray& mediumNames();

inline constexpr int kParameterVersion = 1;
inline constexpr float kMinOutputDb = -24.0f, kMaxOutputDb = 12.0f;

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

    std::atomic<float> *memory, *wow, *flutter, *saturation, *hiss, *wear, *dropouts, *output, *mix;
    std::atomic<float> *artefacts, *dropoutsOn, *crinkles, *azimuth, *crackle;
    std::atomic<float> *medium, *warp, *rumble, *surface, *scratch;
};

/** Text formatting shared by parameters and the UI. */
juce::String formatPercent (float percent);
juce::String formatDb (float db);
juce::String formatHz (float hz);

} // namespace tide::analog
