// Tide Digital — what digital media and coding do to a sound, by type: a lossy codec (an MDCT, a
// hearing model that decides what can be thrown away, a bit budget, and the faults of a stream),
// an old sampler (few bits, a low rate, the aliasing left in), or a glitching player (a skipping
// CD, buffer stutters, dropped packets). Header-only, no JUCE, so tests/DspTests.cpp can run it on
// its own.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "tide_dsp/Constants.h"
#include "tide_dsp/Fft.h"
#include "tide_dsp/Filters.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace tide::dsp
{
/** The frame choices, in the parameter's order. Hops are powers of two near these lengths, so
    the frame sizes of a codec (128 to 1024 samples at 44.1 and 48 kHz) and the pre-echo they give
    stay the same at every sample rate. */
inline constexpr int kNumFrames = 4;
inline constexpr double kHopMs[kNumFrames] = { 2.667, 5.333, 10.667, 21.333 };
inline constexpr float kMinBitrate = 6.0f, kMaxBitrate = 320.0f;
inline constexpr float kMaxLowCutHz = 500.0f;
inline constexpr float kLowCutOffHz = 5.0f; // "off" runs the filter here, far below anything heard

/** The types, in the parameter's order. Codec is what Digital always was. */
enum class Type { codec, sampler, glitch };
inline constexpr int kNumTypes = 3;
inline constexpr float kMinBits = 4.0f, kMaxBits = 16.0f;
inline constexpr float kMinRateHz = 2000.0f, kMaxRateHz = 48000.0f;
inline constexpr float kMaxDriveDb = 24.0f;
inline constexpr float kMinGlitchMs = 10.0f, kMaxGlitchMs = 250.0f;
inline constexpr int kMaxSkipSlices = 3; // a skip jumps back up to this many slices

inline int hopFor (int frame, double sampleRate) noexcept
{
    const double samples = kHopMs[std::clamp (frame, 0, kNumFrames - 1)] * 0.001 * sampleRate;
    return 1 << std::clamp ((int) std::lround (std::log2 (std::max (samples, 1.0))), 5, 14);
}

/** Where an encoder puts its lowpass for a bitrate: what it can afford to code. A table like the
    ones in real encoders, interpolated over log bitrate. */
inline float lowpassFor (float kbps) noexcept
{
    static constexpr float rate[] = { 6, 8, 16, 24, 32, 48, 64, 96, 128, 192, 256, 320 };
    static constexpr float hz[] = { 2600, 3000, 4500, 6000, 8000, 11000, 13000, 15500, 17000, 19000, 20000, 20500 };
    constexpr int n = (int) std::size (rate);
    kbps = std::clamp (kbps, rate[0], rate[n - 1]);
    int i = 0;
    while (i < n - 2 && kbps > rate[i + 1])
        ++i;
    const float t = std::log (kbps / rate[i]) / std::log (rate[i + 1] / rate[i]);
    return hz[i] * std::pow (hz[i + 1] / hz[i], t);
}

/** Threshold of hearing in quiet (Terhardt), dB SPL. */
inline float hearingThresholdDb (float hz) noexcept
{
    const float f = std::clamp (hz, 20.0f, 20000.0f) * 0.001f;
    return 3.64f * std::pow (f, -0.8f) - 6.5f * std::exp (-0.6f * (f - 3.3f) * (f - 3.3f)) + 1.0e-3f * f * f * f * f;
}

inline float bark (float hz) noexcept
{
    return 13.0f * std::atan (0.00076f * hz) + 3.5f * std::atan ((hz / 7500.0f) * (hz / 7500.0f));
}

struct EngineParams
{
    float bitrate = 64.0f;  // kbps, for every channel together
    int frame = 3;          // index into kHopMs
    float swirl = 0.0f;     // 0..1: more of the quiet detail thrown away, and bands that come and go
    float collapse = 0.0f;  // 0..1: how much of the side is dropped, from the top down
    float loss = 0.0f;      // 0..1: share of frames lost
    float mix = 1.0f;
    bool listenLost = false; // hear what is thrown away
    float lowCutHz = 0.0f;   // highpass before the codec, as a phone line's; below 1 Hz is off

    Type type = Type::codec;
    // Sampler
    float bits = 12.0f;       // kMinBits..kMaxBits, fractions allowed so automation is smooth
    float rateHz = 26000.0f;  // the sampler's own rate
    float aliasing = 0.6f;    // 0..1: how much of the anti-alias and reconstruction filters is left out
    float drive = 0.2f;       // 0..1: how hard the converter is hit
    // Glitch (packet loss is `loss`)
    float glitchMs = 60.0f;   // the length of a slice: each slice plays, skips, stutters or drops
    float skips = 0.3f;       // 0..1: how often a slice jumps back, as a CD skips
    float stutter = 0.2f;     // 0..1: how often a slice loops a short grain, as a starved buffer does
};

/** A frame's spectrum for the display: what went in and what came out, by display band. */
inline constexpr int kDisplayBands = 64;
inline constexpr float kDisplayLowHz = 30.0f, kDisplayHighHz = 20000.0f;

struct FrameView
{
    std::array<float, kDisplayBands> inDb {}, outDb {};
    float cutoffHz = 0.0f;  // the codec's lowpass, or the sampler's Nyquist; 0 for none
    float keptShare = 1.0f; // share of the energy that came through
    bool lost = false;
};

struct FrameSink
{
    virtual ~FrameSink() = default;
    virtual void pushFrame (const FrameView& frame) noexcept = 0;
};

//==============================================================================
/** MDCT of 2N windowed samples to N coefficients and back, with the sine window. Scaled so the
    transform is orthogonal: overlap-adding the inverses gives the input back exactly, and the
    coefficients' energy is the signal's. */
class Mdct
{
public:
    void prepare (int hop)
    {
        n = hop;
        const int h = n / 2;
        fft.prepare (h);
        window.resize ((size_t) (2 * n));
        for (int i = 0; i < 2 * n; ++i)
            window[(size_t) i] = (float) std::sin (kPi * (i + 0.5) / (2.0 * n));
        pre.resize ((size_t) h);
        post.resize ((size_t) h);
        for (int j = 0; j < h; ++j)
        {
            pre[(size_t) j] = std::polar (1.0, -kPi * (j + 0.25) / n);
            post[(size_t) j] = std::polar (1.0, -kPi * j / n);
        }
        scratch.resize ((size_t) h);
        folded.resize ((size_t) n);
        scale = (float) std::sqrt (2.0 / n);
    }

    int size() const noexcept { return n; }

    /** in: 2N samples (unwindowed). out: N coefficients. */
    void forward (const float* in, float* out) noexcept
    {
        const int h = n / 2;
        auto z = [&] (int i) { return in[i] * window[(size_t) i]; };
        for (int i = 0; i < h; ++i)
        {
            folded[(size_t) i] = -z (n + h - 1 - i) - z (n + h + i);
            folded[(size_t) (h + i)] = z (i) - z (n - 1 - i);
        }
        dct4 (folded.data(), out);
        for (int k = 0; k < n; ++k)
            out[k] *= scale;
    }

    /** in: N coefficients. out: 2N windowed samples, to overlap-add. */
    void inverse (const float* in, float* out) noexcept
    {
        const int h = n / 2;
        dct4 (in, folded.data());
        for (int i = 0; i < h; ++i)
        {
            const float a = folded[(size_t) i], b = folded[(size_t) (h + i)];
            out[n + h - 1 - i] = -a;
            out[n + h + i] = -a;
            out[i] = b;
            out[n - 1 - i] = -b;
        }
        for (int i = 0; i < 2 * n; ++i)
            out[i] *= window[(size_t) i] * scale;
    }

private:
    // DCT-IV of N values through an N/2-point complex FFT.
    void dct4 (const float* u, float* x) noexcept
    {
        const int h = n / 2;
        for (int j = 0; j < h; ++j)
        {
            const auto c = std::complex<double> (u[2 * j], u[n - 1 - 2 * j]) * pre[(size_t) j];
            scratch[(size_t) j] = Fft::Complex ((float) c.real(), (float) c.imag());
        }
        fft.forward (scratch.data());
        for (int j = 0; j < h; ++j)
        {
            const auto s = scratch[(size_t) j];
            const auto y = std::complex<double> (s.real(), s.imag()) * post[(size_t) j];
            x[2 * j] = (float) y.real();
            x[n - 1 - 2 * j] = (float) -y.imag();
        }
    }

    int n = 0;
    float scale = 1.0f;
    Fft fft;
    std::vector<float> window, folded;
    std::vector<std::complex<double>> pre, post;
    std::vector<Fft::Complex> scratch;
};

//==============================================================================
/** Small, fast and the same on every machine, so a render sounds the same each time. */
struct Random
{
    uint32_t state = 0x9e3779b9u;
    void seed (uint32_t s) noexcept { state = s != 0 ? s : 0x9e3779b9u; }
    float next() noexcept // 0..1
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (float) (state >> 8) * (1.0f / 16777216.0f);
    }
};

