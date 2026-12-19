// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"

namespace tide::haze
{
TideHazeProcessor::TideHazeProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, "TideHaze", createParameterLayout()),
      params (state)
{
}

bool TideHazeProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mainOut = layouts.getMainOutputChannelSet();
    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;
    return layouts.getMainInputChannelSet() == mainOut;
}

void TideHazeProcessor::prepareToPlay (double sampleRate, int)
{
    engine.setParams (params.read());
    engine.prepare (sampleRate); // the only place the engine allocates
    // Fixed for the sample rate: the wow's centre and the oversampling's round trip.
    setLatencySamples (engine.latencySamples());
    ui.sampleRate.store (sampleRate);
}

void TideHazeProcessor::storeMax (std::atomic<float>& target, float value) noexcept
{
    float prev = target.load (std::memory_order_relaxed);
    while (value > prev && ! target.compare_exchange_weak (prev, value, std::memory_order_relaxed))
    {
    }
}

void TideHazeProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer& midi)
{
    juce::ScopedNoDenormals noDenormals;

    const int numSamples = buffer.getNumSamples();
    auto mainBus = getBusBuffer (buffer, true, 0); // in place: input and output share channels
    const int numMain = juce::jmin (mainBus.getNumChannels(), dsp::Engine::kMaxChannels);
    if (numMain == 0 || numSamples == 0)
        return;

    engine.setParams (params.read());

    // Notes fire on the sample they fall on: process up to each, then fire it.
    auto* const* io = mainBus.getArrayOfWritePointers();
    float* at[dsp::Engine::kMaxChannels] {};
    int done = 0;
    auto processUpTo = [&] (int end)
    {
        if (end <= done)
            return;
        for (int ch = 0; ch < numMain; ++ch)
            at[ch] = io[ch] + done;
        engine.process (at, numMain, end - done, this);
        done = end;
    };
    for (const auto metadata : midi)
    {
        processUpTo (juce::jlimit (0, numSamples, metadata.samplePosition));
        handleMidi (metadata.getMessage());
    }
    processUpTo (numSamples);

    float peak = 0.0f;
    for (int ch = 0; ch < numMain; ++ch)
        peak = juce::jmax (peak, mainBus.getMagnitude (ch, 0, numSamples));
    storeMax (ui.outPeak, peak);
    ui.blocksProcessed.fetch_add (1, std::memory_order_release);
}

void TideHazeProcessor::handleMidi (const juce::MidiMessage& m) noexcept
{
    using Trigger = dsp::Engine::Trigger;
    if (m.isAllNotesOff() || m.isAllSoundOff())
    {
        engine.releaseAll();
        return;
    }
    if (! m.isNoteOnOrOff())
        return;
    const int pitchClass = m.getNoteNumber() % 12;
    const bool on = m.isNoteOn(); // a note-on at velocity 0 is a note-off
    if (pitchClass == 0 && on)
        engine.trigger (Trigger::crinkle, m.getFloatVelocity());
    else if (pitchClass == 2 && on)
        engine.trigger (Trigger::click, m.getFloatVelocity());
    else if (pitchClass == 4)
    {
        if (on)
            engine.trigger (Trigger::dropout, m.getFloatVelocity());
        else
            engine.release (Trigger::dropout);
    }
}

void TideHazeProcessor::pushChunk (float pitchCents, float dropoutDb, float peak, int pops) noexcept
{
    if (ui.chunkFifo.getFreeSpace() < 1)
        return; // the editor is closed or behind: it only needs recent chunks
    const auto scope = ui.chunkFifo.write (1);
    ui.chunks[(size_t) scope.startIndex1] = { pitchCents, dropoutDb, peak, pops };
}

int TideHazeProcessor::UiFeed::pullChunks (Chunk* into, int max) noexcept
{
    const auto scope = chunkFifo.read (juce::jmin (max, chunkFifo.getNumReady()));
    int n = 0;
    for (int i = 0; i < scope.blockSize1; ++i)
        into[n++] = chunks[(size_t) (scope.startIndex1 + i)];
    for (int i = 0; i < scope.blockSize2; ++i)
        into[n++] = chunks[(size_t) (scope.startIndex2 + i)];
    return n;
}

//==============================================================================
int TideHazeProcessor::getNumPrograms() { return (int) getFactoryPresets().size(); }

void TideHazeProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, getNumPrograms()))
        return;
    currentProgram = index;
    applyFactoryPreset (state, index);
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withProgramChanged (true));
}

const juce::String TideHazeProcessor::getProgramName (int index)
{
    return juce::isPositiveAndBelow (index, getNumPrograms()) ? juce::String (getFactoryPresets()[(size_t) index].name) : juce::String();
}

void TideHazeProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto tree = state.copyState();
    tree.setProperty ("program", currentProgram.load(), nullptr);
    tree.setProperty ("pluginVersion", JucePlugin_VersionString, nullptr);
    if (auto xml = tree.createXml())
        copyXmlToBinary (*xml, dest);
}

void TideHazeProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes); xml != nullptr && xml->hasTagName (state.state.getType()))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        currentProgram = juce::jlimit (0, getNumPrograms() - 1, (int) tree.getProperty ("program", 0));
        state.replaceState (tree);
    }
}

juce::AudioProcessorEditor* TideHazeProcessor::createEditor() { return new TideHazeEditor (*this); }

} // namespace tide::haze

// JUCE's plug-in wrappers call this to create the processor.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new tide::haze::TideHazeProcessor(); }
