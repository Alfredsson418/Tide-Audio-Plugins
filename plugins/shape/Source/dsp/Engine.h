// Tide Shape — the audio engine: eight bands in minimum-phase, matched or linear-phase mode,
// on stereo, left/right or mid/side. Bells and shelves can be dynamic: their gain moves with the
// level in their band, of the input or of the side chain. No JUCE; prepare() is the only place it
// allocates.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "tide_dsp/EqDesign.h"
#include "LinearPhase.h"
#include "tide_dsp/Dynamics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

// Exact float comparisons here are deliberate: they ask "has this changed at all?", not "is it close?".
#if defined(__clang__)
 #pragma clang diagnostic push
 #pragma clang diagnostic ignored "-Wfloat-equal"
#endif

namespace tide::dsp
{
/** Order is the order of the "Channels" choice parameter: never reorder. */
enum class ChannelMode { stereo, leftRight, midSide };

/** Which channel of a left/right or mid/side pair a band works on. Order is the parameter's: never reorder. */
enum class Placement { both, first, second };

inline constexpr int kNumBands = 8;

struct BandParams
{
    bool on = false;
    FilterType type = FilterType::bell;
    float freq = 1000.0f, gainDb = 0.0f, q = 0.71f;
    int slope = 1;
    Placement placement = Placement::both;

    // Dynamic gain, for bells and shelves in minimum phase or matched. Above the threshold the
    // band's gain moves away from `gainDb` by up to `rangeDb`: down when the range is negative (a
    // cut that follows the level), up when it is positive.
    bool dynamic = false;
    bool external = false; // key: the side chain instead of the band's own input
    float thresholdDb = -30.0f, rangeDb = -6.0f, ratio = 4.0f;
    float attackMs = 10.0f, releaseMs = 150.0f;

    bool operator== (const BandParams&) const = default;
};

struct EngineParams
{
    std::array<BandParams, kNumBands> bands {};
    PhaseMode phase = PhaseMode::minimum;
    ChannelMode channels = ChannelMode::stereo;
    float outputDb = 0.0f;
};

/** Receives mono (L+R)/2 copies of the input and output, for the analyser. Called on the audio thread. */
class AnalyzerSink
{
public:
    virtual ~AnalyzerSink() = default;
    virtual void pushAnalysis (const float* pre, const float* post, int numSamples) noexcept = 0;
};

/** Whether a band's dynamic settings act: they need a gain to move and filters that can move it
    every few samples. Linear phase designs its kernels ahead of time, so its bands stay static. */
constexpr bool bandIsDynamic (const BandParams& p, PhaseMode mode) noexcept
{
    return p.dynamic && typeUsesGain (p.type) && mode != PhaseMode::linear;
}

class Engine
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr int kChunk = 512;      // internal working size; any host block size is split into these
    static constexpr int kSubBlock = 32;    // coefficients are recomputed at most this often, and interpolated in between
    static constexpr double kSmoothingMs = 20.0;
    static constexpr double kFadeMs = 12.0; // band on/off and type changes crossfade over this
    static constexpr double kDetectorRmsMs = 10.0; // the level a dynamic band follows: RMS over this
    static constexpr float kDynamicKneeDb = 6.0f;
    static constexpr float kMaxRangeDb = 24.0f;

    void prepare (double newSampleRate)
    {
        sampleRate = newSampleRate;
        linear.prepare (sampleRate);
        for (auto& m : bandMagnitude)
            m.assign ((size_t) linear.getNumBins(), 1.0f);

        int size = 1;
        while (size < linear.getLatencySamples() + kChunk)
            size <<= 1;
        for (auto& line : bypassLine)
            line.assign ((size_t) size, 0.0f);
        bypassMask = size - 1;

        for (auto& s : scratch)
            s.assign ((size_t) kChunk, 0.0f);
        pre.assign ((size_t) kChunk, 0.0f);
        post.assign ((size_t) kChunk, 0.0f);
        for (auto& k : keyInput)
            k.assign ((size_t) kChunk, 0.0f);
        keySide.assign ((size_t) kChunk, 0.0f);

        smoothingStep = 1.0 / (kSmoothingMs * 0.001 * sampleRate);
        fadeStep = (float) (1.0 / (kFadeMs * 0.001 * sampleRate));
        outputCoeff = (float) (1.0 - std::exp (-1.0 / (0.02 * sampleRate)));
        rmsCoeff = timeConstantCoeff (kDetectorRmsMs, sampleRate);
        reset();
    }

