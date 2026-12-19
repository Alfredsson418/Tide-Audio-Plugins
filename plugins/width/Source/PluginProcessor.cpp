// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"

namespace tide::width
{
TideWidthProcessor::TideWidthProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, "TideWidth", createParameterLayout()),
      params (state)
{
}

bool TideWidthProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    // Stereo in and out, mono in and stereo out (Logic's Mono -> Stereo: pan still places each band),
    // or mono in and out (only the output gain applies).
    const auto in = layouts.getMainInputChannelSet(), out = layouts.getMainOutputChannelSet();
    const auto mono = juce::AudioChannelSet::mono(), stereo = juce::AudioChannelSet::stereo();
    return (out == stereo && (in == stereo || in == mono)) || (out == mono && in == mono);
}

void TideWidthProcessor::prepareToPlay (double sampleRate, int)
{
    engine.setParams (params.read());
    engine.prepare (sampleRate); // the engine allocates nothing at all
    ui.sampleRate.store (sampleRate);
}

void TideWidthProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    const int numIn = getTotalNumInputChannels(), numOut = juce::jmin (2, getTotalNumOutputChannels());
    if (numOut == 0 || numSamples == 0)
        return;
    if (numIn == 1 && numOut == 2)
        buffer.copyFrom (1, 0, buffer, 0, 0, numSamples); // mono in: centre it, then let pan move it
    ui.monoInput.store (numIn < 2, std::memory_order_relaxed);

    engine.setParams (params.read());
    engine.process (buffer.getArrayOfWritePointers(), numOut, numSamples);

    ui.output.push (buffer.getReadPointer (0), buffer.getReadPointer (numOut - 1), numSamples);
    ui.blocksProcessed.fetch_add (1, std::memory_order_release);
}

//==============================================================================
int TideWidthProcessor::getNumPrograms() { return (int) getFactoryPresets().size(); }

void TideWidthProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, getNumPrograms()))
        return;
    currentProgram = index;
    applyFactoryPreset (state, index);
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withProgramChanged (true));
}

const juce::String TideWidthProcessor::getProgramName (int index)
{
    return juce::isPositiveAndBelow (index, getNumPrograms()) ? juce::String (getFactoryPresets()[(size_t) index].name) : juce::String();
}

void TideWidthProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto tree = state.copyState();
    tree.setProperty ("program", currentProgram.load(), nullptr);
    tree.setProperty ("pluginVersion", JucePlugin_VersionString, nullptr);
    if (auto xml = tree.createXml())
        copyXmlToBinary (*xml, dest);
}

void TideWidthProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes); xml != nullptr && xml->hasTagName (state.state.getType()))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        currentProgram = juce::jlimit (0, getNumPrograms() - 1, (int) tree.getProperty ("program", 0));
        state.replaceState (tree);
    }
}

juce::AudioProcessorEditor* TideWidthProcessor::createEditor() { return new TideWidthEditor (*this); }

} // namespace tide::width

// JUCE's plug-in wrappers call this to create the processor.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new tide::width::TideWidthProcessor(); }
