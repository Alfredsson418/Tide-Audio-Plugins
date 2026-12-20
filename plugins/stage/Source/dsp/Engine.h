// Tide Stage — places a sound around a listener in a room seen from above, and hears it from
// somewhere else. Distance comes from level, air taking the highs, a narrower image, early
// reflections from the room's walls (image sources), whose gap after the direct sound shrinks as
// the sound moves away, and the room's tail, which stays as loud while the direct sound falls.
// Behind the listener the sound loses some top, as the ears hide it. "Heard from" then puts the
// listener elsewhere: in the next room through a wall, outside the club, underwater, far away
// outdoors, or hears the sound through a small speaker. Header-only, no JUCE, so
// tests/DspTests.cpp can run it on its own.
// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "tide_dsp/Constants.h"
#include "tide_dsp/Filters.h"
#include "tide_dsp/FractionalDelay.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <vector>

namespace tide::dsp
{
/** The choices, in their parameters' order. Stored by index in sessions: append only. */
enum class Room { booth, studio, club, hall };
inline constexpr int kNumRooms = 4;
enum class Place { here, nextRoom, outside, underwater, farAway, speaker };
inline constexpr int kNumPlaces = 6;
enum class Wall { drywall, wood, brick, glass };
inline constexpr int kNumWalls = 4;
enum class Speaker { phone, radio, car };
inline constexpr int kNumSpeakers = 3;

inline constexpr float kMinDistanceM = 1.0f, kMaxDistanceM = 40.0f;
inline constexpr float kMinThicknessCm = 5.0f, kMaxThicknessCm = 60.0f;
inline constexpr float kSpeedOfSound = 343.0f;   // m/s
inline constexpr float kEarHeightM = 1.5f;       // the source and the listener both sit at ear height
inline constexpr float kSlapMs = 240.0f;          // far away: the echo off buildings behind
inline constexpr float kWallClearanceM = 1.0f;    // a room grows to keep the sound this far from its walls

struct EngineParams
{
    float angleDeg = 0.0f;     // where the sound is around the listener: 0 ahead, 90 right, -90 left, 180 behind
    float distanceM = 1.0f;    // from the listener, kMinDistanceM..kMaxDistanceM
    float width = 1.0f;        // 0..1: the source's own stereo width, up close
    float air = 0.5f;          // 0..1: how much the air takes the highs with distance
    Room room = Room::studio;
    float reflections = 0.5f;  // 0..1: the early reflections' level
    float reverb = 0.35f;      // 0..1: the room's tail
    bool keepLevel = false;    // hold the direct sound's level as it moves back
    float outputDb = 0.0f;

    Place place = Place::here;
    float howFarIn = 1.0f;     // 0..1: from right there to fully in the place
    Wall wall = Wall::drywall;
    float thicknessCm = 12.0f;
    float door = 0.0f;         // 0..1: how far the door is open
    Speaker speaker = Speaker::phone;
    float rattle = 0.5f;       // 0..1: outside the club, the wall buzzing on the hits
    float slap = 0.4f;         // 0..1: far away, the echo off buildings
};

/** What the editor shows: peaks since the last block. */
struct EngineMeters
{
    float outPeak = 0.0f, directPeak = 0.0f, reflectionsPeak = 0.0f; // reflections: the early ones and the tail
};

//==============================================================================
/** A room's shape and surfaces. The listener stands in its middle; the room grows to hold a
    sound further away than its walls, keeping its height and surfaces. */
struct RoomShape
{
    float widthM, depthM, heightM;
    float bounceGain;  // what a wall gives back of what hits it
    float dampingHz;   // the reflections' top
    float decaySeconds; // the tail's RT60
    float tailHz;      // the tail's top
    float predelayMs;  // before the tail builds up
};

inline constexpr RoomShape kRooms[kNumRooms] = {
    { 3.0f, 3.5f, 2.4f, 0.45f, 5000.0f, 0.25f, 5000.0f, 2.0f },   // a vocal booth: small, damped, dry
    { 7.0f, 9.0f, 3.2f, 0.65f, 8000.0f, 0.7f, 7000.0f, 8.0f },   // a studio's live room
    { 16.0f, 22.0f, 6.0f, 0.75f, 7000.0f, 1.4f, 5500.0f, 16.0f }, // a club
    { 30.0f, 45.0f, 14.0f, 0.8f, 6000.0f, 2.6f, 4500.0f, 28.0f }, // a concert hall
};

/** The geometry of the room seen from above, shared by the engine and the display: x across
    (0 in the middle, right positive), y from the wall behind the listener to the wall ahead. The
    listener stands in the middle. */
struct StageGeometry
{
    static constexpr int kNumReflections = 12;

    struct Point3
    {
        float x = 0.0f, y = 0.0f, z = 0.0f;
    };
    struct Reflection
    {
        Point3 image;           // the image source
        int order = 1;
        float delaySamples = 0; // after the direct sound
        float gain = 0.0f;      // relative to a source 1 m away
        float panL = 0.0f, panR = 0.0f;
    };

    float widthM = 0.0f, depthM = 0.0f, heightM = 0.0f;
    Point3 listener, source;
    float directM = 1.0f;
    std::array<Reflection, kNumReflections> reflections {};

