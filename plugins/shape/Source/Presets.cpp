// SPDX-License-Identifier: GPL-3.0-or-later
#include "Presets.h"
#include "Parameters.h"

namespace tide::shape
{
namespace
{
    // Choice values are indices. Type: 0 low pass, 1 high pass, 2 low shelf, 3 high shelf, 4 bell,
    // 5 notch, 6 band pass, 7 all pass. Slope: 0 = 6, 1 = 12, 2 = 18, 3 = 24, 4 = 36, 5 = 48, 6 = 72,
    // 7 = 96 dB/oct. Phase: 0 minimum, 1 matched, 2 linear. Channels: 0 stereo, 1 L/R, 2 M/S.
    // Placement: 0 both, 1 left/mid, 2 right/side.
    struct Band
    {
        int index;
        float type, freq, gain, q, slope = -1.0f, placement = 0.0f;
    };

    /** Makes band `index` (1-based) of a preset dynamic. */
    FactoryPreset dynamic (FactoryPreset p, int index, float threshold, float range, float ratio, float attack, float release, bool sideChain = false)
    {
        using F = ids::Field;
        const int i = index - 1;
        p.values.push_back ({ ids::band (i, F::dynamic), 1.0f });
        p.values.push_back ({ ids::band (i, F::threshold), threshold });
        p.values.push_back ({ ids::band (i, F::range), range });
        p.values.push_back ({ ids::band (i, F::ratio), ratio });
        p.values.push_back ({ ids::band (i, F::attack), attack });
        p.values.push_back ({ ids::band (i, F::release), release });
        p.values.push_back ({ ids::band (i, F::key), sideChain ? 1.0f : 0.0f });
        return p;
    }

    FactoryPreset make (const char* name, std::initializer_list<Band> bands, std::initializer_list<std::pair<juce::String, float>> globals = {})
    {
        using F = ids::Field;
        FactoryPreset p { name, std::vector<std::pair<juce::String, float>> (globals) };
        for (const auto& b : bands)
        {
            const int i = b.index - 1;
            p.values.push_back ({ ids::band (i, F::on), 1.0f });
            p.values.push_back ({ ids::band (i, F::type), b.type });
            p.values.push_back ({ ids::band (i, F::freq), b.freq });
            p.values.push_back ({ ids::band (i, F::gain), b.gain });
            p.values.push_back ({ ids::band (i, F::q), b.q });
            if (b.slope >= 0.0f)
                p.values.push_back ({ ids::band (i, F::slope), b.slope });
            p.values.push_back ({ ids::band (i, F::placement), b.placement });
        }
        return p;
    }
} // namespace

const std::vector<FactoryPreset>& getFactoryPresets()
{
    static const std::vector<FactoryPreset> presets {
        make ("Default", {}),
        make ("Vocal Presence", { { 1, 1, 90, 0, 0.71f, 2 }, { 3, 4, 300, -2.5f, 1.2f }, { 5, 4, 3200, 2.5f, 0.9f }, { 7, 3, 11000, 2.0f, 0.71f } }),
        make ("Kick Punch", { { 1, 1, 28, 0, 0.71f, 3 }, { 3, 4, 60, 3.0f, 1.4f }, { 4, 4, 380, -4.0f, 1.6f }, { 6, 4, 3500, 3.0f, 1.2f } }),
        make ("Bass Clean-Up", { { 1, 1, 35, 0, 0.71f, 4 }, { 4, 4, 250, -3.0f, 1.0f }, { 8, 0, 6000, 0, 0.71f, 1 } }),
        make ("Acoustic Guitar", { { 1, 1, 80, 0, 0.71f, 3 }, { 4, 4, 220, -3.0f, 1.0f }, { 6, 4, 5000, 2.0f, 0.8f }, { 7, 3, 12000, 2.0f, 0.71f } }),
        make ("De-Mud", { { 3, 4, 350, -4.0f, 1.4f } }),
        make ("Air (Matched)", { { 7, 3, 12000, 3.5f, 0.71f } }, { { ids::phase, 1.0f } }),
        make ("Telephone", { { 1, 1, 400, 0, 0.71f, 3 }, { 5, 4, 1500, 4.0f, 1.0f }, { 8, 0, 3400, 0, 0.71f, 3 } }),
        make ("Hum Notch 50 Hz", { { 3, 5, 50, 0, 8.0f }, { 4, 5, 100, 0, 8.0f }, { 5, 5, 150, 0, 8.0f } }),
        make ("Hum Notch 60 Hz", { { 3, 5, 60, 0, 8.0f }, { 4, 5, 120, 0, 8.0f }, { 5, 5, 180, 0, 8.0f } }),
        make ("Mid/Side Widen", { { 1, 1, 120, 0, 0.71f, 1, 2 }, { 7, 3, 8000, 3.0f, 0.71f, -1, 2 } }, { { ids::channels, 2.0f } }),
        make ("Mastering Polish (Linear)", { { 1, 1, 20, 0, 0.71f, 5 }, { 2, 2, 60, 1.0f, 0.71f }, { 4, 4, 300, -1.0f, 0.8f }, { 7, 3, 14000, 1.5f, 0.71f } },
              { { ids::phase, 2.0f } }),
        // Dynamic bands. New presets go at the end: sessions store the program number.
        dynamic (make ("De-Ess (Dynamic)", { { 6, 4, 6500, 0, 2.0f } }), 6, -34.0f, -9.0f, 6.0f, 1.0f, 60.0f),
        dynamic (dynamic (make ("Tame Boom and Harshness (Dynamic)", { { 2, 2, 140, 0, 0.71f }, { 5, 4, 2800, 0, 1.4f } }),
                          2, -24.0f, -6.0f, 3.0f, 15.0f, 180.0f), 5, -30.0f, -5.0f, 4.0f, 5.0f, 120.0f),
        dynamic (make ("Room for the Vocal (Side Chain)", { { 5, 4, 2500, 0, 0.8f } }), 5, -36.0f, -4.0f, 3.0f, 10.0f, 200.0f, true),
        dynamic (make ("Lift the Snap (Dynamic)", { { 6, 4, 4000, 0, 1.2f } }), 6, -30.0f, 4.0f, 3.0f, 2.0f, 80.0f),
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

} // namespace tide::shape
