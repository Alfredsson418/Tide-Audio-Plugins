// Tide Align — the engine: the track's fractional delay, allpass and polarity, the live match
// against the key, the capture Analyse reads and the picture of the last hit.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Header-only, allocation-free after prepare() and independent of JUCE, so it can be tested and
// benchmarked on its own (see tests/DspTests.cpp).
#pragma once

#include "tide_dsp/Dynamics.h"
#include "tide_dsp/Filters.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <memory>
#include <vector>

namespace tide::dsp
{
// The fixed latency lets Align move a track earlier as well as later: at a delay of 0 the track
// comes out kLatencyMs (plus the interpolator's half length) late, and the host shifts it back.
inline constexpr double kLatencyMs = 10.0;
inline constexpr float kMinDelayMs = -10.0f, kMaxDelayMs = 20.0f;
inline constexpr float kMinPhaseHz = 20.0f, kMaxPhaseHz = 2000.0f;
inline constexpr double kSpeedOfSound = 343.0; // m/s at 20 °C, for the distance readouts

struct EngineParams
{
    float delayMs = 0.0f; // > 0 moves the track later, < 0 earlier
    bool invert = false;
    bool phase = false;   // the allpass is in
    float phaseHz = 200.0f; // where the allpass turns the phase by 180°
};

struct EngineMeters
{
    float trackPeak = 0.0f, keyPeak = 0.0f; // linear, this block, at the input
    float match = 0.0f;       // correlation of the track as it goes out with the key, -1..1
    bool matchValid = false;  // both were loud enough to say
};

/** Windowed-sinc coefficients for reading between samples. A track that is lined up to a
    fraction of a sample must not lose its top end on the way, which a short (cubic) interpolator
    would do at half a sample: 32 Kaiser-windowed taps keep it flat to about 0.9 of Nyquist. */
class SincTable
{
public:
    static constexpr int kTaps = 32, kHalf = kTaps / 2, kPhases = 512;
    /** The shortest delay the interpolator can read: the newest tap is the sample just written. */
    static constexpr int kMinDelay = kHalf - 1;

    void prepare()
    {
        coeffs.assign ((size_t) (kPhases + 1) * kTaps, 0.0f);
        for (int p = 0; p <= kPhases; ++p)
        {
            const double t = (double) p / kPhases;
            double sum = 0.0;
            double row[kTaps];
            for (int k = 0; k < kTaps; ++k)
            {
                const double x = (double) (k - kMinDelay) - t; // the tap's distance from the read point
                row[k] = sinc (x) * kaiser (x / (double) kHalf);
                sum += row[k];
            }
            for (int k = 0; k < kTaps; ++k)
                coeffs[(size_t) (p * kTaps + k)] = (float) (row[k] / sum); // unity gain at DC
        }
    }

    /** The taps for fraction t (0 <= t < 1), interpolated between the table's phases. */
    void taps (float t, float* out) const noexcept
    {
        const float pos = t * (float) kPhases;
        const int p = std::min ((int) pos, kPhases - 1);
        const float f = pos - (float) p;
        const float* a = coeffs.data() + p * kTaps;
        const float* b = a + kTaps;
        for (int k = 0; k < kTaps; ++k)
            out[k] = a[k] + f * (b[k] - a[k]);
    }

private:
    static double sinc (double x) { return std::abs (x) < 1.0e-9 ? 1.0 : std::sin (kPi * x) / (kPi * x); }

    static double besselI0 (double x)
    {
        double sum = 1.0, term = 1.0;
        for (int k = 1; k < 30; ++k)
        {
            term *= (x / (2.0 * k)) * (x / (2.0 * k));
            sum += term;
        }
        return sum;
    }

    static double kaiser (double u) // u in -1..1
    {
        constexpr double beta = 8.6;
        if (std::abs (u) >= 1.0)
            return 0.0;
        return besselI0 (beta * std::sqrt (1.0 - u * u)) / besselI0 (beta);
    }

    std::vector<float> coeffs;
};

class Engine
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr double kCaptureSeconds = 1.5; // what Analyse looks at: the last loud 1.5 s
    static constexpr double kScopePreMs = 5.0, kScopePostMs = 20.0; // the picture of the last hit

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        sinc.prepare();
        latency = (int) std::lround (kLatencyMs * 0.001 * sr) + SincTable::kMinDelay;
        maxDelay = delayToSamples (kMaxDelayMs);

