// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"

namespace tide::clip
{
TideClipProcessor::TideClipProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, "TideClip", createParameterLayout()),
      params (state)
{
}

bool TideClipProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mainOut = layouts.getMainOutputChannelSet();
    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == mainOut;
}

void TideClipProcessor::prepareToPlay (double sampleRate, int)
{
    engine.setParams (params.read());
    engine.prepare (sampleRate); // the only place the engine allocates
    setLatencySamples (engine.getLatencySamples()); // fixed: every oversampling choice is padded to 16x's
    ui.sampleRate.store (sampleRate);
}

void TideClipProcessor::storeMax (std::atomic<float>& target, float value) noexcept
{
    float prev = target.load (std::memory_order_relaxed);
    while (value > prev && ! target.compare_exchange_weak (prev, value, std::memory_order_relaxed))
    {
    }
}

void TideClipProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    auto mainBus = getBusBuffer (buffer, true, 0); // in place: input and output share channels
    const int numMain = juce::jmin (mainBus.getNumChannels(), dsp::Engine::kMaxChannels);
    if (numMain == 0 || numSamples == 0)
        return;

    engine.setParams (params.read());
    dsp::EngineMeters meters;
    engine.process (mainBus.getArrayOfWritePointers(), numMain, numSamples, meters, this);

    storeMax (ui.clipDb, meters.clipDb);
    storeMax (ui.outPeak, meters.outPeak);
    ui.blocksProcessed.fetch_add (1, std::memory_order_release);
}

void TideClipProcessor::pushChunk (float drivenPeak, float clippedPeak) noexcept
{
    if (ui.chunkFifo.getFreeSpace() < 1)
        return; // the editor is closed or behind: it only needs recent chunks
    const auto scope = ui.chunkFifo.write (1);
    ui.chunkIn[(size_t) scope.startIndex1] = drivenPeak;
    ui.chunkOut[(size_t) scope.startIndex1] = clippedPeak;
}

int TideClipProcessor::UiFeed::pullChunks (float* in, float* out, int max) noexcept
{
    const auto scope = chunkFifo.read (juce::jmin (max, chunkFifo.getNumReady()));
    int n = 0;
    for (int i = 0; i < scope.blockSize1; ++i, ++n)
    {
        in[n] = chunkIn[(size_t) (scope.startIndex1 + i)];
        out[n] = chunkOut[(size_t) (scope.startIndex1 + i)];
    }
    for (int i = 0; i < scope.blockSize2; ++i, ++n)
    {
        in[n] = chunkIn[(size_t) (scope.startIndex2 + i)];
        out[n] = chunkOut[(size_t) (scope.startIndex2 + i)];
    }
    return n;
}

//==============================================================================
int TideClipProcessor::getNumPrograms() { return (int) getFactoryPresets().size(); }

void TideClipProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, getNumPrograms()))
        return;
    currentProgram = index;
    applyFactoryPreset (state, index);
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withProgramChanged (true));
}

const juce::String TideClipProcessor::getProgramName (int index)
{
    return juce::isPositiveAndBelow (index, getNumPrograms()) ? juce::String (getFactoryPresets()[(size_t) index].name) : juce::String();
}

void TideClipProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto tree = state.copyState();
    tree.setProperty ("program", currentProgram.load(), nullptr);
    tree.setProperty ("pluginVersion", JucePlugin_VersionString, nullptr);
    if (auto xml = tree.createXml())
        copyXmlToBinary (*xml, dest);
}

void TideClipProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes); xml != nullptr && xml->hasTagName (state.state.getType()))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        currentProgram = juce::jlimit (0, getNumPrograms() - 1, (int) tree.getProperty ("program", 0));
        state.replaceState (tree);
    }
}

juce::AudioProcessorEditor* TideClipProcessor::createEditor() { return new TideClipEditor (*this); }

} // namespace tide::clip

// JUCE's plug-in wrappers call this to create the processor.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new tide::clip::TideClipProcessor(); }
