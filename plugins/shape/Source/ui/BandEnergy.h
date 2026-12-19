// What each band is working on, right now: the output filtered to where the band acts, as a
// peak level per display frame. Drives the reactive lighting. UI thread only.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "tide_dsp/EqDesign.h"

#include <array>
#include <cmath>

namespace tide::shape
{
template <int NumBands>
class BandEnergy
{
public:
    /** Points band `b`'s detector at where the band acts: above a low-pass's corner (what it
        removes), below a high-pass's, under a shelf, around a bell. Cheap to call every frame. */
    void setBand (int b, dsp::FilterType type, float hz, double sampleRate)
    {
        auto& d = detectors[(size_t) b];
        if (type == d.type && std::abs (hz - d.hz) < 1.0e-3f && std::abs (sampleRate - d.sampleRate) < 1.0)
            return;
        d.type = type;
        d.hz = hz;
        d.sampleRate = sampleRate;

        constexpr double q = 1.0;
        dsp::AnalogSection s;
        switch (type)
        {
            case dsp::FilterType::lowPass:
            case dsp::FilterType::highShelf: s = { 0.0, 0.0, 1.0, 1.0, 1.0 / q, 1.0 }; break; // high-pass
            case dsp::FilterType::highPass:
            case dsp::FilterType::lowShelf:  s = { 1.0, 0.0, 0.0, 1.0, 1.0 / q, 1.0 }; break; // low-pass
            case dsp::FilterType::bell:
            case dsp::FilterType::notch:
            case dsp::FilterType::bandPass:
            case dsp::FilterType::allPass:   s = { 0.0, 1.0 / q, 0.0, 1.0, 1.0 / q, 1.0 }; break; // band-pass
        }
        d.coeffs = dsp::designBilinear (s, hz, sampleRate);
    }

    void process (const float* samples, int numSamples) noexcept
    {
        for (int i = 0; i < numSamples; ++i)
            fullPeak = std::max (fullPeak, std::abs (samples[i]));
        for (auto& d : detectors)
            for (int i = 0; i < numSamples; ++i)
                d.peak = std::max (d.peak, (float) std::abs (d.state.tick (d.coeffs, samples[i])));
    }

    /** Peak since the last call, then resets. */
    float takePeak (int b) noexcept
    {
        auto& d = detectors[(size_t) b];
        const float p = d.peak;
        d.peak = 0.0f;
        return p;
    }

    /** Broadband peak since the last call, then resets. */
    float takeFullPeak() noexcept
    {
        const float p = fullPeak;
        fullPeak = 0.0f;
        return p;
    }

private:
    float fullPeak = 0.0f;

    struct Detector
    {
        dsp::FilterType type = dsp::FilterType::bell;
        float hz = 0.0f;
        double sampleRate = 0.0;
        dsp::Coeffs coeffs;
        dsp::SectionState state;
        float peak = 0.0f;
    };
    std::array<Detector, NumBands> detectors {};
};
} // namespace tide::shape
