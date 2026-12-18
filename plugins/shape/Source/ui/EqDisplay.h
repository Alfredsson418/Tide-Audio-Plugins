// The EQ display: live pre/post spectrum, each band's curve in its colour, the summed curve, and a
// node per band. Drag a node to set frequency and gain, scroll for Q. A dynamic band also shows
// where its gain is right now, and the furthest its range lets it go.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../dsp/Engine.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <tide_style/tide_style.h>

namespace tide::shape
{
class EqDisplay : public juce::Component,
                  public juce::SettableTooltipClient
{
public:
    enum class Analyzer { prePost, post, off };

    explicit EqDisplay (juce::AudioProcessorValueTreeState& state);

    /** Called once per frame with the analyser curves (dB at SpectrumAnalyser points). */
    void setFrame (const std::vector<float>& preLevels, const std::vector<float>& postLevels, double sampleRate, Analyzer);

    /** How much is going on around each band's frequency right now, 0..1. Makes the nodes and
        curve fills pulse with the music. Set once per frame; used at the next paint. */
    void setBandEnergy (const std::array<float, dsp::kNumBands>& energy) { bandEnergy = energy; }

    /** How far each dynamic band's gain has moved, in dB. Set once per frame. */
    void setDynamics (const std::array<float, dsp::kNumBands>& movesDb) { dynamicDb = movesDb; }

    /** Output level, 0..1: the summed curve glows with it. */
    void setOutputEnergy (float energy) { outputEnergy = energy; }

    /** The part of the view not covered by glass, in local coordinates. Everything live stays inside it. */
    void setClearArea (juce::Rectangle<float> area);

    /** Changes whenever what lies under the glass changes. */
    juce::String staticKey() const;

    float xForFreq (float hz) const noexcept;

    /** Display range of the EQ scale: 0 = ±6 dB, 1 = ±12 dB, 2 = ±24 dB. Click the dB scale to cycle. */
    juce::Value range;

    int getSelectedBand() const noexcept { return selected; }
    void setSelectedBand (int band);
    std::function<void (int)> onSelectionChange;

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseMove (const juce::MouseEvent&) override;
    void mouseExit (const juce::MouseEvent&) override;
    void mouseDown (const juce::MouseEvent&) override;
    void mouseDrag (const juce::MouseEvent&) override;
    void mouseUp (const juce::MouseEvent&) override;
    void mouseDoubleClick (const juce::MouseEvent&) override;
    void mouseWheelMove (const juce::MouseEvent&, const juce::MouseWheelDetails&) override;

private:
    struct Band
    {
        juce::RangedAudioParameter *on, *type, *freq, *gain, *q, *slope, *placement, *dynamic, *range;
        std::unique_ptr<juce::ParameterAttachment> freqAttachment, gainAttachment, qAttachment;

        static float plain (const juce::RangedAudioParameter* p) { return p->convertFrom0to1 (p->getValue()); }
        bool isOn() const { return on->getValue() >= 0.5f; }
        dsp::FilterType filterType() const { return (dsp::FilterType) juce::roundToInt (plain (type)); }
        float hz() const { return plain (freq); }
        float db() const { return plain (gain); }
        float qValue() const { return plain (q); }
        int slopeIndex() const { return juce::roundToInt (plain (slope)); }
        int placementIndex() const { return juce::roundToInt (plain (placement)); }
        bool isDynamic (dsp::PhaseMode mode) const
        {
            return dynamic->getValue() >= 0.5f && dsp::typeUsesGain (filterType()) && mode != dsp::PhaseMode::linear;
        }
        float rangeDb() const { return plain (range); }
    };

    float freqForX (float x) const noexcept;
    float yForDb (float db) const noexcept;
    float dbForY (float y) const noexcept;
    float yForSpectrum (float db) const noexcept;
    float rangeDb() const noexcept;
    juce::Point<float> nodePosition (int band) const;
    int nodeAt (juce::Point<float>) const;
    void updateCurves();
    void updateLiveCurves (bool staticChanged);
    void computeCurve (const Band&, float gainDb, std::vector<float>& out) const;
    dsp::PhaseMode phaseMode() const;
    juce::String curveKey() const;
    void toggle (int band);
    void addBandAt (juce::Point<float>);
    void showBandMenu (int band);
    void select (int band);

    void drawStaticLayer (juce::Graphics&);
    void paintBackground (juce::Graphics&);
    void paintGrid (juce::Graphics&);
    void paintSpectrum (juce::Graphics&, const std::vector<float>& levels, bool filled);
    void paintCurves (juce::Graphics&);
    void paintNodes (juce::Graphics&);
    void paintReadout (juce::Graphics&, int band);

    std::array<Band, dsp::kNumBands> bands;
    juce::RangedAudioParameter &phase, &channels;

    std::vector<float> pre, post;
    Analyzer analyzer = Analyzer::prePost;
    double sampleRate = 48000.0;

    juce::Rectangle<float> clear, plot;

    // Response curves, recomputed only when a setting changes.
    std::vector<float> curveFreqs;
    std::array<std::vector<float>, dsp::kNumBands> bandCurves;
    std::vector<float> sumFirst, sumSecond;
    bool sumsDiffer = false;

    // Dynamic bands: the curve at the gain they have now, the curve at the end of their range, and
    // the sums with the live curves in them.
    std::array<float, dsp::kNumBands> dynamicDb {}, liveCurveDb {};
    std::array<bool, dsp::kNumBands> live {};
    std::array<std::vector<float>, dsp::kNumBands> liveCurves, rangeCurves;
    std::vector<float> liveSumFirst, liveSumSecond;
    juce::String cachedCurveKey;

    struct StaticLayer
    {
        juce::Image image;
        juce::String key;
        float scale = 0.0f;
    };
    StaticLayer staticLayers[2]; // screen scale and backdrop-capture scale
    int nextStaticLayer = 0;

    std::array<float, dsp::kNumBands> bandEnergy {};
    float outputEnergy = 0.0f;
    int hover = -1, dragging = -1, selected = -1;
    bool dragTurnedOn = false;
    juce::Point<float> dragOffset, dragAnchor, dragAnchorNode;
};
} // namespace tide::shape