    void reset() noexcept
    {
        for (auto& b : bands)
        {
            b.built = false;
            b.wet = { 0.0f, 0.0f };
            b.designedValid = false;
            b.magnitudeValid = false;
            b.resetDynamics();
        }
        dynamicDb = {};
        linear.reset();
        linearValid = false;
        for (auto& line : bypassLine)
            std::fill (line.begin(), line.end(), 0.0f);
        outputGain = std::pow (10.0f, params.outputDb / 20.0f);
        activePhase = params.phase;
        primed = false;
    }

    /** Takes effect from the next process() call. */
    void setParams (const EngineParams& p) noexcept { params = p; }

    int getLatencySamples() const noexcept { return latencyFor (params.phase); }
    int latencyFor (PhaseMode mode) const noexcept { return mode == PhaseMode::linear ? linear.getLatencySamples() : 0; }

    /** audio: numChannels (1 or 2) channels, processed in place. sidechain: numSidechain (0..2)
        channels, the key for bands set to it; may be null when numSidechain is 0. */
    void process (float* const* audio, int numChannels, int numSamples, AnalyzerSink* sink,
                  const float* const* sidechain = nullptr, int numSidechain = 0) noexcept
    {
        numChannels = std::min (numChannels, kMaxChannels);
        if (numChannels <= 0)
            return;
        if (sidechain == nullptr)
            numSidechain = 0;

        if (! primed || params.phase != activePhase)
            switchPhase (numChannels);

        for (int done = 0; done < numSamples;)
        {
            const int n = std::min (kChunk, numSamples - done);
            float* io[kMaxChannels] = {};
            for (int c = 0; c < numChannels; ++c)
                io[c] = audio[c] + done;
            if (numSidechain > 0)
                for (int i = 0; i < n; ++i)
                    keySide[(size_t) i] = numSidechain > 1 ? 0.5f * (sidechain[0][done + i] + sidechain[1][done + i])
                                                           : sidechain[0][done + i];
            processChunk (io, numChannels, n, sink, numSidechain > 0);
            done += n;
        }
    }

    /** Keeps the output in time with the processed signal (linear phase has latency) and keeps the
        filters warm, so switching bypass off is seamless. */
    void processBypassed (float* const* audio, int numChannels, int numSamples) noexcept
    {
        numChannels = std::min (numChannels, kMaxChannels);
        if (numChannels <= 0)
            return;
        if (! primed || params.phase != activePhase)
            switchPhase (numChannels);

        for (int done = 0; done < numSamples;)
        {
            const int n = std::min (kChunk, numSamples - done);
            float* io[kMaxChannels] = {};
            for (int c = 0; c < numChannels; ++c)
                io[c] = audio[c] + done;

            if (activePhase == PhaseMode::linear)
            {
                float* work[kMaxChannels] = {};
                for (int c = 0; c < numChannels; ++c)
                {
                    std::copy (io[c], io[c] + n, scratch[(size_t) c].begin());
                    work[c] = scratch[(size_t) c].data();
                }
                encode (work, numChannels, n);
                linear.process (work, numChannels, n, [&] { updateLinearKernel (numChannels); });
                delayDry (io, numChannels, n, linear.getLatencySamples());
            }
            else
            {
                // The bands fade back in when bypass is switched off.
                for (auto& b : bands)
                {
                    b.wet = { 0.0f, 0.0f };
                    b.resetDynamics();
                }
                dynamicDb = {};
                writeDry (io, numChannels, n);
            }
            done += n;
        }
    }

