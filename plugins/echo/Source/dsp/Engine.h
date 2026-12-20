// Tide Echo — the complete audio engine, independent of JUCE.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Signal flow:
//
//   in L ──┬──────────────────────────────────────────────────────────── dry ──┐
//          └─► + ─► low cut ─► high cut ─► limit ─► delay L (tL) ──┬─► duck ─► width ─► wet ─┴─► out
//              ▲                                                   │
//              └──────────────── feedback (own line, or the other ─┘
//                                line in ping-pong mode)
//   (the right channel is the same with delay time tR)
//
//   key (dry input, or the external side chain) ─► peak ─► duck curve ─► attack/release ─► duck
//
// The filters sit inside the loop, on what is written into the lines, so every repeat is
// filtered once more than the one before: the nth repeat has the response H(f)^n.
//
// Real-time safety: prepare() is the only function that allocates. process() does no
// allocation, locking or I/O, and its cost does not depend on the parameter values.
#pragma once

#include "Blocks.h"

#include <array>
#include <cmath>

namespace tide::dsp
{
/** Note values for tempo sync, in quarter notes, shortest first. The list order is saved in
    sessions (the "note" choice parameter): append only, never reorder. */
inline constexpr std::array<float, 18> kNoteBeats { 1.0f / 16.0f, 1.0f / 12.0f, 1.0f / 8.0f, 1.0f / 6.0f, 3.0f / 16.0f, 0.25f,
                                                    1.0f / 3.0f, 0.375f, 0.5f, 2.0f / 3.0f, 0.75f, 1.0f,
                                                    4.0f / 3.0f, 1.5f, 2.0f, 8.0f / 3.0f, 3.0f, 4.0f };

enum class Mode { stereo = 0, pingPong = 1 };

struct EngineParams
{
    bool sync = true;
    float timeMs = 375.0f; // used when sync is off
    int note = 10;         // index into kNoteBeats, used when sync is on (1/8 dotted)
    float bpm = 120.0f;    // host tempo
    float offset = 0.0f;   // -0.5..0.5: the right channel's time is time * (1 + offset)
    Mode mode = Mode::stereo;
    float feedback = 0.4f; // 0..1

    bool lowCutOn = true, highCutOn = true;
    float lowCutHz = 150.0f, highCutHz = 6000.0f;

    bool external = false;         // duck from the side-chain input instead of the dry signal
    float duckDb = 0.0f;           // depth, 0..kMaxDuckDb
    float duckThresholdDb = -30.0f;
    float duckReleaseMs = 250.0f;

    float width = 1.0f; // 0..1, of the repeats
    float mix = 0.3f;   // 0..1: dry at full level up to 0.5, wet at full level from 0.5
};

struct EngineMeters
{
    float maxDuckDb = 0.0f;     // positive dB, largest in the block
    float maxKeyDb = -120.0f;   // what the ducker listens to
    float maxInputDb = -120.0f; // what goes into the delay lines from outside (not the feedback)
    float maxWetDb = -120.0f;   // the repeats, after ducking
    float maxWetRiseDb = 0.0f;  // how sharply the repeats got louder: their fast envelope over their slow one, largest in the block
};

/** Delay times in ms for both channels, as the engine will use them. */
struct DelayTimes
{
    float leftMs, rightMs;
};

class Engine
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr int kSubBlock = 32;
    static constexpr float kMinTimeMs = 1.0f;
    static constexpr float kMaxTimeMs = 2500.0f; // the free time control
    /** Longest delay the lines hold: a synced whole note at 40 bpm. Longer settings are clamped. */
    static constexpr float kMaxDelayMs = 6000.0f;
    static constexpr float kMaxOffset = 0.5f;
    static constexpr float kMaxDuckDb = 40.0f;
    static constexpr float kDuckAttackMs = 5.0f;
    /** The wet rise meter: a peak envelope that falls fast, over one that rises and falls slowly.
        Below kRiseFloor (-80 dB) the repeats are silence and count as no rise. */
    static constexpr float kRiseFastReleaseMs = 30.0f, kRiseSlowAttackMs = 50.0f, kRiseSlowReleaseMs = 300.0f;
    static constexpr float kRiseFloor = 1.0e-4f;
    /** The duck reaches its full depth this far above the threshold, along a smooth curve. */
    static constexpr float kDuckRangeDb = 12.0f;
    /** Small delay-time changes (a knob being turned, tempo drift) glide like tape, bending the
        pitch a little instead of clicking. Two one-pole stages of this time constant: with one,
        the read speed (the pitch) would itself jump when the glide starts. */
    static constexpr float kTimeGlideMs = 30.0f;
    /** A bigger jump (a new note value, a typed time, a preset) would bend the pitch by octaves
        if it glided, so the repeats crossfade from the old time to the new one instead. */
    static constexpr float kTimeJumpMs = 30.0f;
    static constexpr float kTimeFadeMs = 50.0f;
    static constexpr float kFrequencyGlideMs = 20.0f;
    static constexpr float kFadeMs = 20.0f; // gains, filter on/off, mode changes

