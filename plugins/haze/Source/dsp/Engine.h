// Tide Haze — the engine: tape and cassette wear. Saturation (at twice the rate), wow and flutter
// (a delay line read around a fixed centre), hiss, a high end that dulls with wear, dropouts, and
// artefacts: crinkles, azimuth drift and crackle. Memory ages all of them together; each stays its
// own parameter.
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Header-only, allocation-free after prepare() and independent of JUCE, so it can be tested and
// benchmarked on its own (see tests/DspTests.cpp).
#pragma once

#include "tide_dsp/Constants.h"
#include "tide_dsp/Dynamics.h"
#include "tide_dsp/Filters.h"
#include "tide_dsp/FractionalDelay.h"
#include "tide_dsp/Halfband.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <vector>

namespace tide::dsp
{
struct EngineParams
{
    float memory = 0.0f;     // 0..1: ages everything below at once
    float wow = 0.2f;        // 0..1: slow pitch drift
    float flutter = 0.15f;   // 0..1: fast pitch wobble
    float saturation = 0.3f; // 0..1
    float hiss = 0.15f;      // 0..1
    float wear = 0.25f;      // 0..1: the high end dulls
    float dropouts = 0.0f;   // 0..1: how often the level dips, and how far
    float artefacts = 0.0f;  // 0..1: how often and how hard the switched-on artefacts happen
    bool dropoutsOn = true;  // off: no dropouts at all, whatever the knob and Memory say
    bool crinkles = true;    // creased tape: short skips in pitch and stutters in level
    bool azimuth = true;     // a crooked head: the top smears between left and right
    bool crackle = false;    // dirt and splices: crackle and clicks
    float outputDb = 0.0f;
    float mix = 1.0f;
};

/** How far each control is pushed by Memory: 0 leaves it alone, 1 lets Memory take it all the way. */
struct MemoryWeights
{
    static constexpr float wow = 0.7f, flutter = 0.6f, saturation = 0.5f, hiss = 0.6f, wear = 0.8f, dropouts = 0.5f, artefacts = 0.5f;
};

/** A control as Memory ages it: at Memory 0 the control itself, at 1 most of the way to the top. */
inline float aged (float own, float memory, float weight) noexcept
{
    own = std::clamp (own, 0.0f, 1.0f);
    return 1.0f - (1.0f - own) * (1.0f - std::clamp (memory, 0.0f, 1.0f) * weight);
}

/** The settings Memory and the controls add up to: what the engine runs on, and what the display draws. */
struct Effective
{
    float wow, flutter, saturation, hiss, wear, dropouts, artefacts;

    static Effective of (const EngineParams& p) noexcept
    {
        using W = MemoryWeights;
        return { aged (p.wow, p.memory, W::wow), aged (p.flutter, p.memory, W::flutter), aged (p.saturation, p.memory, W::saturation),
                 aged (p.hiss, p.memory, W::hiss), aged (p.wear, p.memory, W::wear), aged (p.dropouts, p.memory, W::dropouts),
                 aged (p.artefacts, p.memory, W::artefacts) };
    }
};

// What 100 % means. Pitch deviations are peak, as a share of the speed.
inline constexpr float kMaxWowPercent = 1.2f, kWowHz = 0.55f, kDriftHz = 0.18f;
inline constexpr float kMaxFlutterPercent = 0.3f, kFlutterHz = 7.0f, kFlutter2Hz = 11.3f;
inline constexpr float kMaxDriveDb = 12.0f; // quiet signals keep their level; a -6 dB sine loses about 5 dB at 100 %
inline constexpr float kHissFloorDb = -84.0f, kHissRangeDb = 48.0f; // 0 % is silent, 1 % is -84 dB
inline constexpr float kWearFromHz = 20000.0f, kWearToHz = 2500.0f;
inline constexpr float kMaxDropoutsPerSecond = 2.5f; // the chance while the tape is not already in one
// Artefacts at 100 %: crinkles a second (each 10 to 40 ms, skipping the read point by up to
// kMaxCrinkleMs), azimuth's skew between the channels, and crackle's pops and clicks a second.
inline constexpr float kMaxCrinklesPerSecond = 1.2f, kMaxCrinkleMs = 0.4f;
inline constexpr float kMaxAzimuthMs = 0.03f, kAzimuthHz = 0.12f;
inline constexpr float kMaxCracklePerSecond = 30.0f, kMaxClicksPerSecond = 0.8f;

inline float wearCutoffHz (float wear) noexcept { return kWearFromHz * std::pow (kWearToHz / kWearFromHz, std::clamp (wear, 0.0f, 1.0f)); }
inline float hissDb (float hiss) noexcept { return kHissFloorDb + kHissRangeDb * std::clamp (hiss, 0.0f, 1.0f); }

/** The display's data: one call per kChunkMs. */
struct ChunkSink
{
    virtual ~ChunkSink() = default;
    /** pitchCents: the speed's deviation, averaged over the chunk. dropoutDb: the deepest dip
        in it (0 or below). peak: the loudest output sample. pops: crackle and clicks in it. */
    virtual void pushChunk (float pitchCents, float dropoutDb, float peak, int pops) noexcept = 0;
};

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
    float bipolar() noexcept { return 2.0f * next() - 1.0f; }
};