    double getSampleRate() const noexcept { return sampleRate; }

    /** How far each band's dynamics have moved its gain, in dB, at the end of the last block. */
    const std::array<float, kNumBands>& getDynamicGainDb() const noexcept { return dynamicDb; }

private:
    /** Second-order TPT state-variable filter: the band-limited key a dynamic band listens to. */
    struct Detector
    {
        double ic1 = 0.0, ic2 = 0.0;

        /** Returns the band-pass, low-pass or high-pass output for a = 1 / (1 + g (g + k)). */
        double tick (double x, double g, double k, double a, int output) noexcept
        {
            const double v3 = x - ic2;
            const double v1 = a * (ic1 + g * v3);
            const double v2 = ic2 + g * v1;
            ic1 = 2.0 * v1 - ic1;
            ic2 = 2.0 * v2 - ic2;
            return output == 0 ? v1 * k : (output == 1 ? v2 : x - k * v1 - v2);
        }
    };

    struct Band
    {
        bool built = false;
        FilterType type = FilterType::bell;
        int slope = 0;
        int count = 0;
        std::array<Coeffs, kMaxSections> current {}, target {}, step {};
        std::array<std::array<SectionState, kMaxSections>, kMaxChannels> state {};
        std::array<float, kMaxChannels> wet {}, wetTarget {};

        double logFreq = 0.0, gainDb = 0.0, logQ = 0.0; // smoothed
        bool designedValid = false;
        double designedLogFreq = 0.0, designedGain = 0.0, designedLogQ = 0.0;
        PhaseMode designedMode = PhaseMode::minimum;

        bool magnitudeValid = false;
        BandParams magnitudeFor {};

        // Dynamics: the detectors (one per channel plus the side chain), the RMS level, the gain
        // move, smoothed by attack and release, in dB.
        std::array<Detector, kMaxChannels + 1> detectors {};
        std::array<float, kMaxChannels + 1> power {};
        GainSmoother smoother;
        GainComputer computer;
        double dynDb = 0.0;
        float moveSign = -1.0f; // -1: the move cuts, +1: it boosts

        void resetDynamics() noexcept
        {
            detectors = {};
            power = {};
            smoother.state = 0.0f;
            dynDb = 0.0;
        }
    };

    static int effectiveSlope (const BandParams& p) noexcept { return typeUsesSlope (p.type) ? std::clamp (p.slope, 0, kNumSlopes - 1) : 0; }
    static double effectiveGain (const BandParams& p) noexcept { return typeUsesGain (p.type) ? (double) p.gainDb : 0.0; }

    bool applies (const BandParams& p, int channel, int numChannels) const noexcept
    {
        if (numChannels < 2 || params.channels == ChannelMode::stereo || p.placement == Placement::both)
            return true;
        return (p.placement == Placement::first) == (channel == 0);
    }

    //==============================================================================
    void switchPhase (int numChannels) noexcept
    {
        const bool fromIir = primed && activePhase != PhaseMode::linear;
        if (! primed)
            outputGain = std::pow (10.0f, params.outputDb / 20.0f);
        activePhase = params.phase;
        primed = true;
        if (fromIir && activePhase != PhaseMode::linear)
            return; // minimum <-> matched: the bands glide to their new coefficients, like any other change

        if (activePhase == PhaseMode::linear)
        {
            for (auto& b : bands)
                b.resetDynamics(); // linear phase keeps every band static
            dynamicDb = {};
            linear.reset();
            linearValid = false;
            updateLinearKernel (numChannels, true);
            return;
        }

        // Into minimum phase or matched: start every band settled, without fades (the latency jumps anyway).
        for (int i = 0; i < kNumBands; ++i)
        {
            auto& b = bands[(size_t) i];
            const auto& p = params.bands[(size_t) i];
            build (b, p);
            for (int c = 0; c < kMaxChannels; ++c)
                b.wet[(size_t) c] = p.on && applies (p, c, numChannels) ? 1.0f : 0.0f;
        }
    }

