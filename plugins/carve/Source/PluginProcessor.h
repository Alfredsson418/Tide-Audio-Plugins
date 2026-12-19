// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Parameters.h"
#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <cstdint>

namespace tide::carve
{
class TideCarveProcessor final : public juce::AudioProcessor
{
public:
    TideCarveProcessor();

    void prepareToPlay (double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override;
    int getCurrentProgram() override { return currentProgram; }
    void setCurrentProgram (int index) override;
    const juce::String getProgramName (int index) override;
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock&) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    juce::AudioProcessorValueTreeState state;

    //==============================================================================
    // Read by the editor. Everything here is written by the audio thread without locks.
    struct UiFeed
    {
        std::array<std::atomic<float>, dsp::kNumBands> keyDb {};  // loudest key level per band since the editor took it
        std::array<std::atomic<float>, dsp::kNumBands> trackDb {}; // the same for the track, before the cut
        std::array<std::atomic<float>, dsp::kNumBands> cutDb {};  // each band's cut now (<= 0)
        std::array<std::atomic<float>, dsp::kNumBands> bellDb {}; // each bell's gain now: the display draws the cascade
        std::atomic<float> keyPeakDb { -120.0f }; // the key's peak since the editor took it
        std::atomic<std::uint32_t> blocksProcessed { 0 };
        std::atomic<int> activeBands { dsp::kNumBands };
        std::atomic<double> sampleRate { 48000.0 };
        std::atomic<bool> sideChainAvailable { false }; // the host has the side-chain bus enabled

        static_assert (std::atomic<float>::is_always_lock_free && std::atomic<double>::is_always_lock_free);
    } ui;

private:
    static void storeMax (std::atomic<float>& target, float value) noexcept;

    ParameterReader params;
    dsp::Engine engine;
    std::atomic<int> currentProgram { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TideCarveProcessor)
};
} // namespace tide::carve
