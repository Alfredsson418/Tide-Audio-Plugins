// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Parameters.h"
#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_analysis/tide_analysis.h>

#include <cstdint>

namespace tide::press
{
class TidePressProcessor final : public juce::AudioProcessor,
                                 private dsp::AnalyzerSink
{
public:
    TidePressProcessor();

    void prepareToPlay (double sampleRate, int maximumExpectedSamplesPerBlock) override;
    void releaseResources() override {}
    bool isBusesLayoutSupported (const BusesLayout&) const override;

    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    void processBlockBypassed (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;
    using juce::AudioProcessor::processBlock;
    using juce::AudioProcessor::processBlockBypassed;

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
        AnalyzerFifo output, sidechain, sidechainUnfiltered; // the key after and before the side-chain filters
        std::atomic<bool> enabled { false };            // set by the editor while it is open
        std::atomic<float> gainReductionDb { 0.0f };    // max since the editor last read it (positive dB)
        std::atomic<float> sidechainDb { -120.0f };     // max since the editor last read it
        // Incremented after every block. Lets the editor tell "no new audio since the last
        // frame" (keep showing the last value) from "the gain reduction really is 0 dB".
        std::atomic<std::uint32_t> blocksProcessed { 0 };
        std::atomic<double> sampleRate { 48000.0 };
        std::atomic<bool> externalAvailable { false };  // host has the side-chain bus enabled

        static_assert (std::atomic<float>::is_always_lock_free && std::atomic<double>::is_always_lock_free);
    } ui;

private:
    void pushAnalysis (const float* output, const float* sidechain, const float* sidechainUnfiltered, int numSamples) noexcept override;
    static void storeMax (std::atomic<float>& target, float value) noexcept;

    ParameterReader params;
    dsp::Engine engine;
    std::atomic<int> currentProgram { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TidePressProcessor)
};
} // namespace tide::press
