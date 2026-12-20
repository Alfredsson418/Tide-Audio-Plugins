// Tide Stage — places a sound on a stage seen from above, and hears it from somewhere else.
// Distance comes from level, air taking the highs, a narrower image and early reflections from
// the room's walls (image sources), whose gap after the direct sound shrinks as the sound moves
// back. No reverb tail: the mix's own reverb stays in charge of that. "Heard from" then puts the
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
inline constexpr float kListenerFromFrontM = 1.0f; // the listener's distance from the wall behind them
inline constexpr float kSlapMs = 240.0f;          // far away: the echo off buildings behind

struct EngineParams
{
    float pan = 0.0f;          // -1 left .. 1 right, across the stage
    float distanceM = 1.0f;    // from the listener, kMinDistanceM..kMaxDistanceM
    float width = 1.0f;        // 0..1: the source's own stereo width, up close
    float air = 0.5f;          // 0..1: how much the air takes the highs with distance
    Room room = Room::studio;
    float reflections = 0.5f;  // 0..1: the early reflections' level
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
    float outPeak = 0.0f, directPeak = 0.0f, reflectionsPeak = 0.0f;
};

//==============================================================================
/** A room's shape and surfaces. The room grows deeper to hold a source further back than it is
    deep, keeping its width, height and surfaces. */
struct RoomShape
{
    float widthM, depthM, heightM;
    float bounceGain; // what a wall gives back of what hits it
    float dampingHz;  // the reflections' top
};

inline constexpr RoomShape kRooms[kNumRooms] = {
    { 3.0f, 3.5f, 2.4f, 0.5f, 5000.0f },   // a vocal booth: small and damped
    { 7.0f, 9.0f, 3.2f, 0.65f, 8000.0f },  // a studio's live room
    { 16.0f, 22.0f, 6.0f, 0.75f, 7000.0f }, // a club
    { 30.0f, 45.0f, 14.0f, 0.8f, 6000.0f }, // a concert hall
};

/** The geometry of the stage seen from above, shared by the engine and the display: x across
    (0 in the middle), y from the wall behind the listener towards the back of the stage. */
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
        g.widthM = shape.widthM;
        g.heightM = shape.heightM;
        g.listener = { 0.0f, kListenerFromFrontM, kEarHeightM };
        // Across the stage, but never into a wall; then back along y to keep the distance.
        const float x = std::clamp (p.pan, -1.0f, 1.0f) * std::min (0.5f * shape.widthM - 0.3f, 0.9f * d);
        const float y = std::sqrt (std::max (0.0f, d * d - x * x));
        g.source = { x, g.listener.y + y, kEarHeightM };
        g.depthM = std::max (shape.depthM, g.source.y + 1.0f);
        g.directM = std::max (1.0f, distance (g.source, g.listener));

        const float w = 0.5f * g.widthM, sx = g.source.x, sy = g.source.y, sz = g.source.z, D = g.depthM, H = g.heightM;
        const Point3 images[kNumReflections] = {
            { -2.0f * w - sx, sy, sz },              // left wall
            { 2.0f * w - sx, sy, sz },               // right wall
            { sx, 2.0f * D - sy, sz },               // back wall, behind the stage
            { sx, -sy, sz },                         // the wall behind the listener
            { sx, sy, -sz },                         // floor
            { sx, sy, 2.0f * H - sz },               // ceiling
            { -2.0f * w - sx, 2.0f * D - sy, sz },   // left, then back
            { 2.0f * w - sx, 2.0f * D - sy, sz },    // right, then back
            { -2.0f * w - sx, -sy, sz },             // left, then behind the listener
            { 2.0f * w - sx, -sy, sz },              // right, then behind the listener
            { sx, 2.0f * D - sy, -sz },              // back, then floor
            { 4.0f * w + sx, sy, sz },               // right, then left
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

    static constexpr double kGlideMs = 30.0;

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
        boost.to (dbToGain (current.bellDb * t) - 1.0f, kUpdate);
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
    int sinceUpdate = 0;
};

