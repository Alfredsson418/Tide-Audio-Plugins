// SPDX-License-Identifier: GPL-3.0-or-later
#include "Presets.h"
#include "Parameters.h"

namespace tide::align
{
const std::vector<FactoryPreset>& getFactoryPresets()
{
    using namespace ids;
    // New presets go at the end: sessions store the program number.
    static const std::vector<FactoryPreset> presets {
        { "Default", {} },
        // Analyse sets the delay and the polarity; these only start from what a pairing usually needs.
        { "Snare Bottom", { { invert, 1 } } },
        { "Low-End Phase Turn", { { phase, 1 }, { phaseFreq, 100 } } },
        { "Low-Mid Phase Turn", { { phase, 1 }, { phaseFreq, 300 } } },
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

} // namespace tide::align