    void encode (float* const* io, int numChannels, int n) const noexcept
    {
        if (numChannels < 2 || params.channels != ChannelMode::midSide)
            return;
        for (int i = 0; i < n; ++i)
        {
            const float l = io[0][i], r = io[1][i];
            io[0][i] = 0.5f * (l + r);
            io[1][i] = 0.5f * (l - r);
        }
    }

    void decode (float* const* io, int numChannels, int n) const noexcept
    {
        if (numChannels < 2 || params.channels != ChannelMode::midSide)
            return;
        for (int i = 0; i < n; ++i)
        {
            const float m = io[0][i], s = io[1][i];
            io[0][i] = m + s;
            io[1][i] = m - s;
        }
    }

    void writeDry (float* const* io, int numChannels, int n) noexcept
    {
        for (int c = 0; c < numChannels; ++c)
        {
            auto& line = bypassLine[(size_t) c];
            for (int i = 0; i < n; ++i)
                line[(size_t) ((bypassWrite + i) & bypassMask)] = io[c][i];
        }
        bypassWrite = (bypassWrite + n) & bypassMask;
    }

    void delayDry (float* const* io, int numChannels, int n, int delay) noexcept
    {
        for (int c = 0; c < numChannels; ++c)
        {
            auto& line = bypassLine[(size_t) c];
            for (int i = 0; i < n; ++i)
            {
                const int w = (bypassWrite + i) & bypassMask;
                line[(size_t) w] = io[c][i];
                io[c][i] = line[(size_t) ((w - delay) & bypassMask)];
            }
        }
        bypassWrite = (bypassWrite + n) & bypassMask;
    }

    void processChunk (float* const* io, int numChannels, int n, AnalyzerSink* sink, bool haveSidechain) noexcept
    {
        writeDry (io, numChannels, n);
        if (sink != nullptr)
            mixToMono (io, numChannels, n, pre.data());

        encode (io, numChannels, n);
        if (activePhase == PhaseMode::linear)
            linear.process (io, numChannels, n, [&] { updateLinearKernel (numChannels); });
        else
        {
            // Dynamic bands listen to the input before any band has shaped it, so each one reacts
            // to its own range of the source, whatever the bands before it did.
            for (int c = 0; c < numChannels; ++c)
                std::copy (io[c], io[c] + n, keyInput[(size_t) c].begin());

            for (int start = 0; start < n; start += kSubBlock)
            {
                const int m = std::min (kSubBlock, n - start);
                for (int i = 0; i < kNumBands; ++i)
                {
                    detect (i, numChannels, start, m, haveSidechain);
                    processBand (bands[(size_t) i], params.bands[(size_t) i], io, numChannels, start, m);
                }
            }
        }
        decode (io, numChannels, n);

        const float target = std::pow (10.0f, params.outputDb / 20.0f);
        for (int i = 0; i < n; ++i)
        {
            outputGain += (target - outputGain) * outputCoeff;
            for (int c = 0; c < numChannels; ++c)
                io[c][i] *= outputGain;
        }

        if (sink != nullptr)
        {
            mixToMono (io, numChannels, n, post.data());
            sink->pushAnalysis (pre.data(), post.data(), n);
        }
    }

    static void mixToMono (float* const* io, int numChannels, int n, float* dest) noexcept
    {
        if (numChannels == 1)
            std::copy (io[0], io[0] + n, dest);
        else
            for (int i = 0; i < n; ++i)
                dest[i] = 0.5f * (io[0][i] + io[1][i]);
    }

    //==============================================================================
    // Minimum phase and matched: cascaded biquads with smoothed, interpolated coefficients.

