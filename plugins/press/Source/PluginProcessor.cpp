// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"

namespace tide::press
{
TidePressProcessor::TidePressProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                                // A second input bus is what makes Logic show its "Side Chain" menu.
                                .withInput ("Sidechain", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, "TidePress", createParameterLayout()),
      params (state)
{
}

bool TidePressProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mainOut = layouts.getMainOutputChannelSet();
    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;
    if (layouts.getMainInputChannelSet() != mainOut)
        return false;

    if (layouts.inputBuses.size() > 1)
    {
        const auto sc = layouts.getChannelSet (true, 1);
        if (! sc.isDisabled() && sc != juce::AudioChannelSet::mono() && sc != juce::AudioChannelSet::stereo())
            return false;
    }
    return true;
}

void TidePressProcessor::prepareToPlay (double sampleRate, int)
{
    engine.prepare (sampleRate); // the only place the engine allocates
    setLatencySamples (engine.getLatencySamples());
    ui.sampleRate.store (sampleRate);
}

void TidePressProcessor::storeMax (std::atomic<float>& target, float value) noexcept
{
    float prev = target.load (std::memory_order_relaxed);
    while (value > prev && ! target.compare_exchange_weak (prev, value, std::memory_order_relaxed))
    {
    }
}

void TidePressProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    auto mainBus = getBusBuffer (buffer, true, 0); // in-place: input and output share channels
    const int numMain = juce::jmin (mainBus.getNumChannels(), dsp::Engine::kMaxChannels);
    if (numMain == 0 || numSamples == 0)
        return;

    const float* sidechain[dsp::Engine::kMaxChannels] = {};
    int numSidechain = 0;
    if (getBusCount (true) > 1)
        if (auto* bus = getBus (true, 1); bus != nullptr && bus->isEnabled())
        {
            const auto scBus = getBusBuffer (buffer, true, 1);
            numSidechain = juce::jmin (scBus.getNumChannels(), dsp::Engine::kMaxChannels);
            for (int c = 0; c < numSidechain; ++c)
                sidechain[c] = scBus.getReadPointer (c);
        }
    ui.externalAvailable.store (numSidechain > 0, std::memory_order_relaxed);

    engine.setParams (params.read());
    dsp::EngineMeters meters;
    engine.process (mainBus.getArrayOfWritePointers(), numMain, numSidechain > 0 ? sidechain : nullptr, numSidechain,
                    numSamples, meters, ui.enabled.load (std::memory_order_relaxed) ? this : nullptr);

    storeMax (ui.gainReductionDb, meters.maxGainReductionDb);
    storeMax (ui.sidechainDb, meters.maxSidechainDb);
    ui.blocksProcessed.fetch_add (1, std::memory_order_release);
}

void TidePressProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    auto mainBus = getBusBuffer (buffer, true, 0);
    const int numMain = juce::jmin (mainBus.getNumChannels(), dsp::Engine::kMaxChannels);
    if (numMain > 0)
        engine.processBypassed (mainBus.getArrayOfWritePointers(), numMain, buffer.getNumSamples());
}

void TidePressProcessor::pushAnalysis (const float* output, const float* sidechain, const float* sidechainUnfiltered, int numSamples) noexcept
{
    ui.output.push (output, numSamples);
    ui.sidechain.push (sidechain, numSamples);
    ui.sidechainUnfiltered.push (sidechainUnfiltered, numSamples);
}

//==============================================================================
int TidePressProcessor::getNumPrograms() { return (int) getFactoryPresets().size(); }

void TidePressProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, getNumPrograms()))
        return;
    currentProgram = index;
    applyFactoryPreset (state, index);
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withProgramChanged (true));
}

const juce::String TidePressProcessor::getProgramName (int index)
{
    return juce::isPositiveAndBelow (index, getNumPrograms()) ? juce::String (getFactoryPresets()[(size_t) index].name) : juce::String();
}

void TidePressProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto tree = state.copyState();
    tree.setProperty ("program", currentProgram.load(), nullptr);
    tree.setProperty ("pluginVersion", JucePlugin_VersionString, nullptr);
    if (auto xml = tree.createXml())
        copyXmlToBinary (*xml, dest);
}

void TidePressProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes); xml != nullptr && xml->hasTagName (state.state.getType()))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        currentProgram = juce::jlimit (0, getNumPrograms() - 1, (int) tree.getProperty ("program", 0));
        state.replaceState (tree);
    }
}

juce::AudioProcessorEditor* TidePressProcessor::createEditor() { return new TidePressEditor (*this); }

} // namespace tide::press

// JUCE's plug-in wrappers call this to create the processor.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new tide::press::TidePressProcessor(); }
