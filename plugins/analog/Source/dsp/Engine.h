// Tide Analog — the engine: what analog media do to a sound. Five media in two families. Tape
// (cassette, reel and VHS): saturation (at twice the rate), wow and flutter (a delay line read
// around a fixed centre), hiss, a high end that dulls with wear, dropouts, and artefacts: crinkles,
// azimuth drift and crackle. Discs (vinyl and shellac): the same saturation, wear and flutter, with
// a warp turning with the record, surface noise swishing with each turn, rumble, a scratch that
// clicks once a turn, and crackle. Each medium also has its own colour (band limits, a head bump,
// mono, hum), which comes in with Wear. Memory ages all of it together; each control stays its own
// parameter.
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
/** The medium being played. Stored by index in sessions: append only. */
enum class Medium { cassette, reel, vinyl, shellac, vhs };
inline constexpr int kMediumCount = 5;
inline bool isDisc (Medium m) noexcept { return m == Medium::vinyl || m == Medium::shellac; }

struct EngineParams
{
    Medium medium = Medium::cassette;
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
    // Discs only.
    float warp = 0.3f;       // 0..1: the record's warp, a wobble in pitch once a turn
    float rumble = 0.2f;     // 0..1: the turntable's low rumble
    float surface = 0.25f;   // 0..1: surface noise, swishing with each turn
    bool scratch = true;     // a scratch on the record: a click once a turn, as loud as Artefacts says
    float outputDb = 0.0f;
    float mix = 1.0f;
};

/** How far each control is pushed by Memory: 0 leaves it alone, 1 lets Memory take it all the way. */
struct MemoryWeights
{
    static constexpr float wow = 0.7f, flutter = 0.6f, saturation = 0.5f, hiss = 0.6f, wear = 0.8f, dropouts = 0.5f, artefacts = 0.5f;
    static constexpr float warp = 0.6f, rumble = 0.5f, surface = 0.6f;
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
    float wow, flutter, saturation, hiss, wear, dropouts, artefacts, warp, rumble, surface;

