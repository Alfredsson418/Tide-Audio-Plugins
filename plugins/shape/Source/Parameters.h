// Tide Shape — parameter definitions.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace tide::shape
{
/** Parameter IDs. They are saved in sessions and presets: never rename one. */
namespace ids
{
    inline constexpr auto phase = "phase";
    inline constexpr auto channels = "channels";
    inline constexpr auto output = "output";

    // Per band: "b1_on", "b1_type", ... "b8_key". New fields go at the end.
    inline constexpr const char* bandFields[] = { "on", "type", "freq", "gain", "q", "slope", "placement",
                                                  "dyn", "threshold", "range", "ratio", "attack", "release", "key" };
    enum class Field { on, type, freq, gain, q, slope, placement, dynamic, threshold, range, ratio, attack, release, key };

    juce::String band (int index, Field field); // index is 0-based; the ID is 1-based
} // namespace ids

inline constexpr int kParameterVersion = 1;
inline constexpr float kMinFreq = 20.0f, kMaxFreq = 20000.0f;
inline constexpr float kMaxGainDb = 24.0f;
inline constexpr float kMinQ = 0.1f, kMaxQ = 40.0f;

/** Choice lists, in the order of the dsp enums. Saved in sessions as indices: only ever append. */
const juce::StringArray& typeNames();
const juce::StringArray& slopeNames();
const juce::StringArray& phaseNames();
const juce::StringArray& channelNames();
const juce::StringArray& placementNames();
const juce::StringArray& keyNames();

/** Where each band starts: Logic's Channel EQ layout, all bands off. */
struct BandDefaults
{
    dsp::FilterType type;
    float freq, q;
    int slope;
};
const BandDefaults& bandDefaults (int band);

juce::AudioProcessorValueTreeState::ParameterLayout createParameterLayout();

/** Lock-free view of every parameter, for the audio thread. */
class ParameterReader
{
public:
    explicit ParameterReader (juce::AudioProcessorValueTreeState& state);

    /** Reads the current values (relaxed atomic loads only). */
    dsp::EngineParams read() const noexcept;

private:
    struct Band
    {
        std::atomic<float> *on, *type, *freq, *gain, *q, *slope, *placement;
        std::atomic<float> *dynamic, *threshold, *range, *ratio, *attack, *release, *key;
    };
    std::array<Band, dsp::kNumBands> bands {};
    std::atomic<float> *phase = nullptr, *channels = nullptr, *output = nullptr;
};

/** Text formatting shared by parameters and the UI. */
juce::String formatFrequency (float hz);
juce::String formatGain (float db);
juce::String formatQ (float q);
juce::String formatTime (float ms);
juce::String formatRatio (float ratio);

} // namespace tide::shape
