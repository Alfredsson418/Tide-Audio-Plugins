// Tide Digital — factory presets, exposed to Logic as AU factory presets.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include <utility>
#include <vector>

namespace tide::digital
{
struct FactoryPreset
{
    const char* name;
    std::vector<std::pair<const char*, float>> values; // plain (unnormalised) values; unlisted params use defaults
};

const std::vector<FactoryPreset>& getFactoryPresets();

/** Applies a preset through the host-notifying path, so automation and undo see it. Called from the
    host's preset thread (normally the main thread), never the audio thread. */
void applyFactoryPreset (juce::AudioProcessorValueTreeState& state, int index);

} // namespace tide::digital