//==============================================================================
/** Encodes and decodes one frame of coefficients, for one or two lanes (mid and side) that share
    a bit budget, as joint stereo does. */
class Codec
{
public:
    static constexpr int kMaxLanes = 2;
    static constexpr float kHeaderBits = 24.0f, kBandBits = 5.0f;
    static constexpr float kFullScaleSpl = 96.0f; // a full-scale sine is taken as 96 dB SPL
    static constexpr float kMaskOffsetDb = -12.0f;
    static constexpr float kSpreadUpDb = 10.0f, kSpreadDownDb = 25.0f; // per Bark

    void prepare (int hop, double sampleRate)
    {
        n = hop;
        sr = sampleRate;
        // Bands of about one Bark, but at least two bins: the scale-factor bands of a codec.
        bandStart.clear();
        const float binHz = (float) (sampleRate / (2.0 * n));
        float lastBark = -1.0f;
        for (int k = 0; k < n; ++k)
        {
            const float z = bark (((float) k + 0.5f) * binHz);
            if (bandStart.empty() || (z - lastBark >= 1.0f && k - bandStart.back() >= 2))
            {
                bandStart.push_back (k);
                lastBark = z;
            }
        }
        bandStart.push_back (n);
        bands = (int) bandStart.size() - 1;
        bandBark.resize ((size_t) bands);
        bandHz.resize ((size_t) bands);
        athEnergy.resize ((size_t) bands);
        for (int b = 0; b < bands; ++b)
        {
            const float hz = 0.5f * (float) (bandStart[(size_t) b] + bandStart[(size_t) b + 1]) * binHz;
            bandHz[(size_t) b] = hz;
            bandBark[(size_t) b] = bark (hz);
            // A sine at the threshold puts N a^2 / 2 into its bin.
            const float a2 = std::pow (10.0f, (hearingThresholdDb (hz) - kFullScaleSpl) / 10.0f);
            athEnergy[(size_t) b] = 0.5f * (float) n * a2;
        }
        spread.resize ((size_t) (bands * bands));
        for (int b = 0; b < bands; ++b)
            for (int j = 0; j < bands; ++j)
            {
                const float dz = bandBark[(size_t) b] - bandBark[(size_t) j]; // > 0: masker below
                const float db = dz >= 0.0f ? -kSpreadUpDb * dz : kSpreadDownDb * dz;
                spread[(size_t) (b * bands + j)] = std::pow (10.0f, db / 10.0f);
            }
        for (auto& l : lanes)
        {
            l.energy.assign ((size_t) bands, 0.0f);
            l.previous.assign ((size_t) n, 0.0f);
            l.logEnergy.assign ((size_t) n, 0.0f);
        }
        logMask.assign ((size_t) bands, 0.0f);
        mask.assign ((size_t) bands, 0.0f);
        lossAnchor = 0;
        reset();
    }

