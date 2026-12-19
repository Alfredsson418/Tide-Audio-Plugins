// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Parameters.h"
#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_analysis/tide_analysis.h>

namespace tide::shape
{
class TideShapeProcessor final : public juce::AudioProcessor,
                                 private dsp::AnalyzerSink,
                                 private juce::Timer
{
public:
    TideShapeProcessor();
    ~TideShapeProcessor() override;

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
    double getTailLengthSeconds() const override;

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
        AnalyzerFifo pre, post;
        std::atomic<bool> enabled { false }; // set by the editor while it is open
        std::atomic<double> sampleRate { 48000.0 };
        std::array<std::atomic<float>, dsp::kNumBands> dynamicDb {}; // each band's dynamic gain move
        std::atomic<bool> sideChainActive { false };

        static_assert (std::atomic<double>::is_always_lock_free);
    } ui;

private:
    void pushAnalysis (const float* pre, const float* post, int numSamples) noexcept override;

    /** Latency changes with the phase mode. Reporting it calls into the host, which is not
        real-time safe, so the message thread polls for a change instead of the audio thread. */
    void timerCallback() override;
    void updateLatency();

    ParameterReader params;
    dsp::Engine engine;
    std::atomic<int> currentProgram { 0 };
    std::atomic<bool> prepared { false };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TideShapeProcessor)
};
} // namespace tide::shape
