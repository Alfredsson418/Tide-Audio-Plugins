// SPDX-License-Identifier: GPL-3.0-or-later
#include "Presets.h"
#include "Parameters.h"

namespace tide::digital
{
const std::vector<FactoryPreset>& getFactoryPresets()
{
    using namespace ids;
    // New presets go at the end: sessions store the program number. Frames: 0 = 3 ms .. 3 = 21 ms.
    static const std::vector<FactoryPreset> presets {
        { "Default", {} },
        { "Voice Memo", { { bitrate, 28 }, { collapse, 100 }, { swirl, 25 }, { lowCut, 80 } } },
        { "Video Call", { { bitrate, 16 }, { collapse, 100 }, { swirl, 35 }, { loss, 4 } } },
        { "Old MP3", { { bitrate, 96 }, { frame, 2 }, { swirl, 30 } } },
        { "Low Stream", { { bitrate, 40 }, { swirl, 50 }, { collapse, 40 } } },
        { "Underwater", { { bitrate, 8 }, { swirl, 80 } } },
        { "Glitch Stream", { { bitrate, 48 }, { frame, 2 }, { loss, 22 } } },
        { "Parallel Haze", { { bitrate, 20 }, { swirl, 60 }, { mix, 40 } } },
        // A video uploaded to an app or a site and squeezed again on the way.
        { "Uploaded Compression", { { bitrate, 112 }, { swirl, 10 } } },
        { "Bad Connection", { { bitrate, 12 }, { collapse, 100 }, { swirl, 40 }, { loss, 8 }, { lowCut, 120 } } },
        { "Phone Call", { { bitrate, 8 }, { collapse, 100 }, { swirl, 20 }, { lowCut, 300 } } },
        // Codec: 1 Voice. Played on: 1 Phone, 2 Laptop, 3 Car.
        { "Voice Note on a Phone", { { codecType, 1 }, { bitrate, 12 }, { speaker, 1 }, { swirl, 10 } } },
        { "Laptop Call", { { codecType, 1 }, { bitrate, 24 }, { speaker, 2 }, { loss, 4 }, { lowCut, 80 } } },
        { "Robot Line", { { codecType, 1 }, { bitrate, 6 }, { swirl, 35 }, { loss, 6 }, { speaker, 1 } } },
        { "Phone Playback", { { bitrate, 96 }, { speaker, 1 } } },
        { "Laptop Speakers", { { bitrate, 160 }, { speaker, 2 } } },
        { "Car Stereo", { { bitrate, 128 }, { speaker, 3 } } },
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

} // namespace tide::digital
