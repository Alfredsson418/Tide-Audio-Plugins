// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"

namespace tide::echo
{
TideEchoProcessor::TideEchoProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                                // A second input bus is what makes Logic show its "Side Chain" menu.
                                .withInput ("Sidechain", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, "TideEcho", createParameterLayout()),
      params (state)
{
}

bool TideEchoProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mainOut = layouts.getMainOutputChannelSet();
    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;
    // No mono in, stereo out: JUCE would put the side chain's first channel in the same buffer
    // channel as the right output, and the engine processes in place.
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

void TideEchoProcessor::prepareToPlay (double sampleRate, int)
{
    engine.prepare (sampleRate); // the only place the engine allocates
    setLatencySamples (engine.getLatencySamples());
}

void TideEchoProcessor::storeMax (std::atomic<float>& target, float value) noexcept
{
    float prev = target.load (std::memory_order_relaxed);
    while (value > prev && ! target.compare_exchange_weak (prev, value, std::memory_order_relaxed))
    {
    }
}

void TideEchoProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    auto mainBus = getBusBuffer (buffer, true, 0); // in-place: input and output share channels
    const int numMain = juce::jmin (mainBus.getNumChannels(), dsp::Engine::kMaxChannels);
    if (numMain == 0 || numSamples == 0)
        return;

    const float* key[dsp::Engine::kMaxChannels] = {};
    int numKey = 0;
    if (getBusCount (true) > 1)
        if (auto* bus = getBus (true, 1); bus != nullptr && bus->isEnabled())
        {
            const auto scBus = getBusBuffer (buffer, true, 1);
            numKey = juce::jmin (scBus.getNumChannels(), dsp::Engine::kMaxChannels);
            for (int c = 0; c < numKey; ++c)
                key[c] = scBus.getReadPointer (c);
        }
    ui.externalAvailable.store (numKey > 0, std::memory_order_relaxed);

    // getPosition() is meant to be called from the audio thread; a host without a tempo keeps the last one.
    if (auto* playHead = getPlayHead())
        if (const auto position = playHead->getPosition())
            if (const auto hostBpm = position->getBpm(); hostBpm.hasValue() && *hostBpm > 0.0)
                bpm = (float) *hostBpm;
    ui.bpm.store (bpm, std::memory_order_relaxed);

    engine.setParams (params.read (bpm));
    dsp::EngineMeters meters;
    engine.process (mainBus.getArrayOfWritePointers(), numMain, numKey > 0 ? key : nullptr, numKey, numSamples, meters);

    storeMax (ui.duckDb, meters.maxDuckDb);
    storeMax (ui.keyDb, meters.maxKeyDb);
    storeMax (ui.inputDb, meters.maxInputDb);
    storeMax (ui.wetDb, meters.maxWetDb);
    storeMax (ui.wetRiseDb, meters.maxWetRiseDb);
    ui.blocksProcessed.fetch_add (1, std::memory_order_release);
}

//==============================================================================
int TideEchoProcessor::getNumPrograms() { return (int) getFactoryPresets().size(); }

void TideEchoProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, getNumPrograms()))
        return;
    currentProgram = index;
    applyFactoryPreset (state, index);
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withProgramChanged (true));
}

const juce::String TideEchoProcessor::getProgramName (int index)
{
    return juce::isPositiveAndBelow (index, getNumPrograms()) ? juce::String (getFactoryPresets()[(size_t) index].name) : juce::String();
}

void TideEchoProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto tree = state.copyState();
    tree.setProperty ("program", currentProgram.load(), nullptr);
    tree.setProperty ("pluginVersion", JucePlugin_VersionString, nullptr);
    if (auto xml = tree.createXml())
        copyXmlToBinary (*xml, dest);
}

void TideEchoProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes); xml != nullptr && xml->hasTagName (state.state.getType()))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        currentProgram = juce::jlimit (0, getNumPrograms() - 1, (int) tree.getProperty ("program", 0));
        state.replaceState (tree);
    }
}

juce::AudioProcessorEditor* TideEchoProcessor::createEditor() { return new TideEchoEditor (*this); }

} // namespace tide::echo

// JUCE's plug-in wrappers call this to create the processor.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new tide::echo::TideEchoProcessor(); }
