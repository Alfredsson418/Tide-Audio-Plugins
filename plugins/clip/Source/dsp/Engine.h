// Tide Clip — the engine: drive, an oversampled clipper with a variable knee, the output, the mix
// and the "clipped" listen.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Header-only, allocation-free after prepare() and independent of JUCE, so it can be tested and
// benchmarked on its own (see tests/DspTests.cpp).
#pragma once

#include "tide_dsp/Constants.h"
#include "tide_dsp/Dynamics.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace tide::dsp
{
inline constexpr int kNumOversampling = 5; // off, 2x, 4x, 8x, 16x: the choice parameter's order
inline constexpr float kMaxDriveDb = 24.0f, kMinCeilingDb = -24.0f, kMaxCeilingDb = 0.0f;

struct EngineParams
{
    float driveDb = 0.0f;
    float ceilingDb = -0.3f;
    float softness = 0.3f;  // 0 hard .. 1 the knee spans the whole way up to the ceiling
    int oversampling = 2;   // 0..4: 1x, 2x, 4x, 8x, 16x
    float outputDb = 0.0f;
    bool match = false;     // turn the output down by the drive, to compare at the same level
    float mix = 1.0f;
    bool listenClipped = false; // hear only what the clipper takes off, at the input's level
    bool hardCeiling = false;   // a last clip at the base rate: not a sample over the ceiling
};

struct EngineMeters
{
    float clipDb = 0.0f;  // the most the peaks were brought down in this block, >= 0
    float inPeak = 0.0f;  // driven, before the clipper (linear)
    float outPeak = 0.0f; // the plug-in's output (linear)
};

/** Gets the waveform display's data: one call per kChunkMs, both peaks linear, in step. */
struct ChunkSink
{
    virtual ~ChunkSink() = default;
    virtual void pushChunk (float drivenPeak, float clippedPeak) noexcept = 0;
};

/** The clipper's curve, for a level relative to the ceiling: straight up to 1 - k, then a
    quadratic knee that meets the ceiling at 1 + k with a flat tangent, then flat. k = 0 is a hard
    clip; the knee is smooth (no corner) for any k > 0, which keeps the upper harmonics down. */
inline float clipCurve (float x, float k) noexcept
{
    const float a = std::abs (x);
    if (a <= 1.0f - k)
        return x;
    const float d = a - (1.0f - k);
    const float y = a >= 1.0f + k ? 1.0f : a - d * d / (4.0f * k);
    return x < 0.0f ? -y : y;
}

/** Kaiser-windowed half-band low-pass, cutoff at a quarter of its rate. Every second tap away
    from the centre is zero, which the polyphase stages below skip. */
inline std::vector<double> halfband (int taps, double beta)
{
    auto i0 = [] (double x) {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 40; ++k)
        {
            term *= (x / (2.0 * k)) * (x / (2.0 * k));
            sum += term;
        }
        return sum;
    };
    const int c = (taps - 1) / 2;
    std::vector<double> h ((size_t) taps, 0.0);
    double odd = 0.0;
    for (int k = 0; k < taps; ++k)
    {
        const int j = k - c;
        if (j == 0 || j % 2 == 0)
            continue;
        const double u = (double) j / (double) (c + 1);
        h[(size_t) k] = std::sin (kPi * j / 2.0) / (kPi * j) * i0 (beta * std::sqrt (1.0 - u * u)) / i0 (beta);
        odd += h[(size_t) k];
    }
    for (auto& v : h)
        v *= 0.5 / odd; // the odd taps sum to a half exactly: flat at DC through both phases
    h[(size_t) c] = 0.5;
    return h;
}

/** One 2x stage: interpolation up and decimation down with the same half-band. Its round trip
    delays by the filter's centre, (taps - 1) / 2 samples at its lower rate. */
