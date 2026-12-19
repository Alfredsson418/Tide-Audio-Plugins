// Tide Swell — parameter definitions.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

namespace tide::swell
{
/** The two shapes. Each has its own count and points. */
enum class LaneId { volume = 0, filter };

/** Parameter IDs. They are saved in sessions and presets: never rename one. */
namespace ids
{
    inline constexpr auto length = "length";
    inline constexpr auto offset = "offset";
    inline constexpr auto depth = "depth";
    inline constexpr auto filterOn = "filterOn";
    inline constexpr auto filterType = "filterType";
    inline constexpr auto filterLow = "filterLow";
    inline constexpr auto filterHigh = "filterHigh";
    inline constexpr auto resonance = "resonance";
    inline constexpr auto output = "output";

    /** Per lane: the number of points in use and each point's time, value and curve. */
    inline constexpr const char* points[2] = { "volPoints", "fltPoints" };
    inline constexpr const char* time[2][dsp::kMaxPoints] = {
        { "volTime1", "volTime2", "volTime3", "volTime4", "volTime5", "volTime6", "volTime7", "volTime8" },
        { "fltTime1", "fltTime2", "fltTime3", "fltTime4", "fltTime5", "fltTime6", "fltTime7", "fltTime8" } };
    inline constexpr const char* value[2][dsp::kMaxPoints] = {
        { "volValue1", "volValue2", "volValue3", "volValue4", "volValue5", "volValue6", "volValue7", "volValue8" },
        { "fltValue1", "fltValue2", "fltValue3", "fltValue4", "fltValue5", "fltValue6", "fltValue7", "fltValue8" } };
    inline constexpr const char* curve[2][dsp::kMaxPoints] = {
        { "volCurve1", "volCurve2", "volCurve3", "volCurve4", "volCurve5", "volCurve6", "volCurve7", "volCurve8" },
        { "fltCurve1", "fltCurve2", "fltCurve3", "fltCurve4", "fltCurve5", "fltCurve6", "fltCurve7", "fltCurve8" } };
} // namespace ids

inline constexpr int kParameterVersion = 1;
inline constexpr float kMinFreq = 20.0f, kMaxFreq = 20000.0f;

/** The shapes a new instance starts with (and the Default preset): a pump on every beat, and a
    filter that opens across the cycle. Plain values: time and value in %, curve -100..100. */
struct DefaultPoint
{
    float time, value, curve;
};
inline constexpr int kDefaultCount[2] = { 3, 2 };
inline constexpr DefaultPoint kDefaultPoints[2][dsp::kMaxPoints] = {
    { { 0, 0, -60 }, { 60, 100, 0 }, { 100, 100, 0 }, { 37.5f, 100, 0 }, { 50, 100, 0 }, { 62.5f, 100, 0 }, { 75, 100, 0 }, { 87.5f, 100, 0 } },
    { { 0, 0, 30 }, { 100, 100, 0 }, { 25, 100, 0 }, { 37.5f, 100, 0 }, { 50, 100, 0 }, { 62.5f, 100, 0 }, { 75, 100, 0 }, { 87.5f, 100, 0 } } };

/** The "length" choice's names, in the order of dsp::kLengthBeats. Append only. */
const juce::StringArray& lengthNames();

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

    std::atomic<float> *length, *offset, *depth, *filterOn, *filterType, *filterLow, *filterHigh, *resonance, *output;
    struct LaneAtoms
    {
        std::atomic<float>* count;
        std::array<std::atomic<float>*, dsp::kMaxPoints> time, value, curve;
    };
    std::array<LaneAtoms, 2> lanes;
};

/** Text formatting shared by parameters and the UI. */
juce::String formatFrequency (float hz);
juce::String formatDb (float db);
juce::String formatPercent (float percent);

} // namespace tide::swell
