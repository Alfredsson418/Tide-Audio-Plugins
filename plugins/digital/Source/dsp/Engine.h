// Tide Digital — the sound of a lossy codec: an MDCT, a hearing model that decides what can be
// thrown away, a bit budget, and the faults of a stream (packet loss, frame repeats). Or, for
// Voice, a speech codec that rebuilds the sound from a model of the voice, as phones and calls
// do. Then, if chosen, the small speaker it plays on. Header-only, no JUCE, so tests/DspTests.cpp
// can run it on its own.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "tide_dsp/Constants.h"
#include "tide_dsp/EqDesign.h"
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

/** The choices, in their parameters' order. Stored by index in sessions: append only. */
enum class CodecType { music, voice };
inline constexpr int kNumCodecs = 2;
enum class Device { off, phone, laptop, car };
inline constexpr int kNumDevices = 4;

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
    CodecType codec = CodecType::music;
    Device speaker = Device::off; // what the coded sound is played on
};

/** A frame's spectrum for the display: what went in and what came out, by display band. */
inline constexpr int kDisplayBands = 64;
inline constexpr float kDisplayLowHz = 30.0f, kDisplayHighHz = 20000.0f;

struct FrameView
{
    std::array<float, kDisplayBands> inDb {}, outDb {};
    float cutoffHz = 0.0f;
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
/** A speech codec of the kind phones and calls use (CELP): rather than the spectrum, it sends a
    model of the voice. Each 20 ms frame gets a filter for the vocal tract (linear prediction,
    its reflection coefficients quantised as log-area ratios), and each 5 ms the excitation that
    drives it: a repeat of the last pitch period, scaled, plus a few pulses for the rest. The fewer
    the bits, the coarser the filter and the fewer the pulses: buzzy, then robotic. Below
    kNarrowbandKbps it is a phone line, 3.4 kHz wide; above, wideband, 7 kHz.

    It runs on one channel at about 24 kHz (the sample rate over a whole factor), and is open-loop
    (no search through the synthesis filter), which keeps it cheap. Its delay is fixed for a
    sample rate: delaySamples(). */
class VoiceCodec
{
public:
    // High enough that the images of a 7 kHz line, going back up, sit far above it.
    static constexpr double kInternalHz = 24000.0, kSubframeMs = 5.0;
    static constexpr int kSubframes = 4, kMaxOrder = 16, kNarrowOrder = 10;
    static constexpr float kNarrowbandKbps = 14.0f, kNarrowHz = 3400.0f, kWideHz = 7000.0f;
    // Bits per subframe for the pitch (lag, gain) and the pulses' gain; per pulse, its place and sign.
    static constexpr float kLagBits = 9.0f, kPitchGainBits = 3.0f, kPulseGainBits = 4.0f;
    static constexpr int kMaxAmplitudeBits = 6;
    static constexpr float kMaxPitchGain = 1.2f;
    static constexpr int kMaxRepeats = 3;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        factor = std::max (1, (int) std::lround (sr / kInternalHz));
        rate = sr / factor;
        sub = std::max (8, (int) std::lround (kSubframeMs * 0.001 * rate));
        frame = kSubframes * sub;
        lookahead = sub;
        minLag = std::max (2, (int) std::lround (0.00125 * rate)); // 800 Hz
        maxLag = std::max (minLag + 1, (int) std::lround (0.017 * rate)); // 59 Hz
        in.assign ((size_t) (kMaxOrder + frame + lookahead), 0.0f);
        window.resize ((size_t) (frame + lookahead));
        for (int i = 0; i < frame + lookahead; ++i)
            window[(size_t) i] = (float) (0.54 - 0.46 * std::cos (2.0 * kPi * i / (frame + lookahead - 1)));
        excitation.assign ((size_t) (maxLag + frame), 0.0f);
        pitch.assign ((size_t) sub, 0.0f);
        target.assign ((size_t) sub, 0.0f);
        order.resize ((size_t) sub);
        int ring = 1;
        while (ring < 2 * frame + lookahead + 2)
            ring <<= 1;
        out.assign ((size_t) ring, 0.0f);
        outMask = ring - 1;
        for (auto& f : antiAlias)
            f.setCutoff (prewarp (0.45 * rate, sr));
        bandGlide = (float) std::exp (-1.0 / (0.03 * rate)); // 30 ms
        reset();
    }