    void reset() noexcept
    {
        random.seed (0x2545f491u);
        inBurst = false;
        repeats = 0;
        for (auto& l : lanes)
            std::fill (l.previous.begin(), l.previous.end(), 0.0f);
    }

    int bandCount() const noexcept { return bands; }
    float lastCutoffHz() const noexcept { return cutoffHz; }
    bool lastFrameLost() const noexcept { return frameLost; }

    /** Bits the frame may spend: the bitrate over one hop. */
    float budgetBits (float kbps) const noexcept { return kbps * 1000.0f * (float) n / (float) sr; }

    /** Bits the last frame spent, by the same estimate the allocation used. */
    float lastBits() const noexcept { return spentBits; }

    /** Codes coefficients in place. */
    void process (float* const* coeffs, int numLanes, const EngineParams& p) noexcept
    {
        numLanes = std::clamp (numLanes, 1, kMaxLanes);

        // What the encoder can afford: a lowpass that follows the bitrate.
        cutoffHz = std::min (lowpassFor (p.bitrate), 0.49f * (float) sr);
        const float binHz = (float) (sr / (2.0 * n));
        const int cutBin = std::clamp ((int) std::ceil (cutoffHz / binHz), 1, n);
        for (int l = 0; l < numLanes; ++l)
            std::fill (coeffs[l] + cutBin, coeffs[l] + n, 0.0f);

        // Joint stereo: the side goes first, from the top down, as intensity stereo drops it.
        if (numLanes > 1 && p.collapse > 0.0f)
        {
            const float sideHz = p.collapse >= 1.0f ? 0.0f : 20000.0f * std::pow (100.0f / 20000.0f, p.collapse);
            const int sideBin = std::clamp ((int) std::ceil (sideHz / binHz), 0, n);
            std::fill (coeffs[1] + sideBin, coeffs[1] + n, 0.0f);
        }

        // Energy per band and lane (mean per bin), and the mask from the two together: noise in
        // the side shows up in the left and right as much as noise in the mid.
        for (int l = 0; l < numLanes; ++l)
            for (int b = 0; b < bands; ++b)
            {
                float e = 0.0f;
                for (int k = bandStart[(size_t) b]; k < bandStart[(size_t) b + 1]; ++k)
                    e += coeffs[l][k] * coeffs[l][k];
                lanes[(size_t) l].energy[(size_t) b] = e / (float) (bandStart[(size_t) b + 1] - bandStart[(size_t) b]);
            }
        const float offset = std::pow (10.0f, kMaskOffsetDb / 10.0f);
        for (int b = 0; b < bands; ++b)
        {
            float m = 0.0f;
            for (int j = 0; j < bands; ++j)
            {
                float e = lanes[0].energy[(size_t) j];
                if (numLanes > 1)
                    e += lanes[1].energy[(size_t) j];
                m += e * spread[(size_t) (b * bands + j)];
            }
            mask[(size_t) b] = std::max (m * offset, athEnergy[(size_t) b]);
            logMask[(size_t) b] = std::log2 (mask[(size_t) b]);
        }
        for (int l = 0; l < numLanes; ++l)
            for (int k = 0; k < cutBin; ++k)
                lanes[(size_t) l].logEnergy[(size_t) k] = std::log2 (coeffs[l][k] * coeffs[l][k] + 1.0e-30f);

        // Find how far over the mask the noise must go to fit the budget: more noise, fewer bits.
        const float budget = budgetBits (p.bitrate);
        float lo = -40.0f, hi = 60.0f; // dB of noise over the mask
        if (bitsFor (lo, numLanes, cutBin) <= budget)
            hi = lo;
        else
            for (int it = 0; it < 24; ++it)
            {
                const float mid = 0.5f * (lo + hi);
                (bitsFor (mid, numLanes, cutBin) > budget ? lo : hi) = mid;
            }
        const float noiseGain = std::pow (10.0f, hi / 10.0f);
        spentBits = bitsFor (hi, numLanes, cutBin);

        // Quantise like AAC (companded by 3/4, rounded with a dead zone) at the step that gives
        // each band its noise. Swirl widens the dead zone and lets coded bands drop out at random.
        const float rounding = 0.4054f - 0.38f * p.swirl;
        for (int l = 0; l < numLanes; ++l)
        {
            auto& lane = lanes[(size_t) l];
            for (int b = 0; b < bands; ++b)
            {
                const int k0 = bandStart[(size_t) b], k1 = bandStart[(size_t) b + 1];
                const float e = lane.energy[(size_t) b];
                const float noise = mask[(size_t) b] * noiseGain;
                const bool drop = p.swirl > 0.0f && bandHz[(size_t) b] > 2000.0f && random.next() < 0.3f * p.swirl;
                if (e <= noise || k0 >= cutBin || drop)
                {
                    std::fill (coeffs[l] + k0, coeffs[l] + k1, 0.0f);
                    continue;
                }
                // The step is set where the band's typical coefficient sits.
                const float step = std::sqrt (12.0f * noise);
                const float rms = std::sqrt (e);
                const float s = std::pow (0.75f * step / std::pow (rms, 0.25f), 4.0f / 3.0f);
                for (int k = k0; k < k1; ++k)
                {
                    const float c = coeffs[l][k];
                    const float q = std::floor (std::pow (std::abs (c) / s, 0.75f) + rounding);
                    coeffs[l][k] = q <= 0.0f ? 0.0f : std::copysign (std::pow (q, 4.0f / 3.0f) * s, c);
                }
            }
        }

        // A stream that drops packets, in bursts: the decoder repeats the last frame it has (its
        // aliasing no longer cancels, which gives the metallic stutter), then gives up.
        frameLost = false;
        if (p.loss > 0.0f)
        {
            const float stay = 0.5f;
            const float enter = std::min (1.0f, p.loss * (1.0f - stay) / std::max (1.0e-3f, 1.0f - p.loss));
            inBurst = random.next() < (inBurst ? stay : enter);
            frameLost = inBurst;
        }
        else
            inBurst = false;
        for (int l = 0; l < numLanes; ++l)
        {
            auto& prev = lanes[(size_t) l].previous;
            if (frameLost)
            {
                const float g = repeats < kMaxRepeats ? 1.0f : 0.0f;
                for (int k = 0; k < n; ++k)
                    coeffs[l][k] = prev[(size_t) k] * g;
            }
            else
                std::copy (coeffs[l], coeffs[l] + n, prev.begin());
        }
        repeats = frameLost ? repeats + 1 : 0;
    }

private:
    static constexpr int kMaxRepeats = 3;

