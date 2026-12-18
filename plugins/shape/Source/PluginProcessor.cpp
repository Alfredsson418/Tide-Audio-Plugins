// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"

namespace tide::shape
{
TideShapeProcessor::TideShapeProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, "TideShape", createParameterLayout()),
      params (state)
{
    startTimerHz (20);
}

TideShapeProcessor::~TideShapeProcessor() { stopTimer(); }

bool TideShapeProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto out = layouts.getMainOutputChannelSet();
    if (out != juce::AudioChannelSet::mono() && out != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == out;
}

void TideShapeProcessor::prepareToPlay (double sampleRate, int)
{
    engine.setParams (params.read());
    engine.prepare (sampleRate); // the only place the engine allocates
    ui.sampleRate.store (sampleRate);
    prepared = true;
    updateLatency();
}

double TideShapeProcessor::getTailLengthSeconds() const
{
    // The longest ringing: a 96 dB/oct filter at 20 Hz, or the linear-phase kernel.
    return 0.5;
}

void TideShapeProcessor::timerCallback()
{
    if (prepared)
        updateLatency();
}

void TideShapeProcessor::updateLatency()
{
    const auto mode = (dsp::PhaseMode) juce::jlimit (0, 2, (int) std::lround (state.getRawParameterValue (ids::phase)->load()));
    const int latency = engine.latencyFor (mode);
    if (latency != getLatencySamples())
        setLatencySamples (latency);
}

void TideShapeProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numChannels = juce::jmin (getTotalNumOutputChannels(), dsp::Engine::kMaxChannels);
    if (numChannels == 0 || buffer.getNumSamples() == 0)
        return;

    engine.setParams (params.read());
    engine.process (buffer.getArrayOfWritePointers(), numChannels, buffer.getNumSamples(),
                    ui.enabled.load (std::memory_order_relaxed) ? this : nullptr);
}

void TideShapeProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    const int numChannels = juce::jmin (getTotalNumOutputChannels(), dsp::Engine::kMaxChannels);
    if (numChannels == 0)
        return;
    engine.setParams (params.read());
    engine.processBypassed (buffer.getArrayOfWritePointers(), numChannels, buffer.getNumSamples());
}

void TideShapeProcessor::pushAnalysis (const float* pre, const float* post, int numSamples) noexcept
{
    ui.pre.push (pre, numSamples);
    ui.post.push (post, numSamples);
}

//==============================================================================
int TideShapeProcessor::getNumPrograms() { return (int) getFactoryPresets().size(); }

void TideShapeProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, getNumPrograms()))
        return;
    currentProgram = index;
    applyFactoryPreset (state, index);
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withProgramChanged (true));
}

const juce::String TideShapeProcessor::getProgramName (int index)
{
    return juce::isPositiveAndBelow (index, getNumPrograms()) ? juce::String (getFactoryPresets()[(size_t) index].name) : juce::String();
}

void TideShapeProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto tree = state.copyState();
    tree.setProperty ("program", currentProgram.load(), nullptr);
    tree.setProperty ("pluginVersion", JucePlugin_VersionString, nullptr);
    if (auto xml = tree.createXml())
        copyXmlToBinary (*xml, dest);
}

void TideShapeProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes); xml != nullptr && xml->hasTagName (state.state.getType()))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        currentProgram = juce::jlimit (0, getNumPrograms() - 1, (int) tree.getProperty ("program", 0));
        state.replaceState (tree);
    }
}

juce::AudioProcessorEditor* TideShapeProcessor::createEditor() { return new TideShapeEditor (*this); }

} // namespace tide::shape

// JUCE's plug-in wrappers call this to create the processor.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new tide::shape::TideShapeProcessor(); }
