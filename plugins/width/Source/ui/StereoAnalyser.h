// UI-thread analysis of the stereo field. The audio thread only copies frames into a FIFO; the FFT
// runs here. Each bin lands on a grid of frequency (rows) by position (columns): its position
// comes from the balance of its level between left and right. Beside it each cell keeps the
// cross-term of left and right over time: when it stays negative, that content is out of phase
// and the map colours it, since it would cancel in mono. Uncorrelated content (its cross-term
// averages out) is not flagged: it is wide, not inverted.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "../StereoFifo.h"

#include <juce_dsp/juce_dsp.h>

#include <array>

namespace tide::width
{
class StereoAnalyser
{
public:
    static constexpr int kOrder = 12;
    static constexpr int kSize = 1 << kOrder;
    static constexpr int kRows = 96;   // 20 Hz at row 0 .. 20 kHz at the top
    static constexpr int kColumns = 128; // hard left .. hard right
    static constexpr float kMinHz = 20.0f, kMaxHz = 20000.0f;
    static constexpr float kFloorDb = -84.0f, kTopDb = -12.0f; // the brightness scale

    StereoAnalyser();

    /** Drains the FIFO and updates the grid. dt: seconds since the last call. */
    void update (StereoFifo& fifo, double sampleRate, float dt);

    /** 0..1 brightness of a cell, and the part of its energy that is out of phase (0..1). */
    float brightness (int row, int column) const noexcept { return bright[index (row, column)]; }
    float antiPhase (int row, int column) const noexcept { return anti[index (row, column)]; }

    /** Correlation of left and right between two frequencies: 1 = mono, 0 = unrelated, -1 = inverted.
        Returns 1 when there is nothing to measure. */
    float correlation (float loHz, float hiHz) const noexcept;
    /** Whether anything above the floor sits between two frequencies. */
    bool hasSignal (float loHz, float hiHz) const noexcept;

    /** 0..1 loudness of everything at one position, summed over frequency (drives the lights). */
    float columnLevel (int column) const noexcept { return columns[(size_t) column]; }

    static float rowFrequency (float row) noexcept; // row 0..kRows-1, fractional allowed
    static float rowForFrequency (float hz) noexcept;
    /** Column (fractional) for a position -1..1. */
    static float columnForPosition (float pos) noexcept { return (pos * 0.5f + 0.5f) * (float) (kColumns - 1); }

private:
    static constexpr size_t index (int row, int column) noexcept { return (size_t) (row * kColumns + column); }
    void analyse (double sampleRate, float dt);
    void decay (float dt);
    void clearFrame();

    juce::dsp::FFT fft { kOrder };
    std::vector<float> window;
    std::vector<Frame> ring, pulled;
    int writePos = 0;
    std::vector<float> fftL, fftR;

    std::vector<float> heat, heatCross, heatMag, bright, anti; // per cell: power, Re(L R*), |L||R|, display values
    struct RowStats
    {
        float ll = 0.0f, rr = 0.0f, lr = 0.0f;
    };
    std::array<RowStats, kRows> rows {};
    std::array<float, kColumns> columns {};
    std::vector<float> frame, frameCross, frameMag; // this FFT's contribution, before smoothing
    std::array<RowStats, kRows> frameRows {};
    float idleSeconds = 0.0f;
};
} // namespace tide::width
