// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Parameters.h"
#include "dsp/Analysis.h"
#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <cstdint>

namespace tide::align
{
class TideAlignProcessor final : public juce::AudioProcessor,
                                 private juce::Timer
{
public:
    TideAlignProcessor();
    ~TideAlignProcessor() override;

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
    // Analyse, on the message thread. It reads the last loud 1.5 s the engine captured, measures
    // the offset and the polarity, and writes them into the Delay and Invert parameters as one
    // gesture, so the host records it like any other change and nothing is hidden.

    void startAnalysis();
    bool isAnalysing() const noexcept { return analysing; }
    /** Takes the capture if the audio thread has let go of it, and analyses it. The timer calls
        it; the snapshot tool calls it directly. */
    void pollAnalysis();
    const dsp::AlignResult& getLastResult() const noexcept { return lastResult; }
    std::uint32_t getResultSerial() const noexcept { return resultSerial; }

    float getCaptureFill() const noexcept { return engine.captureFill(); }
    std::uint32_t getScopeSerial() const noexcept { return engine.getScopeSerial(); }
    bool readScope (std::vector<float>& track, std::vector<float>& key) const { return engine.readScope (track, key); }
    double getScopePreMs() const noexcept { return dsp::Engine::kScopePreMs; }

    //==============================================================================
    // Read by the editor. Everything here is written by the audio thread without locks.
    struct UiFeed
    {
        std::atomic<float> trackPeak { 0.0f }, keyPeak { 0.0f }; // loudest since the editor took them
        std::atomic<float> match { 0.0f };                       // the track going out against the key, -1..1
        std::atomic<bool> matchValid { false };
        std::atomic<std::uint32_t> blocksProcessed { 0 };
        std::atomic<double> sampleRate { 48000.0 };
        std::atomic<bool> sideChainAvailable { false }; // the host has the side-chain bus enabled

        static_assert (std::atomic<float>::is_always_lock_free && std::atomic<double>::is_always_lock_free);
    } ui;

private:
    void timerCallback() override { pollAnalysis(); }
    void finishAnalysis (dsp::AlignResult);
    void writeParameter (const char* id, float plainValue);
    static void storeMax (std::atomic<float>& target, float value) noexcept;

    static juce::String encodeResult (const dsp::AlignResult&);
    static dsp::AlignResult decodeResult (const juce::String&);

    ParameterReader params;
    dsp::Engine engine;
    juce::CriticalSection prepareLock; // prepareToPlay against reading the capture; never on the audio thread
    std::atomic<int> currentProgram { 0 };

    bool analysing = false;
    int analysisPolls = 0;
    dsp::AlignResult lastResult;
    std::uint32_t resultSerial = 0;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TideAlignProcessor)
};
} // namespace tide::align
