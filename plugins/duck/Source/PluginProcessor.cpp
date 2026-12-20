// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"

namespace tide::duck
{
TideDuckProcessor::TideDuckProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                                // A second input bus is what makes Logic show its "Side Chain" menu: the key.
                                .withInput ("Sidechain", juce::AudioChannelSet::stereo(), true)),
      // The state keeps its tag from when the plug-in was called Carve: sessions store it, and
      // setStateInformation only takes a state with this tag.
      state (*this, nullptr, "TideCarve", createParameterLayout()),
      params (state)
{
    for (auto& k : ui.keyDb)
        k.store (-120.0f);
    for (auto& t : ui.trackDb)
        t.store (-120.0f);
}

bool TideDuckProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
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

void TideDuckProcessor::prepareToPlay (double sampleRate, int)
{
    engine.setParams (params.read());
    engine.prepare (sampleRate); // the only place the engine allocates (and it allocates nothing)
    ui.sampleRate.store (sampleRate);
    ui.activeBands.store (engine.getNumActiveBands());
}

void TideDuckProcessor::storeMax (std::atomic<float>& target, float value) noexcept
{
    float prev = target.load (std::memory_order_relaxed);
    while (value > prev && ! target.compare_exchange_weak (prev, value, std::memory_order_relaxed))
    {
    }
}

void TideDuckProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    auto mainBus = getBusBuffer (buffer, true, 0); // in place: input and output share channels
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
    ui.sideChainAvailable.store (numSidechain > 0, std::memory_order_relaxed);

    engine.setParams (params.read());
    dsp::EngineMeters meters;
    engine.process (mainBus.getArrayOfWritePointers(), numMain, numSidechain > 0 ? sidechain : nullptr, numSidechain,
                    numSamples, meters);

    const auto& bells = engine.getBellGainsDb();
    for (int k = 0; k < dsp::kNumBands; ++k)
    {
        storeMax (ui.keyDb[(size_t) k], meters.keyDb[(size_t) k]);
        storeMax (ui.trackDb[(size_t) k], meters.trackDb[(size_t) k]);
        ui.cutDb[(size_t) k].store (meters.cutDb[(size_t) k], std::memory_order_relaxed);
        ui.bellDb[(size_t) k].store ((float) bells[(size_t) k], std::memory_order_relaxed);
    }
    storeMax (ui.keyPeakDb, meters.maxKeyDb);
    ui.blocksProcessed.fetch_add (1, std::memory_order_release);
}

//==============================================================================
int TideDuckProcessor::getNumPrograms() { return (int) getFactoryPresets().size(); }

void TideDuckProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, getNumPrograms()))
        return;
    currentProgram = index;
    applyFactoryPreset (state, index);
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withProgramChanged (true));
}

const juce::String TideDuckProcessor::getProgramName (int index)
{
    return juce::isPositiveAndBelow (index, getNumPrograms()) ? juce::String (getFactoryPresets()[(size_t) index].name) : juce::String();
}

void TideDuckProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto tree = state.copyState();
    tree.setProperty ("program", currentProgram.load(), nullptr);
    tree.setProperty ("pluginVersion", JucePlugin_VersionString, nullptr);
    if (auto xml = tree.createXml())
        copyXmlToBinary (*xml, dest);
}

void TideDuckProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes); xml != nullptr && xml->hasTagName (state.state.getType()))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        currentProgram = juce::jlimit (0, getNumPrograms() - 1, (int) tree.getProperty ("program", 0));
        state.replaceState (tree);
    }
}

juce::AudioProcessorEditor* TideDuckProcessor::createEditor() { return new TideDuckEditor (*this); }

} // namespace tide::duck

// JUCE's plug-in wrappers call this to create the processor.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new tide::duck::TideDuckProcessor(); }