    static DelayTimes delayTimes (const EngineParams& p) noexcept
    {
        const float bpm = std::clamp (p.bpm, 20.0f, 999.0f);
        const float beats = kNoteBeats[(size_t) std::clamp (p.note, 0, (int) kNoteBeats.size() - 1)];
        const float base = p.sync ? 60000.0f / bpm * beats : p.timeMs;
        const float offset = std::clamp (p.offset, -kMaxOffset, kMaxOffset);
        return { std::clamp (base, kMinTimeMs, kMaxDelayMs), std::clamp (base * (1.0f + offset), kMinTimeMs, kMaxDelayMs) };
    }

    /** Dry and wet gains for a mix of 0..1: both at unity at 50 %. */
    static void mixGains (float mix, float& dry, float& wet) noexcept
    {
        mix = std::clamp (mix, 0.0f, 1.0f);
        dry = std::min (1.0f, 2.0f * (1.0f - mix));
        wet = std::min (1.0f, 2.0f * mix);
    }

    /** One repeat of an impulse fed to both inputs, before mix, width and ducking. */
    struct Tap
    {
        float seconds;
        int channel; // 0 left, 1 right
        float gain;  // from the feedback alone; the filters take more off each repeat
    };

    /** The repeats an impulse produces, earliest first per channel, up to maxSeconds or
        maxTaps, stopping once they are 60 dB down. Returns how many were written. */
    static int taps (const EngineParams& p, float maxSeconds, Tap* out, int maxTaps) noexcept
    {
        const auto t = delayTimes (p);
        const float tl = t.leftMs * 0.001f, tr = t.rightMs * 0.001f;
        const float fb = std::clamp (p.feedback, 0.0f, 1.0f);
        constexpr float kFloor = 0.001f;
        int count = 0;
        auto add = [&] (float s, int ch, float g) {
            if (count < maxTaps && s <= maxSeconds && g >= kFloor)
                out[count++] = { s, ch, g };
            return s <= maxSeconds && g >= kFloor && count < maxTaps;
        };

        if (p.mode == Mode::pingPong)
        {
            // Mono into the left line; each line feeds the other: L, R, L, R…
            float s = 0.0f, g = 1.0f;
            for (int n = 0;; ++n)
            {
                const int ch = n & 1;
                s += ch == 0 ? tl : tr;
                if (! add (s, ch, g) || fb <= 0.0f)
                    break;
                g *= fb;
            }
            return count;
        }

        for (int ch = 0; ch < 2; ++ch)
        {
            const float step = ch == 0 ? tl : tr;
            float g = 1.0f;
            for (int n = 1;; ++n)
            {
                if (! add (step * (float) n, ch, g) || fb <= 0.0f)
                    break;
                g *= fb;
            }
        }
        return count;
    }

    /** Allocates. Call from prepareToPlay(), never from the audio thread. */
    void prepare (double sampleRate)
    {
        sr = sampleRate;
        const int maxSamples = (int) std::ceil (kMaxDelayMs * 0.001 * sr) + 4;
        for (auto& ch : chans)
            ch.line.prepare (maxSamples);

        timeGlide = 1.0f - timeConstantCoeff (kTimeGlideMs, sr);
        jumpSamples = (float) (kTimeJumpMs * 0.001 * sr);
        fadeStep = (float) (1.0 / (kTimeFadeMs * 0.001 * sr));
        freqGlide = 1.0f - timeConstantCoeff (kFrequencyGlideMs, sr, kSubBlock);
        duckAttack = timeConstantCoeff (kDuckAttackMs, sr);
        riseFastRelease = timeConstantCoeff (kRiseFastReleaseMs, sr);
        riseSlowAttack = timeConstantCoeff (kRiseSlowAttackMs, sr);
        riseSlowRelease = timeConstantCoeff (kRiseSlowReleaseMs, sr);
        for (auto* s : { &feedback, &mix, &width, &pingPong, &lowCutAmount, &highCutAmount })
            s->prepare (sr, kFadeMs);
        reset();
    }

    void reset() noexcept
    {
        for (auto& ch : chans)
        {
            ch.line.clear();
            ch.lowCut.reset();
            ch.highCut.reset();
        }
        duckState = 0.0f;
        riseFast = riseSlow = 0.0f;
        snapOnNextBlock = true;
    }

