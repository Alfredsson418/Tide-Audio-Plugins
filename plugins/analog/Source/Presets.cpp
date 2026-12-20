// SPDX-License-Identifier: GPL-3.0-or-later
#include "Presets.h"
#include "Parameters.h"

namespace tide::analog
{
const std::vector<FactoryPreset>& getFactoryPresets()
{
    using namespace ids;
    // New presets go at the end: sessions store the program number.
    static const std::vector<FactoryPreset> presets {
        { "Default", {} },
        // Pads and chords that drift a little, as if played back off an old deck.
        { "Gentle Drift", { { wow, 18 }, { flutter, 5 }, { saturation, 15 }, { hiss, 0 }, { wear, 10 } } },
        { "Warm Tape", { { wow, 6 }, { flutter, 6 }, { saturation, 60 }, { hiss, 8 }, { wear, 18 } } },
        { "Old Cassette", { { memory, 35 }, { wow, 30 }, { flutter, 25 }, { saturation, 40 }, { hiss, 30 }, { wear, 45 }, { artefacts, 25 } } },
        { "Faded Memory", { { memory, 70 } } },
        { "Seasick", { { wow, 85 }, { flutter, 20 }, { saturation, 20 }, { wear, 30 } } },
        { "Lost Tape", { { memory, 45 }, { dropouts, 50 }, { wear, 55 }, { hiss, 35 }, { artefacts, 40 }, { crackle, 1 } } },
        { "Answering Machine", { { wow, 30 }, { flutter, 55 }, { saturation, 65 }, { hiss, 40 }, { wear, 85 }, { dropouts, 15 }, { artefacts, 45 } } },
        { "Parallel Warmth", { { saturation, 75 }, { wear, 40 }, { wow, 10 }, { flutter, 0 }, { hiss, 0 }, { mix, 40 } } },
        // A loop sampled off an old tape: dust and splices, and little movement.
        { "Dusty Loop", { { wow, 10 }, { flutter, 10 }, { saturation, 40 }, { wear, 50 }, { hiss, 25 }, { artefacts, 50 }, { crackle, 1 }, { azimuth, 0 } } },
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

} // namespace tide::analog