    // The perceptual entropy of the frame at a noise level: what each coefficient above the
    // noise costs to code, plus a scale factor for each band that is coded at all. An entropy
    // coder spends close to this; charging the band's mean to every bin would overcharge tonal
    // bands, whose energy sits in a few bins.
    float bitsFor (float noiseDb, int numLanes, int cutBin) const noexcept
    {
        const float logGain = noiseDb * (3.3219281f / 10.0f); // log2 (10^(dB/10))
        float bits = kHeaderBits * (float) numLanes;
        for (int l = 0; l < numLanes; ++l)
        {
            const auto& lane = lanes[(size_t) l];
            for (int b = 0; b < bands; ++b)
            {
                const int k0 = bandStart[(size_t) b];
                if (k0 >= cutBin)
                    break;
                const float floorLog = logMask[(size_t) b] + logGain;
                if (lane.energy[(size_t) b] <= std::exp2 (floorLog))
                    continue;
                float band = kBandBits;
                for (int k = k0, k1 = std::min (bandStart[(size_t) b + 1], cutBin); k < k1; ++k)
                    band += std::max (0.0f, 0.5f * (lane.logEnergy[(size_t) k] - floorLog));
                bits += band;
            }
        }
        return bits;
    }

    struct Lane
    {
        std::vector<float> energy, previous, logEnergy;
    };

    int n = 0, bands = 0;
    double sr = 48000.0;
    std::vector<int> bandStart;
    std::vector<float> bandBark, bandHz, athEnergy, spread, mask, logMask;
    std::array<Lane, kMaxLanes> lanes;
    Random random;
    bool inBurst = false, frameLost = false;
    int repeats = 0, lossAnchor = 0;
    float cutoffHz = 20000.0f, spentBits = 0.0f;
};

//==============================================================================
/** An old sampler: the converter driven into its ceiling, a sample-and-hold at its own rate, and
    few bits, with the filters that should hide the aliasing only partly there. Per sample, both
    channels. */
class Sampler
{
public:
    static constexpr double kGlideMs = 30.0;
    static constexpr int kFilterUpdate = 32;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        glide = (float) std::exp (-1.0 / (kGlideMs * 0.001 * sr));
        filterGlide = (float) std::exp (-(double) kFilterUpdate / (kGlideMs * 0.001 * sr));
    }

    void reset (const EngineParams& p) noexcept
    {
        for (auto& c : ch)
            c = {};
        logRate = std::log (rateTarget (p));
        bits = p.bits;
        aliasing = p.aliasing;
        drive = p.drive;
        phase = 1.0f;
        sinceFilter = 0;
        setFilters();
    }

    float rateHz() const noexcept { return std::exp (logRate); }

    void process (float& l, float& r, bool stereo, const EngineParams& p) noexcept
    {
        bits = p.bits + (bits - p.bits) * glide;
        aliasing = p.aliasing + (aliasing - p.aliasing) * glide;
        drive = p.drive + (drive - p.drive) * glide;
        if (sinceFilter-- <= 0)
        {
            const float target = std::log (rateTarget (p));
            logRate = target + (logRate - target) * filterGlide;
            setFilters();
            sinceFilter = kFilterUpdate - 1;
        }
        const float gain = std::pow (10.0f, kMaxDriveDb * drive / 20.0f);
        const float makeup = 1.0f / std::sqrt (gain);
        const float steps = std::exp2 (std::clamp (bits, kMinBits, kMaxBits) - 1.0f);
        const float filtered = 1.0f - std::clamp (aliasing, 0.0f, 1.0f);
        phase += std::min (1.0f, std::exp (logRate) / (float) sr);
        const bool hold = phase >= 1.0f;
        if (hold)
            phase -= 1.0f;
        l = channel (ch[0], l, gain, makeup, steps, filtered, hold);
        r = stereo ? channel (ch[1], r, gain, makeup, steps, filtered, hold) : l;
    }