/** What each place does, fully in it. */
inline Muffle wallMuffle (Wall wall, float thicknessCm) noexcept
{
    // Mass law: a heavier, thicker wall lets less through, and less of the highs.
    struct Material { float cutHz, lossDb; };
    static constexpr Material materials[kNumWalls] = { { 800.0f, 12.0f }, { 600.0f, 16.0f }, { 220.0f, 26.0f }, { 1400.0f, 13.0f } };
    const auto& m = materials[std::clamp ((int) wall, 0, kNumWalls - 1)];
    const float th = std::clamp (thicknessCm, kMinThicknessCm, kMaxThicknessCm) / 12.0f;
    Muffle mu;
    mu.lowpassHz = std::clamp (m.cutHz / th, 80.0f, 4000.0f);
    mu.gainDb = -(m.lossDb + 12.0f * std::log2 (th));
    mu.bellHz = 120.0f; // the next room's own boom
    mu.bellDb = 3.0f;
    mu.mono = 0.6f;
    return mu;
}

inline Muffle placeMuffle (Place place) noexcept
{
    Muffle m;
    switch (place)
    {
        case Place::outside: // only the bass and the kick through brick
            m.lowpassHz = 160.0f; m.gainDb = -12.0f; m.bellHz = 70.0f; m.bellDb = 4.0f; m.mono = 1.0f;
            break;
        case Place::underwater:
            m.lowpassHz = 500.0f; m.gainDb = -6.0f; m.bellHz = 250.0f; m.bellDb = 5.0f; m.bellQ = 0.8f; m.mono = 0.5f;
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
        case Speaker::phone: m.highpassHz = 380.0f; m.lowpassHz = 3600.0f; m.bellHz = 1500.0f; m.bellDb = 5.0f; m.bellQ = 1.0f; m.mono = 1.0f; break;
        case Speaker::radio: m.highpassHz = 180.0f; m.lowpassHz = 5000.0f; m.bellHz = 900.0f; m.bellDb = 4.0f; m.mono = 1.0f; break;
        case Speaker::car: m.highpassHz = 50.0f; m.lowpassHz = 9000.0f; m.bellHz = 90.0f; m.bellDb = 6.0f; m.bellQ = 1.2f; m.mono = 0.0f; break;
    }
    return m;
}

inline float speakerDrive (Speaker s) noexcept
{
    constexpr float drive[kNumSpeakers] = { 0.4f, 0.25f, 0.12f };
    return drive[std::clamp ((int) s, 0, kNumSpeakers - 1)];
}