class Engine
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr double kCentreMs = 10.0; // the wow's centre: room for its deepest swing either way
    static constexpr int kHalfbandTaps = 63;
    static constexpr double kHalfbandBeta = 8.0;
    static constexpr double kChunkMs = 10.0;
    static constexpr double kGlideMs = 30.0;
    static constexpr int kFilterUpdate = 16; // samples between cutoff updates: tan() is too dear per sample

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        centre = (int) std::lround (kCentreMs * 0.001 * sr);
        const auto h = halfband (kHalfbandTaps, kHalfbandBeta);
        for (auto& c : channels)
        {
            c.stage.prepare (h);
            // Deepest swing: wow's sine and drift together, flutter's two sines, a crinkle's skip and
            // azimuth's skew.
            c.tape.prepare (centre + (int) std::ceil (2.0 * wowSamples (1.0f) + 2.0 * flutterSamples (1.0f)
                                                      + (kMaxCrinkleMs + kMaxAzimuthMs) * 0.001 * sr) + 8);
        }
        latency = centre + channels[0].stage.getCentre();
        for (auto& d : dry)
            d.prepare (latency);
        glide = (float) std::exp (-1.0 / (kGlideMs * 0.001 * sr));
        chunkLength = std::max (1, (int) std::lround (kChunkMs * 0.001 * sr));
        hissHighpass = 1.0f - (float) std::exp (-2.0 * kPi * 800.0 / sr);
        dropAttack = (float) std::exp (-1.0 / (0.006 * sr));
        dropRelease = (float) std::exp (-1.0 / (0.030 * sr));
        reset();
    }

    void reset() noexcept
    {
        for (auto& c : channels)
        {
            c.stage.reset();
            c.tape.clear();
            c.wear.reset();
            c.hissState = 0.0f;
        }
        for (auto& d : dry)
            d.clear();
        random.seed (0x51ed2705u);
        const auto e = Effective::of (params);
        wowDepth = e.wow;
        flutterDepth = e.flutter;
        satAmount = e.saturation;
        hissGain = hissLevel (e.hiss);
        wearAmount = e.wear;
        output = dbToGain (params.outputDb);
        mix = params.mix;
        azimuthDepth = params.azimuth ? e.artefacts : 0.0f;
        azimuthDrift = azimuthTarget = 0.0f;
        azimuthCountdown = 0;
        crinkleLength = crinklePos = 0;
        crinkleSkip = crinkleDepth = crinkleRate = 0.0f;
        popLevel = 0.0f;
        popDecay = 0.0f;
        heldDropouts = 0;
        heldDepth = 1.0f;
        pendingCrinkle = 0.0f;
        heldActive = false;
        chunkPops = 0;
        wowPhase = flutterPhase = flutter2Phase = 0.0;
        drift = driftTarget = 0.0f;
        driftCountdown = 0;
        dropEnv = 1.0f;
        dropRemaining = 0;
        dropDepth = 1.0f;
        lastDelay = (float) centre;
        filterCountdown = 0;
        chunkFill = 0;
        chunkCents = 0.0;
        chunkDropDb = 0.0f;
        chunkPeak = 0.0f;
    }

    void setParams (const EngineParams& p) noexcept { params = p; }

    /** What a note can fire. A note always fires, whatever the switches and amounts say: it is
        played on purpose. Velocity (0..1) sets how hard. */
    enum class Trigger
    {
        crinkle, // a crinkle now
        click,   // a click now
        dropout  // a dropout, held until release()
    };
    /** Fires at the next sample processed: split the block at the note to place it exactly. */
    void trigger (Trigger what, float velocity) noexcept
    {
        velocity = std::clamp (velocity, 0.0f, 1.0f);
        switch (what)
        {
            case Trigger::crinkle:
                // Waits for one under way to end: restarting it would jump the read point.
                pendingCrinkle = std::max (0.25f, velocity);
                break;
            case Trigger::click:
                popLevel = dbToGain (-36.0f + 26.0f * velocity);
                popDecay = (float) std::exp (-1.0 / (0.0003 * sr));
                ++chunkPops;
                break;
            case Trigger::dropout:
                heldDropouts = std::min (heldDropouts + 1, 16);
                heldDepth = dbToGain (-(4.0f + 26.0f * velocity));
                break;
        }
    }
    /** Lets go of every held dropout: all notes off (hosts send it when the transport stops). */
    void releaseAll() noexcept { heldDropouts = 0; }
    /** Lets go of a held dropout (one per note released). */
    void release (Trigger what) noexcept
    {
        if (what == Trigger::dropout && heldDropouts > 0)
            --heldDropouts;
    }

    /** Fixed for a sample rate: the wow's centre plus the oversampling's round trip. */
    int latencySamples() const noexcept { return latency; }

    void process (float* const* io, int numChannels, int numSamples, ChunkSink* sink = nullptr) noexcept
    {
        numChannels = std::clamp (numChannels, 1, kMaxChannels);
        const auto e = Effective::of (params);
        const float outTarget = dbToGain (params.outputDb);
        const float hissTarget = hissLevel (e.hiss);
        const float wowStep = (float) (kWowHz / sr), flutterStep = (float) (kFlutterHz / sr), flutter2Step = (float) (kFlutter2Hz / sr);
        const int driftPeriod = std::max (1, (int) (sr / (2.0 * kDriftHz)));
        const float driftCoeff = (float) std::exp (-2.0 * kPi * kDriftHz / sr);
        // Switched off, a kind of event can no longer start; one under way runs out.
        const float dropChance = params.dropoutsOn ? (float) (kMaxDropoutsPerSecond * e.dropouts / sr) : 0.0f;
        const float crinkleChance = params.crinkles ? (float) (kMaxCrinklesPerSecond * e.artefacts / sr) : 0.0f;
        const float crackleChance = params.crackle ? (float) (kMaxCracklePerSecond * e.artefacts / sr) : 0.0f;
        const float clickChance = params.crackle ? (float) (kMaxClicksPerSecond * e.artefacts / sr) : 0.0f;
        const float azimuthTargetDepth = params.azimuth && numChannels > 1 ? e.artefacts : 0.0f;
        const int azimuthPeriod = std::max (1, (int) (sr / (2.0 * kAzimuthHz)));
        const float azimuthCoeff = (float) std::exp (-2.0 * kPi * kAzimuthHz / sr);
        const float azimuthMax = (float) (kMaxAzimuthMs * 0.001 * sr);

        for (int i = 0; i < numSamples; ++i)
        {
            auto follow = [this] (float& v, float target) { v = target + (v - target) * glide; };
            follow (wowDepth, e.wow);
            follow (flutterDepth, e.flutter);
            follow (satAmount, e.saturation);
            follow (hissGain, hissTarget);
            follow (wearAmount, e.wear);
            follow (output, outTarget);
            follow (mix, params.mix);
            follow (azimuthDepth, azimuthTargetDepth);

            // The tape's speed: wow (a slow sine and a slower random drift) and flutter.
            wowPhase += wowStep;
            flutterPhase += flutterStep;
            flutter2Phase += flutter2Step;
            for (double* ph : { &wowPhase, &flutterPhase, &flutter2Phase })
                if (*ph >= 1.0)
                    *ph -= 1.0;
            if (--driftCountdown <= 0)
            {
                driftTarget = random.bipolar();
                driftCountdown = driftPeriod;
            }
            drift = driftTarget + (drift - driftTarget) * driftCoeff;
            const float wowShape = 0.75f * (float) std::sin (2.0 * kPi * wowPhase) + 0.25f * drift;
            const float flutterShape = 0.7f * (float) std::sin (2.0 * kPi * flutterPhase) + 0.3f * (float) std::sin (2.0 * kPi * flutter2Phase + 1.3);
            float delay = (float) centre + wowSamples (wowDepth) * wowShape + flutterSamples (flutterDepth) * flutterShape;

            // Crinkles: a crease passes the head. The read point bumps out and back (a chirp in
            // pitch) and the level stutters, over a smooth window so neither clicks.
            if (crinklePos >= crinkleLength && pendingCrinkle > 0.0f)
            {
                startCrinkle (pendingCrinkle, pendingCrinkle);
                pendingCrinkle = 0.0f;
            }
            else if (crinklePos >= crinkleLength && crinkleChance > 0.0f && random.next() < crinkleChance)
                startCrinkle (std::sqrt (e.artefacts), e.artefacts * random.next());
            float stutter = 1.0f;
            if (crinklePos < crinkleLength)
            {
                const float t = (float) crinklePos / (float) crinkleLength;
                const float window = 0.5f - 0.5f * (float) std::cos (2.0 * kPi * t);
                delay += crinkleSkip * window;
                stutter = 1.0f - crinkleDepth * window * (0.5f + 0.5f * (float) std::sin (2.0 * kPi * crinkleRate * crinklePos));
                ++crinklePos;
            }

            // Azimuth: the head sits slightly crooked and wanders, so one channel reads a little
            // ahead of the other and the top smears between them.
            if (--azimuthCountdown <= 0)
            {
                azimuthTarget = random.bipolar();
                azimuthCountdown = azimuthPeriod;
            }
            azimuthDrift = azimuthTarget + (azimuthDrift - azimuthTarget) * azimuthCoeff;
            const float skew = azimuthMax * azimuthDepth * (0.35f + 0.65f * azimuthDrift);

            // Crackle: dirt and splices, as short decaying bursts the same in both channels, under
            // the same wear as the music. Clicks are rarer and louder.
            if (crackleChance > 0.0f)
            {
                const float roll = random.next();
                if (roll < clickChance || roll < crackleChance)
                {
                    const bool click = roll < clickChance;
                    popLevel = dbToGain ((click ? -34.0f : -54.0f) + (click ? 16.0f : 24.0f) * e.artefacts * random.next());
                    popDecay = (float) std::exp (-1.0 / ((click ? 0.0003 : 0.0001) * (0.5 + random.next()) * sr));
                    ++chunkPops;
                }
            }
            float pop = 0.0f;
            if (popLevel > 1.0e-6f)
            {
                pop = popLevel * random.bipolar();
                popLevel *= popDecay;
            }

            // Dropouts: the oxide thins for a moment, so the level dips and the top goes dull.
            if (heldDropouts > 0)
            {
                // A held note: in a dropout until it is let go, then released as usual.
                dropRemaining = 1;
                dropDepth = heldDepth;
                heldActive = true;
            }
            else if (heldActive)
            {
                dropRemaining = 0;
                heldActive = false;
            }
            else if (! params.dropoutsOn)
                dropRemaining = 0; // switched off mid-dip: it releases as usual
            if (dropRemaining <= 0 && dropChance > 0.0f && random.next() < dropChance)
            {
                dropRemaining = (int) ((0.03 + 0.17 * random.next()) * sr);
                dropDepth = dbToGain (-(4.0f + 14.0f * e.dropouts * random.next()));
            }
            const float dropTarget = dropRemaining > 0 ? dropDepth : 1.0f;
            if (dropRemaining > 0)
                --dropRemaining;
            dropEnv = dropTarget + (dropEnv - dropTarget) * (dropTarget < dropEnv ? dropAttack : dropRelease);

            if (--filterCountdown <= 0)
            {
                // The crooked head loses top too, as it swings furthest.
                const float hz = wearCutoffHz (wearAmount) * std::pow (dropEnv, 1.5f) * (1.0f - 0.35f * azimuthDepth * std::abs (azimuthDrift));
                const float g = prewarp (hz, sr);
                for (auto& c : channels)
                    c.wear.configure (2, g, 0.6f);
                filterCountdown = kFilterUpdate;
            }

            const float wearBlend = std::min (1.0f, 8.0f * (wearAmount + 1.0f - dropEnv + azimuthDepth));
            const float drive = dbToGain (kMaxDriveDb * satAmount);
            const float blend = std::min (1.0f, 5.0f * satAmount);
            const float bias = 0.15f * satAmount;
            const float biasOut = std::tanh (bias), slope = 1.0f - biasOut * biasOut;
            float peak = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
            {
                auto& c = channels[(size_t) ch];
                const float x = io[ch][i];

                // Saturation at twice the rate, so its harmonics don't fold back down. Off-centre,
                // so it adds even harmonics as tape does; divided by the drive and its own slope,
                // so quiet signals come out at the level they went in.
                float a, b;
                c.stage.up (x, a, b);
                auto saturate = [&] (float u) {
                    const float s = (std::tanh (u * drive + bias) - biasOut) / (drive * slope);
                    return u + (s - u) * blend;
                };
                const float recorded = c.stage.down2 (saturate (a), saturate (b));

                float played = c.tape.read (delay + (ch == 0 ? skew : -skew)) * stutter + pop;
                c.tape.write (recorded);

                // Hiss, bright as tape's, under the same wear as the music.
                const float noise = random.bipolar();
                c.hissState += hissHighpass * (noise - c.hissState);
                played += (noise - c.hissState) * hissGain;
                // Faded in over the first steps of Wear (or by a dropout), so 0 % is a clean wire
                // rather than a 20 kHz lowpass that still turns the phase.
                const float dulled = c.wear.process<FilterMode::lowpass> (played);
                played = (played + (dulled - played) * wearBlend) * dropEnv;

                const float wet = played * output;
                const float d = dry[(size_t) ch].process (x, latency);
                const float y = d + (wet - d) * mix;
                io[ch][i] = y;
                peak = std::max (peak, std::abs (y));
            }

            if (sink != nullptr)
            {
                // The speed is one minus the delay's rate of change.
                chunkCents += -1731.234 * (double) (delay - lastDelay); // 1200 / ln 2, for small changes
                chunkDropDb = std::min (chunkDropDb, 20.0f * std::log10 (std::max (dropEnv, 1.0e-6f)));
                chunkPeak = std::max (chunkPeak, peak);
                if (++chunkFill >= chunkLength)
                {
                    sink->pushChunk ((float) (chunkCents / chunkFill), chunkDropDb, chunkPeak, chunkPops);
                    chunkPops = 0;
                    chunkFill = 0;
                    chunkCents = 0.0;
                    chunkDropDb = 0.0f;
                    chunkPeak = 0.0f;
                }
            }
            lastDelay = delay;
        }
    }

