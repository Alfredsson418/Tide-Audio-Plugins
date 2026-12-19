// Live spectrum with the compressed band shaded; drag the edges to set it, drag inside to move it.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

namespace tide::press
{
class SpectrumView : public juce::Component,
                     public juce::SettableTooltipClient
{
public:
    explicit SpectrumView (juce::AudioProcessorValueTreeState& state);

    /** Called once per frame with the analyser curves (dB at SpectrumAnalyser points) and the current gain reduction. */
    void setFrame (const std::vector<float>& outputLevels, const std::vector<float>& sidechainLevels,
                   const std::vector<float>& sidechainUnfilteredLevels, float gainReductionDb, bool showSidechain);

    /** The part of the view not covered by glass, in local coordinates. The live spectrum, labels and
        interaction stay inside it; only the background and band shading run on underneath the glass. */
    void setClearArea (juce::Rectangle<float> area);

    /** Where the gain-reduction needle behind the spectrum points, in dB; drawn at the next setFrame. */
    void setNeedle (float gainReductionDb) noexcept { needleDb = gainReductionDb; }

    /** Changes whenever what lies under the glass changes (size, clear area, band settings). */
    juce::String staticKey() const;

    /** The x position (local) of a frequency on the spectrum's axis. */
    float xForFreq (float hz) const noexcept;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;

private:
    enum class Target { none, low, high, band, hpf, lpf };

    struct Edge
    {
        juce::RangedAudioParameter& on;
        juce::RangedAudioParameter& freq;
        juce::RangedAudioParameter& slope;
        juce::ParameterAttachment freqAttachment;

        Edge (juce::AudioProcessorValueTreeState&, const char* onId, const char* freqId, const char* slopeId);
        bool isOn() const { return on.getValue() >= 0.5f; }
        float hz() const { return freq.convertFrom0to1 (freq.getValue()); }
        int slopeIndex() const { return juce::roundToInt (slope.convertFrom0to1 (slope.getValue())); }
    };

    float freqForX (float x) const noexcept;
    float yForLevel (float db) const noexcept;
    float bandWeight (float hz) const noexcept; // 0..1: how much of the signal at hz is in the band
    Target targetAt (juce::Point<float>) const;
    void toggle (juce::RangedAudioParameter&);

    void drawStaticLayer (juce::Graphics&);
    void paintBackground (juce::Graphics&);
    void paintGrid (juce::Graphics&);
    void paintBandShading (juce::Graphics&);
    void paintNeedleScale (juce::Graphics&);
    void paintNeedle (juce::Graphics&);
    juce::Point<float> needlePivot() const noexcept;
    float needleRadius() const noexcept;
    void paintSpectrum (juce::Graphics&, const std::vector<float>& levels, juce::Colour, bool filled);
    void paintBand (juce::Graphics&);
    void paintSidechainFilters (juce::Graphics&);
    /** 0..1: how much of the key at hz the detector hears through the side-chain filters. */
    float keyFilterWeight (float hz) const noexcept;
    juce::Rectangle<float> filterPill (bool highPass) const;

    Edge low, high;
    juce::RangedAudioParameter &makeup, &mix, &scHpfOn, &scHpfFreq, &scLpfOn, &scLpfFreq;
    juce::ParameterAttachment hpfAttachment, lpfAttachment; // carry the filter pills' drag gestures

    std::vector<float> output, sidechain, sidechainUnfiltered;
    float gainReduction = 0.0f, needleDb = 0.0f;
    bool sidechainVisible = false;

    juce::Rectangle<float> clear, plot;
    float levelBottom = 0.0f; // y of kBottomDb: the bottom of the plot

    struct StaticLayer
    {
        juce::Image image;
        juce::String key;
        float scale = 0.0f;
    };
    StaticLayer staticLayers[2]; // screen scale and backdrop-capture scale
    int nextStaticLayer = 0;
    Target hover = Target::none, dragging = Target::none;
    float dragStartLow = 0.0f, dragStartHigh = 0.0f, dragStartX = 0.0f, dragStartFilter = 0.0f;
};
} // namespace tide::press