    static StageGeometry of (const EngineParams& p, double sampleRate) noexcept
    {
        StageGeometry g;
        const auto& shape = kRooms[std::clamp ((int) p.room, 0, kNumRooms - 1)];
        const float d = std::clamp (p.distanceM, kMinDistanceM, kMaxDistanceM);
        const float a = p.angleDeg * (float) kPi / 180.0f;
        const float x = d * std::sin (a), y = d * std::cos (a);
        g.widthM = std::max (shape.widthM, 2.0f * (std::abs (x) + kWallClearanceM));
        g.depthM = std::max (shape.depthM, 2.0f * (std::abs (y) + kWallClearanceM));
        g.heightM = shape.heightM;
        g.listener = { 0.0f, 0.5f * g.depthM, kEarHeightM };
        g.source = { x, g.listener.y + y, kEarHeightM };
        g.directM = std::max (1.0f, distance (g.source, g.listener));

        const float w = 0.5f * g.widthM, sx = g.source.x, sy = g.source.y, sz = g.source.z, D = g.depthM, H = g.heightM;
        const Point3 images[kNumReflections] = {
            { -2.0f * w - sx, sy, sz },              // left wall
            { 2.0f * w - sx, sy, sz },               // right wall
            { sx, 2.0f * D - sy, sz },               // the wall ahead
            { sx, -sy, sz },                         // the wall behind
            { sx, sy, -sz },                         // floor
            { sx, sy, 2.0f * H - sz },               // ceiling
            { -2.0f * w - sx, 2.0f * D - sy, sz },   // left, then ahead
            { 2.0f * w - sx, 2.0f * D - sy, sz },    // right, then ahead
            { -2.0f * w - sx, -sy, sz },             // left, then behind
            { 2.0f * w - sx, -sy, sz },              // right, then behind
            { sx, 2.0f * D - sy, -sz },              // ahead, then floor
            { sx - 4.0f * w, sy, sz },               // right, then left
        };
        const int orders[kNumReflections] = { 1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 2, 2 };
        for (int i = 0; i < kNumReflections; ++i)
        {
            auto& r = g.reflections[(size_t) i];
            r.image = images[i];
            r.order = orders[i];
            const float path = distance (r.image, g.listener);
            r.delaySamples = (path - g.directM) / kSpeedOfSound * (float) sampleRate;
            r.gain = std::pow (shape.bounceGain, (float) r.order) / std::max (1.0f, path);
            // Where it comes from, left to right, with an equal-power pan.
            const float side = (r.image.x - g.listener.x) / std::max (0.01f, std::hypot (r.image.x - g.listener.x, r.image.y - g.listener.y));
            r.panL = std::sqrt (0.5f * (1.0f - side));
            r.panR = std::sqrt (0.5f * (1.0f + side));
        }
        return g;
    }

    static float distance (Point3 a, Point3 b) noexcept { return std::sqrt ((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y) + (a.z - b.z) * (a.z - b.z)); }
};

//==============================================================================
/** A state-variable filter giving low, band and high at once: the band output makes a bell. */
struct Svf
{
    float g = 0.0f, k = 1.0f, a1 = 0.0f, a2 = 0.0f, a3 = 0.0f, s1 = 0.0f, s2 = 0.0f;

    void set (float gain, float q) noexcept
    {
        g = gain;
        k = 1.0f / q;
        a1 = 1.0f / (1.0f + g * (g + k));
        a2 = g * a1;
        a3 = g * a2;
    }
    void reset() noexcept { s1 = s2 = 0.0f; }

    /** A bell: the input plus the band around the cutoff, scaled to `boost` (linear, minus one). */
    float bell (float x, float boost) noexcept
    {
        const float v3 = x - s2;
        const float v1 = a1 * s1 + a2 * v3;
        const float v2 = s2 + a2 * s1 + a3 * v3;
        s1 = 2.0f * v1 - s1;
        s2 = 2.0f * v2 - s2;
        return x + boost * k * v1;
    }
};

/** A value that moves in a straight line to its target over a set number of samples: values
    worked out every few samples then never step. */
struct Ramp
{
    float value = 0.0f, step = 0.0f;
    int left = 0;

    void to (float target, int samples) noexcept
    {
        step = (target - value) / (float) samples;
        left = samples;
    }
    void jump (float target) noexcept
    {
        value = target;
        left = 0;
    }
    float next() noexcept
    {
        if (left > 0)
        {
            value += step;
            if (--left == 0)
                step = 0.0f;
        }
        return value;
    }
};

inline float lerpLog (float from, float to, float t) noexcept { return from * std::pow (to / from, t); }
inline float dbToGain (float db) noexcept { return std::pow (10.0f, db / 20.0f); }

/** What a place does to the sound, fully in it; `amount` scales it in from nothing. */
struct Muffle
{
    float lowpassHz = 20000.0f, highpassHz = 10.0f;
    float bellHz = 200.0f, bellDb = 0.0f, bellQ = 0.9f;
    float gainDb = 0.0f, mono = 0.0f;
};

/** One place, run on both channels: a muffle that is the input itself at amount 0. */
class PlaceFilter
{
public:
    static constexpr int kUpdate = 32;

    // Slow enough that a cutoff sweeping past a note turns its phase gently.
    static constexpr double kGlideMs = 80.0;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        glide = (float) std::exp (-(double) kUpdate / (kGlideMs * 0.001 * sr));
        reset();
    }
    void reset() noexcept
    {
        for (auto& c : ch)
        {
            c.lp.reset();
            c.hp.reset();
            c.bell.reset();
        }
        for (auto* r : { &boost, &gain, &mono, &blend })
            r->jump (0.0f);
        gain.jump (1.0f);
        sinceUpdate = 0;
        fresh = true;
    }

    /** Sets what the place does at `amount`; call every sample, it updates every kUpdate. */
    void set (const Muffle& m, float amount) noexcept
    {
        if (sinceUpdate-- > 0)
            return;
        sinceUpdate = kUpdate - 1;
        // A change of wall, thickness or speaker glides, in octaves and decibels.
        if (fresh)
            current = m;
        else
        {
            auto logGlide = [this] (float& v, float to) { v = to * std::pow (v / to, glide); };
            auto linGlide = [this] (float& v, float to) { v = to + (v - to) * glide; };
            logGlide (current.lowpassHz, m.lowpassHz);
            logGlide (current.highpassHz, m.highpassHz);
            logGlide (current.bellHz, m.bellHz);
            linGlide (current.bellDb, m.bellDb);
            linGlide (current.bellQ, m.bellQ);
            linGlide (current.gainDb, m.gainDb);
            linGlide (current.mono, m.mono);
        }
        const bool wasFresh = fresh;
        fresh = false;

        const float t = std::clamp (amount, 0.0f, 1.0f);
        const float lp = prewarp (lerpLog (20000.0f, current.lowpassHz, t), sr);
        const float hp = prewarp (lerpLog (10.0f, current.highpassHz, t), sr);
        const float bell = prewarp (current.bellHz, sr);
        for (auto& c : ch)
        {
            c.lp.setCutoff (lp);
            c.hp.configure (2, hp, 0.70710678f);
            c.bell.set (bell, current.bellQ);
        }
        // A bell still travelling to its new frequency is held back, so it doesn't sweep its boost
        // through every note on the way (half its level per octave left to go).
        const float hold = std::exp2 (-std::abs (std::log2 (current.bellHz / m.bellHz)));
        bellHold = wasFresh ? 1.0f : hold + (bellHold - hold) * glide;
        boost.to (dbToGain (current.bellDb * t * bellHold) - 1.0f, kUpdate);
        gain.to (dbToGain (current.gainDb * t), kUpdate);
        mono.to (current.mono * t, kUpdate);
        // Near amount 0 the filters still sit at the edges of hearing; blend them in so the place
        // starts from the input itself.
        blend.to (std::min (1.0f, t * 20.0f), kUpdate);
    }