    void reset() noexcept
    {
        std::fill (in.begin(), in.end(), 0.0f);
        std::fill (excitation.begin(), excitation.end(), 0.0f);
        std::fill (out.begin(), out.end(), 0.0f);
        synthesis.fill (0.0);
        previousLar.fill (0.0f);
        for (auto& f : antiAlias)
            f.reset();
        for (auto& f : reconstruct)
            f.reset();
        for (auto& f : band)
            f.reset();
        bandHz = -1.0f;
        count = 0;
        phase = 0;
        held = 0.0f;
        index = 0;
        random.seed (0x51a7e5u);
        inBurst = false;
        lost = false;
        repeats = 0;
        lastLag = minLag;
        lastPitchGain = 0.0f;
    }

    /** From the input to the output, in samples at the plug-in's rate, give or take a few. */
    int delaySamples() const noexcept { return (frame + lookahead) * factor; }
    int factorOfRate() const noexcept { return factor; }
    float bandwidthHz() const noexcept { return bandHz; }
    bool lastFrameLost() const noexcept { return lost; }
    float budgetBits (float kbps) const noexcept { return kbps * 1000.0f * (float) frame / (float) rate; }
    float lastBits() const noexcept { return spentBits; }

    /** One sample in, one out, at the plug-in's rate. */
    float process (float x, const EngineParams& p) noexcept
    {
        const float down = antiAlias[1].process (antiAlias[0].process (x));
        if (++phase >= factor)
        {
            phase = 0;
            push (down, p);
            held = out[(size_t) ((index - (frame + lookahead)) & outMask)];
        }
        // Back up to the plug-in's rate: the sample once per factor, filtered steeply at the line's
        // width so its images above are gone.
        const float up = phase == 0 ? held * (float) factor : 0.0f;
        return reconstruct[1].process (reconstruct[0].process (up));
    }

private:
    void push (float x, const EngineParams& p) noexcept
    {
        // The line's bandwidth, narrow or wide with the bitrate, gliding between them.
        const float hz = p.bitrate < kNarrowbandKbps ? kNarrowHz : kWideHz;
        if (bandHz < 0.0f || std::abs (bandHz / hz - 1.0f) > 1.0e-4f)
        {
            bandHz = bandHz < 0.0f ? hz : hz * std::pow (bandHz / hz, bandGlide);
            const float g = prewarp (std::min ((double) bandHz, 0.45 * rate), rate);
            for (auto& f : band)
                f.setCutoff (g);
            const float up = prewarp (std::min ((double) bandHz * 1.05, 0.45 * rate), sr);
            for (auto& f : reconstruct)
                f.setCutoff (up);
        }
        x = band[1].process (band[0].process (x));
        in[(size_t) (kMaxOrder + count)] = x;
        ++index;
        if (++count < frame + lookahead)
            return;
        codeFrame (p);
        // The frame's last samples become the filter's history; the lookahead starts the next.
        std::copy (in.begin() + frame, in.end(), in.begin());
        count = lookahead;
    }

