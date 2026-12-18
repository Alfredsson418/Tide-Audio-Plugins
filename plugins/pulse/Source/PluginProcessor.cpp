// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"

namespace tide::pulse
{
TidePulseProcessor::TidePulseProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, "TidePulse", createParameterLayout()),
      params (state)
{
}

bool TidePulseProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mainOut = layouts.getMainOutputChannelSet();
    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == mainOut;
}

void TidePulseProcessor::prepareToPlay (double sampleRate, int)
{
    engine.prepare (sampleRate); // the only place the engine allocates
    setLatencySamples (engine.getLatencySamples());
}

void TidePulseProcessor::storeMax (std::atomic<float>& target, float value) noexcept
{
    float prev = target.load (std::memory_order_relaxed);
    while (value > prev && ! target.compare_exchange_weak (prev, value, std::memory_order_relaxed))
    {
    }
}

void TidePulseProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    auto mainBus = getBusBuffer (buffer, true, 0); // in-place: input and output share channels
    const int numMain = juce::jmin (mainBus.getNumChannels(), dsp::Engine::kMaxChannels);
    if (numMain == 0 || numSamples == 0)
        return;

    // getPosition() is meant to be called from the audio thread. Without a song position the LFO
    // runs free at the synced rate; without a tempo it keeps the last one.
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
    ui.bpm.store (bpm, std::memory_order_relaxed);
    ui.playing.store (transport.playing, std::memory_order_relaxed);

    engine.setParams (params.read());
    engine.setTransport (transport);
    dsp::EngineMeters meters;
    engine.process (mainBus.getArrayOfWritePointers(), numMain, numSamples, meters);

    ui.phase.store (meters.phase, std::memory_order_relaxed);
    ui.gainLA.store (meters.gain[0][0], std::memory_order_relaxed);
    ui.gainLB.store (meters.gain[0][1], std::memory_order_relaxed);
    ui.gainRA.store (meters.gain[1][0], std::memory_order_relaxed);
    ui.gainRB.store (meters.gain[1][1], std::memory_order_relaxed);
    storeMax (ui.inputDb, meters.maxInputDb);
    ui.blocksProcessed.fetch_add (1, std::memory_order_release);
}

//==============================================================================
int TidePulseProcessor::getNumPrograms() { return (int) getFactoryPresets().size(); }

void TidePulseProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, getNumPrograms()))
        return;
    currentProgram = index;
    applyFactoryPreset (state, index);
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withProgramChanged (true));
}

const juce::String TidePulseProcessor::getProgramName (int index)
{
    return juce::isPositiveAndBelow (index, getNumPrograms()) ? juce::String (getFactoryPresets()[(size_t) index].name) : juce::String();
}

void TidePulseProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto tree = state.copyState();
    tree.setProperty ("program", currentProgram.load(), nullptr);
    tree.setProperty ("pluginVersion", JucePlugin_VersionString, nullptr);
    if (auto xml = tree.createXml())
        copyXmlToBinary (*xml, dest);
}

void TidePulseProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes); xml != nullptr && xml->hasTagName (state.state.getType()))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        currentProgram = juce::jlimit (0, getNumPrograms() - 1, (int) tree.getProperty ("program", 0));
        state.replaceState (tree);
    }
}

juce::AudioProcessorEditor* TidePulseProcessor::createEditor() { return new TidePulseEditor (*this); }

} // namespace tide::pulse

// JUCE's plug-in wrappers call this to create the processor.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new tide::pulse::TidePulseProcessor(); }