    /** Sets the band's structure to its parameters, settled: smoothing done, coefficients final, state cleared. */
    void build (Band& b, const BandParams& p) noexcept
    {
        b.type = p.type;
        b.slope = effectiveSlope (p);
        b.built = true;
        b.logFreq = std::log ((double) p.freq);
        b.gainDb = effectiveGain (p);
        b.logQ = std::log ((double) p.q);
        b.resetDynamics();
        design (b, b.current);
        b.target = b.current;
        b.step = {};
        b.state = {};
    }

    int design (Band& b, std::array<Coeffs, kMaxSections>& out) noexcept
    {
        const double gain = std::clamp (b.gainDb + b.dynDb, -48.0, 48.0);
        const auto proto = makePrototype (b.type, gain, std::exp (b.logQ), b.slope);
        b.count = designBand (proto, b.type, activePhase, std::exp (b.logFreq), sampleRate, out);
        b.designedValid = true;
        b.designedLogFreq = b.logFreq;
        b.designedGain = gain;
        b.designedLogQ = b.logQ;
        b.designedMode = activePhase;
        return b.count;
    }

    static void smooth (double& value, double target, double alpha) noexcept
    {
        value += (target - value) * alpha;
        if (std::abs (target - value) < 1.0e-6)
            value = target;
    }

    void processBand (Band& b, const BandParams& p, float* const* io, int numChannels, int start, int m) noexcept
    {
        bool restructure = ! b.built || b.type != p.type || b.slope != effectiveSlope (p);
        bool sounding = false;
        for (int c = 0; c < numChannels; ++c)
            sounding = sounding || b.wet[(size_t) c] > 0.0f;

        // A new type or slope: fade the band out, swap the structure while it is silent, fade it in.
        bool settled = false;
        if (restructure && ! sounding)
        {
            build (b, p);
            restructure = false;
            settled = true;
        }

        bool wanted = false;
        for (int c = 0; c < numChannels; ++c)
        {
            b.wetTarget[(size_t) c] = p.on && ! restructure && applies (p, c, numChannels) ? 1.0f : 0.0f;
            wanted = wanted || b.wetTarget[(size_t) c] > 0.0f;
        }

        if (! sounding && ! wanted)
        {
            b.designedValid = false; // idle: it is rebuilt, settled, when it is next switched on
            b.resetDynamics();
            return;
        }

        bool moving = false;
        if (! sounding)
        {
            if (! settled)
                build (b, p); // switching on: start settled at the current settings
        }
        else if (! restructure)
        {
            const double alpha = 1.0 - std::exp (-(double) m * smoothingStep);
            smooth (b.logFreq, std::log ((double) p.freq), alpha);
            smooth (b.gainDb, effectiveGain (p), alpha);
            smooth (b.logQ, std::log ((double) p.q), alpha);

            if (! b.designedValid || b.designedMode != activePhase || b.designedLogFreq != b.logFreq
                || b.designedGain != std::clamp (b.gainDb + b.dynDb, -48.0, 48.0) || b.designedLogQ != b.logQ)
            {
                design (b, b.target);
                const double inv = 1.0 / m;
                for (int s = 0; s < b.count; ++s)
                {
                    const auto& from = b.current[(size_t) s];
                    const auto& to = b.target[(size_t) s];
                    b.step[(size_t) s] = { (to.b0 - from.b0) * inv, (to.b1 - from.b1) * inv, (to.b2 - from.b2) * inv,
                                           (to.a1 - from.a1) * inv, (to.a2 - from.a2) * inv };
                }
                moving = true;
            }
        }

        for (int c = 0; c < numChannels; ++c)
        {
            float& wet = b.wet[(size_t) c];
            const float wetTarget = b.wetTarget[(size_t) c];
            if (wet <= 0.0f && wetTarget <= 0.0f)
                continue;
            auto& state = b.state[(size_t) c];
            if (wet <= 0.0f)
                state = {}; // this channel is coming back from silence: no stale state

            auto coeffs = b.current;
            float* x = io[c] + start;
            for (int i = 0; i < m; ++i)
            {
                const double in = x[i];
                double y = in;
                for (int s = 0; s < b.count; ++s)
                {
                    y = state[(size_t) s].tick (coeffs[(size_t) s], y);
                    if (moving)
                    {
                        auto& k = coeffs[(size_t) s];
                        const auto& d = b.step[(size_t) s];
                        k.b0 += d.b0; k.b1 += d.b1; k.b2 += d.b2; k.a1 += d.a1; k.a2 += d.a2;
                    }
                }

                double mix = 1.0;
                if (wet != wetTarget || wet < 1.0f)
                {
                    wet = wet < wetTarget ? std::min (wetTarget, wet + fadeStep) : std::max (wetTarget, wet - fadeStep);
                    // Raised-cosine fade: a linear ramp's corners are audible when wet and dry differ in phase.
                    mix = 0.5 - 0.5 * std::cos (kPi * (double) wet);
                }
                x[i] = (float) (in + mix * (y - in));
            }
        }

        if (moving)
            b.current = b.target; // exact, whatever rounding the per-sample steps collected
    }

