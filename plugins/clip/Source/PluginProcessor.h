// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Parameters.h"
#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <cstdint>

namespace tide::clip
{
class TideClipProcessor final : public juce::AudioProcessor,
                                private dsp::ChunkSink
{
public:
    TideClipProcessor();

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
        std::atomic<float> clipDb { 0.0f };  // the most the peaks were brought down since the editor took it
        std::atomic<float> outPeak { 0.0f }; // the loudest output since then (linear)
        std::atomic<std::uint32_t> blocksProcessed { 0 };
        std::atomic<double> sampleRate { 48000.0 };

        /** The waveform: one entry per dsp::Engine::kChunkMs, the driven and the clipped peak. */
        static constexpr int kChunks = 1024;
        juce::AbstractFifo chunkFifo { kChunks };
        std::array<float, kChunks> chunkIn {}, chunkOut {};

        /** UI thread: copies up to `max` chunks, oldest first; returns how many. */
        int pullChunks (float* in, float* out, int max) noexcept;

        static_assert (std::atomic<float>::is_always_lock_free && std::atomic<double>::is_always_lock_free);
    } ui;

private:
    void pushChunk (float drivenPeak, float clippedPeak) noexcept override;
    static void storeMax (std::atomic<float>& target, float value) noexcept;

    ParameterReader params;
    dsp::Engine engine;
    std::atomic<int> currentProgram { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TideClipProcessor)
};
} // namespace tide::clip
