// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Parameters.h"
#include "StereoFifo.h"
#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <cstdint>

namespace tide::width
{
class TideWidthProcessor final : public juce::AudioProcessor
{
public:
    TideWidthProcessor();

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
        StereoFifo output; // what Width puts out, for the stereo map
        std::atomic<std::uint32_t> blocksProcessed { 0 };
        std::atomic<double> sampleRate { 48000.0 };
        std::atomic<bool> monoInput { false }; // one input channel: nothing to widen, pan still works

        static_assert (std::atomic<double>::is_always_lock_free);
    } ui;

private:
    ParameterReader params;
    dsp::Engine engine;
    std::atomic<int> currentProgram { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TideWidthProcessor)
};
} // namespace tide::width