    //==============================================================================
    // Dynamics: the band-limited key's level drives a gain move, after the static gain's own glide.

    void detect (int index, int numChannels, int start, int m, bool haveSidechain) noexcept
    {
        auto& b = bands[(size_t) index];
        const auto& p = params.bands[(size_t) index];
        bool sounding = false;
        for (int c = 0; c < numChannels; ++c)
            sounding = sounding || b.wet[(size_t) c] > 0.0f || b.wetTarget[(size_t) c] > 0.0f;

        const bool active = bandIsDynamic (p, activePhase) && b.built && b.type == p.type && sounding;
        if (! active)
        {
            // Settings that stop the dynamics let the move release back to the static gain.
            if (b.dynDb != 0.0)
            {
                b.smoother.setTimes (p.attackMs, p.releaseMs, sampleRate);
                for (int i = 0; i < m; ++i)
                    b.smoother.process (0.0f);
                b.dynDb = std::abs (b.smoother.state) < 1.0e-4f ? 0.0 : -(double) b.moveSign * (double) b.smoother.state;
                if (b.dynDb == 0.0)
                    b.resetDynamics();
            }
            dynamicDb[(size_t) index] = (float) b.dynDb;
            return;
        }

        // The detector follows the band: a band pass at a bell's frequency and Q, a low pass under
        // a low shelf, a high pass over a high shelf. It uses the smoothed frequency, so it glides too.
        const int output = p.type == FilterType::bell ? 0 : (p.type == FilterType::lowShelf ? 1 : 2);
        const double fc = clampFrequency (std::exp (b.logFreq), sampleRate);
        const double g = std::tan (kPi * fc / sampleRate);
        const double k = output == 0 ? 1.0 / std::clamp (std::exp (b.logQ), 0.1, 40.0) : std::sqrt (2.0);
        const double a = 1.0 / (1.0 + g * (g + k));

        const float range = std::clamp (p.rangeDb, -kMaxRangeDb, kMaxRangeDb);
        b.computer.set (p.thresholdDb, p.ratio, kDynamicKneeDb);
        b.smoother.setTimes (p.attackMs, p.releaseMs, sampleRate);
        const bool fromSide = p.external && haveSidechain;

        for (int i = start; i < start + m; ++i)
        {
            float level = 0.0f;
            auto listen = [&] (int slot, float x)
            {
                const float y = (float) b.detectors[(size_t) slot].tick ((double) x, g, k, a, output);
                float& pw = b.power[(size_t) slot];
                pw = y * y + rmsCoeff * (pw - y * y);
                level = std::max (level, pw);
            };
            if (fromSide)
                listen (kMaxChannels, keySide[(size_t) i]);
            else
                for (int c = 0; c < numChannels; ++c)
                    if (applies (p, c, numChannels))
                        listen (c, keyInput[(size_t) c][(size_t) i]);

            // The move is smoothed as an amount of gain reduction, so attack always means "moving
            // away from the static gain", for a cut and for a boost alike. When the range changes
            // sign, the move releases to the static gain before it heads the other way.
            const float sign = range < 0.0f ? -1.0f : 1.0f;
            if (sign != b.moveSign && b.smoother.state > -1.0e-3f)
                b.moveSign = sign;
            const float reduction = sign == b.moveSign ? std::max (b.computer.gainDb (powerToDb (level)), -std::abs (range)) : 0.0f;
            b.smoother.process (reduction);
        }

        b.dynDb = -(double) b.moveSign * (double) b.smoother.state;
        dynamicDb[(size_t) index] = (float) b.dynDb;
    }