    void codeFrame (const EngineParams& p) noexcept
    {
        const bool narrow = p.bitrate < kNarrowbandKbps;
        const int nOrder = narrow ? kNarrowOrder : kMaxOrder;
        const float budget = budgetBits (p.bitrate);
        const float placeBits = std::log2 ((float) sub) + 1.0f; // where a pulse is, and its sign
        const float fixedBits = (float) kSubframes * (kLagBits + kPitchGainBits + kPulseGainBits);
        // A quarter of the bits for the vocal tract, but never so many that a pulse a subframe
        // won't fit.
        const float tractBits = std::min (0.25f * budget, budget - fixedBits - (float) kSubframes * placeBits);
        const int larBits = std::clamp ((int) (tractBits / (float) nOrder), 2, 6);
        const float spare = budget - (float) (nOrder * larBits) - fixedBits;
        auto pulsesFor = [&] (int bits) { return (int) (spare / ((float) kSubframes * (placeBits + (float) bits))); };
        // More pulses first; once half the subframe has one, more bits go to their levels.
        int amplitudeBits = 0;
        while (amplitudeBits < kMaxAmplitudeBits && pulsesFor (amplitudeBits + 1) >= sub / 2)
            ++amplitudeBits;
        const int pulses = std::clamp (pulsesFor (amplitudeBits), 1, sub);
        spentBits = (float) (nOrder * larBits) + fixedBits + (float) (kSubframes * pulses) * (placeBits + (float) amplitudeBits);

        // The vocal tract: linear prediction over the frame and its lookahead.
        std::array<float, kMaxOrder + 1> lar {};
        analyse (nOrder, larBits, lar);

        // A stream that drops packets, in bursts, as Music's: the decoder keeps the last filter
        // and repeats the last pitch, fading, then gives up.
        if (p.loss > 0.0f)
        {
            const float stay = 0.5f;
            const float enter = std::min (1.0f, p.loss * (1.0f - stay) / std::max (1.0e-3f, 1.0f - p.loss));
            inBurst = random.next() < (inBurst ? stay : enter);
        }
        else
            inBurst = false;
        lost = inBurst;
        repeats = lost ? repeats + 1 : 0;

        const int frameStart = index - (frame + lookahead);
        for (int s = 0; s < kSubframes; ++s)
        {
            // The filter glides from the last frame's to this one's over the subframes.
            std::array<float, kMaxOrder + 1> a {};
            const float w = lost ? 0.0f : (float) (s + 1) / (float) kSubframes;
            std::array<float, kMaxOrder + 1> k {};
            for (int i = 1; i <= kMaxOrder; ++i)
            {
                const float l = previousLar[(size_t) i] + (lar[(size_t) i] - previousLar[(size_t) i]) * w;
                k[(size_t) i] = std::tanh (0.5f * l); // the log-area ratio back to a reflection coefficient
            }
            toDirect (k, a);

            const int s0 = s * sub;
            float* exc = excitation.data() + maxLag + s0;
            if (lost)
            {
                const float fade = repeats <= kMaxRepeats ? std::pow (0.7f, (float) repeats) * std::min (0.9f, lastPitchGain + 0.3f) : 0.0f;
                for (int n = 0; n < sub; ++n)
                    exc[n] = exc[n - lastLag] * fade;
            }
            else
                encodeSubframe (s0, a, pulses, amplitudeBits, p.swirl, exc);

            // The decoder: the excitation through the vocal tract.
            for (int n = 0; n < sub; ++n)
            {
                double y = exc[n];
                for (int i = 1; i <= kMaxOrder; ++i)
                    y -= a[(size_t) i] * synthesis[(size_t) (i - 1)];
                for (int i = kMaxOrder - 1; i > 0; --i)
                    synthesis[(size_t) i] = synthesis[(size_t) (i - 1)];
                synthesis[0] = std::isfinite (y) ? std::clamp (y, -8.0, 8.0) : 0.0;
                out[(size_t) ((frameStart + s0 + n) & outMask)] = (float) synthesis[0];
            }
        }
        if (! lost)
            previousLar = lar;
        std::copy (excitation.begin() + frame, excitation.end(), excitation.begin());
    }

