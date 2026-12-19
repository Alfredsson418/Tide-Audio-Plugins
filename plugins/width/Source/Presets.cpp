// SPDX-License-Identifier: GPL-3.0-or-later
#include "Presets.h"
#include "Parameters.h"

namespace tide::width
{
const std::vector<FactoryPreset>& getFactoryPresets()
{
    using namespace ids;
    // Band counts are the choice's index: 0 = one band .. 3 = four.
    // New presets go at the end: sessions store the program number.
    static const std::vector<FactoryPreset> presets {
        { "Default", {} },
        { "Bass Mono", { { mono, 1 }, { monoFreq, 120 } } },
        { "Master Width", { { bands, 2 }, { crossover[0], 200 }, { crossover[1], 4000 }, { width[0], 80 }, { width[1], 110 }, { width[2], 130 },
                            { mono, 1 }, { monoFreq, 100 } } },
        { "Wide Air", { { bands, 1 }, { crossover[0], 6000 }, { width[1], 150 } } },
        { "Tame a Wide Synth", { { bands, 0 }, { width[0], 60 } } },
        { "Focus the Centre", { { balance, -30 }, { mono, 1 }, { monoFreq, 150 } } },
        { "Move the Mids Left", { { bands, 2 }, { crossover[0], 300 }, { crossover[1], 5000 }, { pan[1], -40 } } },
        { "Mono", { { bands, 0 }, { width[0], 0 } } },
        { "Side Only", { { balance, 100 } } },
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

} // namespace tide::width
