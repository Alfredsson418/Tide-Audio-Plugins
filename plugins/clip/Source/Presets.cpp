// SPDX-License-Identifier: GPL-3.0-or-later
#include "Presets.h"
#include "Parameters.h"

namespace tide::clip
{
const std::vector<FactoryPreset>& getFactoryPresets()
{
    using namespace ids;
    // New presets go at the end: sessions store the program number.
    static const std::vector<FactoryPreset> presets {
        { "Default", {} },
        { "Drum Bus Punch", { { drive, 6 }, { ceiling, -1 }, { softness, 20 } } },
        { "Loud Kick", { { drive, 9 }, { ceiling, -0.5 }, { softness, 10 }, { oversampling, 3 } } },
        { "Master Safety", { { drive, 2 }, { ceiling, -0.3 }, { softness, 50 }, { oversampling, 3 }, { hardCeiling, 1 } } },
        { "Soft Saturation", { { drive, 9 }, { ceiling, -3 }, { softness, 100 }, { match, 1 } } },
        { "Parallel Crush", { { drive, 18 }, { ceiling, -6 }, { softness, 0 }, { match, 1 }, { mix, 40 } } },
        // No oversampling on purpose: the aliasing is the sound.
        { "Gritty Square", { { drive, 18 }, { ceiling, -6 }, { softness, 0 }, { oversampling, 0 }, { match, 1 } } },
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

} // namespace tide::clip