    // Autocorrelation, Levinson-Durbin, then the reflection coefficients quantised as log-area ratios.
    void analyse (int nOrder, int larBits, std::array<float, kMaxOrder + 1>& lar) noexcept
    {
        std::array<double, kMaxOrder + 1> r {};
        const float* x = in.data() + kMaxOrder;
        const int len = frame + lookahead;
        for (int lag = 0; lag <= nOrder; ++lag)
        {
            double acc = 0.0;
            for (int n = lag; n < len; ++n)
                acc += (double) (x[n] * window[(size_t) n]) * (double) (x[n - lag] * window[(size_t) (n - lag)]);
            // A lag window keeps the formants from growing too sharp.
            const double bw = 2.0 * kPi * 60.0 * lag / rate;
            r[(size_t) lag] = acc * std::exp (-0.5 * bw * bw);
        }
        r[0] = r[0] * 1.0001 + 1.0e-9;

        std::array<double, kMaxOrder + 1> a {}, next {};
        a[0] = 1.0;
        double err = r[0];
        for (int i = 1; i <= nOrder; ++i)
        {
            double acc = r[(size_t) i];
            for (int j = 1; j < i; ++j)
                acc += a[(size_t) j] * r[(size_t) (i - j)];
            const double ki = std::clamp (-acc / err, -0.995, 0.995);
            next = a;
            for (int j = 1; j < i; ++j)
                next[(size_t) j] = a[(size_t) j] + ki * a[(size_t) (i - j)];
            next[(size_t) i] = ki;
            a = next;
            err *= 1.0 - ki * ki;
            // Quantise: the first two ratios span more, as they do in real coders.
            const float range = i <= 2 ? 6.0f : 3.0f;
            const float levels = (float) (1 << larBits), step = 2.0f * range / levels;
            const float l = (float) std::log ((1.0 + ki) / (1.0 - ki));
            const float q = std::clamp (std::floor ((l + range) / step), 0.0f, levels - 1.0f);
            lar[(size_t) i] = -range + (q + 0.5f) * step;
        }
    }

    // Reflection coefficients to the direct-form filter 1 + a1 z^-1 + ...
    static void toDirect (const std::array<float, kMaxOrder + 1>& k, std::array<float, kMaxOrder + 1>& a) noexcept
    {
        std::array<float, kMaxOrder + 1> prev {};
        a.fill (0.0f);
        a[0] = 1.0f;
        for (int i = 1; i <= kMaxOrder; ++i)
        {
            prev = a;
            for (int j = 1; j < i; ++j)
                a[(size_t) j] = prev[(size_t) j] + k[(size_t) i] * prev[(size_t) (i - j)];
            a[(size_t) i] = k[(size_t) i];
        }
    }

    void encodeSubframe (int s0, const std::array<float, kMaxOrder + 1>& a, int pulses, int amplitudeBits, float swirl, float* exc) noexcept
    {
        // What the filter leaves: the residual it needs as excitation.
        const float* x = in.data() + kMaxOrder + s0;
        for (int n = 0; n < sub; ++n)
        {
            float e = x[n];
            for (int i = 1; i <= kMaxOrder; ++i)
                e += a[(size_t) i] * x[n - i];
            target[(size_t) n] = e;
        }

        // The pitch: the past excitation at the lag that matches best, repeated where the lag is
        // shorter than the subframe.
        float bestScore = 0.0f, bestGain = 0.0f;
        int bestLag = lastLag;
        for (int lag = minLag; lag <= maxLag; ++lag)
        {
            float c = 0.0f, e = 0.0f;
            for (int n = 0; n < sub; ++n)
            {
                const float v = n < lag ? exc[n - lag] : pitch[(size_t) (n - lag)];
                pitch[(size_t) n] = v;
                c += target[(size_t) n] * v;
                e += v * v;
            }
            if (e > 1.0e-9f && c > 0.0f && c * c / e > bestScore)
            {
                bestScore = c * c / e;
                bestGain = c / e;
                bestLag = lag;
            }
        }
        const float gainLevels = (float) ((1 << (int) kPitchGainBits) - 1);
        const float gain = std::round (std::clamp (bestGain, 0.0f, kMaxPitchGain) / kMaxPitchGain * gainLevels) / gainLevels * kMaxPitchGain;
        for (int n = 0; n < sub; ++n)
        {
            pitch[(size_t) n] = n < bestLag ? exc[n - bestLag] : pitch[(size_t) (n - bestLag)];
            target[(size_t) n] -= gain * pitch[(size_t) n];
        }
        lastLag = bestLag;
        lastPitchGain = gain;

        // The pulses: the strongest places of what is left. With no bits for their levels, all at
        // one gain with their signs; with some, each at its own level under the loudest.
        for (int n = 0; n < sub; ++n)
            order[(size_t) n] = n;
        std::nth_element (order.begin(), order.begin() + (pulses - 1), order.end(),
                          [this] (int i, int j) { return std::abs (target[(size_t) i]) > std::abs (target[(size_t) j]); });
        float sum = 0.0f, loudest = 0.0f;
        for (int i = 0; i < pulses; ++i)
        {
            const float v = std::abs (target[(size_t) order[(size_t) i]]);
            sum += v;
            loudest = std::max (loudest, v);
        }
        float g = amplitudeBits > 0 ? loudest : sum / (float) pulses;
        g = g > 1.0e-9f ? std::exp2 (std::round (std::log2 (g) * 4.0f) * 0.25f) : 0.0f; // 1.5 dB steps
        const float levels = (float) (1 << amplitudeBits);
        // Swirl: now and then the pulses give way to noise, for a hoarse, washy voice.
        const bool noisy = swirl > 0.0f && random.next() < 0.6f * swirl;
        const float noiseLevel = g * std::sqrt (3.0f * (float) pulses / (float) sub);
        for (int n = 0; n < sub; ++n)
            exc[n] = gain * pitch[(size_t) n] + (noisy ? noiseLevel * (2.0f * random.next() - 1.0f) : 0.0f);
        if (! noisy && g > 0.0f) // a silent subframe has no pulses to scale
            for (int i = 0; i < pulses; ++i)
            {
                const int at = order[(size_t) i];
                const float level = amplitudeBits > 0 ? std::clamp (std::round (std::abs (target[(size_t) at]) / g * levels), 1.0f, levels) / levels : 1.0f;
                exc[at] += std::copysign (g * level, target[(size_t) at]);
            }
    }