    static Effective of (const EngineParams& p) noexcept
    {
        using W = MemoryWeights;
        return { aged (p.wow, p.memory, W::wow), aged (p.flutter, p.memory, W::flutter), aged (p.saturation, p.memory, W::saturation),
                 aged (p.hiss, p.memory, W::hiss), aged (p.wear, p.memory, W::wear), aged (p.dropouts, p.memory, W::dropouts),
                 aged (p.artefacts, p.memory, W::artefacts), aged (p.warp, p.memory, W::warp), aged (p.rumble, p.memory, W::rumble),
                 aged (p.surface, p.memory, W::surface) };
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

// Discs at 100 %: the warp's swing in pitch (with its second harmonic), and the noises' levels.
inline constexpr float kMaxWarpPercent = 1.5f;
inline constexpr float kSurfaceFloorDb = -80.0f, kSurfaceRangeDb = 46.0f, kRumbleFloorDb = -72.0f, kRumbleRangeDb = 40.0f;
inline constexpr float kRumbleHz = 25.0f, kScratchPhase = 0.37f;

/** What each medium is like. Its band limits, bump, mono and hum come in with Wear, so every medium
    is clean with every control at 0. */
struct MediumCharacter
{
    float wowScale, flutterScale;   // tape's speed faults, against a cassette's
    float noiseDb;                  // hiss or surface noise, against the control's own level
    float wearToHz;                 // where Wear takes the top at 100 %
    float bumpDb;                   // a tape head's low bump
    float humDb;                    // mains hum (with Hiss), below 0 dBFS; -200 for none
    float mono;                     // 0 stereo .. 1 one channel
    float lowCutHz, highCutHz;      // the medium's band; 0 for none
    float rotationHz;               // discs: the turn
    float crackleScale;             // how much dirtier its crackle is
};

inline const MediumCharacter& character (Medium m) noexcept
{
    static constexpr MediumCharacter table[kMediumCount] = {
        { 1.0f, 1.0f, 0.0f, 2500.0f, 0.0f, -200.0f, 0.0f, 0.0f, 0.0f, 0.5556f, 1.0f },     // cassette
        { 0.35f, 0.5f, -10.0f, 6000.0f, 2.5f, -200.0f, 0.0f, 0.0f, 0.0f, 0.5556f, 1.0f },  // reel tape: steadier, quieter, a head bump
        { 1.0f, 0.3f, 0.0f, 3500.0f, 0.0f, -200.0f, 0.0f, 0.0f, 0.0f, 0.5556f, 1.2f },    // vinyl at 33 1/3
        { 1.0f, 0.4f, 12.0f, 2000.0f, 0.0f, -200.0f, 1.0f, 120.0f, 5500.0f, 1.3f, 1.8f }, // shellac at 78: narrow, noisy, mono
        { 1.0f, 1.4f, 4.0f, 1800.0f, 0.0f, -66.0f, 0.35f, 0.0f, 0.0f, 0.5556f, 1.0f },   // VHS: dull, hissy, a hum
    };
    return table[std::clamp ((int) m, 0, kMediumCount - 1)];
}

inline float wearCutoffHz (float wear, float toHz = kWearToHz) noexcept { return kWearFromHz * std::pow (toHz / kWearFromHz, std::clamp (wear, 0.0f, 1.0f)); }
inline float wearCutoffHz (float wear, Medium m) noexcept { return wearCutoffHz (wear, character (m).wearToHz); }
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
    static constexpr double kCentreMs = 10.0; // the wow's and the warp's centre: room for their deepest swing either way
    static constexpr int kHalfbandTaps = 63;
    static constexpr double kHalfbandBeta = 8.0;
    static constexpr double kChunkMs = 10.0;
    static constexpr double kGlideMs = 30.0;
    static constexpr double kMediumGlideMs = 120.0; // a change of medium crossfades its colour, its noises and its speed
    static constexpr int kFilterUpdate = 16; // samples between cutoff updates: tan() is too dear per sample

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        centre = (int) std::lround (kCentreMs * 0.001 * sr);
        const auto h = halfband (kHalfbandTaps, kHalfbandBeta);
        for (auto& c : channels)
        {
            c.stage.prepare (h);
            // Deepest swing: wow's sine and drift together, the warp at the slowest turn, flutter's
            // two sines (at the most a medium scales them), a crinkle's skip and azimuth's skew.
            c.tape.prepare (centre + (int) std::ceil (2.0 * wowSamples (1.0f) + 2.0 * warpSamples (1.0f, 0.5556f) + 3.0 * flutterSamples (1.0f)
                                                      + (kMaxCrinkleMs + kMaxAzimuthMs) * 0.001 * sr) + 8);
        }
        latency = centre + channels[0].stage.getCentre();
        for (auto& d : dry)
            d.prepare (latency);
        glide = (float) std::exp (-1.0 / (kGlideMs * 0.001 * sr));
        mediumGlide = (float) std::exp (-1.0 / (kMediumGlideMs * 0.001 * sr));
        chunkLength = std::max (1, (int) std::lround (kChunkMs * 0.001 * sr));
        hissHighpass = 1.0f - (float) std::exp (-2.0 * kPi * 800.0 / sr);
        surfaceLow = 1.0f - (float) std::exp (-2.0 * kPi * 250.0 / sr);
        surfaceHigh = 1.0f - (float) std::exp (-2.0 * kPi * 3500.0 / sr);
        bumpLow = 1.0f - (float) std::exp (-2.0 * kPi * 40.0 / sr);
        bumpHigh = 1.0f - (float) std::exp (-2.0 * kPi * 110.0 / sr);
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
            c.lowCut.reset();
            c.highCut.reset();
            c.hissState = c.surfaceLowState = c.surfaceHighState = c.bumpLowState = c.bumpHighState = 0.0f;
        }
        for (auto& d : dry)
            d.clear();
        random.seed (0x51ed2705u);
        const auto e = Effective::of (params);
        const auto& m = character (params.medium);
        const float tape = isDisc (params.medium) ? 0.0f : 1.0f;
        wowDepth = e.wow * tape * m.wowScale;
        flutterDepth = e.flutter * m.flutterScale;
        warpDepth = e.warp * (1.0f - tape);
        satAmount = e.saturation;
        hissGain = hissLevel (e.hiss, m.noiseDb) * tape;
        surfaceGain = noiseLevel (e.surface, kSurfaceFloorDb, kSurfaceRangeDb, m.noiseDb) * (1.0f - tape);
        rumbleGain = noiseLevel (e.rumble, kRumbleFloorDb, kRumbleRangeDb, 0.0f) * (1.0f - tape);
        wearAmount = e.wear;
        output = dbToGain (params.outputDb);
        mix = params.mix;
        azimuthDepth = params.azimuth ? e.artefacts * tape : 0.0f;
        colour = mediumColour (m, e.wear);
        colourTarget = colour;
        rotationHz = m.rotationHz;
        azimuthDrift = azimuthTarget = 0.0f;
        azimuthCountdown = 0;
        crinkleLength = crinklePos = 0;
        crinkleSkip = crinkleDepth = crinkleRate = 0.0f;
        popLevel = 0.0f;
        popDecay = 0.0f;
        chunkPops = 0;
        wowPhase = flutterPhase = flutter2Phase = rotation = humPhase = 0.0;
        drift = driftTarget = 0.0f;
        driftCountdown = 0;
        rumbleTarget = rumble1 = rumble2 = 0.0f;
        rumbleCountdown = 0;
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