        int size = 1;
        while (size < (int) std::ceil (maxDelay) + SincTable::kTaps + 2)
            size <<= 1;
        for (auto& line : lines)
            line.assign ((size_t) size, 0.0f);
        mask = size - 1;
        keyLine.prepare (latency);

        glideCoeff = timeConstantCoeff (15.0, sr);
        jumpSamples = (float) (0.001 * sr); // a change over 1 ms crossfades instead of gliding
        fadeLength = std::max (1, (int) std::lround (0.02 * sr));
        polarity.prepare (sr, 10.0);
        phaseMix.prepare (sr, 20.0);
        phaseHzCoeff = timeConstantCoeff (30.0, sr, kSubBlock);
        matchCoeff = timeConstantCoeff (250.0, sr);

        captureSize = (int) std::lround (kCaptureSeconds * sr);
        captureTrack.assign ((size_t) captureSize, 0.0f);
        captureKey.assign ((size_t) captureSize, 0.0f);

        scopePre = (int) std::lround (kScopePreMs * 0.001 * sr);
        scopeLength = scopePre + (int) std::lround (kScopePostMs * 0.001 * sr);
        scopeTrackRing.assign ((size_t) scopeLength, 0.0f);
        scopeKeyRing.assign ((size_t) scopeLength, 0.0f);
        scopeTrack = std::make_unique<std::atomic<float>[]> ((size_t) scopeLength);
        scopeKey = std::make_unique<std::atomic<float>[]> ((size_t) scopeLength);
        onsetFastRelease = timeConstantCoeff (5.0, sr);
        onsetSlowAttack = timeConstantCoeff (40.0, sr);
        onsetSlowRelease = timeConstantCoeff (150.0, sr);
        onsetHoldoff = (int) std::lround (0.12 * sr);