    double sr = 48000.0, rate = 16000.0;
    int factor = 3, sub = 80, frame = 320, lookahead = 80, minLag = 20, maxLag = 272;
    std::vector<float> in, window, excitation, pitch, target, out;
    std::vector<int> order;
    int outMask = 0, count = 0, phase = 0, index = 0;
    float held = 0.0f, bandHz = -1.0f, spentBits = 0.0f;
    std::array<double, kMaxOrder> synthesis {};
    std::array<float, kMaxOrder + 1> previousLar {};
    std::array<Butterworth4<FilterMode::lowpass>, 2> antiAlias, reconstruct, band;
    Random random;
    bool inBurst = false, lost = false;
    float bandGlide = 0.99f;
    int repeats = 0, lastLag = 20;
    float lastPitchGain = 0.0f;
};

//==============================================================================
/** A small speaker the sound is played on: its range, the resonance of its box, how hard it is
    pushed, and whether it is one speaker or two. Fixed per device; the engine crossfades two of
    them to change device. */
class SpeakerModel
{
public:
    void setUp (Device d, double sampleRate) noexcept
    {
        device = d;
        float hp = 10.0f, lp = 20000.0f, bellHz = 1000.0f, bellDb = 0.0f, bellQ = 1.0f;
        switch (d)
        {
            // A phone: nothing below its tiny driver's reach, harsh upper mids, one speaker, pushed hard.
            case Device::phone: hp = 550.0f; lp = 7000.0f; bellHz = 2500.0f; bellDb = 8.0f; bellQ = 1.5f; drive = 0.7f; width = 0.0f; break;
            // A laptop: a little more low end, boxy plastic in the upper mids, two speakers close together.
            case Device::laptop: hp = 280.0f; lp = 14000.0f; bellHz = 2200.0f; bellDb = 5.0f; bellQ = 1.0f; drive = 0.35f; width = 0.4f; break;
            // A car: full range, the cabin's boom.
            case Device::car: hp = 40.0f; lp = 11000.0f; bellHz = 70.0f; bellDb = 9.0f; bellQ = 1.0f; drive = 0.1f; width = 1.0f; break;
            case Device::off: drive = 0.0f; width = 1.0f; break;
        }
        for (auto& c : ch)
        {
            c.hp.setCutoff (prewarp (hp, sampleRate));
            c.lp.setCutoff (prewarp (lp, sampleRate));
        }
        bell = designBilinear (makePrototype (FilterType::bell, bellDb, bellQ, 0).sections[0], bellHz, sampleRate);
    }

