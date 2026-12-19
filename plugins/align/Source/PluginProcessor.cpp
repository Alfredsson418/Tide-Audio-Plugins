// SPDX-License-Identifier: GPL-3.0-or-later
#include "PluginProcessor.h"
#include "PluginEditor.h"
#include "Presets.h"

namespace tide::align
{
namespace
{
    const juce::Identifier analysisProperty { "analysis" };
}

TideAlignProcessor::TideAlignProcessor()
    : juce::AudioProcessor (BusesProperties()
                                .withInput ("Input", juce::AudioChannelSet::stereo(), true)
                                .withOutput ("Output", juce::AudioChannelSet::stereo(), true)
                                // A second input bus is what makes Logic show its "Side Chain" menu: the key,
                                // the track this one is lined up to.
                                .withInput ("Sidechain", juce::AudioChannelSet::stereo(), true)),
      state (*this, nullptr, "TideAlign", createParameterLayout()),
      params (state)
{
}

TideAlignProcessor::~TideAlignProcessor() { stopTimer(); }

bool TideAlignProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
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

void TideAlignProcessor::prepareToPlay (double sampleRate, int)
{
    {
        const juce::ScopedLock lock (prepareLock);
        engine.setParams (params.read());
        engine.prepare (sampleRate); // the only place the engine allocates
    }
    setLatencySamples (engine.getLatencySamples()); // fixed: 10 ms and the interpolator's half length
    ui.sampleRate.store (sampleRate);
}

void TideAlignProcessor::storeMax (std::atomic<float>& target, float value) noexcept
{
    float prev = target.load (std::memory_order_relaxed);
    while (value > prev && ! target.compare_exchange_weak (prev, value, std::memory_order_relaxed))
    {
    }
}

void TideAlignProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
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

    storeMax (ui.trackPeak, meters.trackPeak);
    storeMax (ui.keyPeak, meters.keyPeak);
    ui.match.store (meters.match, std::memory_order_relaxed);
    ui.matchValid.store (meters.matchValid, std::memory_order_relaxed);
    ui.blocksProcessed.fetch_add (1, std::memory_order_release);
}

void TideAlignProcessor::processBlockBypassed (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;
    auto mainBus = getBusBuffer (buffer, true, 0);
    const int numMain = juce::jmin (mainBus.getNumChannels(), dsp::Engine::kMaxChannels);
    if (numMain > 0)
        engine.processBypassed (mainBus.getArrayOfWritePointers(), numMain, buffer.getNumSamples());
}

//==============================================================================
void TideAlignProcessor::startAnalysis()
{
    if (analysing || ! ui.sideChainAvailable.load()) // nothing to measure against
        return;
    analysing = true;
    analysisPolls = 0;
    pollAnalysis();
    if (analysing)
        startTimer (10);
}

void TideAlignProcessor::pollAnalysis()
{
    if (! analysing)
        return;

    std::vector<float> track, key;
    double sampleRate = 0.0;
    {
        const juce::ScopedLock lock (prepareLock);
        if (! engine.tryFreezeCapture())
        {
            // The audio thread is in the middle of a block; it lets go within one. If it never does,
            // something is badly wrong: give up rather than keep the capture frozen.
            if (++analysisPolls > 200)
            {
                engine.releaseCapture();
                stopTimer();
                analysing = false;
            }
            return;
        }
        engine.copyCapture (track, key);
        engine.releaseCapture();
        sampleRate = engine.getSampleRate();
    }
    stopTimer();
    analysing = false;
    finishAnalysis (dsp::analyse (track, key, sampleRate));
}

void TideAlignProcessor::finishAnalysis (dsp::AlignResult result)
{
    if (result.valid && ! result.outOfRange)
    {
        writeParameter (ids::delay, result.delayMs);
        writeParameter (ids::invert, result.invert ? 1.0f : 0.0f);
    }
    lastResult = std::move (result);
    ++resultSerial;
}

void TideAlignProcessor::writeParameter (const char* id, float plainValue)
{
    if (auto* p = state.getParameter (id))
    {
        p->beginChangeGesture();
        p->setValueNotifyingHost (p->convertTo0to1 (plainValue));
        p->endChangeGesture();
    }
}

// The last result is kept with the session, so the offset curve is still there when it is
// opened again. It is only shown: the sound depends on the parameters alone.
juce::String TideAlignProcessor::encodeResult (const dsp::AlignResult& r)
{
    std::vector<float> values { r.valid ? 1.0f : 0.0f, r.delayMs, r.invert ? 1.0f : 0.0f, r.match,
                                r.outOfRange ? 1.0f : 0.0f, r.seconds };
    values.insert (values.end(), r.curve.begin(), r.curve.end());
    juce::MemoryBlock block (values.data(), values.size() * sizeof (float));
    return block.toBase64Encoding();
}

dsp::AlignResult TideAlignProcessor::decodeResult (const juce::String& text)
{
    dsp::AlignResult r;
    juce::MemoryBlock block;
    if (text.isEmpty() || ! block.fromBase64Encoding (text))
        return r;
    const auto count = block.getSize() / sizeof (float);
    if (count != 6 + (size_t) dsp::kCurvePoints)
        return r;
    std::vector<float> v (count);
    std::memcpy (v.data(), block.getData(), count * sizeof (float));
    r.valid = v[0] > 0.5f;
    r.delayMs = v[1];
    r.invert = v[2] > 0.5f;
    r.match = v[3];
    r.outOfRange = v[4] > 0.5f;
    r.seconds = v[5];
    r.curve.assign (v.begin() + 6, v.end());
    return r;
}

//==============================================================================
int TideAlignProcessor::getNumPrograms() { return (int) getFactoryPresets().size(); }

void TideAlignProcessor::setCurrentProgram (int index)
{
    if (! juce::isPositiveAndBelow (index, getNumPrograms()))
        return;
    currentProgram = index;
    applyFactoryPreset (state, index);
    updateHostDisplay (juce::AudioProcessorListener::ChangeDetails().withProgramChanged (true));
}

const juce::String TideAlignProcessor::getProgramName (int index)
{
    return juce::isPositiveAndBelow (index, getNumPrograms()) ? juce::String (getFactoryPresets()[(size_t) index].name) : juce::String();
}

void TideAlignProcessor::getStateInformation (juce::MemoryBlock& dest)
{
    auto tree = state.copyState();
    tree.setProperty ("program", currentProgram.load(), nullptr);
    tree.setProperty ("pluginVersion", JucePlugin_VersionString, nullptr);
    if (resultSerial > 0)
        tree.setProperty (analysisProperty, encodeResult (lastResult), nullptr);
    if (auto xml = tree.createXml())
        copyXmlToBinary (*xml, dest);
}

void TideAlignProcessor::setStateInformation (const void* data, int sizeInBytes)
{
    if (auto xml = getXmlFromBinary (data, sizeInBytes); xml != nullptr && xml->hasTagName (state.state.getType()))
    {
        auto tree = juce::ValueTree::fromXml (*xml);
        currentProgram = juce::jlimit (0, getNumPrograms() - 1, (int) tree.getProperty ("program", 0));
        if (tree.hasProperty (analysisProperty))
        {
            lastResult = decodeResult (tree.getProperty (analysisProperty).toString());
            ++resultSerial;
            tree.removeProperty (analysisProperty, nullptr);
        }
        state.replaceState (tree);
    }
}

juce::AudioProcessorEditor* TideAlignProcessor::createEditor() { return new TideAlignEditor (*this); }

} // namespace tide::align

// JUCE's plug-in wrappers call this to create the processor.
juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter() { return new tide::align::TideAlignProcessor(); }