        reset();
    }

    void reset() noexcept
    {
        for (auto& line : lines)
            std::fill (line.begin(), line.end(), 0.0f);
        keyLine.clear();
        writePos = 0;
        currentDelay = targetDelay();
        fadeRemaining = 0;
        polarity.snap (params.invert ? -1.0f : 1.0f);
        phaseMix.snap (params.phase ? 1.0f : 0.0f);
        phaseHz = std::clamp (params.phaseHz, kMinPhaseHz, kMaxPhaseHz);
        configureAllpass();
        for (auto& a : allpass)
            a.reset();
        subBlockCount = 0;
        sxy = sxx = syy = 0.0f;
        captureWrite = 0;
        captureFilled.store (0, std::memory_order_relaxed);
        std::fill (scopeTrackRing.begin(), scopeTrackRing.end(), 0.0f);
        std::fill (scopeKeyRing.begin(), scopeKeyRing.end(), 0.0f);
        scopeWrite = 0;
        onsetFast = onsetSlow = 0.0f;
        postCountdown = -1;
        holdoff = 0;
    }

    void setParams (const EngineParams& p) noexcept { params = p; }

    /** Samples of latency to report to the host: a delay of 0 ms comes out this late. */
    int getLatencySamples() const noexcept { return latency; }
    double getSampleRate() const noexcept { return sr; }

    /** The total delay in samples (latency included) for a delay setting in ms. */
    float delayToSamples (float delayMs) const noexcept
    {
        return (float) latency + (float) (std::clamp (delayMs, kMinDelayMs, kMaxDelayMs) * 0.001 * sr);
    }

    /** In place. `sidechain` may be null (no key): the track is still delayed and turned, but
        nothing is measured or captured. */
    void process (float* const* channels, int numChannels, const float* const* sidechain, int numSidechain,
                  int numSamples, EngineMeters& meters) noexcept
    {
        numChannels = std::min (numChannels, kMaxChannels);
        const float target = targetDelay();
        polarity.setTarget (params.invert ? -1.0f : 1.0f);
        phaseMix.setTarget (params.phase ? 1.0f : 0.0f);
        const float phaseTarget = std::clamp (params.phaseHz, kMinPhaseHz, kMaxPhaseHz);
        const bool haveKey = sidechain != nullptr && numSidechain > 0;
        const float keyScale = haveKey ? 1.0f / (float) numSidechain : 0.0f;
        const float trackScale = 1.0f / (float) std::max (1, numChannels);

        float trackPeak = 0.0f, keyPeak = 0.0f;
        float tapsA[SincTable::kTaps], tapsB[SincTable::kTaps];

        // The capture holds only blocks where both tracks sound, so Analyse still finds the last
        // hits after the transport stops. The message thread freezes it to read it (tryFreezeCapture).
        captureWriting.store (true, std::memory_order_seq_cst);
        const bool captureOpen = haveKey && ! captureFrozen.load (std::memory_order_seq_cst);
        bool blockLoud = false;
        if (captureOpen)
        {
            float tp = 0.0f, kp = 0.0f;
            for (int i = 0; i < numSamples; ++i)
            {
                float t = 0.0f, k = 0.0f;
                for (int c = 0; c < numChannels; ++c)
                    t += channels[c][i];
                for (int c = 0; c < numSidechain; ++c)
                    k += sidechain[c][i];
                tp = std::max (tp, std::abs (t * trackScale));
                kp = std::max (kp, std::abs (k * keyScale));
            }
            blockLoud = tp > kCaptureGate && kp > kCaptureGate;
        }

        for (int i = 0; i < numSamples; ++i)
        {
            if ((subBlockCount++ & (kSubBlock - 1)) == 0)
            {
                phaseHz = phaseTarget + phaseHzCoeff * (phaseHz - phaseTarget);
                configureAllpass();
            }

            // Delay: small changes glide, jumps crossfade between two read heads.
            if (fadeRemaining == 0 && std::abs (target - currentDelay) > jumpSamples)
            {
                fadeFrom = currentDelay;
                currentDelay = target;
                fadeRemaining = fadeLength;
            }
            else if (fadeRemaining == 0)
            {
                currentDelay = target + glideCoeff * (currentDelay - target);
                if (std::abs (currentDelay - target) < 1.0e-4f)
                    currentDelay = target;
            }

            float trackIn = 0.0f;
            for (int c = 0; c < numChannels; ++c)
            {
                trackIn += channels[c][i];
                lines[(size_t) c][(size_t) writePos] = channels[c][i];
            }
            trackIn *= trackScale;
            trackPeak = std::max (trackPeak, std::abs (trackIn));

            const int wholeA = (int) currentDelay;
            sinc.taps (currentDelay - (float) wholeA, tapsA);
            int wholeB = 0;
            float fade = 1.0f;
            if (fadeRemaining > 0)
            {
                wholeB = (int) fadeFrom;
                sinc.taps (fadeFrom - (float) wholeB, tapsB);
                fade = 1.0f - (float) fadeRemaining / (float) fadeLength; // weight of the new head
                --fadeRemaining;
            }

            const float pol = polarity.next();
            const float mix = phaseMix.next();
            float out = 0.0f;
            for (int c = 0; c < numChannels; ++c)
            {
                float y = read (lines[(size_t) c], wholeA, tapsA);
                if (fade < 1.0f)
                    y = fade * y + (1.0f - fade) * read (lines[(size_t) c], wholeB, tapsB);
                const float ap = allpass[(size_t) c].process<FilterMode::allpass> (y);
                y = pol * (y + mix * (ap - y));
                channels[c][i] = y;
                out += y;
            }
            out *= trackScale;
            writePos = (writePos + 1) & mask;

            if (! haveKey)
                continue;

            float keyIn = 0.0f;
            for (int c = 0; c < numSidechain; ++c)
                keyIn += sidechain[c][i];
            keyIn *= keyScale;
            keyPeak = std::max (keyPeak, std::abs (keyIn));
            const float key = keyLine.process (keyIn, latency); // in step with a delay of 0

            sxy = out * key + matchCoeff * (sxy - out * key);
            sxx = out * out + matchCoeff * (sxx - out * out);
            syy = key * key + matchCoeff * (syy - key * key);

            if (blockLoud)
            {
                captureTrack[(size_t) captureWrite] = trackIn;
                captureKey[(size_t) captureWrite] = keyIn;
                captureWrite = captureWrite + 1 == captureSize ? 0 : captureWrite + 1;
                const int filled = captureFilled.load (std::memory_order_relaxed);
                if (filled < captureSize)
                    captureFilled.store (filled + 1, std::memory_order_relaxed);
            }

            trackScope (out, key);
        }
        captureWriting.store (false, std::memory_order_seq_cst);

        meters.trackPeak = trackPeak;
        meters.keyPeak = keyPeak;
        meters.matchValid = haveKey && sxx > kMatchFloor && syy > kMatchFloor;
        meters.match = meters.matchValid ? std::clamp (sxy / std::sqrt (sxx * syy), -1.0f, 1.0f) : 0.0f;
    }

    /** Bypassed: the track keeps its latency (so it stays in time with the rest) but nothing else. */
    void processBypassed (float* const* channels, int numChannels, int numSamples) noexcept
    {
        numChannels = std::min (numChannels, kMaxChannels);
        for (int i = 0; i < numSamples; ++i)
        {
            for (int c = 0; c < numChannels; ++c)
            {
                auto& line = lines[(size_t) c];
                line[(size_t) writePos] = channels[c][i];
                channels[c][i] = line[(size_t) ((writePos - latency) & mask)];
            }
            writePos = (writePos + 1) & mask;
        }
    }

    //==============================================================================
    // The capture, read by the message thread. Freeze it, copy it, release it: while it is frozen
    // the audio thread leaves it alone, and it never waits for the message thread.

    /** Asks the audio thread to stop writing; true once it has (call again until it is). */
    bool tryFreezeCapture() noexcept
    {
        captureFrozen.store (true, std::memory_order_seq_cst);
        return ! captureWriting.load (std::memory_order_seq_cst);
    }

    /** Only between a successful tryFreezeCapture() and releaseCapture(): the capture, oldest first. */
    void copyCapture (std::vector<float>& track, std::vector<float>& key) const
    {
        const int filled = captureFilled.load (std::memory_order_relaxed);
        track.resize ((size_t) filled);
        key.resize ((size_t) filled);
        int from = filled < captureSize ? 0 : captureWrite;
        for (int i = 0; i < filled; ++i)
        {
            track[(size_t) i] = captureTrack[(size_t) from];
            key[(size_t) i] = captureKey[(size_t) from];
            from = from + 1 == captureSize ? 0 : from + 1;
        }
    }

    void releaseCapture() noexcept { captureFrozen.store (false, std::memory_order_seq_cst); }

    /** How full the capture is, 0..1 (any thread). */
    float captureFill() const noexcept
    {
        return captureSize > 0 ? (float) captureFilled.load (std::memory_order_relaxed) / (float) captureSize : 0.0f;
    }

    //==============================================================================
    // The last hit on the key, with the track as it goes out, both in step (any thread reads).

    int getScopeLength() const noexcept { return scopeLength; }
    int getScopePre() const noexcept { return scopePre; }
    std::uint32_t getScopeSerial() const noexcept { return scopeSeq.load (std::memory_order_acquire); }

    /** Copies the last hit; false if none yet, or if a new one was being written (try next frame). */
    bool readScope (std::vector<float>& track, std::vector<float>& key) const
    {
        const auto before = scopeSeq.load (std::memory_order_acquire);
        if (before == 0 || (before & 1u) != 0)
            return false;
        track.resize ((size_t) scopeLength);
        key.resize ((size_t) scopeLength);
        for (int i = 0; i < scopeLength; ++i)
        {
            track[(size_t) i] = scopeTrack[(size_t) i].load (std::memory_order_relaxed);
            key[(size_t) i] = scopeKey[(size_t) i].load (std::memory_order_relaxed);
        }
        std::atomic_thread_fence (std::memory_order_acquire);
        return scopeSeq.load (std::memory_order_relaxed) == before;
    }