class HalfbandStage
{
public:
    void prepare (const std::vector<double>& h)
    {
        const int n = (int) h.size();
        centre = (n - 1) / 2;
        for (int p = 0; p < 2; ++p)
        {
            phase[p].clear();
            for (int k = p; k < n; k += 2)
                if (h[(size_t) k] != 0.0)
                    phase[p].push_back ({ (k - p) / 2, (float) (2.0 * h[(size_t) k]) });
        }
        down.clear();
        for (int k = 0; k < n; ++k)
            if (h[(size_t) k] != 0.0)
                down.push_back ({ k, (float) h[(size_t) k] });
        upLength = centre + 2;
        downLength = n + 1;
        upHistory.assign ((size_t) upLength * 2, 0.0f);
        downHistory.assign ((size_t) downLength * 2, 0.0f);
        reset();
    }

    void reset() noexcept
    {
        std::fill (upHistory.begin(), upHistory.end(), 0.0f);
        std::fill (downHistory.begin(), downHistory.end(), 0.0f);
        upPos = downPos = 0;
    }

    /** One sample in, two out (at twice the rate). */
    inline void up (float x, float& y0, float& y1) noexcept
    {
        // The history is stored twice over, so a run of taps never wraps.
        upPos = upPos == 0 ? upLength - 1 : upPos - 1;
        upHistory[(size_t) upPos] = upHistory[(size_t) (upPos + upLength)] = x;
        const float* hist = upHistory.data() + upPos; // hist[d] = x[n - d]
        y0 = dot (phase[0], hist);
        y1 = dot (phase[1], hist);
    }

    /** Two samples in (the earlier first), one out. */
    inline float down2 (float a, float b) noexcept
    {
        push (a);
        const float* hist = downHistory.data() + downPos; // hist[k] = w[2n - k]
        float acc = 0.0f;
        for (const auto& t : down)
            acc += t.coeff * hist[t.offset];
        push (b);
        return acc;
    }

    int getCentre() const noexcept { return centre; }

private:
    struct Tap
    {
        int offset;
        float coeff;
    };

    static inline float dot (const std::vector<Tap>& taps, const float* hist) noexcept
    {
        float acc = 0.0f;
        for (const auto& t : taps)
            acc += t.coeff * hist[t.offset];
        return acc;
    }

    inline void push (float v) noexcept
    {
        downPos = downPos == 0 ? downLength - 1 : downPos - 1;
        downHistory[(size_t) downPos] = downHistory[(size_t) (downPos + downLength)] = v;
    }

    std::vector<Tap> phase[2], down;
    std::vector<float> upHistory, downHistory;
    int upLength = 1, downLength = 1, upPos = 0, downPos = 0, centre = 0;
};

inline constexpr int kMaxStages = kNumOversampling - 1; // 16x

/** The half-band of each stage, the first (at the base rate) the longest: later stages only have
    to keep out images an octave or more away. Lengths are such that every round trip is a whole
    number of base-rate samples. */
inline constexpr int kStageTaps[kMaxStages] = { 95, 33, 17, 17 };
inline constexpr double kStageBeta[kMaxStages] = { 9.0, 8.0, 7.0, 7.0 };

/** Latency of a chain of `stages` 2x stages, in base-rate samples. */
constexpr int chainLatency (int stages) noexcept
{
    int total = 0;
    for (int s = 0; s < stages; ++s)
        total += ((kStageTaps[s] - 1) / 2) >> s; // the stage's centre, at its lower rate
    return total;
}