private:
    struct Channel
    {
        Butterworth4<FilterMode::lowpass> pre, post;
        float held = 0.0f;
    };

    float channel (Channel& c, float x, float gain, float makeup, float steps, float filtered, bool hold) noexcept
    {
        // A converter clips at full scale; the makeup keeps the level roughly where it was.
        const float driven = std::clamp (x * gain, -1.0f, 1.0f);
        const float pre = driven + (c.pre.process (driven) - driven) * filtered;
        if (hold)
            c.held = std::round (pre * steps) / steps;
        const float out = c.held + (c.post.process (c.held) - c.held) * filtered;
        return out * makeup;
    }

    float rateTarget (const EngineParams& p) const noexcept { return std::clamp (p.rateHz, kMinRateHz, kMaxRateHz); }

    void setFilters() noexcept
    {
        // Both filters sit just under the sampler's Nyquist, as a sampler's would.
        const float g = prewarp (std::min (0.45 * (double) std::exp (logRate), 0.45 * sr), sr);
        for (auto& c : ch)
        {
            c.pre.setCutoff (g);
            c.post.setCutoff (g);
        }
    }

    double sr = 48000.0;
    std::array<Channel, 2> ch;
    float glide = 0.0f, filterGlide = 0.0f;
    float logRate = 0.0f, bits = 12.0f, aliasing = 0.0f, drive = 0.0f, phase = 1.0f;
    int sinceFilter = 0;
};

//==============================================================================
/** A player that glitches: the audio is cut into slices, and each slice plays on, jumps back (a
    skipping CD), loops a short grain (a starved buffer) or drops out (a lost packet). Every jump
    crossfades over a couple of milliseconds, so it stutters without clicking. With nothing
    switched on it passes the input through, to the sample. */
class Glitch
{
public:
    static constexpr double kFadeMs = 2.0;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        int size = 1;
        const double longest = (kMaxSkipSlices + 1) * kMaxGlitchMs * 0.001 * sr;
        while (size < (int) longest + 1)
            size <<= 1;
        for (auto& b : buffer)
            b.assign ((size_t) size, 0.0f);
        mask = size - 1;
        fadeLen = std::max (1, (int) std::lround (kFadeMs * 0.001 * sr));
        reset();
    }

    void reset() noexcept
    {
        for (auto& b : buffer)
            std::fill (b.begin(), b.end(), 0.0f);
        random.seed (0x5bd1e995u);
        write = read = previous = 0;
        sliceLeft = 0;
        fadeLeft = 0;
        mode = Mode::play;
        stutterSlices = 0;
        gain = 1.0f;
    }

    /** Returns true at the start of each slice that glitches. */
    bool process (float& l, float& r, bool stereo, const EngineParams& p) noexcept
    {
        buffer[0][(size_t) write] = l;
        buffer[1][(size_t) write] = stereo ? r : l;
        bool event = false;
        if (sliceLeft <= 0)
            event = startSlice (p);
        --sliceLeft;

        if (mode == Mode::stutter && ((read - loopStart) & mask) >= grain)
            jump (loopStart);

        float outL = buffer[0][(size_t) read], outR = buffer[1][(size_t) read];
        if (fadeLeft > 0)
        {
            const float a = (float) fadeLeft / (float) fadeLen;
            outL += (buffer[0][(size_t) previous] - outL) * a;
            outR += (buffer[1][(size_t) previous] - outR) * a;
            previous = (previous + 1) & mask;
            --fadeLeft;
        }
        const float target = mode == Mode::drop ? 0.0f : 1.0f;
        gain = gain < target ? std::min (target, gain + 1.0f / (float) fadeLen) : std::max (target, gain - 1.0f / (float) fadeLen);
        l = outL * gain;
        if (stereo)
            r = outR * gain;
        read = (read + 1) & mask;
        write = (write + 1) & mask;
        return event;
    }

private:
    enum class Mode { play, skip, stutter, drop };

    bool startSlice (const EngineParams& p)
    {
        const int len = std::max (4 * fadeLen, (int) std::lround (std::clamp (p.glitchMs, kMinGlitchMs, kMaxGlitchMs) * 0.001f * (float) sr));
        sliceLeft = len;
        if (stutterSlices > 0 && p.stutter > 0.0f)
        {
            --stutterSlices;
            return true;
        }
        stutterSlices = 0;
        const float pDrop = std::clamp (p.loss, 0.0f, 1.0f);
        const float pSkip = 0.4f * std::clamp (p.skips, 0.0f, 1.0f);
        const float pStutter = 0.4f * std::clamp (p.stutter, 0.0f, 1.0f);
        // Draw only when something can happen, so a glitch with nothing on stays the input.
        const float u = pDrop + pSkip + pStutter > 0.0f ? random.next() : 1.0f;
        if (u < pDrop)
        {
            mode = Mode::drop;
            toNow();
            return true;
        }
        if (u < pDrop + pSkip)
        {
            mode = Mode::skip;
            const int slices = 1 + std::min (kMaxSkipSlices - 1, (int) (random.next() * (float) kMaxSkipSlices));
            jump ((write - slices * len) & mask);
            return true;
        }
        if (u < pDrop + pSkip + pStutter)
        {
            mode = Mode::stutter;
            grain = std::max (4 * fadeLen, len >> (1 + std::min (2, (int) (random.next() * 3.0f))));
            loopStart = (write - grain) & mask;
            stutterSlices = random.next() < 0.5f ? 1 : 0;
            jump (loopStart);
            return true;
        }
        mode = Mode::play;
        toNow();
        return false;
    }

    void toNow() noexcept
    {
        if (read != write)
            jump (write);
    }

    void jump (int to) noexcept
    {
        previous = read;
        read = to;
        fadeLeft = fadeLen;
    }

    double sr = 48000.0;
    std::array<std::vector<float>, 2> buffer;
    int mask = 0, write = 0, read = 0, previous = 0, fadeLen = 1, fadeLeft = 0;
    int sliceLeft = 0, loopStart = 0, grain = 1, stutterSlices = 0;
    Mode mode = Mode::play;
    float gain = 1.0f;
    Random random;
};

