// SPDX-License-Identifier: GPL-3.0-or-later
#include "Presets.h"
#include "Parameters.h"

namespace tide::swell
{
namespace
{
    using Values = std::vector<std::pair<const char*, float>>;

    /** A shape as parameter values: its point count and each point's time and value (%) and curve. */
    Values shape (LaneId lane, std::initializer_list<DefaultPoint> points)
    {
        const int l = (int) lane;
        Values v { { ids::points[l], (float) points.size() } };
        int i = 0;
        for (const auto& pt : points)
        {
            v.push_back ({ ids::time[l][i], pt.time });
            v.push_back ({ ids::value[l][i], pt.value });
            v.push_back ({ ids::curve[l][i], pt.curve });
            ++i;
        }
        return v;
    }

    Values operator+ (Values a, const Values& b)
    {
        a.insert (a.end(), b.begin(), b.end());
        return a;
    }

    const Values flatVolume = shape (LaneId::volume, { { 0, 100, 0 } });
} // namespace

const std::vector<FactoryPreset>& getFactoryPresets()
{
    using namespace ids;
    // Lengths are the choice's index: 0 = 1/16, 1 = 1/8, 2 = 1/4, 3 = 1/2, 4 = 1 bar, 5 = 2 bars, 6 = 4 bars.
    // New presets go at the end: sessions store the program number.
    static const std::vector<FactoryPreset> presets {
        { "Default", {} },
        { "Hard Pump", Values { { depth, 100 } } + shape (LaneId::volume, { { 0, 0, -80 }, { 45, 100, 0 }, { 100, 100, 0 } }) },
        { "Half-Time Pump", Values { { length, 3 }, { depth, 75 } } + shape (LaneId::volume, { { 0, 0, -60 }, { 55, 100, 0 }, { 100, 100, 0 } }) },
        { "Offbeat Duck", Values { { offset, 50 }, { depth, 60 } } },
        { "Trance Gate 1/16", Values { { length, 0 }, { depth, 100 } }
                                  + shape (LaneId::volume, { { 0, 100, 0 }, { 50, 100, 0 }, { 50, 0, 0 }, { 100, 0, 0 } }) },
        { "Stutter 1/8", Values { { length, 1 }, { depth, 100 } }
                             + shape (LaneId::volume, { { 0, 100, 0 }, { 70, 100, 0 }, { 70, 0, 0 }, { 100, 0, 0 } }) },
        { "Swell In Over a Bar", Values { { length, 4 }, { depth, 100 } } + shape (LaneId::volume, { { 0, 0, 40 }, { 100, 100, 0 } }) },
        { "Filter Rise, 4 Bars", Values { { length, 6 }, { filterOn, 1 }, { filterLow, 200 }, { filterHigh, 12000 }, { resonance, 30 } }
                                     + flatVolume + shape (LaneId::filter, { { 0, 0, 30 }, { 100, 100, 0 } }) },
        { "Wobble 1/8", Values { { length, 1 }, { filterOn, 1 }, { filterLow, 150 }, { filterHigh, 3000 }, { resonance, 60 } }
                            + flatVolume + shape (LaneId::filter, { { 0, 0, 0 }, { 50, 100, 0 } }) },
        { "High-Pass Build, 2 Bars", Values { { length, 5 }, { filterOn, 1 }, { filterType, 1 }, { filterLow, 20 }, { filterHigh, 2000 }, { resonance, 20 } }
                                         + flatVolume + shape (LaneId::filter, { { 0, 0, 50 }, { 100, 100, 0 } }) },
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

} // namespace tide::swell