class Engine
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr double kChunkMs = 5.0; // one waveform column

    /** Every choice is padded to the longest, so the latency never changes with the setting. */
    static constexpr int kLatency = chainLatency (kMaxStages);

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        for (int s = 0; s < kMaxStages; ++s)
        {
            const auto h = halfband (kStageTaps[s], kStageBeta[s]);
            for (auto& chain : chains)
                for (auto& ch : chain.channels)
                    ch.stages[(size_t) s].prepare (h);
        }
        for (auto& chain : chains)
            for (auto& ch : chain.channels)
                ch.pad.prepare (kLatency);
        for (auto& d : dryLine)
            d.prepare (kLatency);
        for (auto& d : drivenLine)
            d.prepare (kLatency);

        for (auto* s : { &drive, &ceiling, &output, &mixSmooth })
            s->prepare (sr, 20.0);
        listen.prepare (sr, 20.0);
        fadeLength = std::max (1, (int) std::lround (0.02 * sr));
        softCoeff = timeConstantCoeff (20.0, sr);
        chunkLength = std::max (1, (int) std::lround (kChunkMs * 0.001 * sr));
        reset();
    }

    void reset() noexcept
    {
        for (auto& chain : chains)
            resetChain (chain);
        for (auto& d : dryLine)
            d.clear();
        for (auto& d : drivenLine)
            d.clear();
        audible = std::clamp (params.oversampling, 0, kNumOversampling - 1);
        incoming = -1;
        fadeRemaining = primeRemaining = 0;
        drive.snap (dbToGain (params.driveDb));
        ceiling.snap (dbToGain (params.ceilingDb));
        output.snap (outputGain());
        mixSmooth.snap (params.mix);
        listen.snap (params.listenClipped ? 1.0f : 0.0f);
        knee = std::clamp (params.softness, 0.0f, 1.0f);
        chunkCount = 0;
        chunkIn = chunkOut = 0.0f;
    }

    void setParams (const EngineParams& p) noexcept { params = p; }
    int getLatencySamples() const noexcept { return kLatency; }
    double getSampleRate() const noexcept { return sr; }

    /** In place. */
    void process (float* const* channels, int numChannels, int numSamples, EngineMeters& meters,
                  ChunkSink* sink = nullptr) noexcept
    {
        numChannels = std::min (numChannels, kMaxChannels);
        drive.setTarget (dbToGain (params.driveDb));
        ceiling.setTarget (dbToGain (std::clamp (params.ceilingDb, kMinCeilingDb, kMaxCeilingDb)));
        output.setTarget (outputGain());
        mixSmooth.setTarget (std::clamp (params.mix, 0.0f, 1.0f));
        listen.setTarget (params.listenClipped ? 1.0f : 0.0f);
        const float kneeTarget = std::clamp (params.softness, 0.0f, 1.0f);

        // A new oversampling choice runs unheard until its filters are full, then fades in over
        // the one it replaces. Both are padded to the same latency: they line up sample for sample.
        const int wanted = std::clamp (params.oversampling, 0, kNumOversampling - 1);
        if (wanted == audible)
            incoming = -1;
        else if (wanted != incoming)
        {
            incoming = wanted;
            resetChain (chains[(size_t) incoming]);
            primeRemaining = 2 * kLatency + 16;
            fadeRemaining = fadeLength;
        }
        const bool hard = params.hardCeiling;

        float maxIn = 0.0f, maxClipped = 0.0f, maxOut = 0.0f;
        for (int i = 0; i < numSamples; ++i)
        {
            const float g = drive.next();
            const float c = ceiling.next();
            const float out = output.next();
            const float wet = mixSmooth.next();
            const float l = listen.next();
            knee = kneeTarget + softCoeff * (knee - kneeTarget);
            float fade = 0.0f; // weight of the incoming chain
            if (incoming >= 0)
            {
                if (primeRemaining > 0)
                    --primeRemaining;
                else
                    fade = 1.0f - (float) --fadeRemaining / (float) fadeLength;
            }
            const float mix = wet + l * (1.0f - wet); // listening to the clipped part is all wet

            float sampleIn = 0.0f, sampleClipped = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float x = channels[ch][i];
                const float driven = x * g;
                float clipped = run (chains[(size_t) audible].channels[(size_t) ch], audible, driven, c);
                if (incoming >= 0)
                {
                    const float next = run (chains[(size_t) incoming].channels[(size_t) ch], incoming, driven, c);
                    clipped += fade * (next - clipped);
                }
                // The filters on the way down ring past the ceiling (up to about 2 dB, driven hard).
                // A last clip at the base rate stops that, but aliases again: the user's choice.
                if (hard)
                    clipped = std::clamp (clipped, -c, c);

                const float drivenLate = drivenLine[(size_t) ch].process (driven, kLatency);
                const float dryLate = dryLine[(size_t) ch].process (x, kLatency);
                // What was taken off, at the input's level (before the drive): with the clipped
                // signal taken back down by the drive, it adds up to the dry input again.
                const float delta = (drivenLate - clipped) / g;
                const float y = out * clipped + l * (delta - out * clipped);
                channels[ch][i] = dryLate + mix * (y - dryLate);

                sampleIn = std::max (sampleIn, std::abs (drivenLate));
                sampleClipped = std::max (sampleClipped, std::abs (clipped));
                maxOut = std::max (maxOut, std::abs (channels[ch][i]));
            }
            maxIn = std::max (maxIn, sampleIn);
            maxClipped = std::max (maxClipped, sampleClipped);
            if (incoming >= 0 && primeRemaining == 0 && fadeRemaining == 0)
            {
                audible = incoming;
                incoming = -1;
            }

            chunkIn = std::max (chunkIn, sampleIn);
            chunkOut = std::max (chunkOut, sampleClipped);
            if (++chunkCount >= chunkLength)
            {
                if (sink != nullptr)
                    sink->pushChunk (chunkIn, chunkOut);
                chunkCount = 0;
                chunkIn = chunkOut = 0.0f;
            }
        }

        meters.inPeak = maxIn;
        meters.outPeak = maxOut;
        meters.clipDb = maxIn > 1.0e-6f && maxClipped > 1.0e-9f ? std::max (0.0f, 20.0f * std::log10 (maxIn / maxClipped)) : 0.0f;
    }