    //==============================================================================
    // Linear phase: the kernel is rebuilt (and crossfaded in) whenever the settings change.

    void updateLinearKernel (int numChannels, bool immediate = false) noexcept
    {
        if (! immediate && ! linear.canTakeKernel())
            return;
        if (linearValid && linearFor == params.bands && linearChannels == params.channels && linearNumChannels == numChannels)
            return;

        const int bins = linear.getNumBins();
        for (int i = 0; i < kNumBands; ++i)
        {
            const auto& p = params.bands[(size_t) i];
            auto& b = bands[(size_t) i];
            if (! p.on || (b.magnitudeValid && b.magnitudeFor == p))
                continue;
            const auto proto = makePrototype (p.type, effectiveGain (p), p.q, effectiveSlope (p));
            const double fc = clampFrequency (p.freq, sampleRate);
            auto& mag = bandMagnitude[(size_t) i];
            for (int k = 0; k < bins; ++k)
                mag[(size_t) k] = (float) std::sqrt (proto.magnitudeSquared (linear.binFrequency (k, sampleRate) / fc));
            b.magnitudeValid = true;
            b.magnitudeFor = p;
        }

        for (int c = 0; c < numChannels; ++c)
        {
            float* mag = linear.magnitude (c);
            std::fill (mag, mag + bins, 1.0f);
            for (int i = 0; i < kNumBands; ++i)
            {
                const auto& p = params.bands[(size_t) i];
                if (! p.on || ! applies (p, c, numChannels))
                    continue;
                const auto& bm = bandMagnitude[(size_t) i];
                for (int k = 0; k < bins; ++k)
                    mag[k] *= bm[(size_t) k];
            }
        }

        linear.commitKernels (numChannels, immediate);
        linearValid = true;
        linearFor = params.bands;
        linearChannels = params.channels;
        linearNumChannels = numChannels;
    }

    //==============================================================================
    EngineParams params;
    double sampleRate = 48000.0;
    PhaseMode activePhase = PhaseMode::minimum;
    bool primed = false;

    std::array<Band, kNumBands> bands {};
    double smoothingStep = 0.0;
    float fadeStep = 0.0f, outputGain = 1.0f, outputCoeff = 0.0f, rmsCoeff = 0.0f;
    std::array<float, kNumBands> dynamicDb {};
    std::array<std::vector<float>, kMaxChannels> keyInput;
    std::vector<float> keySide;

    LinearPhaseConvolver linear;
    std::array<std::vector<float>, kNumBands> bandMagnitude;
    bool linearValid = false;
    std::array<BandParams, kNumBands> linearFor {};
    ChannelMode linearChannels = ChannelMode::stereo;
    int linearNumChannels = 0;

    std::array<std::vector<float>, kMaxChannels> bypassLine, scratch;
    int bypassWrite = 0, bypassMask = 0;
    std::vector<float> pre, post;
};
} // namespace tide::dsp

#if defined(__clang__)
 #pragma clang diagnostic pop
#endif
