// SPDX-License-Identifier: GPL-3.0-or-later
#include "Presets.h"
#include "Parameters.h"

namespace tide::stage
{
const std::vector<FactoryPreset>& getFactoryPresets()
{
    using namespace ids;
    // New presets go at the end: sessions store the program number. Rooms: 0 Booth, 1 Studio,
    // 2 Club, 3 Hall. Places: 1 Next Room, 2 Outside, 3 Underwater, 4 Far Away, 5 Speaker.
    // Walls: 0 Drywall, 1 Wood, 2 Brick, 3 Glass. Speakers: 0 Phone, 1 Radio, 2 Car.
    static const std::vector<FactoryPreset> presets {
        { "Default", {} },
        { "Lead Up Front", { { distance, 1.0f }, { width, 80.0f }, { reflections, 20.0f }, { reverb, 15.0f } } },
        { "Front Row", { { distance, 2.5f }, { room, 2 }, { reflections, 35.0f }, { reverb, 30.0f } } },
        { "Back of the Club", { { distance, 16.0f }, { room, 2 }, { reflections, 70.0f }, { reverb, 55.0f }, { air, 60.0f } } },
        { "Pad at the Back", { { distance, 12.0f }, { room, 3 }, { reflections, 60.0f }, { reverb, 60.0f } } },
        { "Off to the Side", { { angle, -70.0f }, { distance, 5.0f }, { room, 1 }, { reflections, 50.0f } } },
        { "Vocal Booth", { { distance, 1.0f }, { room, 0 }, { reflections, 55.0f }, { reverb, 25.0f } } },
        { "Next Room", { { place, 1 }, { distance, 3.0f } } },
        { "Through Brick", { { place, 1 }, { wall, 2 }, { thickness, 25.0f }, { distance, 3.0f } } },
        { "Door Ajar", { { place, 1 }, { wall, 1 }, { door, 35.0f }, { distance, 3.0f } } },
        { "Club Next Door", { { place, 2 }, { room, 2 }, { distance, 6.0f }, { reverb, 50.0f }, { rattle, 60.0f } } },
        { "Underwater", { { place, 3 }, { distance, 2.0f } } },
        { "Across the Field", { { place, 4 }, { distance, 25.0f }, { air, 80.0f }, { slap, 50.0f } } },
        { "Phone Speaker", { { place, 5 }, { speaker, 0 }, { distance, 1.5f }, { room, 0 } } },
        { "Radio in the Kitchen", { { place, 5 }, { speaker, 1 }, { distance, 3.0f }, { room, 1 }, { reflections, 55.0f } } },
        { "Car Stereo", { { place, 5 }, { speaker, 2 }, { distance, 1.0f }, { room, 0 }, { reflections, 25.0f } } },
        { "Behind You", { { angle, 180.0f }, { distance, 3.0f }, { room, 1 }, { reflections, 50.0f } } },
        { "Over the Shoulder", { { angle, 140.0f }, { distance, 1.5f }, { room, 1 }, { reflections, 35.0f }, { reverb, 25.0f } } },
        { "Back of the Hall", { { angle, 180.0f }, { distance, 20.0f }, { room, 3 }, { reflections, 60.0f }, { reverb, 65.0f } } },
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

} // namespace tide::stage