    void process (float& l, float& r) noexcept
    {
        const float m = 0.5f * (l + r), mo = mono.next(), b = blend.next();
        const float bo = boost.next(), g = gain.next();
        l += (m - l) * mo;
        r += (m - r) * mo;
        l += (run (ch[0], l, bo, g) - l) * b;
        r += (run (ch[1], r, bo, g) - r) * b;
    }

private:
    struct Channel
    {
        Butterworth4<FilterMode::lowpass> lp;
        Section hp;
        Svf bell;
    };

    static float run (Channel& c, float x, float boost, float gain) noexcept
    {
        x = c.hp.process<FilterMode::highpass> (x);
        x = c.lp.process (x);
        return c.bell.bell (x, boost) * gain;
    }

    double sr = 48000.0;
    std::array<Channel, 2> ch;
    Ramp boost, gain, mono, blend;
    Muffle current;
    float glide = 0.0f;
    bool fresh = true;
    float bellHold = 1.0f;
    int sinceUpdate = 0;
};

/** What each place does, fully in it. */
inline Muffle wallMuffle (Wall wall, float thicknessCm) noexcept
{
    // Mass law: a heavier, thicker wall lets less through, and less of the highs.
    // Each material also rings in its own way: drywall booms hollow, wood is warm, brick is dead,
    // glass rings high.
    struct Material { float cutHz, lossDb, bellHz, bellDb, bellQ; };
    static constexpr Material materials[kNumWalls] = {
        { 800.0f, 12.0f, 110.0f, 6.0f, 1.4f },
        { 600.0f, 16.0f, 260.0f, 5.0f, 1.0f },
        { 200.0f, 26.0f, 70.0f, 2.0f, 0.7f },
        { 1600.0f, 14.0f, 2600.0f, 7.0f, 2.5f },
    };
    const auto& m = materials[std::clamp ((int) wall, 0, kNumWalls - 1)];
    const float th = std::clamp (thicknessCm, kMinThicknessCm, kMaxThicknessCm) / 12.0f;
    Muffle mu;
    mu.lowpassHz = std::clamp (m.cutHz / th, 60.0f, 4000.0f);
    mu.gainDb = -(m.lossDb + 12.0f * std::log2 (th));
    mu.bellHz = m.bellHz;
    mu.bellDb = m.bellDb;
    mu.bellQ = m.bellQ;
    mu.mono = 0.6f;
    return mu;
}

inline Muffle placeMuffle (Place place) noexcept
{
    Muffle m;
    switch (place)
    {
        case Place::outside: // only the bass and the kick through brick
            m.lowpassHz = 120.0f; m.gainDb = -10.0f; m.bellHz = 60.0f; m.bellDb = 6.0f; m.mono = 1.0f;
            break;
        case Place::underwater:
            m.lowpassHz = 380.0f; m.gainDb = -6.0f; m.bellHz = 300.0f; m.bellDb = 6.0f; m.bellQ = 0.9f; m.mono = 0.5f;
            break;
        case Place::farAway: // the air takes the highs, the ground the lows
            m.lowpassHz = 2500.0f; m.highpassHz = 90.0f; m.gainDb = -14.0f; m.mono = 0.7f;
            break;
        case Place::here: case Place::nextRoom: case Place::speaker: break;
    }
    return m;
}

inline Muffle speakerMuffle (Speaker s) noexcept
{
    Muffle m;
    switch (s)
    {
        // A phone is all harsh upper mids; a radio boxy and mid-heavy; a car's speakers full, with
        // the cabin's boom.
        case Speaker::phone: m.highpassHz = 550.0f; m.lowpassHz = 3400.0f; m.bellHz = 2500.0f; m.bellDb = 8.0f; m.bellQ = 1.5f; m.mono = 1.0f; break;
        case Speaker::radio: m.highpassHz = 200.0f; m.lowpassHz = 4500.0f; m.bellHz = 800.0f; m.bellDb = 6.0f; m.bellQ = 1.2f; m.mono = 1.0f; break;
        case Speaker::car: m.highpassHz = 40.0f; m.lowpassHz = 11000.0f; m.bellHz = 70.0f; m.bellDb = 9.0f; m.bellQ = 1.0f; m.mono = 0.0f; break;
    }
    return m;
}

inline float speakerDrive (Speaker s) noexcept
{
    constexpr float drive[kNumSpeakers] = { 0.7f, 0.35f, 0.1f };
    return drive[std::clamp ((int) s, 0, kNumSpeakers - 1)];
}

//==============================================================================
/** A small seeded random generator: the far-away wind is the same on every render. */
struct Random
{
    std::uint32_t state = 0x9e3779b9u;
    void seed (std::uint32_t s) noexcept { state = s != 0 ? s : 0x9e3779b9u; }
    float next() noexcept // 0..1
    {
        state ^= state << 13;
        state ^= state >> 17;
        state ^= state << 5;
        return (float) (state >> 8) * (1.0f / 16777216.0f);
    }
};

