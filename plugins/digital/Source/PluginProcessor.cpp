// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"

namespace tide::digital
{
TideDigitalProcessor::TideDigitalProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      // The state keeps its tag from when the plug-in was called Erode: sessions store it, and
      // setStateInformation only takes a state with this tag.
      state (*this, nullptr, "TideErode", createParameterLayout()),
      params (state)
{
}

bool TideDigitalProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mainOut = layouts.getMainOutputChannelSet();
    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == mainOut;
}

void TideDigitalProcessor::prepareToPlay (double sampleRate, int)
{
    engine.setParams (params.read());
    engine.prepare (sampleRate); // the only place the engine allocates
    // Fixed for the sample rate: every frame size is padded to the longest one's.
    setLatencySamples (engine.latencySamples());
    ui.sampleRate.store (sampleRate);
}

void TideDigitalProcessor::storeMax (std::atomic<float>& target, float value) noexcept
{
    float prev = target.load (std::memory_order_relaxed);
    while (value > prev && ! target.compare_exchange_weak (prev, value, std::memory_order_relaxed))
    {
    }
}

void TideDigitalProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    auto mainBus = getBusBuffer (buffer, true, 0); // in place: input and output share channels
    const int numMain = juce::jmin (mainBus.getNumChannels(), dsp::Engine::kMaxChannels);
    if (numMain == 0 || numSamples == 0)
        return;

    engine.setParams (params.read());
    engine.process (mainBus.getArrayOfWritePointers(), numMain, numSamples, this);

    float peak = 0.0f;
    for (int ch = 0; ch < numMain; ++ch)
        peak = juce::jmax (peak, mainBus.getMagnitude (ch, 0, numSamples));
    storeMax (ui.outPeak, peak);
    ui.blocksProcessed.fetch_add (1, std::memory_order_release);
}

void TideDigitalProcessor::pushFrame (const dsp::FrameView& frame) noexcept
{
    if (ui.frameFifo.getFreeSpace() < 1)
        return; // the editor is closed or behind: it only needs recent frames
    const auto scope = ui.frameFifo.write (1);
    ui.frames[(size_t) scope.startIndex1] = frame;
}

int TideDigitalProcessor::UiFeed::pullFrames (dsp::FrameView* into, int max) noexcept
{
    const auto scope = frameFifo.read (juce::jmin (max, frameFifo.getNumReady()));
    int n = 0;
    for (int i = 0; i < scope.blockSize1; ++i)
        into[n++] = frames[(size_t) (scope.startIndex1 + i)];
    for (int i = 0; i < scope.blockSize2; ++i)
        into[n++] = frames[(size_t) (scope.startIndex2 + i)];
    return n;
}

//==============================================================================
int TideDigitalProcessor::getNumPrograms() { return (int) getFactoryPresets().size(); }

void TideDigitalProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, getNumPrograms()))
        return;
    currentProgram = index;
    applyFactoryPreset (state, index);
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withProgramChanged (true));
}

const juce::String TideDigitalProcessor::getProgramName (int index)
{
    return juce::isPositiveAndBelow (index, getNumPrograms()) ? juce::String (getFactoryPresets()[(size_t) index].name) : juce::String();
}

void TideDigitalProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto tree = state.copyState();
    tree.setProperty ("program", currentProgram.load(), nullptr);
    tree.setProperty ("pluginVersion", JucePlugin_VersionString, nullptr);
    if (auto xml = tree.createXml())
        copyXmlToBinary (*xml, dest);
}

void TideDigitalProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes); xml != nullptr && xml->hasTagName (state.state.getType()))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        currentProgram = juce::jlimit (0, getNumPrograms() - 1, (int) tree.getProperty ("program", 0));
        state.replaceState (tree);
    }
}

juce::AudioProcessorEditor* TideDigitalProcessor::createEditor() { return new TideDigitalEditor (*this); }

} // namespace tide::digital

// JUCE's plug-in wrappers call this to create the processor.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new tide::digital::TideDigitalProcessor(); }
