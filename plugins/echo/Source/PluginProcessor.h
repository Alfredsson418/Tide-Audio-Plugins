// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Parameters.h"
#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <cstdint>

namespace tide::echo
{
class TideEchoProcessor final : public juce::AudioProcessor
{
public:
    TideEchoProcessor();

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
    /** Fixed, so it never depends on the parameters: long enough for a synced half note at
        60 bpm to die away at 70 % feedback. At higher feedback the repeats ring on past it. */
    double getTailLengthSeconds() const override { return 12.0; }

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
        // Maxima since the editor last read them.
        std::atomic<float> duckDb { 0.0f };      // positive dB
        std::atomic<float> keyDb { -120.0f };
        std::atomic<float> inputDb { -120.0f };
        std::atomic<float> wetDb { -120.0f };
        std::atomic<float> wetRiseDb { 0.0f };   // how sharply the repeats got louder (for the rings' flash)
        // Incremented after every block. Lets the editor tell "no new audio since the last
        // frame" (keep showing the last value) from "the level really is silent".
        std::atomic<std::uint32_t> blocksProcessed { 0 };
        std::atomic<float> bpm { 120.0f };              // the host tempo the engine syncs to
        std::atomic<bool> externalAvailable { false };  // host has the side-chain bus enabled

        static_assert (std::atomic<float>::is_always_lock_free);
    } ui;

private:
    static void storeMax (std::atomic<float>& target, float value) noexcept;

    ParameterReader params;
    dsp::Engine engine;
    float bpm = 120.0f; // last tempo the host gave; kept when it gives none
    std::atomic<int> currentProgram { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TideEchoProcessor)
};
} // namespace tide::echo
