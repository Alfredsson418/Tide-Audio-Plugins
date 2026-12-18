// SPDX-License-Identifier: GPL-3.0-or-later
#include "Presets.h"
#include "Parameters.h"

namespace tide::press
{
const std::vector<FactoryPreset>& getFactoryPresets()
{
    using namespace ids;
    // Choice values are indices: detection 0 Peak / 1 RMS; scSource 0 Internal / 1 External;
    // slopes 0 = 12, 1 = 24, 2 = 48 dB/oct.
    static const std::vector<FactoryPreset> presets {
        { "Default", {} },
        { "Kick Ducks Bass",
          { { scSource, 1 }, { lowOn, 0 }, { highFreq, 160 }, { highSlope, 1 },
            { scHpfOn, 1 }, { scHpfFreq, 30 }, { scLpfOn, 1 }, { scLpfFreq, 120 },
            { threshold, -30 }, { ratio, 6 }, { knee, 4 }, { attack, 1 }, { release, 120 }, { lookahead, 2 } } },
        { "Kick Clears Pad Lows",
          { { scSource, 1 }, { lowFreq, 60 }, { highFreq, 400 }, { lowSlope, 1 }, { highSlope, 1 },
            { scLpfOn, 1 }, { scLpfFreq, 150 }, { threshold, -28 }, { ratio, 4 }, { attack, 3 }, { release, 180 }, { lookahead, 1 } } },
        { "Vocal Pocket",
          { { scSource, 1 }, { lowFreq, 900 }, { highFreq, 4500 }, { lowSlope, 1 }, { highSlope, 1 },
            { scHpfOn, 1 }, { scHpfFreq, 150 }, { scLpfOn, 1 }, { scLpfFreq, 6000 },
            { detection, 1 }, { threshold, -32 }, { ratio, 3 }, { knee, 10 }, { attack, 15 }, { release, 220 } } },
        { "De-Esser",
          { { lowFreq, 5000 }, { highOn, 0 }, { lowSlope, 2 },
            { scHpfOn, 1 }, { scHpfFreq, 4500 },
            { threshold, -30 }, { ratio, 6 }, { knee, 3 }, { attack, 0.5f }, { release, 60 }, { lookahead, 1 } } },
        { "Tame Low Mids",
          { { lowFreq, 180 }, { highFreq, 500 }, { detection, 1 },
            { threshold, -24 }, { ratio, 3 }, { knee, 8 }, { attack, 20 }, { release, 160 } } },
        { "Low End Control",
          { { lowOn, 0 }, { highFreq, 120 }, { highSlope, 2 }, { detection, 1 },
            { threshold, -20 }, { ratio, 4 }, { knee, 6 }, { attack, 25 }, { release, 200 } } },
        { "Full-Band Glue",
          { { lowOn, 0 }, { highOn, 0 }, { detection, 1 },
            { threshold, -18 }, { ratio, 2 }, { knee, 10 }, { attack, 30 }, { release, 250 }, { makeup, 2 } } },
        { "Parallel Punch",
          { { lowOn, 0 }, { highOn, 0 },
            { threshold, -36 }, { ratio, 8 }, { knee, 2 }, { attack, 5 }, { release, 80 }, { makeup, 9 }, { mix, 40 } } },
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

} // namespace tide::press
