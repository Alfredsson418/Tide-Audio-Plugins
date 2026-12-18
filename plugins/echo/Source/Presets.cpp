// SPDX-License-Identifier: GPL-3.0-or-later
#include "Presets.h"
#include "Parameters.h"

namespace tide::echo
{
const std::vector<FactoryPreset>& getFactoryPresets()
{
    using namespace ids;
    // Choice values are indices: note into noteNames() (5 = 1/16, 6 = 1/8T, 8 = 1/8, 10 = 1/8D,
    // 11 = 1/4, 13 = 1/4D, 14 = 1/2); mode 0 Stereo / 1 Ping-Pong; keySource 0 Input / 1 Side Chain.
    static const std::vector<FactoryPreset> presets {
        { "Default", {} },
        { "Dotted Eighth Ping-Pong",
          { { note, 10 }, { mode, 1 }, { feedback, 45 }, { lowCut, 200 }, { highCut, 5000 }, { mix, 30 } } },
        { "Quarter Note",
          { { note, 11 }, { feedback, 35 }, { lowCut, 120 }, { highCut, 7000 }, { mix, 25 } } },
        { "Slapback",
          { { sync, 0 }, { time, 95 }, { feedback, 8 }, { lowCut, 120 }, { highCut, 3500 }, { width, 0 }, { mix, 35 } } },
        { "Vocal Throw, Ducked",
          { { note, 11 }, { mode, 1 }, { feedback, 40 }, { lowCut, 300 }, { highCut, 6000 },
            { duck, 18 }, { duckThreshold, -36 }, { duckRelease, 350 }, { mix, 40 } } },
        { "Dark Repeats",
          { { note, 13 }, { feedback, 60 }, { lowCut, 250 }, { highCut, 1800 }, { mix, 30 } } },
        { "Triplet Bounce",
          { { note, 6 }, { mode, 1 }, { feedback, 50 }, { offset, 0 }, { lowCut, 400 }, { highCut, 8000 }, { mix, 28 } } },
        { "Wide Doubler",
          { { sync, 0 }, { time, 14 }, { offset, 50 }, { feedback, 0 }, { lowCutOn, 0 }, { highCut, 9000 }, { mix, 45 } } },
        { "Endless Wash",
          { { note, 14 }, { mode, 1 }, { feedback, 92 }, { lowCut, 350 }, { highCut, 2500 },
            { duck, 24 }, { duckThreshold, -40 }, { duckRelease, 800 }, { mix, 35 } } },
        { "Keyed by Side Chain",
          { { note, 8 }, { feedback, 50 }, { lowCut, 200 }, { highCut, 5000 },
            { keySource, 1 }, { duck, 24 }, { duckThreshold, -30 }, { duckRelease, 200 }, { mix, 50 } } },
    };
    return presets;
}

void applyFactoryPreset (juce::AudioProcessorValueTreeState& state, int index)
{
    const auto& presets = getFactoryPresets();
    if (! juce::isPositiveAndBelow (index, (int) presets.size()))
        return;

    const auto& preset = presets[(size_t) index];
    for (auto* p : state.processor.getParameters())
    {
        auto* ranged = dynamic_cast<juce::RangedAudioParameter*> (p);
        if (ranged == nullptr)
            continue;

        float normalised = ranged->getDefaultValue();
        for (const auto& [id, value] : preset.values)
            if (ranged->getParameterID() == id)
                normalised = ranged->convertTo0to1 (value);

        if (std::abs (ranged->getValue() - normalised) > 1.0e-6f)
        {
            ranged->beginChangeGesture();
            ranged->setValueNotifyingHost (normalised);
            ranged->endChangeGesture();
        }
    }
}

} // namespace tide::echo