    /** Fixed for a sample rate: the wow's centre plus the oversampling's round trip. */
    int latencySamples() const noexcept { return latency; }

    void process (float* const* io, int numChannels, int numSamples, ChunkSink* sink = nullptr) noexcept
    {
        numChannels = std::clamp (numChannels, 1, kMaxChannels);
        const auto e = Effective::of (params);
        const auto& m = character (params.medium);
        // The tape's controls act on tape, the disc's on discs; changing medium glides between them.
        const float tape = isDisc (params.medium) ? 0.0f : 1.0f, disc = 1.0f - tape;
        const float outTarget = dbToGain (params.outputDb);
        const float hissTarget = hissLevel (e.hiss, m.noiseDb) * tape;
        const float surfaceTarget = noiseLevel (e.surface, kSurfaceFloorDb, kSurfaceRangeDb, m.noiseDb) * disc;
        const float rumbleTarget2 = noiseLevel (e.rumble, kRumbleFloorDb, kRumbleRangeDb, 0.0f) * disc;
        const float humTarget = e.hiss > 0.0f && m.humDb > -100.0f ? dbToGain (m.humDb + 30.0f * e.hiss) * tape : 0.0f;
        colourTarget = mediumColour (m, e.wear);
        const float wowStep = (float) (kWowHz / sr), flutterStep = (float) (kFlutterHz / sr), flutter2Step = (float) (kFlutter2Hz / sr);
        const float humStep = (float) (60.0 / sr);
        const int driftPeriod = std::max (1, (int) (sr / (2.0 * kDriftHz)));
        const float driftCoeff = (float) std::exp (-2.0 * kPi * kDriftHz / sr);
        const int rumblePeriod = std::max (1, (int) (sr / (2.0 * kRumbleHz)));
        const float rumbleCoeff = (float) std::exp (-2.0 * kPi * kRumbleHz / sr);
        // Switched off, a kind of event can no longer start; one under way runs out. Tape's events
        // don't happen on a disc.
        const float dropChance = params.dropoutsOn ? (float) (kMaxDropoutsPerSecond * e.dropouts * tape / sr) : 0.0f;
        const float crinkleChance = params.crinkles ? (float) (kMaxCrinklesPerSecond * e.artefacts * tape / sr) : 0.0f;
        const float crackleChance = params.crackle ? (float) (kMaxCracklePerSecond * m.crackleScale * e.artefacts / sr) : 0.0f;
        const float clickChance = params.crackle ? (float) (kMaxClicksPerSecond * m.crackleScale * e.artefacts / sr) : 0.0f;
        const bool scratching = params.scratch && disc > 0.0f && e.artefacts > 0.0f;
        const float azimuthTargetDepth = params.azimuth && numChannels > 1 ? e.artefacts * tape : 0.0f;
        const int azimuthPeriod = std::max (1, (int) (sr / (2.0 * kAzimuthHz)));
        const float azimuthCoeff = (float) std::exp (-2.0 * kPi * kAzimuthHz / sr);
        const float azimuthMax = (float) (kMaxAzimuthMs * 0.001 * sr);

        for (int i = 0; i < numSamples; ++i)
        {
            auto follow = [this] (float& v, float target) { v = target + (v - target) * glide; };
            auto slow = [this] (float& v, float target) { v = target + (v - target) * mediumGlide; };
            follow (flutterDepth, e.flutter * m.flutterScale);
            follow (satAmount, e.saturation);
            follow (wearAmount, e.wear);
            follow (output, outTarget);
            follow (mix, params.mix);
            follow (azimuthDepth, azimuthTargetDepth);
            slow (wowDepth, e.wow * tape * m.wowScale);
            slow (warpDepth, e.warp * disc);
            slow (hissGain, hissTarget);
            slow (surfaceGain, surfaceTarget);
            slow (rumbleGain, rumbleTarget2);
            slow (humGain, humTarget);
            slow (rotationHz, m.rotationHz);
            colour.glideTo (colourTarget, mediumGlide);

            // The tape's speed: wow (a slow sine and a slower random drift) and flutter. A disc's:
            // the warp, once a turn with a little of twice a turn, as a record dished off true.
            wowPhase += wowStep;
            flutterPhase += flutterStep;
            flutter2Phase += flutter2Step;
            humPhase += humStep;
            const double lastRotation = rotation;
            rotation += rotationHz / sr;
            for (double* ph : { &wowPhase, &flutterPhase, &flutter2Phase, &rotation, &humPhase })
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
            const float warpShape = ((float) std::sin (2.0 * kPi * rotation) + 0.35f * (float) std::sin (4.0 * kPi * rotation + 0.9)) / 1.7f;
            float delay = (float) centre + wowSamples (wowDepth) * wowShape + flutterSamples (flutterDepth) * flutterShape
                        + warpSamples (warpDepth, rotationHz) * warpShape;

            // Crinkles: a crease passes the head. The read point bumps out and back (a chirp in
            // pitch) and the level stutters, over a smooth window so neither clicks.
            if (crinklePos >= crinkleLength && crinkleChance > 0.0f && random.next() < crinkleChance)
            {
                crinkleLength = std::max (1, (int) ((0.010 + 0.030 * random.next()) * sr));
                crinklePos = 0;
                crinkleSkip = (random.next() < 0.5f ? -1.0f : 1.0f) * (0.3f + 0.7f * random.next()) * kMaxCrinkleMs * 0.001f * (float) sr
                              * std::sqrt (e.artefacts);
                crinkleDepth = 0.3f + 0.5f * e.artefacts * random.next();
                crinkleRate = (float) ((60.0 + 140.0 * random.next()) / sr);
            }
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
            // The scratch: the same click each time the needle passes it, once a turn.
            if (scratching && lastRotation < kScratchPhase && rotation >= kScratchPhase)
            {
                popLevel = std::max (popLevel, dbToGain (-40.0f + 22.0f * e.artefacts));
                popDecay = (float) std::exp (-1.0 / (0.00025 * sr));
                ++chunkPops;
            }
            float pop = 0.0f;
            if (popLevel > 1.0e-6f)
            {
                pop = popLevel * random.bipolar();
                popLevel *= popDecay;
            }

            // Dropouts: the oxide thins for a moment, so the level dips and the top goes dull.
            if (! params.dropoutsOn)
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
                const float hz = wearCutoffHz (wearAmount, colour.wearToHz) * std::pow (dropEnv, 1.5f)
                               * (1.0f - 0.35f * azimuthDepth * std::abs (azimuthDrift));
                const float g = prewarp (hz, sr);
                const float lowG = prewarp (std::max (20.0f, colour.lowCutHz), sr), highG = prewarp (std::min (20000.0f, colour.highCutHz), sr);
                for (auto& c : channels)
                {
                    c.wear.configure (2, g, 0.6f);
                    c.lowCut.configure (2, lowG, 0.7071f);
                    c.highCut.configure (2, highG, 0.7071f);
                }
                filterCountdown = kFilterUpdate;
            }

            // Disc noises: surface noise, mostly the same in both grooves' walls, swishing once a
            // turn; and rumble, a slow random wander the same in both.
            // Drawn only while there is surface noise, so tape's random sequence is the one it always had.
            const float common = surfaceGain > 0.0f ? random.bipolar() : 0.0f;
            const float swish = 0.7f + 0.3f * (float) std::sin (2.0 * kPi * rotation + 2.1);
            float rumble = 0.0f;
            if (rumbleGain > 0.0f)
            {
                if (--rumbleCountdown <= 0)
                {
                    rumbleTarget = random.bipolar();
                    rumbleCountdown = rumblePeriod;
                }
                rumble1 = rumbleTarget + (rumble1 - rumbleTarget) * rumbleCoeff;
                rumble2 = rumble1 + (rumble2 - rumble1) * rumbleCoeff;
                rumble = rumble2 * rumbleGain * 3.0f;
            }
            const float hum = humGain > 0.0f ? humGain * ((float) std::sin (2.0 * kPi * humPhase) + 0.5f * (float) std::sin (6.0 * kPi * humPhase)) : 0.0f;

            const float wearBlend = std::min (1.0f, 8.0f * (wearAmount + 1.0f - dropEnv + azimuthDepth));
            const float drive = dbToGain (kMaxDriveDb * satAmount);
            const float blend = std::min (1.0f, 5.0f * satAmount);
            const float bias = 0.15f * satAmount;
            const float biasOut = std::tanh (bias), slope = 1.0f - biasOut * biasOut;
            const float bumpGain = dbToGain (colour.bumpDb) - 1.0f;
            float played[kMaxChannels] {};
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

                float y = c.tape.read (delay + (ch == 0 ? skew : -skew)) * stutter + pop;
                c.tape.write (recorded);

                // Hiss, bright as tape's, under the same wear as the music.
                const float noise = random.bipolar();
                c.hissState += hissHighpass * (noise - c.hissState);
                y += (noise - c.hissState) * hissGain;
                if (surfaceGain > 0.0f)
                {
                    const float n = 0.8f * common + 0.45f * noise;
                    c.surfaceHighState += surfaceHigh * (n - c.surfaceHighState);
                    c.surfaceLowState += surfaceLow * (c.surfaceHighState - c.surfaceLowState);
                    y += (c.surfaceHighState - c.surfaceLowState) * surfaceGain * 2.5f * swish;
                }
                y += rumble + hum;

                // A tape head's bump: a little more of the band around 40 to 110 Hz.
                if (bumpGain != 0.0f)
                {
                    c.bumpHighState += bumpHigh * (y - c.bumpHighState);
                    c.bumpLowState += bumpLow * (y - c.bumpLowState);
                    y += (c.bumpHighState - c.bumpLowState) * bumpGain;
                }
                // The medium's band, faded in with its colour.
                if (colour.lowCutAmount > 0.0f)
                    y += (c.lowCut.process<FilterMode::highpass> (y) - y) * colour.lowCutAmount;
                if (colour.highCutAmount > 0.0f)
                    y += (c.highCut.process<FilterMode::lowpass> (y) - y) * colour.highCutAmount;

                // Faded in over the first steps of Wear (or by a dropout), so 0 % is a clean wire
                // rather than a 20 kHz lowpass that still turns the phase.
                const float dulled = c.wear.process<FilterMode::lowpass> (y);
                played[ch] = (y + (dulled - y) * wearBlend) * dropEnv;
            }
            // Mono media: both channels towards their middle.
            if (numChannels == 2 && colour.mono > 0.0f)
            {
                const float mid = 0.5f * (played[0] + played[1]);
                played[0] += (mid - played[0]) * colour.mono;
                played[1] += (mid - played[1]) * colour.mono;
            }