    void reset() noexcept
    {
        for (auto& c : ch)
        {
            c.hp.reset();
            c.lp.reset();
            c.bell = {};
        }
    }

    void process (float& l, float& r) noexcept
    {
        if (device == Device::off)
            return;
        const float m = 0.5f * (l + r), s = 0.5f * (l - r) * width;
        float x[2] = { m + s, m - s };
        const float k = 1.0f + 6.0f * drive;
        for (int i = 0; i < 2; ++i)
        {
            auto& c = ch[(size_t) i];
            const float y = (float) c.bell.tick (bell, c.lp.process (c.hp.process (x[i])));
            x[i] = std::tanh (k * y) / k;
        }
        l = x[0];
        r = x[1];
    }

private:
    struct Channel
    {
        Butterworth4<FilterMode::highpass> hp;
        Butterworth4<FilterMode::lowpass> lp;
        SectionState bell;
    };
    Device device = Device::off;
    float drive = 0.0f, width = 1.0f;
    Coeffs bell;
    std::array<Channel, 2> ch;
};

/** The top of what comes through, as the display draws it: Music's lowpass, or Voice's line. */
inline float edgeHzFor (const EngineParams& p) noexcept
{
    if (p.codec == CodecType::voice)
        return p.bitrate < VoiceCodec::kNarrowbandKbps ? VoiceCodec::kNarrowHz : VoiceCodec::kWideHz;
    return lowpassFor (p.bitrate);
}

