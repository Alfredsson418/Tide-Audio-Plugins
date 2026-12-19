// SPDX-License-Identifier: GPL-3.0-or-later
#include "Presets.h"
#include "Parameters.h"

namespace tide::carve
{
const std::vector<FactoryPreset>& getFactoryPresets()
{
    using namespace ids;
    // New presets go at the end: sessions store the program number.
    static const std::vector<FactoryPreset> presets {
        { "Default", {} },
        { "Vocal Over Guitars", { { low, 250 }, { high, 6000 }, { depth, 5 }, { threshold, -38 }, { release, 200 } } },
        { "Gentle Vocal Pocket", { { low, 300 }, { high, 8000 }, { depth, 3 }, { threshold, -40 }, { release, 250 } } },
        { "Kick Through Bass", { { low, 30 }, { high, 200 }, { depth, 9 }, { threshold, -30 }, { attack, 2 }, { release, 80 } } },
        { "Lead Over Pads", { { low, 200 }, { high, 8000 }, { depth, 6 }, { threshold, -36 }, { release, 300 } } },
        { "Dialogue Over Music", { { low, 150 }, { high, 8000 }, { depth, 10 }, { threshold, -42 }, { attack, 15 }, { release, 400 } } },
        { "Snare Space", { { low, 150 }, { high, 6000 }, { depth, 6 }, { threshold, -32 }, { attack, 1 }, { release, 60 } } },
        { "Deep Carve", { { low, 40 }, { high, 16000 }, { depth, 15 }, { threshold, -44 }, { release, 200 } } },
        // Unmask: only as much as the track covers the key.
        { "Unmask Vocal", { { mode, 1 }, { margin, 3 }, { low, 200 }, { high, 8000 }, { depth, 9 }, { threshold, -48 }, { release, 200 } } },
        { "Unmask Kick", { { mode, 1 }, { margin, 4 }, { low, 30 }, { high, 250 }, { depth, 12 }, { threshold, -40 }, { attack, 2 }, { release, 80 } } },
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

} // namespace tide::carve