            float peak = 0.0f;
            for (int ch = 0; ch < numChannels; ++ch)
            {
                const float wet = played[ch] * output;
                const float d = dry[(size_t) ch].process (io[ch][i], latency);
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
    // A delay swinging by A samples at f Hz changes the speed by up to 2 pi f A / sr.
    float wowSamples (float depth) const noexcept { return (float) (depth * kMaxWowPercent * 0.01 * sr / (2.0 * kPi * kWowHz)); }
    float flutterSamples (float depth) const noexcept { return (float) (depth * kMaxFlutterPercent * 0.01 * sr / (2.0 * kPi * kFlutterHz)); }
    float warpSamples (float depth, float hz) const noexcept { return (float) (depth * kMaxWarpPercent * 0.01 * sr / (2.0 * kPi * std::max (0.1f, hz))); }
    static float hissLevel (float hiss, float offsetDb) noexcept { return hiss <= 0.0f ? 0.0f : dbToGain (hissDb (hiss) + offsetDb) * 1.73f; } // uniform noise: rms 1/sqrt(3)
    static float noiseLevel (float amount, float floorDb, float rangeDb, float offsetDb) noexcept
    {
        return amount <= 0.0f ? 0.0f : dbToGain (floorDb + rangeDb * std::clamp (amount, 0.0f, 1.0f) + offsetDb);
    }

    /** A medium's fixed colour as far as Wear brings it in: full from 25 % Wear. */
    struct Colour
    {
        float wearToHz = kWearToHz, bumpDb = 0.0f, mono = 0.0f, lowCutHz = 20.0f, highCutHz = 20000.0f, lowCutAmount = 0.0f, highCutAmount = 0.0f;

        void glideTo (const Colour& t, float k) noexcept
        {
            for (auto [v, target] : { std::pair { &wearToHz, t.wearToHz }, { &bumpDb, t.bumpDb }, { &mono, t.mono }, { &lowCutHz, t.lowCutHz },
                                      { &highCutHz, t.highCutHz }, { &lowCutAmount, t.lowCutAmount }, { &highCutAmount, t.highCutAmount } })
                *v = target + (*v - target) * k;
        }
    };

    static Colour mediumColour (const MediumCharacter& m, float wear) noexcept
    {
        const float in = std::clamp (4.0f * wear, 0.0f, 1.0f);
        Colour c;
        c.wearToHz = m.wearToHz;
        c.bumpDb = m.bumpDb * in;
        c.mono = m.mono * in;
        c.lowCutHz = m.lowCutHz > 0.0f ? m.lowCutHz : 20.0f;
        c.highCutHz = m.highCutHz > 0.0f ? m.highCutHz : 20000.0f;
        c.lowCutAmount = m.lowCutHz > 0.0f ? in : 0.0f;
        c.highCutAmount = m.highCutHz > 0.0f ? in : 0.0f;
        return c;
    }

    struct Channel
    {
        HalfbandStage stage;
        FractionalDelay tape;
        Section wear, lowCut, highCut;
        float hissState = 0.0f, surfaceLowState = 0.0f, surfaceHighState = 0.0f, bumpLowState = 0.0f, bumpHighState = 0.0f;
    };

    double sr = 48000.0;
    int centre = 480, latency = 511;
    std::array<Channel, kMaxChannels> channels;
    std::array<DelayLine, kMaxChannels> dry;
    EngineParams params;
    Random random;

    float glide = 0.0f, mediumGlide = 0.0f, hissHighpass = 0.0f, dropAttack = 0.0f, dropRelease = 0.0f;
    float surfaceLow = 0.0f, surfaceHigh = 0.0f, bumpLow = 0.0f, bumpHigh = 0.0f;
    float wowDepth = 0.0f, flutterDepth = 0.0f, warpDepth = 0.0f, satAmount = 0.0f, hissGain = 0.0f, wearAmount = 0.0f, output = 1.0f, mix = 1.0f;
    float surfaceGain = 0.0f, rumbleGain = 0.0f, humGain = 0.0f, rotationHz = 0.5556f;
    Colour colour, colourTarget;
    double wowPhase = 0.0, flutterPhase = 0.0, flutter2Phase = 0.0, rotation = 0.0, humPhase = 0.0;
    float drift = 0.0f, driftTarget = 0.0f;
    int driftCountdown = 0;
    float rumbleTarget = 0.0f, rumble1 = 0.0f, rumble2 = 0.0f;
    int rumbleCountdown = 0;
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

    int chunkLength = 480, chunkFill = 0;
    double chunkCents = 0.0;
    float chunkDropDb = 0.0f, chunkPeak = 0.0f;
};
} // namespace tide::dsp