//==============================================================================
class Engine
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr double kSwitchFadeMs = 20.0, kMixGlideMs = 20.0, kListenFadeMs = 15.0, kLowCutGlideMs = 30.0;
    static constexpr int kLowCutUpdate = 32; // samples between cutoff updates: tan() is too dear per sample
    static constexpr double kWarmMs = 10.0; // a new speaker runs unheard this long before it fades in
    static constexpr int kVoiceFilterDelay = 5; // the voice codec's filters, in its own samples: measured by testVoice

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        maxHop = hopFor (kNumFrames - 1, sr);
        latency = 2 * maxHop;
        for (int f = 0; f < kNumFrames; ++f)
            chains[(size_t) f].prepare (hopFor (f, sr), sr, latency);
        int size = 1;
        while (size < latency + 1)
            size <<= 1;
        for (auto& h : history)
            h.assign ((size_t) size, 0.0f);
        for (auto& h : coded)
            h.assign ((size_t) size, 0.0f);
        historyMask = size - 1;
        voice.prepare (sr);
        voicePad = std::max (0, latency - voice.delaySamples() - kVoiceFilterDelay * voice.factorOfRate());
        warmSamples = (int) std::lround (kWarmMs * 0.001 * sr);
        voiceView.prepare (chains[(size_t) kNumFrames - 1].mdct.size());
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
            c.reset();
        active = std::clamp (params.frame, 0, kNumFrames - 1);
        pending = -1;
        fade = 0.0f;
        mix = params.mix;
        listen = params.listenLost ? 1.0f : 0.0f;
        voice.reset();
        voiceView.reset();
        voiceOn = params.codec == CodecType::voice;
        voiceMix = voiceOn ? 1.0f : 0.0f;
        voiceAge = voiceOn ? voice.delaySamples() + latency : 0;
        speakerDevice[0] = params.speaker;
        speakers[0].setUp (params.speaker, sr);
        speakers[0].reset();
        activeSpeaker = 0;
        speakerPending = false;
        speakerFade = 0.0f;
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
        const int target = std::clamp (params.frame, 0, kNumFrames - 1);
        if (target != active && target != pending)
        {
            // The new frame size runs unheard until its buffers hold real audio, then crossfades in.
            pending = target;
            chains[(size_t) pending].reset();
            fade = 0.0f;
        }
        else if (target == active && pending >= 0)
        {
            pending = -1; // switched back before the fade began: keep what is playing
            fade = 0.0f;
        }

        const float listenTarget = params.listenLost ? 1.0f : 0.0f;
        // Voice starts afresh and runs unheard until it gives real output, then fades in.
        const bool wantVoice = params.codec == CodecType::voice;
        if (wantVoice && ! voiceOn && voiceMix <= 0.0f)
        {
            voice.reset();
            voiceView.reset();
            voiceAge = 0;
        }
        voiceOn = wantVoice;
        if (! speakerPending && params.speaker != speakerDevice[(size_t) activeSpeaker])
        {
            const int next = 1 - activeSpeaker;
            speakerDevice[(size_t) next] = params.speaker;
            speakers[(size_t) next].setUp (params.speaker, sr);
            speakers[(size_t) next].reset();
            speakerPending = true;
            speakerFade = 0.0f;
            speakerWarm = 0;
        }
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
            const bool musicShown = voiceMix < 0.5f;
            runChain (chains[(size_t) active], stereo, wetL, wetR, sink, musicShown && (pending < 0 || fade < 0.5f));
            if (pending >= 0)
            {
                float newL = 0.0f, newR = 0.0f;
                auto& next = chains[(size_t) pending];
                runChain (next, stereo, newL, newR, sink, musicShown && fade >= 0.5f);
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

            // Voice: one channel, as calls are, read so it comes out lined up with the rest.
            if (voiceOn || voiceMix > 0.0f)
            {
                const int at = (writePos - voicePad) & historyMask;
                const float v = voice.process (0.5f * (coded[0][(size_t) at] + coded[1][(size_t) at]), params);
                if (voiceAge < voice.delaySamples() + latency)
                    ++voiceAge;
                else
                    voiceMix = voiceOn ? std::min (1.0f, voiceMix + switchStep) : std::max (0.0f, voiceMix - switchStep);
                wetL += (v - wetL) * voiceMix;
                wetR += (v - wetR) * voiceMix;
                if (! musicShown && sink != nullptr)
                    showVoice (0.5f * (coded[0][(size_t) dryPos] + coded[1][(size_t) dryPos]), v, sink);
            }

            // The speaker it plays on, after the codec: what is lost stays the codec's alone.
            float playL = wetL, playR = wetR;
            speakers[(size_t) activeSpeaker].process (playL, playR);
            if (speakerPending)
            {
                float nextL = wetL, nextR = wetR;
                speakers[(size_t) (1 - activeSpeaker)].process (nextL, nextR);
                if (speakerWarm < warmSamples)
                    ++speakerWarm;
                else
                {
                    speakerFade = std::min (1.0f, speakerFade + switchStep);
                    playL += (nextL - playL) * speakerFade;
                    playR += (nextR - playR) * speakerFade;
                    if (speakerFade >= 1.0f)
                    {
                        activeSpeaker = 1 - activeSpeaker;
                        speakerPending = false;
                    }
                }
            }
            mix = params.mix + (mix - params.mix) * mixCoeff;
            listen = listen < listenTarget ? std::min (listenTarget, listen + listenStep) : std::max (listenTarget, listen - listenStep);
            // What is thrown away is the wet's difference from the delayed dry.
            const float outL = dryL + (playL - dryL) * mix, outR = dryR + (playR - dryR) * mix;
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
    };

    struct Chain
    {
        Mdct mdct;
        Codec codec;
        std::array<Lane, 2> lanes;
        std::vector<int> displayBand;
        std::array<int, kDisplayBands> fillBin {};
        FrameView view;
        int pad = 0, pos = 0, filled = 0;

        void prepare (int hop, double sampleRate, int totalLatency)
        {
            mdct.prepare (hop);
            codec.prepare (hop, sampleRate);
            pad = totalLatency - 2 * hop;
            for (auto& l : lanes)
            {
                l.in.assign ((size_t) (2 * hop), 0.0f);
                l.out.assign ((size_t) (2 * hop), 0.0f);
                l.frame.assign ((size_t) (2 * hop), 0.0f);
                l.coeffs.assign ((size_t) hop, 0.0f);
                l.decoded.assign ((size_t) hop, 0.0f);
            }
        }

        void reset() noexcept
        {
            for (auto& l : lanes)
            {
                std::fill (l.in.begin(), l.in.end(), 0.0f);
                std::fill (l.out.begin(), l.out.end(), 0.0f);
            }
            codec.reset();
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
        const float l = coded[0][(size_t) at], r = coded[1][(size_t) at];
        const int lanes = stereo ? 2 : 1;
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
        if (report && sink != nullptr)
            accumulate (c, coeffs.data(), lanes, c.view.inDb);
        c.codec.process (coeffs.data(), lanes, params);
        if (report && sink != nullptr)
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

    /** The display for Voice: what went in and what came out, through the same transform and
        bands as the longest Music frame, so both read alike. */
    struct VoiceView
    {
        Mdct mdct;
        std::vector<float> in, out, inCoeffs, outCoeffs;
        FrameView view;
        int pos = 0;

        void prepare (int hop)
        {
            mdct.prepare (hop);
            in.assign ((size_t) (2 * hop), 0.0f);
            out.assign ((size_t) (2 * hop), 0.0f);
            inCoeffs.assign ((size_t) hop, 0.0f);
            outCoeffs.assign ((size_t) hop, 0.0f);
        }
        void reset() noexcept
        {
            std::fill (in.begin(), in.end(), 0.0f);
            std::fill (out.begin(), out.end(), 0.0f);
            pos = 0;
        }
    };

    void showVoice (float x, float y, FrameSink* sink) noexcept
    {
        auto& v = voiceView;
        const int n = v.mdct.size();
        v.in[(size_t) (n + v.pos)] = x;
        v.out[(size_t) (n + v.pos)] = y;
        if (++v.pos < n)
            return;
        v.pos = 0;
        v.mdct.forward (v.in.data(), v.inCoeffs.data());
        v.mdct.forward (v.out.data(), v.outCoeffs.data());
        float* inPtr[] = { v.inCoeffs.data() };
        float* outPtr[] = { v.outCoeffs.data() };
        const auto& c = chains[(size_t) kNumFrames - 1];
        accumulate (c, inPtr, 1, v.view.inDb);
        accumulate (c, outPtr, 1, v.view.outDb);
        float in = 0.0f, out = 0.0f;
        for (int b = 0; b < kDisplayBands; ++b)
        {
            in += v.view.inDb[(size_t) b];
            out += v.view.outDb[(size_t) b];
        }
        v.view.keptShare = in > 1.0e-12f ? std::min (1.0f, out / in) : 1.0f;
        for (auto* bandsDb : { &v.view.inDb, &v.view.outDb })
            for (auto& d : *bandsDb)
                d = 10.0f * std::log10 (d + 1.0e-12f);
        v.view.cutoffHz = voice.bandwidthHz();
        // Display frames and voice frames are about as long: mark the voice frame playing now,
        // so the share lost reads true.
        v.view.lost = voice.lastFrameLost();
        sink->pushFrame (v.view);
        std::copy (v.in.begin() + n, v.in.end(), v.in.begin());
        std::copy (v.out.begin() + n, v.out.end(), v.out.begin());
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
    std::array<Chain, kNumFrames> chains;
    std::array<std::vector<float>, 2> history, coded; // the input as it is, and through the low cut
    std::array<Butterworth4<FilterMode::highpass>, 2> lowCut;
    float lowCutHz = kLowCutOffHz, lowCutCoeff = 0.0f, lowCutOn = 0.0f; // lowCutOn fades like the listen
    int sinceLowCut = 0;
    int historyMask = 0, writePos = 0;
    int active = 3, pending = -1;
    float fade = 0.0f, switchStep = 0.0f;
    float mix = 1.0f, mixCoeff = 0.0f, listen = 0.0f, listenStep = 0.0f;
    VoiceCodec voice;
    VoiceView voiceView;
    int voicePad = 0, voiceAge = 0;
    bool voiceOn = false;
    float voiceMix = 0.0f;
    std::array<SpeakerModel, 2> speakers;
    std::array<Device, 2> speakerDevice { Device::off, Device::off };
    int activeSpeaker = 0, speakerWarm = 0, warmSamples = 480;
    bool speakerPending = false;
    float speakerFade = 0.0f;
    EngineParams params;
};
} // namespace tide::dsp
