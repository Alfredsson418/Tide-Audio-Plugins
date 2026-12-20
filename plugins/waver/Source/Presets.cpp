// SPDX-License-Identifier: GPL-3.0-or-later
#include "Presets.h"
#include "Parameters.h"

namespace tide::waver
{
const std::vector<FactoryPreset>& getFactoryPresets()
{
    using namespace ids;
    // Choice values are indices: note into noteNames() (2 = 1/16, 3 = 1/8T, 5 = 1/8, 8 = 1/4,
    // 11 = 1/2); shape 0 Sine / 1 Triangle / 2 Square / 3 Ramp Up / 4 Ramp Down;
    // mode 0 Tremolo / 1 Pan / 2 Harmonic.
    static const std::vector<FactoryPreset> presets {
        { "Default", {} },
        { "Amp Tremolo", { { sync, 0 }, { rate, 5.5f }, { depth, 60 } } },
        { "Helicopter Chop", { { note, 2 }, { shape, 2 }, { smooth, 10 }, { depth, 100 } } },
        { "Slow Auto-Pan", { { mode, 1 }, { note, 11 }, { depth, 80 } } },
        { "Fast Ping Pan", { { mode, 1 }, { note, 5 }, { shape, 1 }, { depth, 100 } } },
        { "Harmonic Shimmer", { { mode, 2 }, { sync, 0 }, { rate, 3.5f }, { depth, 70 }, { split, 700 } } },
        { "Quarter-Note Pump", { { note, 8 }, { shape, 3 }, { smooth, 15 }, { depth, 70 } } },
        { "Low-End Pump", { { note, 8 }, { shape, 3 }, { smooth, 15 }, { depth, 90 }, { highOn, 1 }, { highFreq, 150 } } },
        { "Stereo Flutter", { { note, 3 }, { depth, 40 }, { stereo, 90 } } },
        { "Gated Highs", { { note, 2 }, { shape, 2 }, { depth, 100 }, { lowOn, 1 }, { lowFreq, 3000 } } },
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

} // namespace tide::waver