/** The room's tail: eight delay lines fed back through a Hadamard matrix, each losing its top and
    as much level per pass as the decay time asks. The lines' lengths scale with the room; the
    engine keeps two, so a change of room starts a fresh one while the old one rings out. */
class Tail
{
public:
    static constexpr int kLines = 8;
    static constexpr double kLineMs[kLines] = { 29.7, 33.9, 38.3, 42.7, 47.9, 53.3, 59.9, 66.1 };
    static constexpr double kMaxScale = 1.0;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        for (int i = 0; i < kLines; ++i)
            lines[(size_t) i].prepare ((int) std::ceil (kLineMs[i] * kMaxScale * 0.001 * sr) + 8);
        reset();
    }

    void reset() noexcept
    {
        for (auto& l : lines)
            l.clear();
        for (auto& f : damping)
            f.reset();
    }

    /** Sets the room: its size (0..1 of the longest lines), decay time and top. Only while it is
        silent: the lengths change at once. */
    void set (float scale, float decaySeconds, float topHz) noexcept
    {
        const float g = prewarp (topHz, sr);
        for (int i = 0; i < kLines; ++i)
        {
            const float len = std::max (FractionalDelay::kMinDelaySamples, (float) (kLineMs[i] * 0.001 * sr) * scale);
            lengths[(size_t) i] = len;
            // Each pass loses 60 dB over the decay time, in proportion to the line's length.
            feedback[(size_t) i] = std::pow (10.0f, -3.0f * (len / (float) sr) / std::max (0.05f, decaySeconds));
            damping[(size_t) i].configure (1, g, 0.0f);
        }
    }

    void process (float in, float& outL, float& outR) noexcept
    {
        std::array<float, kLines> v;
        for (int i = 0; i < kLines; ++i)
            v[(size_t) i] = damping[(size_t) i].process<FilterMode::lowpass> (lines[(size_t) i].read (lengths[(size_t) i])) * feedback[(size_t) i];
        // Half the lines to each side, with mixed signs, so left and right are uncorrelated.
        outL = v[0] - v[2] + v[4] - v[6];
        outR = v[1] - v[3] + v[5] - v[7];
        // A fast Hadamard transform, normalised: it keeps the energy and mixes every line into every other.
        for (int h = 1; h < kLines; h <<= 1)
            for (int i = 0; i < kLines; i += 2 * h)
                for (int j = i; j < i + h; ++j)
                {
                    const float a = v[(size_t) j], b = v[(size_t) (j + h)];
                    v[(size_t) j] = a + b;
                    v[(size_t) (j + h)] = a - b;
                }
        constexpr float norm = 0.35355339f; // 1 / sqrt (8)
        for (int i = 0; i < kLines; ++i)
            lines[(size_t) i].write (v[(size_t) i] * norm + ((i & 1) ? -in : in));
    }

private:
    double sr = 48000.0;
    std::array<FractionalDelay, kLines> lines;
    std::array<float, kLines> lengths {};
    std::array<float, kLines> feedback {};
    std::array<Section, kLines> damping;
};

