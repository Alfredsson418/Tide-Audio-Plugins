// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"

namespace tide::swell
{
TideSwellProcessor::TideSwellProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, "TideSwell", createParameterLayout()),
      params (state)
{
}

bool TideSwellProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == out;
}

void TideSwellProcessor::prepareToPlay (double sampleRate, int)
{
    engine.setParams (params.read());
    engine.prepare (sampleRate); // the engine allocates nothing at all
}

void TideSwellProcessor::pushMono (AnalyzerFifo& fifo, const juce::AudioBuffer<float>& buffer, int numChannels) noexcept
{
    const float scale = 1.0f / (float) numChannels;
    for (int start = 0; start < buffer.getNumSamples(); start += (int) monoScratch.size())
    {
        const int n = juce::jmin ((int) monoScratch.size(), buffer.getNumSamples() - start);
        for (int i = 0; i < n; ++i)
        {
            float sum = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
                sum += buffer.getReadPointer (ch)[start + i];
            monoScratch[(size_t) i] = sum * scale;
        }
        fifo.push (monoScratch.data(), n);
    }
}

void TideSwellProcessor::storeMax (std::atomic<float>& target, float value) noexcept
{
    float prev = target.load (std::memory_order_relaxed);
    while (value > prev && ! target.compare_exchange_weak (prev, value, std::memory_order_relaxed))
    {
    }
}

void TideSwellProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    const int numChannels = juce::jmin (2, getTotalNumOutputChannels());
    if (numChannels == 0 || numSamples == 0)
        return;

    // getPosition() is meant to be called from the audio thread. Without a song position the cycle
    // runs on at the tempo; without a tempo it keeps the last one.
    dsp::Transport transport;
    if (auto* playHead = getPlayHead())
        if (const auto position = playHead->getPosition())
        {
            if (const auto hostBpm = position->getBpm(); hostBpm.hasValue() && *hostBpm > 0.0)
                bpm = (float) *hostBpm;
            if (const auto ppq = position->getPpqPosition(); ppq.hasValue())
            {
                transport.ppq = *ppq;
                transport.playing = position->getIsPlaying();
            }
        }
    transport.bpm = bpm;

    engine.setParams (params.read());
    engine.setTransport (transport);
    pushMono (ui.input, buffer, numChannels);
    dsp::EngineMeters meters;
    engine.process (buffer.getArrayOfWritePointers(), numChannels, numSamples, meters);

    ui.phase.store (meters.phase, std::memory_order_relaxed);
    ui.gain.store (meters.gain, std::memory_order_relaxed);
    ui.filterValue.store (meters.filterValue, std::memory_order_relaxed);
    ui.bpm.store (bpm, std::memory_order_relaxed);
    ui.playing.store (transport.playing, std::memory_order_relaxed);
    storeMax (ui.inputDb, meters.maxInputDb);
    pushMono (ui.output, buffer, numChannels);
    ui.blocksProcessed.fetch_add (1, std::memory_order_release);
}

//==============================================================================
int TideSwellProcessor::getNumPrograms() { return (int) getFactoryPresets().size(); }

void TideSwellProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, getNumPrograms()))
        return;
    currentProgram = index;
    applyFactoryPreset (state, index);
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withProgramChanged (true));
}

const juce::String TideSwellProcessor::getProgramName (int index)
{
    return juce::isPositiveAndBelow (index, getNumPrograms()) ? juce::String (getFactoryPresets()[(size_t) index].name) : juce::String();
}

void TideSwellProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto tree = state.copyState();
    tree.setProperty ("program", currentProgram.load(), nullptr);
    tree.setProperty ("pluginVersion", JucePlugin_VersionString, nullptr);
    if (auto xml = tree.createXml())
        copyXmlToBinary (*xml, dest);
}

void TideSwellProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes); xml != nullptr && xml->hasTagName (state.state.getType()))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        currentProgram = juce::jlimit (0, getNumPrograms() - 1, (int) tree.getProperty ("program", 0));
        state.replaceState (tree);
    }
}

juce::AudioProcessorEditor* TideSwellProcessor::createEditor() { return new TideSwellEditor (*this); }

} // namespace tide::swell

// JUCE's plug-in wrappers call this to create the processor.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new tide::swell::TideSwellProcessor(); }