private:
    /** A crease reaches the head: size scales the skip, depth the level's stutter (both 0..1). */
    void startCrinkle (float size, float depth) noexcept
    {
        crinkleLength = std::max (1, (int) ((0.010 + 0.030 * random.next()) * sr));
        crinklePos = 0;
        crinkleSkip = (random.next() < 0.5f ? -1.0f : 1.0f) * (0.3f + 0.7f * random.next()) * kMaxCrinkleMs * 0.001f * (float) sr * size;
        crinkleDepth = 0.3f + 0.5f * depth;
        crinkleRate = (float) ((60.0 + 140.0 * random.next()) / sr);
    }

    // A delay swinging by A samples at f Hz changes the speed by up to 2 pi f A / sr.
    float wowSamples (float depth) const noexcept { return (float) (depth * kMaxWowPercent * 0.01 * sr / (2.0 * kPi * kWowHz)); }
    float flutterSamples (float depth) const noexcept { return (float) (depth * kMaxFlutterPercent * 0.01 * sr / (2.0 * kPi * kFlutterHz)); }
    static float hissLevel (float hiss) noexcept { return hiss <= 0.0f ? 0.0f : dbToGain (hissDb (hiss)) * 1.73f; } // uniform noise: rms 1/sqrt(3)

    struct Channel
    {
        HalfbandStage stage;
        FractionalDelay tape;
        Section wear;
        float hissState = 0.0f;
    };

    double sr = 48000.0;
    int centre = 480, latency = 511;
    std::array<Channel, kMaxChannels> channels;
    std::array<DelayLine, kMaxChannels> dry;
    EngineParams params;
    Random random;

    float glide = 0.0f, hissHighpass = 0.0f, dropAttack = 0.0f, dropRelease = 0.0f;
    float wowDepth = 0.0f, flutterDepth = 0.0f, satAmount = 0.0f, hissGain = 0.0f, wearAmount = 0.0f, output = 1.0f, mix = 1.0f;
    double wowPhase = 0.0, flutterPhase = 0.0, flutter2Phase = 0.0;
    float drift = 0.0f, driftTarget = 0.0f;
    int driftCountdown = 0;
    float dropEnv = 1.0f, dropDepth = 1.0f;
    int dropRemaining = 0;
    float lastDelay = 0.0f;
    int filterCountdown = 0;
    float azimuthDepth = 0.0f, azimuthDrift = 0.0f, azimuthTarget = 0.0f;
    int azimuthCountdown = 0;
    int crinkleLength = 0, crinklePos = 0;
    float crinkleSkip = 0.0f, crinkleDepth = 0.0f, crinkleRate = 0.0f;
    float popLevel = 0.0f, popDecay = 0.0f;
    int chunkPops = 0;
    int heldDropouts = 0;
    float heldDepth = 1.0f, pendingCrinkle = 0.0f;
    bool heldActive = false;

    int chunkLength = 480, chunkFill = 0;
    double chunkCents = 0.0;
    float chunkDropDb = 0.0f, chunkPeak = 0.0f;
};
} // namespace tide::dsp