//==============================================================================
class Engine
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr double kSwitchFadeMs = 20.0, kMixGlideMs = 20.0, kListenFadeMs = 15.0, kLowCutGlideMs = 30.0;
    static constexpr int kLowCutUpdate = 32; // samples between cutoff updates: tan() is too dear per sample
    // The sampler and glitch chains come after the codec's frames. Their frame is only for the
    // display: they hand the MDCT their output, which it gives back whole.
    static constexpr int kSamplerChain = kNumFrames, kGlitchChain = kNumFrames + 1, kNumChains = kNumFrames + 2;
    static constexpr int kEffectFrame = 2;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        maxHop = hopFor (kNumFrames - 1, sr);
        latency = 2 * maxHop;
        for (int f = 0; f < kNumFrames; ++f)
            chains[(size_t) f].prepare (hopFor (f, sr), sr, latency, Type::codec);
        chains[kSamplerChain].prepare (hopFor (kEffectFrame, sr), sr, latency, Type::sampler);
        chains[kGlitchChain].prepare (hopFor (kEffectFrame, sr), sr, latency, Type::glitch);
        int size = 1;
        while (size < latency + 1)
            size <<= 1;
        for (auto& h : history)
            h.assign ((size_t) size, 0.0f);
        for (auto& h : coded)
            h.assign ((size_t) size, 0.0f);
        historyMask = size - 1;
        lowCutCoeff = (float) std::exp (-(double) kLowCutUpdate / (kLowCutGlideMs * 0.001 * sr));
        switchStep = (float) (1.0 / (kSwitchFadeMs * 0.001 * sr));
        mixCoeff = (float) std::exp (-1.0 / (kMixGlideMs * 0.001 * sr));
        listenStep = (float) (1.0 / (kListenFadeMs * 0.001 * sr));
        // Bins to display bands, per chain.
        for (auto& c : chains)
        {
            const int n = c.mdct.size();
            c.displayBand.resize ((size_t) n);
            for (int k = 0; k < n; ++k)
            {
                const float hz = ((float) k + 0.5f) * (float) (sr / (2.0 * n));
                const float t = std::log (std::max (hz, 1.0f) / kDisplayLowHz) / std::log (kDisplayHighHz / kDisplayLowHz);
                c.displayBand[(size_t) k] = t < 0.0f || t >= 1.0f ? -1 : std::min (kDisplayBands - 1, (int) (t * kDisplayBands));
            }
            // Display bands narrower than a bin (the lows, with short frames) read the bin
            // under their centre, so the display has no gaps.
            for (int b = 0; b < kDisplayBands; ++b)
            {
                const float hz = kDisplayLowHz * std::pow (kDisplayHighHz / kDisplayLowHz, ((float) b + 0.5f) / (float) kDisplayBands);
                const int bin = std::clamp ((int) (hz / (float) (sr / (2.0 * n))), 0, n - 1);
                c.fillBin[(size_t) b] = std::find (c.displayBand.begin(), c.displayBand.end(), b) == c.displayBand.end() ? bin : -1;
            }
        }
        reset();
    }

    void reset() noexcept
    {
        for (auto& h : history)
            std::fill (h.begin(), h.end(), 0.0f);
        for (auto& h : coded)
            std::fill (h.begin(), h.end(), 0.0f);
        writePos = 0;
        for (auto& f : lowCut)
            f.reset();
        lowCutHz = lowCutTarget();
        setLowCut (lowCutHz);
        sinceLowCut = 0;
        lowCutOn = params.lowCutHz >= 1.0f ? 1.0f : 0.0f;
        for (auto& c : chains)
            c.reset (params);
        active = targetChain();
        pending = -1;
        fade = 0.0f;
        mix = params.mix;
        listen = params.listenLost ? 1.0f : 0.0f;
    }

    void setParams (const EngineParams& p) noexcept { params = p; }

    /** Fixed for a sample rate: twice the longest frame's hop, whatever the frame choice. */
    int latencySamples() const noexcept { return latency; }

    int hopSamples (int frame) const noexcept { return chains[(size_t) std::clamp (frame, 0, kNumFrames - 1)].mdct.size(); }

    /** Bits the active chain's last frame spent, and its budget: for tests. */
    float lastFrameBits() const noexcept { return chains[(size_t) active].codec.lastBits(); }
    float frameBudget() const noexcept { return chains[(size_t) active].codec.budgetBits (params.bitrate); }

    void process (float* const* channels, int numChannels, int numSamples, FrameSink* sink = nullptr) noexcept
    {
        numChannels = std::clamp (numChannels, 1, kMaxChannels);
        const bool stereo = numChannels > 1;
        const int target = targetChain();
        if (target != active && target != pending)
        {
            // The new frame size, or type, runs unheard until its buffers hold real audio, then
            // crossfades in.
            pending = target;
            chains[(size_t) pending].reset (params);
            fade = 0.0f;
        }
        else if (target == active && pending >= 0)
        {
            pending = -1; // switched back before the fade began: keep what is playing
            fade = 0.0f;
        }

        const float listenTarget = params.listenLost ? 1.0f : 0.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            const float inL = channels[0][i];
            const float inR = stereo ? channels[1][i] : inL;
            history[0][(size_t) writePos] = inL;
            history[1][(size_t) writePos] = inR;
            // The codec hears the input through the low cut; the dry stays whole.
            if (sinceLowCut-- <= 0)
            {
                lowCutHz = lowCutTarget() + (lowCutHz - lowCutTarget()) * lowCutCoeff;
                setLowCut (lowCutHz);
                sinceLowCut = kLowCutUpdate - 1;
            }
            // Off is the input itself: even a filter far below hearing turns the phase of the
            // bass. The filter keeps running, so turning it on blends in a settled signal.
            const float onTarget = params.lowCutHz >= 1.0f ? 1.0f : 0.0f;
            lowCutOn = lowCutOn < onTarget ? std::min (onTarget, lowCutOn + listenStep) : std::max (onTarget, lowCutOn - listenStep);
            const float hpL = lowCut[0].process (inL);
            coded[0][(size_t) writePos] = inL + (hpL - inL) * lowCutOn;
            if (stereo)
            {
                const float hpR = lowCut[1].process (inR);
                coded[1][(size_t) writePos] = inR + (hpR - inR) * lowCutOn;
            }
            else
                coded[1][(size_t) writePos] = coded[0][(size_t) writePos];

            float wetL = 0.0f, wetR = 0.0f;
            runChain (chains[(size_t) active], stereo, wetL, wetR, sink, pending < 0 || fade < 0.5f);
            if (pending >= 0)
            {
                float newL = 0.0f, newR = 0.0f;
                auto& next = chains[(size_t) pending];
                runChain (next, stereo, newL, newR, sink, fade >= 0.5f);
                if (next.primed())
                {
                    fade = std::min (1.0f, fade + switchStep);
                    wetL += (newL - wetL) * fade;
                    wetR += (newR - wetR) * fade;
                    if (fade >= 1.0f)
                    {
                        active = pending;
                        pending = -1;
                        fade = 0.0f;
                    }
                }
            }

            const int dryPos = (writePos - latency) & historyMask;
            const float dryL = history[0][(size_t) dryPos], dryR = history[1][(size_t) dryPos];
            mix = params.mix + (mix - params.mix) * mixCoeff;
            listen = listen < listenTarget ? std::min (listenTarget, listen + listenStep) : std::max (listenTarget, listen - listenStep);
            // What is thrown away is the wet's difference from the delayed dry.
            const float outL = dryL + (wetL - dryL) * mix, outR = dryR + (wetR - dryR) * mix;
            const float lostL = dryL - wetL, lostR = dryR - wetR;
            channels[0][i] = outL + (lostL - outL) * listen;
            if (stereo)
                channels[1][i] = outR + (lostR - outR) * listen;
            writePos = (writePos + 1) & historyMask;
        }
    }