//==============================================================================
class Engine
{
public:
    static constexpr int kMaxChannels = 2;
    static constexpr double kGlideMs = 30.0, kGeometryGlideMs = 50.0, kPlaceGlideMs = 120.0;
    static constexpr int kGeometryUpdate = 32; // samples between geometry updates
    static constexpr double kMaxReflectionMs = 400.0;
    static constexpr double kDiffuseMs[2][2] = { { 5.3, 7.9 }, { 6.1, 8.7 } }; // per channel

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
        for (auto& f : places)
            f.prepare (sr);
        speakerFilter.prepare (sr);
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
            erDelay.write (mid * levelGain.next());
            const float room = erGain.next();
            el = diffuse (diffusers[0], damping[0].process<FilterMode::lowpass> (el)) * room;
            er = diffuse (diffusers[1], damping[1].process<FilterMode::lowpass> (er)) * room;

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
                const float dg = dbToGain (-5.0f * t);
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
            }
            else
                places[2].reset();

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
                    l += s;
                    r += s;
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
        float pan = 0.0f, logDistance = 0.0f, width = 1.0f, air = 0.5f, reflections = 0.5f, keepLevel = 0.0f;
        float outputDb = 0.0f, howFarIn = 1.0f, door = 0.0f, rattle = 0.5f, slap = 0.4f;

        void glideTowards (const Targets& t, float c) noexcept
        {
            auto g = [c] (float& v, float to) { v = to + (v - to) * c; };
            g (pan, t.pan);
            g (logDistance, t.logDistance);
            g (width, t.width);
            g (air, t.air);
            g (reflections, t.reflections);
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
        t.pan = std::clamp (params.pan, -1.0f, 1.0f);
        t.logDistance = std::log (std::clamp (params.distanceM, kMinDistanceM, kMaxDistanceM));
        t.width = std::clamp (params.width, 0.0f, 1.0f);
        t.air = std::clamp (params.air, 0.0f, 1.0f);
        t.reflections = std::clamp (params.reflections, 0.0f, 1.0f);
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
        p.pan = smooth.pan;
        p.distanceM = std::exp (smooth.logDistance);
        const auto g = StageGeometry::of (p, sr);
        const float c = jump ? 0.0f : geometryGlide;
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
            target.delay = r.delaySamples + (target.delay - r.delaySamples) * c;
            target.gainL = r.gain * r.panL + (target.gainL - r.gain * r.panL) * c;
            target.gainR = r.gain * r.panR + (target.gainR - r.gain * r.panR) * c;
            set (tap.delay, target.delay);
            set (tap.gainL, target.gainL);
            set (tap.gainR, target.gainR);
        }

        // The direct sound falls 6 dB a doubling; Keep level holds it, and lifts the reflections
        // with it so the distance still shows in their balance.
        const float level = 1.0f / g.directM;
        const float makeup = 1.0f + (1.0f / level - 1.0f) * smooth.keepLevel; // 1 when not keeping
        set (levelGain, makeup);
        set (directGain, level * makeup);
        // Outdoors there are no walls: far away fades the room out.
        set (erGain, smooth.reflections * (1.0f - amount[(size_t) Place::farAway]));

        // Equal power across the stage, 0 dB in the middle.
        const float angle = (0.5f * smooth.pan + 0.5f) * 0.5f * (float) kPi;
        set (panL, std::sqrt (2.0f) * std::cos (angle));
        set (panR, std::sqrt (2.0f) * std::sin (angle));
        // Further back, a source takes up less of the view.
        const float d = g.directM;
        set (widthNarrowing, std::clamp (std::sqrt (2.0f / d), 0.15f, 1.0f));

        const float airHz = 20000.0f / (1.0f + smooth.air * 0.12f * (d - 1.0f));
        for (auto& f : air)
            f.configure (1, prewarp (airHz, sr), 0.0f);
        set (airBlend, std::clamp ((20000.0f - airHz) / 2000.0f, 0.0f, 1.0f));

        const auto& shape = kRooms[std::clamp ((int) params.room, 0, kNumRooms - 1)];
        dampingHz = shape.dampingHz + (dampingHz - shape.dampingHz) * c;
        for (auto& f : damping)
            f.configure (1, prewarp (dampingHz, sr), 0.0f);
        const float doorHz = lerpLog (20000.0f, 4500.0f, amount[(size_t) Place::nextRoom]);
        for (auto& f : doorLp)
            f.configure (1, prewarp (doorHz, sr), 0.0f);
        slapLp.configure (1, prewarp (1500.0, sr), 0.0f);
        for (auto& f : rattleLow)
            f.configure (1, prewarp (150.0, sr), 0.0f);
        rattleHp.configure (2, prewarp (1500.0, sr), 0.70710678f);
        set (outGain, dbToGain (smooth.outputDb));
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
    Ramp panL, panR, directGain, levelGain, erGain, outGain, widthNarrowing, airBlend;
    float dampingHz = 8000.0f;

    std::array<float, kNumPlaces> amount {};
    std::array<PlaceFilter, 4> places; // next room, outside, underwater, far away
    PlaceFilter speakerFilter;
};
} // namespace tide::dsp