//==============================================================================
class Engine
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr double kGlideMs = 30.0, kGeometryGlideMs = 50.0, kPlaceGlideMs = 120.0;
    static constexpr int kGeometryUpdate = 32; // samples between geometry updates
    static constexpr double kMaxReflectionMs = 400.0;
    static constexpr double kDiffuseMs[2][2] = { { 5.3, 7.9 }, { 6.1, 8.7 } }; // per channel
    static constexpr float kRearHz = 2500.0f, kRearMix = 0.75f;     // behind: the top the ears hide
    // ...and the outer ear's shadow, where hearing is keenest: behind sounds hollow, not just dull.
    static constexpr float kRearDipHz = 4000.0f, kRearDipDb = -9.0f, kRearDipQ = 1.0f;
    static constexpr float kTailScale[kNumRooms] = { 0.35f, 0.6f, 0.85f, 1.0f };
    // How loud each room's tail is at Reverb 50 %, against the direct sound 4 m away: bigger
    // rooms ring louder. The sends are fitted to give those levels (testReverb holds them).
    static constexpr float kTailLevelDb[kNumRooms] = { -4.0f, 0.0f, 1.0f, 2.0f };
    static constexpr float kTailSend[kNumRooms] = { 1.153f, 0.977f, 1.038f, 0.732f };
    static constexpr float kTailCalibration = 0.2f;                 // set by testReverb's critical distance
    static constexpr double kWobbleMs = 3.0, kWobbleDepthMs = 1.5, kWobbleHz = 0.35;
    static constexpr double kWindStepMs = 350.0, kRoomFadeMs = 25.0, kTailCrossfadeMs = 30.0;

    void prepare (double sampleRate)
    {
        sr = sampleRate;
        erDelay.prepare ((int) std::ceil (kMaxReflectionMs * 0.001 * sr) + 4);
        slapDelay.prepare ((int) std::ceil (kSlapMs * 0.001 * sr) + 4);
        for (int c = 0; c < 2; ++c)
            for (int i = 0; i < 2; ++i)
            {
                auto& a = diffusers[(size_t) c][(size_t) i];
                a.length = std::max (1, (int) std::lround (kDiffuseMs[c][i] * 0.001 * sr));
                a.buffer.assign ((size_t) a.length, 0.0f);
            }
        glide = coeff (kGlideMs);
        geometryGlide = (float) std::exp (-(double) kGeometryUpdate / (kGeometryGlideMs * 0.001 * sr));
        placeGlide = coeff (kPlaceGlideMs);
        rattleAttack = coeff (2.0);
        rattleRelease = coeff (80.0);
        windGlide = (float) std::exp (-(double) kGeometryUpdate / (400.0 * 0.001 * sr));
        for (auto& f : places)
            f.prepare (sr);
        speakerFilter.prepare (sr);
        for (auto& t : tails)
            t.tail.prepare (sr);
        for (auto& w : wobble)
            w.prepare ((int) std::ceil ((kWobbleMs + kWobbleDepthMs) * 0.001 * sr) + 4);
        for (auto& f : rearLp)
            f.configure (1, prewarp (kRearHz, sr), 0.0f);
        for (auto& f : rearDip)
            f.set (prewarp (kRearDipHz, sr), kRearDipQ);
        reset();
    }

    void reset() noexcept
    {
        erDelay.clear();
        slapDelay.clear();
        for (auto& c : diffusers)
            for (auto& a : c)
            {
                std::fill (a.buffer.begin(), a.buffer.end(), 0.0f);
                a.pos = 0;
            }
        for (auto& f : air)
            f.reset();
        for (auto& f : damping)
            f.reset();
        for (auto& f : places)
            f.reset();
        speakerFilter.reset();
        doorLp[0].reset();
        doorLp[1].reset();
        slapLp.reset();
        for (auto& f : rattleLow)
            f.reset();
        rattleHp.reset();
        rattleEnv = 0.0f;
        drive = speakerDrive (params.speaker);
        for (auto& t : tails)
            t.tail.reset();
        for (auto& w : wobble)
            w.clear();
        for (auto& f : rearLp)
            f.reset();
        for (auto& f : rearDip)
            f.reset();
        wobblePhase = 0.0f;
        wobbleDirty = false;
        random.seed (0x5747u);
        wind = windTarget = 0.0f;
        sinceWind = 0;

        smooth = targets();
        for (int i = 0; i < kNumPlaces; ++i)
            amount[(size_t) i] = i == (int) params.place ? params.howFarIn : 0.0f;
        dampingHz = kRooms[std::clamp ((int) params.room, 0, kNumRooms - 1)].dampingHz;
        sinceGeometry = 0;
        updateGeometry (true);
    }

    void setParams (const EngineParams& p) noexcept { params = p; }

    /** No lookahead and no oversampling: Stage adds no latency. */
    int getLatencySamples() const noexcept { return 0; }

    void process (float* const* channels, int numChannels, int numSamples, EngineMeters& meters) noexcept
    {
        numChannels = std::clamp (numChannels, 1, kMaxChannels);
        const bool stereo = numChannels > 1;
        const Targets target = targets();
        const auto wallM = wallMuffle (params.wall, params.thicknessCm);
        const auto speakerM = speakerMuffle (params.speaker);
        const float driveTarget = speakerDrive (params.speaker);

        for (int i = 0; i < numSamples; ++i)
        {
            smooth.glideTowards (target, glide);
            drive = driveTarget + (drive - driveTarget) * glide;
            for (int k = 0; k < kNumPlaces; ++k)
            {
                const float to = k == (int) params.place ? smooth.howFarIn : 0.0f;
                amount[(size_t) k] = to + (amount[(size_t) k] - to) * placeGlide;
            }
            if (sinceGeometry-- <= 0)
                updateGeometry (false);

            float l = channels[0][i];
            float r = stereo ? channels[1][i] : l;

            // A small speaker plays the sound before it is placed: it stands on the stage.
            if (const float t = amount[(size_t) Place::speaker]; t > 1.0e-4f)
            {
                speakerFilter.set (speakerM, t);
                speakerFilter.process (l, r);
                const float k = 1.0f + 6.0f * drive;
                l += t * (std::tanh (k * l) / k - l);
                r += t * (std::tanh (k * r) / k - r);
            }
            else
                speakerFilter.reset();

            // The source: its width narrows as it moves back, then it is panned across the stage.
            const float mid = 0.5f * (l + r), side = 0.5f * (l - r) * smooth.width * widthNarrowing.next();
            float dl = (mid + side) * panL.next(), dr = (mid - side) * panR.next();
            // The air takes the highs: a gentle lowpass, blended in from nothing up close.
            const float airMix = airBlend.next(), direct = directGain.next();
            dl += (air[0].process<FilterMode::lowpass> (dl) - dl) * airMix;
            dr += (air[1].process<FilterMode::lowpass> (dr) - dr) * airMix;
            // Behind, the ears hide the top.
            const float rear = rearMix.next(), dip = rearDipGain.next();
            dl += (rearLp[0].process<FilterMode::lowpass> (dl) - dl) * rear;
            dr += (rearLp[1].process<FilterMode::lowpass> (dr) - dr) * rear;
            dl = rearDip[0].bell (dl, dip);
            dr = rearDip[1].bell (dr, dip);
            dl *= direct;
            dr *= direct;

            // Early reflections of the source, from the room's walls, floor and ceiling.
            float el = 0.0f, er = 0.0f;
            for (auto& tap : taps)
            {
                const float v = erDelay.read (tap.delay.next());
                el += v * tap.gainL.next();
                er += v * tap.gainR.next();
            }
            // The tail builds from the sound after the room's predelay.
            const float send = tailSend.next();
            float tl = 0.0f, tr = 0.0f;
            for (auto& t : tails)
            {
                float l1 = 0.0f, r1 = 0.0f;
                t.tail.process (erDelay.read (t.predelay) * send * t.input.next(), l1, r1);
                tl += l1;
                tr += r1;
            }
            erDelay.write (mid * levelGain.next());
            const float room = erGain.next(), fade = tapFade.next();
            el *= fade;
            er *= fade;
            el = diffuse (diffusers[0], damping[0].process<FilterMode::lowpass> (el)) * room;
            er = diffuse (diffusers[1], damping[1].process<FilterMode::lowpass> (er)) * room;
            el += tl;
            er += tr;

            meters.directPeak = std::max (meters.directPeak, std::max (std::abs (dl), std::abs (dr)));
            meters.reflectionsPeak = std::max (meters.reflectionsPeak, std::max (std::abs (el), std::abs (er)));
            l = dl + el;
            r = dr + er;

            // Heard from somewhere else: each place is the input at amount 0, so they run one after
            // the other and a change of place crossfades as one amount falls and the next rises.
            if (const float t = amount[(size_t) Place::nextRoom]; t > 1.0e-4f)
            {
                auto& f = places[0];
                f.set (wallM, t);
                const float inL = l, inR = r;
                f.process (l, r);
                // An open door lets more through, and more of the top.
                const float door = std::clamp (smooth.door, 0.0f, 1.0f);
                const float dg = dbToGain (-3.0f * t);
                const float dlp = doorLp[0].process<FilterMode::lowpass> (inL) * dg;
                const float drp = doorLp[1].process<FilterMode::lowpass> (inR) * dg;
                l += (dlp - l) * door;
                r += (drp - r) * door;
            }
            else
                places[0].reset();

            if (const float t = amount[(size_t) Place::outside]; t > 1.0e-4f)
            {
                // The wall buzzes on the hits: the bass, clipped to a buzz and kept to its top,
                // gated by how loud the bass is.
                const float low = rattleLow[1].process<FilterMode::lowpass> (rattleLow[0].process<FilterMode::lowpass> (0.5f * (l + r)));
                const float level = std::abs (low);
                rattleEnv = level + (rattleEnv - level) * (level > rattleEnv ? rattleAttack : rattleRelease);
                const float buzz = rattleHp.process<FilterMode::highpass> (std::clamp (low * 40.0f, -1.0f, 1.0f));
                const float gate = std::clamp ((rattleEnv - 0.03f) / 0.12f, 0.0f, 1.0f);
                const float rattle = buzz * gate * 0.06f * smooth.rattle * t;
                places[1].set (placeMuffle (Place::outside), t);
                places[1].process (l, r);
                l += rattle;
                r += rattle;
            }
            else
                places[1].reset();

            if (const float t = amount[(size_t) Place::underwater]; t > 1.0e-4f)
            {
                places[2].set (placeMuffle (Place::underwater), t);
                places[2].process (l, r);
                // The water sways: a slow pitch wobble, out of step between the ears.
                wobblePhase += (float) (kWobbleHz / sr);
                if (wobblePhase >= 1.0f)
                    wobblePhase -= 1.0f;
                const float base = (float) (kWobbleMs * 0.001 * sr), depth = (float) (kWobbleDepthMs * 0.001 * sr);
                wobbleDirty = true;
                const float in[2] = { l, r };
                float out[2];
                for (int c = 0; c < 2; ++c)
                {
                    const float lfo = std::sin (2.0f * (float) kPi * (wobblePhase + 0.25f * (float) c));
                    out[c] = wobble[(size_t) c].read (2.0f + t * (base + depth * lfo));
                    wobble[(size_t) c].write (in[c]);
                }
                l += (out[0] - l) * t;
                r += (out[1] - r) * t;
            }
            else
            {
                places[2].reset();
                if (wobbleDirty)
                {
                    for (auto& w : wobble)
                        w.clear();
                    wobbleDirty = false;
                }
            }

            {
                const float t = amount[(size_t) Place::farAway];
                // Buildings far behind give the sound back once, late and dull.
                const float slapIn = slapLp.process<FilterMode::lowpass> (0.5f * (l + r));
                const float slap = slapDelay.read ((float) (kSlapMs * 0.001 * sr));
                slapDelay.write (slapIn);
                if (t > 1.0e-4f)
                {
                    places[3].set (placeMuffle (Place::farAway), t);
                    places[3].process (l, r);
                    const float s = slap * 0.35f * smooth.slap * t;
                    // The wind carries the sound in and out.
                    const float w = windGain.next();
                    l = (l + s) * w;
                    r = (r + s) * w;
                }
                else
                    places[3].reset();
            }

            const float out = outGain.next();
            l *= out;
            r *= out;
            meters.outPeak = std::max (meters.outPeak, std::max (std::abs (l), std::abs (r)));
            channels[0][i] = stereo ? l : 0.5f * (l + r);
            if (stereo)
                channels[1][i] = r;
        }
    }