private:
    struct Channel
    {
        std::array<HalfbandStage, kMaxStages> stages;
        DelayLine pad;
    };
    struct Chain
    {
        std::array<Channel, kMaxChannels> channels;
    };

    float outputGain() const noexcept { return dbToGain (params.outputDb - (params.match ? params.driveDb : 0.0f)); }

    static void resetChain (Chain& chain) noexcept
    {
        for (auto& ch : chain.channels)
        {
            for (auto& s : ch.stages)
                s.reset();
            ch.pad.clear();
        }
    }

    /** One base-rate sample through a chain of `stages` 2x stages: up, the curve at the top rate,
        down, then the padding to kLatency. Each stage takes its samples oldest first. */
    inline float run (Channel& ch, int stages, float x, float c) noexcept
    {
        float a[1 << kMaxStages], b[1 << kMaxStages];
        float* src = a;
        float* dst = b;
        src[0] = x;
        int n = 1;
        for (int s = 0; s < stages; ++s)
        {
            for (int j = 0; j < n; ++j)
                ch.stages[(size_t) s].up (src[j], dst[2 * j], dst[2 * j + 1]);
            std::swap (src, dst);
            n *= 2;
        }
        const float inv = 1.0f / c;
        for (int j = 0; j < n; ++j)
            src[j] = c * clipCurve (src[j] * inv, knee);
        for (int s = stages - 1; s >= 0; --s)
        {
            n /= 2;
            for (int j = 0; j < n; ++j)
                dst[j] = ch.stages[(size_t) s].down2 (src[2 * j], src[2 * j + 1]);
            std::swap (src, dst);
        }
        return ch.pad.process (src[0], kLatency - chainLatency (stages));
    }

    double sr = 48000.0;
    EngineParams params;
    std::array<Chain, kNumOversampling> chains;
    std::array<DelayLine, kMaxChannels> dryLine, drivenLine;
    int audible = 2, incoming = -1, fadeRemaining = 0, primeRemaining = 0, fadeLength = 1;
    LinearSmoother drive, ceiling, output, mixSmooth, listen;
    float knee = 0.3f, softCoeff = 0.0f;
    int chunkLength = 1, chunkCount = 0;
    float chunkIn = 0.0f, chunkOut = 0.0f;
};

} // namespace tide::dsp