    /** No latency: the dry signal passes straight through. */
    int getLatencySamples() const noexcept { return 0; }
    double getSampleRate() const noexcept { return sr; }

    void setParams (const EngineParams& p) noexcept { params = p; }

    /** main: numMainChannels (1 or 2) channels, processed in place.
        key: numKey (0..2) side-chain channels, may be null when numKey is 0. */
    void process (float* const* main, int numMainChannels, const float* const* key, int numKey,
                  int numSamples, EngineMeters& meters) noexcept
    {
        const int numMain = std::clamp (numMainChannels, 1, kMaxChannels);
        const bool useKey = params.external && numKey > 0 && key != nullptr;
        updateBlockParams();

        float duckMax = 0.0f, keyPeak = 0.0f, inPeak = 0.0f, wetPeak = 0.0f, riseMax = 1.0f;

        for (int start = 0; start < numSamples; start += kSubBlock)
        {
            const int len = std::min (kSubBlock, numSamples - start);
            updateFilters();

            for (int i = 0; i < len; ++i)
            {
                const int n = start + i;
                const float inL = main[0][n];
                const float inR = numMain > 1 ? main[1][n] : inL;

                // 1. Ducker: how loud is the key, and how far to pull the repeats down.
                float k;
                if (! useKey)
                    k = std::max (std::abs (inL), std::abs (inR));
                else
                    k = numKey > 1 ? std::max (std::abs (key[0][n]), std::abs (key[1][n])) : std::abs (key[0][n]);
                keyPeak = std::max (keyPeak, k);
                inPeak = std::max (inPeak, std::max (std::abs (inL), std::abs (inR)));

                float over = (gainToDb (k) - params.duckThresholdDb) / kDuckRangeDb;
                over = std::clamp (over, 0.0f, 1.0f);
                const float targetDb = -duckDepthDb * over * over * (3.0f - 2.0f * over);
                const float c = targetDb < duckState ? duckAttack : duckRelease;
                duckState = targetDb + c * (duckState - targetDb);
                duckMax = std::max (duckMax, -duckState);
                const float duck = dbToGain (duckState);

                // 2. Read the repeats.
                auto& L = chans[0];
                auto& R = chans[1];
                const float oL = L.readRepeat (timeGlide, jumpSamples, fadeStep);
                const float oR = R.readRepeat (timeGlide, jumpSamples, fadeStep);

                // 3. Write input plus feedback, crossfading between the two routings.
                const float fb = feedback.next();
                const float pp = pingPong.next();
                const float stereoL = inL + fb * oL, stereoR = inR + fb * oR;
                const float pingL = 0.5f * (inL + inR) + fb * oR, pingR = fb * oL;
                const float lowAmt = lowCutAmount.next(), highAmt = highCutAmount.next();
                L.line.write (L.shape (stereoL + pp * (pingL - stereoL), lowAmt, highAmt));
                R.line.write (R.shape (stereoR + pp * (pingR - stereoR), lowAmt, highAmt));

                // 4. Repeats: duck, width, then mix with the dry signal.
                float eL = oL * duck, eR = oR * duck;
                const float mid = 0.5f * (eL + eR), side = 0.5f * (eL - eR) * width.next();
                eL = mid + side;
                eR = mid - side;
                const float w = std::max (std::abs (eL), std::abs (eR));
                wetPeak = std::max (wetPeak, w);

                // For the display: a repeat starting shows as the fast envelope jumping above the
                // slow one; a held sound keeps the two together.
                riseFast = w > riseFast ? w : w + riseFastRelease * (riseFast - w);
                riseSlow = w + (w > riseSlow ? riseSlowAttack : riseSlowRelease) * (riseSlow - w);
                if (riseFast > kRiseFloor)
                    riseMax = std::max (riseMax, riseFast / std::max (riseSlow, kRiseFloor));

                float dryGain, wetGain;
                mixGains (mix.next(), dryGain, wetGain);
                if (numMain > 1)
                {
                    main[0][n] = inL * dryGain + eL * wetGain;
                    main[1][n] = inR * dryGain + eR * wetGain;
                }
                else
                {
                    main[0][n] = inL * dryGain + 0.5f * (eL + eR) * wetGain;
                }
            }
        }

        meters.maxDuckDb = duckMax;
        meters.maxKeyDb = gainToDb (keyPeak);
        meters.maxInputDb = gainToDb (inPeak);
        meters.maxWetDb = gainToDb (wetPeak);
        meters.maxWetRiseDb = gainToDb (riseMax);
    }

private:
    struct Channel
    {
        FractionalDelay line;
        Svf lowCut, highCut;
        float delay = 0.0f, glideMid = 0.0f, target = 0.0f; // samples
        float fadeFrom = 0.0f, fade = 1.0f; // fade: 0..1 progress of a crossfade from fadeFrom to delay