private:
    static constexpr int kSubBlock = 16;
    static constexpr float kCaptureGate = 0.00316f; // -50 dBFS
    static constexpr float kMatchFloor = 1.0e-6f;   // -60 dBFS mean square
    static constexpr float kOnsetRatio = 4.0f;      // 12 dB over the slow envelope
    static constexpr float kOnsetFloor = 0.01f;     // -40 dBFS

    float targetDelay() const noexcept
    {
        return std::clamp (delayToSamples (params.delayMs), (float) SincTable::kMinDelay, maxDelay);
    }

    float read (const std::vector<float>& line, int whole, const float* taps) const noexcept
    {
        // Tap k reads the sample `whole - kMinDelay + k` samples before the one just written.
        const int newest = writePos - whole + SincTable::kMinDelay;
        float acc = 0.0f;
        for (int k = 0; k < SincTable::kTaps; ++k)
            acc += taps[k] * line[(size_t) ((newest - k) & mask)];
        return acc;
    }

    void configureAllpass() noexcept
    {
        const float g = prewarp (phaseHz, sr);
        for (auto& a : allpass)
            a.configure (2, g, 0.7071f);
    }

    void trackScope (float out, float key) noexcept
    {
        scopeTrackRing[(size_t) scopeWrite] = out;
        scopeKeyRing[(size_t) scopeWrite] = key;
        scopeWrite = scopeWrite + 1 == scopeLength ? 0 : scopeWrite + 1;

        const float m = std::abs (key);
        onsetFast = m > onsetFast ? m : m + onsetFastRelease * (onsetFast - m);
        onsetSlow = m + (m > onsetSlow ? onsetSlowAttack : onsetSlowRelease) * (onsetSlow - m);
        if (holdoff > 0)
            --holdoff;
        if (postCountdown < 0 && holdoff == 0 && onsetFast > kOnsetFloor && onsetFast > kOnsetRatio * onsetSlow)
        {
            postCountdown = scopeLength - scopePre;
            holdoff = onsetHoldoff;
        }
        if (postCountdown > 0 && --postCountdown == 0)
        {
            publishScope();
            postCountdown = -1;
        }
    }

    void publishScope() noexcept
    {
        const auto seq = scopeSeq.load (std::memory_order_relaxed);
        scopeSeq.store (seq + 1, std::memory_order_relaxed);
        std::atomic_thread_fence (std::memory_order_release);
        int from = scopeWrite; // the oldest sample in the ring
        for (int i = 0; i < scopeLength; ++i)
        {
            scopeTrack[(size_t) i].store (scopeTrackRing[(size_t) from], std::memory_order_relaxed);
            scopeKey[(size_t) i].store (scopeKeyRing[(size_t) from], std::memory_order_relaxed);
            from = from + 1 == scopeLength ? 0 : from + 1;
        }
        scopeSeq.store (seq + 2, std::memory_order_release);
    }

    double sr = 48000.0;
    EngineParams params;
    SincTable sinc;
    int latency = 0;
    float maxDelay = 0.0f;

    std::vector<float> lines[kMaxChannels];
    int mask = 0, writePos = 0;
    DelayLine keyLine;

    float currentDelay = 0.0f, fadeFrom = 0.0f, glideCoeff = 0.0f, jumpSamples = 1.0f;
    int fadeRemaining = 0, fadeLength = 1;
    LinearSmoother polarity, phaseMix;
    float phaseHz = 200.0f, phaseHzCoeff = 0.0f;
    Section allpass[kMaxChannels];
    int subBlockCount = 0;

    float sxy = 0.0f, sxx = 0.0f, syy = 0.0f, matchCoeff = 0.0f;

    std::vector<float> captureTrack, captureKey;
    int captureSize = 0, captureWrite = 0;
    std::atomic<int> captureFilled { 0 };
    std::atomic<bool> captureFrozen { false }, captureWriting { false };

    std::vector<float> scopeTrackRing, scopeKeyRing;
    std::unique_ptr<std::atomic<float>[]> scopeTrack, scopeKey;
    int scopeLength = 0, scopePre = 0, scopeWrite = 0;
    std::atomic<std::uint32_t> scopeSeq { 0 };
    float onsetFast = 0.0f, onsetSlow = 0.0f, onsetFastRelease = 0.0f, onsetSlowAttack = 0.0f, onsetSlowRelease = 0.0f;
    int postCountdown = -1, holdoff = 0, onsetHoldoff = 1;
};

} // namespace tide::dsp