private:
    struct Targets
    {
        float dirX = 0.0f, dirY = 1.0f; // the direction, glided as a vector so it turns the short way
        float logDistance = 0.0f, width = 1.0f, air = 0.5f, reflections = 0.5f, reverb = 0.35f, keepLevel = 0.0f;
        float outputDb = 0.0f, howFarIn = 1.0f, door = 0.0f, rattle = 0.5f, slap = 0.4f;

        void glideTowards (const Targets& t, float c) noexcept
        {
            auto g = [c] (float& v, float to) { v = to + (v - to) * c; };
            g (dirX, t.dirX);
            g (dirY, t.dirY);
            g (logDistance, t.logDistance);
            g (width, t.width);
            g (air, t.air);
            g (reflections, t.reflections);
            g (reverb, t.reverb);
            g (keepLevel, t.keepLevel);
            g (outputDb, t.outputDb);
            g (howFarIn, t.howFarIn);
            g (door, t.door);
            g (rattle, t.rattle);
            g (slap, t.slap);
        }
    };

    struct Tap
    {
        Ramp delay, gainL, gainR;
    };

    struct Allpass
    {
        std::vector<float> buffer;
        int length = 1, pos = 0;
    };

    Targets targets() const noexcept
    {
        Targets t;
        const float a = params.angleDeg * (float) kPi / 180.0f;
        t.dirX = std::sin (a);
        t.dirY = std::cos (a);
        t.logDistance = std::log (std::clamp (params.distanceM, kMinDistanceM, kMaxDistanceM));
        t.width = std::clamp (params.width, 0.0f, 1.0f);
        t.air = std::clamp (params.air, 0.0f, 1.0f);
        t.reflections = std::clamp (params.reflections, 0.0f, 1.0f);
        t.reverb = std::clamp (params.reverb, 0.0f, 1.0f);
        t.keepLevel = params.keepLevel ? 1.0f : 0.0f;
        t.outputDb = params.outputDb;
        t.howFarIn = std::clamp (params.howFarIn, 0.0f, 1.0f);
        t.door = std::clamp (params.door, 0.0f, 1.0f);
        t.rattle = std::clamp (params.rattle, 0.0f, 1.0f);
        t.slap = std::clamp (params.slap, 0.0f, 1.0f);
        return t;
    }

    static float coeff (double ms, double sampleRate) noexcept { return (float) std::exp (-1.0 / (ms * 0.001 * sampleRate)); }
    float coeff (double ms) const noexcept { return coeff (ms, sr); }

    /** Everything that follows from where the source stands, at the glided values. */
    void updateGeometry (bool jump) noexcept
    {
        sinceGeometry = kGeometryUpdate - 1;
        EngineParams p = params;
        // A change of room fades the reflections out, moves them, and fades them back in: sliding
        // every delay to the new room's would chirp.
        const float fadeStep = (float) (kGeometryUpdate / (kRoomFadeMs * 0.001 * sr));
        bool moveTaps = jump;
        if (jump)
        {
            geometryRoom = params.room;
            roomFade = 1.0f;
        }
        else if (geometryRoom != params.room)
        {
            if (roomFade <= 0.0f && roomFadeSent <= 0.0f)
            {
                geometryRoom = params.room;
                moveTaps = true;
            }
            roomFade = std::max (0.0f, roomFade - fadeStep);
        }
        else
            roomFade = std::min (1.0f, roomFade + fadeStep);
        p.room = geometryRoom;
        // Halfway through a turn the vector is shorter than 1; its direction is what counts.
        const float dirLen = std::max (1.0e-4f, std::hypot (smooth.dirX, smooth.dirY));
        const float dirX = smooth.dirX / dirLen, dirY = smooth.dirY / dirLen;
        p.angleDeg = std::atan2 (dirX, dirY) * 180.0f / (float) kPi;
        p.distanceM = std::exp (smooth.logDistance);
        const auto g = StageGeometry::of (p, sr);
        const float c = jump ? 0.0f : geometryGlide;
        const float cTaps = moveTaps ? 0.0f : c;
        // Every value below ramps to where it should be by the next update, so nothing steps.
        auto set = [jump] (Ramp& ramp, float target)
        {
            if (jump)
                ramp.jump (target);
            else
                ramp.to (target, kGeometryUpdate);
        };
        // A change of room glides its reflections into place rather than jumping (which would
        // click): the taps follow a smoothed copy of the room's.
        for (int i = 0; i < StageGeometry::kNumReflections; ++i)
        {
            const auto& r = g.reflections[(size_t) i];
            auto& tap = taps[(size_t) i];
            auto& target = tapTargets[(size_t) i];
            target.delay = r.delaySamples + (target.delay - r.delaySamples) * cTaps;
            target.gainL = r.gain * r.panL + (target.gainL - r.gain * r.panL) * cTaps;
            target.gainR = r.gain * r.panR + (target.gainR - r.gain * r.panR) * cTaps;
            if (moveTaps)
            {
                tap.delay.jump (target.delay);
                tap.gainL.jump (target.gainL);
                tap.gainR.jump (target.gainR);
            }
            else
            {
                set (tap.delay, target.delay);
                set (tap.gainL, target.gainL);
                set (tap.gainR, target.gainR);
            }
        }

        // The direct sound falls 6 dB a doubling while the tail stays put. Keep level holds the
        // sum of the direct sound, the reflections and the tail at what it is 1 m away, turning
        // all three together, so the distance still shows in their balance but not in loudness.
        const float level = 1.0f / g.directM;
        const float walls = 1.0f - amount[(size_t) Place::farAway];
        EngineParams nearby = p;
        nearby.distanceM = kMinDistanceM;
        const float tailEnergy = tailEnergyNow (walls);
        const float here = energyAt (StageGeometry::of (nearby, sr), 1.0f, walls, tailEnergy);
        const float there = energyAt (g, level, walls, tailEnergy);
        const float makeupTarget = 1.0f + (std::sqrt (here / std::max (1.0e-9f, there)) - 1.0f) * smooth.keepLevel; // 1 when not keeping
        makeup = jump ? makeupTarget : makeupTarget + (makeup - makeupTarget) * geometryGlide;
        set (levelGain, makeup);
        set (directGain, level * makeup);
        // Outdoors there are no walls: far away fades the room out.
        set (erGain, smooth.reflections * (1.0f - amount[(size_t) Place::farAway]));
        set (tapFade, roomFade);
        roomFadeSent = roomFade;

        // Equal power from left to right, 0 dB in the middle: in stereo, ahead and behind pan alike,
        // and the rear's darker, hollower top tells them apart.
        const float angle = (0.5f * dirX + 0.5f) * 0.5f * (float) kPi;
        set (panL, std::sqrt (2.0f) * std::cos (angle));
        set (panR, std::sqrt (2.0f) * std::sin (angle));
        // Further back, a source takes up less of the view.
        const float d = g.directM;
        set (widthNarrowing, std::clamp (std::sqrt (2.0f / d), 0.15f, 1.0f));

        const float behind = std::clamp (-dirY, 0.0f, 1.0f);
        set (rearMix, kRearMix * behind);
        set (rearDipGain, dbToGain (kRearDipDb * behind) - 1.0f);

        const float airHz = 20000.0f / (1.0f + smooth.air * 0.25f * (d - 1.0f));
        for (auto& f : air)
            f.configure (1, prewarp (airHz, sr), 0.0f);
        set (airBlend, std::clamp ((20000.0f - airHz) / 2000.0f, 0.0f, 1.0f));

        const auto& shape = kRooms[std::clamp ((int) params.room, 0, kNumRooms - 1)];
        dampingHz = shape.dampingHz + (dampingHz - shape.dampingHz) * c;
        for (auto& f : damping)
            f.configure (1, prewarp (dampingHz, sr), 0.0f);
        // The tail. A change of room moves the input to the other tail, set up afresh for the new
        // room, while the old one rings out: stretching one tail's lines would bend its pitch.
        // A change waits until the last crossfade has finished.
        const float mixStep = (float) (kGeometryUpdate / (kTailCrossfadeMs * 0.001 * sr));
        if (jump)
        {
            for (auto& t : tails)
                setUpTail (t, params.room);
            tailMix = 0.0f;
            activeTail = 0;
        }
        else
        {
            const float to = (float) activeTail;
            tailMix = to > tailMix ? std::min (to, tailMix + mixStep) : std::max (to, tailMix - mixStep);
            const bool settled = std::abs (tailMix - to) < 1.0e-6f;
            if (tails[(size_t) activeTail].room != params.room && settled)
            {
                activeTail = 1 - activeTail;
                auto& t = tails[(size_t) activeTail];
                t.tail.reset();
                setUpTail (t, params.room);
            }
        }
        for (int k = 0; k < 2; ++k)
        {
            auto& t = tails[(size_t) k];
            const int room = (int) t.room;
            const float weight = k == 0 ? 1.0f - tailMix : tailMix;
            set (t.input, weight * kTailSend[room]);
        }
        // Heard from another room, outside or underwater, the room around the sound carries more
        // of it than the sound itself; far away outdoors there is no room at all.
        const float placeBoostDb = 6.0f * amount[(size_t) Place::nextRoom] + 4.0f * amount[(size_t) Place::outside]
                                   + 6.0f * amount[(size_t) Place::underwater];
        set (tailSend, smooth.reverb * kTailCalibration * dbToGain (placeBoostDb) * (1.0f - amount[(size_t) Place::farAway]));

        // Far away, the wind: a slow random swell of up to 3 dB either way, seeded.
        if (sinceWind-- <= 0)
        {
            sinceWind = (int) (kWindStepMs * 0.001 * sr / kGeometryUpdate);
            windTarget = 2.0f * random.next() - 1.0f;
        }
        wind = windTarget + (wind - windTarget) * windGlide;
        set (windGain, dbToGain (3.0f * wind * amount[(size_t) Place::farAway]));

        const float doorHz = lerpLog (20000.0f, 9000.0f, amount[(size_t) Place::nextRoom]);
        for (auto& f : doorLp)
            f.configure (1, prewarp (doorHz, sr), 0.0f);
        slapLp.configure (1, prewarp (1500.0, sr), 0.0f);
        for (auto& f : rattleLow)
            f.configure (1, prewarp (150.0, sr), 0.0f);
        rattleHp.configure (2, prewarp (1500.0, sr), 0.70710678f);
        set (outGain, dbToGain (smooth.outputDb));
    }

    /** What the room's tail adds, in energy against the direct sound 1 m away, from the room's
        level at 4 m. Without the places' boosts, which are meant to be heard. */
    float tailEnergyNow (float room) const noexcept
    {
        const int r = std::clamp ((int) params.room, 0, kNumRooms - 1);
        const float send = smooth.reverb / 0.5f * room;
        return send * send * std::pow (10.0f, 0.1f * kTailLevelDb[r]) / 16.0f;
    }

    /** The direct sound at `direct`, its early reflections and the tail, in energy. */
    float energyAt (const StageGeometry& g, float direct, float room, float tailEnergy) const noexcept
    {
        float reflections = 0.0f;
        for (const auto& r : g.reflections)
            reflections += 0.5f * r.gain * r.gain * (r.panL * r.panL + r.panR * r.panR);
        const float er = smooth.reflections * room;
        return direct * direct + reflections * er * er + tailEnergy;
    }

    // Two short allpasses per channel smear the reflections into a cluster rather than a comb.
    static float diffuse (std::array<Allpass, 2>& chain, float x) noexcept
    {
        constexpr float g = 0.5f;
        for (auto& a : chain)
        {
            const float delayed = a.buffer[(size_t) a.pos];
            const float v = x + g * delayed;
            a.buffer[(size_t) a.pos] = v;
            a.pos = (a.pos + 1) % a.length;
            x = delayed - g * v;
        }
        return x;
    }

    double sr = 48000.0;
    EngineParams params;
    Targets smooth;
    float glide = 0.0f, geometryGlide = 0.0f, placeGlide = 0.0f, rattleAttack = 0.0f, rattleRelease = 0.0f;
    int sinceGeometry = 0;

    struct TapTarget
    {
        float delay = 2.0f, gainL = 0.0f, gainR = 0.0f;
    };
    std::array<Tap, StageGeometry::kNumReflections> taps {};
    std::array<TapTarget, StageGeometry::kNumReflections> tapTargets {};
    FractionalDelay erDelay, slapDelay;
    std::array<std::array<Allpass, 2>, 2> diffusers;
    std::array<Section, 2> air, damping, doorLp;
    Section slapLp, rattleHp;
    std::array<Section, 2> rattleLow;
    float rattleEnv = 0.0f, drive = 0.0f;
    Ramp panL, panR, directGain, levelGain, erGain, outGain, widthNarrowing, airBlend, rearMix, rearDipGain, tapFade;
    Ramp tailSend, windGain;
    float dampingHz = 8000.0f, makeup = 1.0f;
    std::array<Section, 2> rearLp;
    std::array<Svf, 2> rearDip;

    struct RoomTail
    {
        Tail tail;
        Room room = Room::studio;
        float predelay = 2.0f; // samples
        Ramp input;
    };
    std::array<RoomTail, 2> tails;
    int activeTail = 0;
    float tailMix = 0.0f; // 0: all into the first tail, 1: all into the second

    void setUpTail (RoomTail& t, Room room) noexcept
    {
        const int r = std::clamp ((int) room, 0, kNumRooms - 1);
        t.room = (Room) r;
        t.tail.set (kTailScale[r], kRooms[r].decaySeconds, kRooms[r].tailHz);
        t.predelay = std::max (FractionalDelay::kMinDelaySamples, (float) (kRooms[r].predelayMs * 0.001 * sr));
    }

    std::array<FractionalDelay, 2> wobble;
    float wobblePhase = 0.0f;
    bool wobbleDirty = false;

    Random random;
    float wind = 0.0f, windTarget = 0.0f, windGlide = 0.0f;
    Room geometryRoom = Room::studio;
    float roomFade = 1.0f, roomFadeSent = 1.0f;
    int sinceWind = 0;

    std::array<float, kNumPlaces> amount {};
    std::array<PlaceFilter, 4> places; // next room, outside, underwater, far away
    PlaceFilter speakerFilter;
};
} // namespace tide::dsp