private:
    struct Lane
    {
        std::vector<float> in, out, coeffs, decoded, frame;
        std::vector<float> clean, cleanCoeffs; // the sampler's and glitch's input, for the display
    };

    struct Chain
    {
        Type type = Type::codec;
        Mdct mdct;
        Codec codec;
        Sampler sampler;
        Glitch glitch;
        bool glitched = false; // a slice glitched during this frame
        std::array<Lane, 2> lanes;
        std::vector<int> displayBand;
        std::array<int, kDisplayBands> fillBin {};
        FrameView view;
        int pad = 0, pos = 0, filled = 0;

        void prepare (int hop, double sampleRate, int totalLatency, Type chainType)
        {
            type = chainType;
            mdct.prepare (hop);
            codec.prepare (hop, sampleRate);
            if (type == Type::sampler)
                sampler.prepare (sampleRate);
            if (type == Type::glitch)
                glitch.prepare (sampleRate);
            pad = totalLatency - 2 * hop;
            for (auto& l : lanes)
            {
                l.clean.assign (type == Type::codec ? 0 : (size_t) (2 * hop), 0.0f);
                l.cleanCoeffs.assign (type == Type::codec ? 0 : (size_t) hop, 0.0f);
                l.in.assign ((size_t) (2 * hop), 0.0f);
                l.out.assign ((size_t) (2 * hop), 0.0f);
                l.frame.assign ((size_t) (2 * hop), 0.0f);
                l.coeffs.assign ((size_t) hop, 0.0f);
                l.decoded.assign ((size_t) hop, 0.0f);
            }
        }

        void reset (const EngineParams& p) noexcept
        {
            for (auto& l : lanes)
            {
                std::fill (l.in.begin(), l.in.end(), 0.0f);
                std::fill (l.out.begin(), l.out.end(), 0.0f);
                std::fill (l.clean.begin(), l.clean.end(), 0.0f);
            }
            codec.reset();
            if (type == Type::sampler)
                sampler.reset (p);
            if (type == Type::glitch)
                glitch.reset();
            glitched = false;
            pos = 0;
            filled = 0;
        }

        // Its output is the codec's once both frames over a sample hold real input.
        bool primed() const noexcept { return filled >= 2 * mdct.size(); }
    };

    void runChain (Chain& c, bool stereo, float& outL, float& outR, FrameSink* sink, bool report) noexcept
    {
        const int n = c.mdct.size();
        const int at = (writePos - c.pad) & historyMask;
        float l = coded[0][(size_t) at], r = coded[1][(size_t) at];
        const int lanes = stereo ? 2 : 1;
        if (c.type != Type::codec)
        {
            c.lanes[0].clean[(size_t) (n + c.pos)] = stereo ? 0.5f * (l + r) : l;
            if (stereo)
                c.lanes[1].clean[(size_t) (n + c.pos)] = 0.5f * (l - r);
            if (c.type == Type::sampler)
                c.sampler.process (l, r, stereo, params);
            else
                c.glitched |= c.glitch.process (l, r, stereo, params);
        }
        c.lanes[0].in[(size_t) (n + c.pos)] = stereo ? 0.5f * (l + r) : l;
        if (stereo)
            c.lanes[1].in[(size_t) (n + c.pos)] = 0.5f * (l - r);
        const float m = c.lanes[0].out[(size_t) c.pos];
        const float s = stereo ? c.lanes[1].out[(size_t) c.pos] : 0.0f;
        outL = m + s;
        outR = m - s;
        if (c.filled < 2 * n)
            ++c.filled;
        if (++c.pos < n)
            return;
        c.pos = 0;

        std::array<float*, 2> coeffs { c.lanes[0].coeffs.data(), c.lanes[1].coeffs.data() };
        for (int i = 0; i < lanes; ++i)
            c.mdct.forward (c.lanes[(size_t) i].in.data(), coeffs[(size_t) i]);
        if (c.type != Type::codec)
        {
            // The sampler and glitch have done their work already; the MDCT gives their output
            // back whole. Their input is analysed too, so the display can show what changed.
            if (report && sink != nullptr)
            {
                std::array<float*, 2> clean { c.lanes[0].cleanCoeffs.data(), c.lanes[1].cleanCoeffs.data() };
                double in = 0.0, err = 0.0;
                for (int i = 0; i < lanes; ++i)
                {
                    c.mdct.forward (c.lanes[(size_t) i].clean.data(), clean[(size_t) i]);
                    for (int k = 0; k < n; ++k)
                    {
                        const double d = (double) clean[(size_t) i][k] - coeffs[(size_t) i][k];
                        in += (double) clean[(size_t) i][k] * clean[(size_t) i][k];
                        err += d * d;
                    }
                }
                accumulate (c, clean.data(), lanes, c.view.inDb);
                accumulate (c, coeffs.data(), lanes, c.view.outDb);
                for (auto* bandsDb : { &c.view.inDb, &c.view.outDb })
                    for (auto& v : *bandsDb)
                        v = 10.0f * std::log10 (v + 1.0e-12f);
                c.view.keptShare = in > 1.0e-12 ? (float) std::clamp (1.0 - err / in, 0.0, 1.0) : 1.0f;
                c.view.cutoffHz = c.type == Type::sampler ? 0.5f * c.sampler.rateHz() : 0.0f;
                c.view.lost = c.glitched;
                sink->pushFrame (c.view);
            }
            c.glitched = false;
            for (auto& lane : c.lanes)
                if (! lane.clean.empty())
                    std::copy (lane.clean.begin() + n, lane.clean.end(), lane.clean.begin());
        }
        else
        {
            if (report && sink != nullptr)
                accumulate (c, coeffs.data(), lanes, c.view.inDb);
            c.codec.process (coeffs.data(), lanes, params);
        }
        if (c.type == Type::codec && report && sink != nullptr)
        {
            accumulate (c, coeffs.data(), lanes, c.view.outDb);
            float in = 0.0f, out = 0.0f;
            for (int b = 0; b < kDisplayBands; ++b)
            {
                in += c.view.inDb[(size_t) b];
                out += c.view.outDb[(size_t) b];
            }
            c.view.keptShare = in > 1.0e-12f ? std::min (1.0f, out / in) : 1.0f;
            for (auto* bandsDb : { &c.view.inDb, &c.view.outDb })
                for (auto& v : *bandsDb)
                    v = 10.0f * std::log10 (v + 1.0e-12f);
            c.view.cutoffHz = c.codec.lastCutoffHz();
            c.view.lost = c.codec.lastFrameLost();
            sink->pushFrame (c.view);
        }
        for (int i = 0; i < lanes; ++i)
        {
            auto& lane = c.lanes[(size_t) i];
            c.mdct.inverse (coeffs[(size_t) i], lane.frame.data());
            for (int k = 0; k < n; ++k)
            {
                lane.out[(size_t) k] = lane.out[(size_t) (n + k)] + lane.frame[(size_t) k];
                lane.out[(size_t) (n + k)] = lane.frame[(size_t) (n + k)];
            }
            std::copy (lane.in.begin() + n, lane.in.end(), lane.in.begin());
        }
    }

    // Energy by display band, scaled so a full-scale sine reads 0 dB.
    void accumulate (const Chain& c, float* const* coeffs, int lanes, std::array<float, kDisplayBands>& into) const noexcept
    {
        into.fill (0.0f);
        const float norm = 2.0f / (float) c.mdct.size();
        for (int i = 0; i < lanes; ++i)
        {
            // Mid and side are half of left plus and minus right: twice their energy is the
            // energy in left and right.
            const float g = lanes > 1 ? 2.0f * norm : norm;
            for (int k = 0; k < c.mdct.size(); ++k)
                if (const int b = c.displayBand[(size_t) k]; b >= 0)
                    into[(size_t) b] += coeffs[i][k] * coeffs[i][k] * g;
            for (int b = 0; b < kDisplayBands; ++b)
                if (const int k = c.fillBin[(size_t) b]; k >= 0)
                    into[(size_t) b] += coeffs[i][k] * coeffs[i][k] * g;
        }
    }

    int targetChain() const noexcept
    {
        switch (params.type)
        {
            case Type::sampler: return kSamplerChain;
            case Type::glitch: return kGlitchChain;
            case Type::codec: break;
        }
        return std::clamp (params.frame, 0, kNumFrames - 1);
    }

    float lowCutTarget() const noexcept { return std::clamp (params.lowCutHz, kLowCutOffHz, kMaxLowCutHz); }
    void setLowCut (float hz) noexcept
    {
        const float g = prewarp (hz, sr);
        for (auto& f : lowCut)
            f.setCutoff (g);
    }

    double sr = 48000.0;
    int maxHop = 1024, latency = 2048;
    std::array<Chain, kNumChains> chains;
    std::array<std::vector<float>, 2> history, coded; // the input as it is, and through the low cut
    std::array<Butterworth4<FilterMode::highpass>, 2> lowCut;
    float lowCutHz = kLowCutOffHz, lowCutCoeff = 0.0f, lowCutOn = 0.0f; // lowCutOn fades like the listen
    int sinceLowCut = 0;
    int historyMask = 0, writePos = 0;
    int active = 3, pending = -1;
    float fade = 0.0f, switchStep = 0.0f;
    float mix = 1.0f, mixCoeff = 0.0f, listen = 0.0f, listenStep = 0.0f;
    EngineParams params;
};
} // namespace tide::dsp