        /** Reads the line at the current delay time, gliding toward small changes of the target
            and crossfading to big ones. A jump that arrives mid-fade waits for the fade to end. */
        inline float readRepeat (float glide, float jump, float step) noexcept
        {
            if (fade < 1.0f)
            {
                fade = std::min (1.0f, fade + step);
                const float from = line.read (fadeFrom), to = line.read (delay);
                return from + fade * (to - from);
            }
            if (std::abs (target - delay) > jump)
            {
                fadeFrom = delay;
                delay = glideMid = target;
                fade = step;
                const float from = line.read (fadeFrom), to = line.read (delay);
                return from + fade * (to - from);
            }
            glideMid += glide * (target - glideMid);
            delay += glide * (glideMid - delay);
            return line.read (delay);
        }

        /** The feedback-loop filters and limiter. A switched-off filter is faded out to an exact
            bypass, so the loop is untouched when both are off. */
        inline float shape (float x, float lowAmount, float highAmount) noexcept
        {
            float hp;
            lowCut.process (x, hp);
            x += lowAmount * (hp - x);
            float unused;
            const float lp = highCut.process (x, unused);
            x += highAmount * (lp - x);
            return softLimit (x);
        }
    };

    // Frequencies glide in log2(Hz) so automation stays smooth.
    struct Glide
    {
        float current = 0.0f, target = 0.0f;
        void step (float amount, bool snap) noexcept { current = snap ? target : current + amount * (target - current); }
        float hz() const noexcept { return std::exp2 (current); }
    };

    void updateBlockParams() noexcept
    {
        const bool snap = snapOnNextBlock;
        const auto times = delayTimes (params);
        chans[0].target = std::max (FractionalDelay::kMinDelaySamples, times.leftMs * 0.001f * (float) sr);
        chans[1].target = std::max (FractionalDelay::kMinDelaySamples, times.rightMs * 0.001f * (float) sr);
        if (snap)
            for (auto& ch : chans)
            {
                ch.delay = ch.glideMid = ch.target;
                ch.fade = 1.0f;
            }

        const float maxHz = 0.45f * (float) sr;
        lowCut.target = std::log2 (std::clamp (params.lowCutHz, 10.0f, maxHz));
        highCut.target = std::log2 (std::clamp (params.highCutHz, 10.0f, maxHz));

        duckDepthDb = std::clamp (params.duckDb, 0.0f, kMaxDuckDb);
        duckRelease = timeConstantCoeff (std::max (1.0f, params.duckReleaseMs), sr);

        auto set = [snap] (LinearSmoother& s, float v) { snap ? s.snap (v) : s.setTarget (v); };
        set (feedback, std::clamp (params.feedback, 0.0f, 1.0f));
        set (mix, std::clamp (params.mix, 0.0f, 1.0f));
        set (width, std::clamp (params.width, 0.0f, 1.0f));
        set (pingPong, params.mode == Mode::pingPong ? 1.0f : 0.0f);
        set (lowCutAmount, params.lowCutOn ? 1.0f : 0.0f);
        set (highCutAmount, params.highCutOn ? 1.0f : 0.0f);
    }

    void updateFilters() noexcept
    {
        const bool snap = snapOnNextBlock;
        snapOnNextBlock = false;
        lowCut.step (freqGlide, snap);
        highCut.step (freqGlide, snap);
        const float gLow = prewarp (lowCut.hz(), sr), gHigh = prewarp (highCut.hz(), sr);
        for (auto& ch : chans)
        {
            ch.lowCut.setCutoff (gLow);
            ch.highCut.setCutoff (gHigh);
        }
    }

    EngineParams params;
    std::array<Channel, kMaxChannels> chans;
    LinearSmoother feedback, mix, width, pingPong, lowCutAmount, highCutAmount;
    Glide lowCut, highCut;

    double sr = 48000.0;
    float timeGlide = 0.001f, jumpSamples = 1440.0f, fadeStep = 0.0005f, freqGlide = 0.1f;
    float duckAttack = 0.0f, duckRelease = 0.0f, duckDepthDb = 0.0f, duckState = 0.0f;
    float riseFastRelease = 0.0f, riseSlowAttack = 0.0f, riseSlowRelease = 0.0f, riseFast = 0.0f, riseSlow = 0.0f;
    bool snapOnNextBlock = true;
};

} // namespace tide::dsp
