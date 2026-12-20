// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "Parameters.h"
#include "dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>

#include <array>
#include <cstdint>

namespace tide::digital
{
class TideDigitalProcessor final : public juce::AudioProcessor,
                                 private dsp::FrameSink
{
public:
    TideDigitalProcessor();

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
        std::atomic<float> outPeak { 0.0f }; // the loudest output since the editor took it (linear)
        std::atomic<std::uint32_t> blocksProcessed { 0 };
        std::atomic<double> sampleRate { 48000.0 };

        /** The codec's frames as the display sees them, oldest first. */
        static constexpr int kFrames = 128;
        juce::AbstractFifo frameFifo { kFrames };
        std::array<dsp::FrameView, kFrames> frames {};

        /** UI thread: copies up to `max` frames, oldest first; returns how many. */
        int pullFrames (dsp::FrameView* into, int max) noexcept;

        static_assert (std::atomic<float>::is_always_lock_free && std::atomic<double>::is_always_lock_free);
    } ui;

private:
    void pushFrame (const dsp::FrameView& frame) noexcept override;
    static void storeMax (std::atomic<float>& target, float value) noexcept;

    ParameterReader params;
    dsp::Engine engine;
    std::atomic<int> currentProgram { 0 };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (TideDigitalProcessor)
};
} // namespace tide::digital
