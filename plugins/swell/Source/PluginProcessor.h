// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Parameters.h"
#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_analysis/tide_analysis.h>

#include <cstdint>

namespace tide::swell
{
class TideSwellProcessor final : public juce::AudioProcessor
{
public:
    TideSwellProcessor();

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
        std::atomic<float> phase { 0.0f };       // where in the cycle the shapes are
        std::atomic<float> gain { 1.0f };        // the volume shape's gain now
        std::atomic<float> filterValue { 1.0f }; // the filter shape's value now (0..1)
        std::atomic<float> inputDb { -120.0f };  // the input's peak since the editor took it
        std::atomic<float> bpm { 120.0f };
        std::atomic<bool> playing { false };
        std::atomic<std::uint32_t> blocksProcessed { 0 };
        AnalyzerFifo input, output; // mono sums, for the Filter panel's spectra

        static_assert (std::atomic<float>::is_always_lock_free);
    } ui;

private:
    static void storeMax (std::atomic<float>& target, float value) noexcept;
    /** Audio thread: the mono sum of the buffer into a FIFO, through a scratch buffer sized once. */
    void pushMono (AnalyzerFifo&, const juce::AudioBuffer<float>&, int numChannels) noexcept;

    std::vector<float> monoScratch = std::vector<float> (1024, 0.0f);

    ParameterReader params;
    float bpm = 120.0f; // the host's last tempo, kept when a block brings none
    dsp::Engine engine;
    std::atomic<int> currentProgram { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TideSwellProcessor)
};
} // namespace tide::swell
