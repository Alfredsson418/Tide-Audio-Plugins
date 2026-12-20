// Tide Stage — DSP tests and benchmark. Needs no JUCE:
//   c++ -std=c++20 -O2 -I Source -I ../../shared tests/DspTests.cpp -o dsp_tests && ./dsp_tests
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dsp/Engine.h"

#include <atomic>
#include <chrono>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <random>
#include <vector>

// ---------------------------------------------------------------------------
// Allocation counter: proves the audio path never touches the heap.
static std::atomic<long> gAllocations { 0 };
void* operator new (std::size_t n)
{
    ++gAllocations;
    if (void* p = std::malloc (n ? n : 1)) return p;
    throw std::bad_alloc();
}
void operator delete (void* p) noexcept { std::free (p); }
void operator delete (void* p, std::size_t) noexcept { std::free (p); }

// ---------------------------------------------------------------------------
static int failures = 0;
#define CHECK(cond, ...)                                                   \
    do {                                                                   \
        if (! (cond)) { ++failures; std::printf ("  FAIL: " __VA_ARGS__); std::printf ("\n"); } \
    } while (0)

using namespace tide::dsp;

struct Stereo
{
    std::vector<float> l, r;
};

static std::unique_ptr<Engine> make (double sr, const EngineParams& p)
{
    auto e = std::make_unique<Engine>();
    e->setParams (p);
    e->prepare (sr);
    return e;
}

/** Nothing on: up close, in the middle, no reflections, heard from right there. */
static EngineParams dry()
{
    EngineParams p;
    p.reflections = 0.0f;
    p.reverb = 0.0f;
    p.air = 0.0f;
    return p;
}

static Stereo run (Engine& e, Stereo x, int block = 256, EngineMeters* meters = nullptr)
{
    EngineMeters m;
    for (size_t done = 0; done < x.l.size(); done += (size_t) block)
    {
        const int len = (int) std::min ((size_t) block, x.l.size() - done);
        float* ch[] = { x.l.data() + done, x.r.data() + done };
        e.process (ch, 2, len, meters != nullptr ? *meters : m);
    }
    return x;
}

static std::vector<float> sine (double hz, double sr, double seconds, float amp)
{
    std::vector<float> x ((size_t) (sr * seconds));
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = amp * (float) std::sin (2.0 * kPi * hz * (double) i / sr);
    return x;
}

static Stereo mono (std::vector<float> x) { return { x, x }; }

/** A wide pad chord with a kick on every beat at 120 BPM. */
static Stereo music (double sr, double seconds)
{
    const size_t n = (size_t) (sr * seconds);
    Stereo s { std::vector<float> (n), std::vector<float> (n) };
    const double notes[] = { 110.0, 164.8, 220.0, 277.2, 329.6 };
    for (size_t i = 0; i < n; ++i)
    {
        const double t = (double) i / sr;
        double l = 0.0, r = 0.0;
        for (double f : notes)
            for (int h = 1; h <= 5; ++h)
            {
                l += 0.03 / h * std::sin (2.0 * kPi * f * h * t);
                r += 0.03 / h * std::sin (2.0 * kPi * f * h * 1.003 * t + 0.4);
            }
        const double beat = std::fmod (t, 0.5);
        const double kick = 0.6 * std::exp (-beat * 18.0) * std::sin (2.0 * kPi * (50.0 + 90.0 * std::exp (-beat * 30.0)) * beat);
        s.l[i] = (float) (l + kick);
        s.r[i] = (float) (r + kick);
    }
    return s;
}

static double energy (const std::vector<float>& x, size_t from, size_t to = (size_t) -1)
{
    double e = 0.0;
    for (size_t i = from; i < std::min (to, x.size()); ++i)
        e += (double) x[i] * x[i];
    return e;
}

static double db (double v) { return 20.0 * std::log10 (v + 1e-30); }
static double powerDb (double e) { return 10.0 * std::log10 (e + 1e-30); }

/** Amplitude of the tone at hz in x over [from, end), Hann-windowed. */
static double toneAmp (const std::vector<float>& x, double hz, double sr, size_t from)
{
    std::complex<double> acc = 0.0;
    double wsum = 0.0;
    const size_t n = x.size() - from;
    for (size_t i = 0; i < n; ++i)
    {
        const double w = 0.5 - 0.5 * std::cos (2.0 * kPi * (double) i / (double) n);
        acc += w * (double) x[from + i] * std::polar (1.0, -2.0 * kPi * hz * (double) (from + i) / sr);
        wsum += w;
    }
    return 2.0 * std::abs (acc) / wsum;
}

/** The gain in dB at hz, of a mono sine through the engine, on the left channel. */
static double gainAt (const EngineParams& p, double hz, double sr = 48000.0)
{
    auto e = make (sr, p);
    const auto y = run (*e, mono (sine (hz, sr, 1.0, 0.25f)));
    return db (toneAmp (y.l, hz, sr, (size_t) (0.4 * sr)) / 0.25);
}

// ---------------------------------------------------------------------------
static void testDryAndLatency()
{
    std::printf ("nothing on is the input, with no latency\n");
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        auto e = make (sr, dry());
        CHECK (e->getLatencySamples() == 0, "latency %d", e->getLatencySamples());
        const auto x = music (sr, 1.0);
        const auto y = run (*e, x);
        double worst = 0.0;
        for (size_t i = 0; i < x.l.size(); ++i)
            worst = std::max ({ worst, (double) std::abs (y.l[i] - x.l[i]), (double) std::abs (y.r[i] - x.r[i]) });
        CHECK (worst < 1e-5, "%.0f Hz: differs from the input by %g", sr, worst);
    }
}

static void testDistance()
{
    std::printf ("distance: level, air and width\n");
    const double sr = 48000.0;
    for (float d : { 2.0f, 8.0f })
    {
        EngineParams p = dry();
        p.distanceM = d;
        const double g = gainAt (p, 500.0);
        std::printf ("  %2.0f m: %.1f dB\n", d, g);
        CHECK (std::abs (g + 20.0 * std::log10 (d)) < 0.5, "%.0f m: %.1f dB, not %.1f", d, g, -20.0 * std::log10 (d));
        p.keepLevel = true;
        CHECK (std::abs (gainAt (p, 500.0)) < 0.3, "%.0f m with Keep level: %.1f dB", d, gainAt (p, 500.0));
    }

    // With the room and its tail on, Keep level holds the whole sound, not just the direct part:
    // further away it grows roomier, not louder.
    for (Room room : { Room::studio, Room::hall })
    {
        auto loudness = [&] (float d)
        {
            EngineParams q;
            q.room = room;
            q.reflections = 0.5f;
            q.reverb = 0.5f;
            q.air = 0.0f;
            q.keepLevel = true;
            q.distanceM = d;
            auto e = make (sr, q);
            const auto y = run (*e, music (sr, 2.0));
            return powerDb (energy (y.l, (size_t) sr) + energy (y.r, (size_t) sr));
        };
        const double at1 = loudness (1.0f);
        for (float d : { 4.0f, 12.0f, 40.0f })
        {
            const double change = loudness (d) - at1;
            std::printf ("  room %d, Keep level: %2.0f m %+.1f dB against 1 m\n", (int) room, d, change);
            CHECK (std::abs (change) < 2.0, "room %d with Keep level: %.0f m is %+.1f dB against 1 m", (int) room, d, change);
        }
    }

    EngineParams far = dry();
    far.distanceM = 30.0f;
    far.keepLevel = true;
    far.air = 1.0f;
    const double tilt = gainAt (far, 8000.0) - gainAt (far, 300.0);
    std::printf ("  30 m with full air: 8 kHz %.1f dB against 300 Hz\n", tilt);
    CHECK (tilt < -6.0, "air takes too little of the top at 30 m: %.1f dB", tilt);

    // A wide source narrows as it moves back.
    auto side = [&] (float d)
    {
        EngineParams p = dry();
        p.distanceM = d;
        p.keepLevel = true;
        auto e = make (sr, p);
        const auto y = run (*e, music (sr, 1.0));
        std::vector<float> s (y.l.size()), m (y.l.size());
        for (size_t i = 0; i < s.size(); ++i)
        {
            s[i] = y.l[i] - y.r[i];
            m[i] = y.l[i] + y.r[i];
        }
        return energy (s, 4800) / energy (m, 4800);
    };
    const double nearSide = side (1.0f), farSide = side (20.0f);
    CHECK (farSide < 0.2 * nearSide, "width: side share %.4f near, %.4f far", nearSide, farSide);
}

static void testAngle()
{
    std::printf ("around the listener\n");
    const double sr = 48000.0;
    EngineParams p = dry();
    p.angleDeg = 90.0f;
    auto e = make (sr, p);
    const auto y = run (*e, mono (sine (440.0, sr, 0.5, 0.3f)));
    const double ratio = powerDb (energy (y.l, 4800)) - powerDb (energy (y.r, 4800));
    CHECK (ratio < -30.0, "fully right: left %.1f dB against right", ratio);
    p.angleDeg = 0.0f;
    CHECK (std::abs (gainAt (p, 440.0)) < 0.1, "the middle is not 0 dB: %.2f", gainAt (p, 440.0));

    // Behind: the same in the middle, with less top and a hollow where the outer ear shadows it.
    EngineParams behind = p;
    behind.angleDeg = 180.0f;
    const double lowDrop = gainAt (p, 200.0) - gainAt (behind, 200.0);
    const double dipDrop = gainAt (p, 4000.0) - gainAt (behind, 4000.0);
    const double topDrop = gainAt (p, 8000.0) - gainAt (behind, 8000.0);
    std::printf ("  behind: %.1f dB lost at 200 Hz, %.1f at 4 kHz, %.1f at 8 kHz\n", lowDrop, dipDrop, topDrop);
    CHECK (std::abs (lowDrop) < 1.0 && topDrop > 6.0 && dipDrop > topDrop, "behind: %.1f dB lost at 200 Hz, %.1f at 4 kHz, %.1f at 8 kHz",
           lowDrop, dipDrop, topDrop);
    // To the side, no colour yet.
    EngineParams side = p;
    side.angleDeg = -90.0f; // on the left, where gainAt listens
    CHECK (std::abs (gainAt (side, 4000.0) - gainAt (side, 200.0)) < 0.5, "to the side is coloured");
    // Behind and to the right is still to the right.
    behind.angleDeg = 135.0f;
    auto e2 = make (sr, behind);
    const auto y2 = run (*e2, mono (sine (440.0, sr, 0.5, 0.3f)));
    CHECK (energy (y2.l, 4800) < 0.3 * energy (y2.r, 4800), "behind right is not on the right");

    // From 170 to -170 degrees the sound turns the short way, behind, never passing in front.
    EngineParams from = dry(), to = dry();
    from.angleDeg = 170.0f;
    to.angleDeg = -170.0f;
    auto e3 = make (sr, from);
    Stereo s = mono (sine (8000.0, sr, 0.6, 0.3f));
    double brightest = 0.0;
    EngineMeters m;
    for (size_t done = 0; done < s.l.size(); done += 128)
    {
        if (done >= (size_t) (0.3 * sr))
            e3->setParams (to);
        float* ch[] = { s.l.data() + done, s.r.data() + done };
        e3->process (ch, 2, 128, m);
        if (done >= (size_t) (0.31 * sr))
            brightest = std::max (brightest, (double) m.outPeak);
        m = {};
    }
    CHECK (brightest < 0.3 * 0.5, "turning behind passed in front: peak %.3f", brightest);
}

/** The energy the room's tail adds to music, against the direct sound's. */
static double tailToDirectDb (EngineParams p, double sr = 48000.0)
{
    p.reflections = 0.0f;
    const auto x = music (sr, 2.0);
    auto wet = make (sr, p);
    const auto y = run (*wet, x);
    p.reverb = 0.0f;
    auto direct = make (sr, p);
    const auto d = run (*direct, x);
    const size_t from = (size_t) sr; // once the tail has built up
    const double total = energy (y.l, from) + energy (y.r, from), dry = energy (d.l, from) + energy (d.r, from);
    // The tail is uncorrelated with the direct sound, so their energies add.
    return powerDb (std::max (1e-12, total - dry)) - powerDb (dry);
}

/** How long the tail rings: the time to fall 30 dB after an impulse, doubled. */
static double decaySeconds (EngineParams p, double sr = 48000.0, const EngineParams* startIn = nullptr)
{
    p.reflections = 0.0f;
    auto e = make (sr, startIn != nullptr ? *startIn : p);
    if (startIn != nullptr)
    {
        // Change over from another room first, in silence.
        Stereo quiet { std::vector<float> ((size_t) (0.2 * sr)), std::vector<float> ((size_t) (0.2 * sr)) };
        run (*e, quiet);
        e->setParams (p);
        run (*e, quiet);
    }
    Stereo x { std::vector<float> ((size_t) (8.0 * sr)), std::vector<float> ((size_t) (8.0 * sr)) };
    x.l[0] = x.r[0] = 1.0f;
    const auto y = run (*e, x);
    // Energy left from each point on (Schroeder), skipping the direct impulse.
    std::vector<double> left (y.l.size() + 1, 0.0);
    for (size_t i = y.l.size(); i-- > 1;)
        left[i] = left[i + 1] + (double) y.l[i] * y.l[i] + (double) y.r[i] * y.r[i];
    const double start = left[1];
    size_t at5 = 0, at35 = 0;
    for (size_t i = 1; i < y.l.size(); ++i)
    {
        if (at5 == 0 && left[i] < start * std::pow (10.0, -0.5))
            at5 = i;
        if (at35 == 0 && left[i] < start * std::pow (10.0, -3.5))
            at35 = i;
    }
    return 2.0 * (double) (at35 - at5) / sr;
}

static void testReverb()
{
    std::printf ("the room's tail\n");
    EngineParams p;
    p.room = Room::studio;
    p.distanceM = 4.0f;
    p.reverb = 0.5f;
    p.air = 0.0f;
    // Halfway up, in the studio, the tail is as loud as the direct sound about 4 m away.
    const double at4 = tailToDirectDb (p);
    std::printf ("  studio, halfway: tail %.1f dB against the direct sound at 4 m\n", at4);
    CHECK (std::abs (at4) < 2.0, "studio at 4 m: tail %.1f dB against the direct sound", at4);
    p.distanceM = 1.0f;
    const double at1 = tailToDirectDb (p);
    p.distanceM = 16.0f;
    const double at16 = tailToDirectDb (p);
    CHECK (at16 > at1 + 18.0, "the tail does not grow with distance: %.1f dB at 1 m, %.1f at 16 m", at1, at16);
    p.distanceM = 4.0f;
    p.reverb = 0.0f;
    CHECK (tailToDirectDb (p) < -60.0, "reverb off still leaves a tail: %.1f dB", tailToDirectDb (p));

    p.reverb = 0.5f;
    for (Room room : { Room::booth, Room::studio, Room::club, Room::hall })
    {
        EngineParams q = p;
        q.room = room;
        q.distanceM = 4.0f;
        const double level = tailToDirectDb (q), want = Engine::kTailLevelDb[(int) room];
        std::printf ("  room %d: tail %.1f dB at 4 m (wants %.1f)\n", (int) room, level, want);
        CHECK (std::abs (level - want) < 1.0, "room %d: tail %.1f dB at 4 m, wants %.1f", (int) room, level, want);
    }
    for (Room room : { Room::booth, Room::studio, Room::club, Room::hall })
    {
        p.room = room;
        const double t = decaySeconds (p), want = kRooms[(int) room].decaySeconds;
        std::printf ("  room %d rings %.2f s (wants %.2f)\n", (int) room, t, want);
        CHECK (std::abs (t - want) < 0.35 * want, "room %d rings %.2f s, wants %.2f", (int) room, t, want);
    }

    // A change of room reaches the tail, there and back.
    EngineParams booth = p, hall = p;
    booth.room = Room::booth;
    hall.room = Room::hall;
    const double toHall = decaySeconds (hall, 48000.0, &booth), backToBooth = decaySeconds (booth, 48000.0, &hall);
    CHECK (toHall > 1.5 && backToBooth < 0.4, "after a change of room: %.2f s in the hall, %.2f s back in the booth", toHall, backToBooth);

    // Through a wall, the room carries more of the sound than the sound itself.
    p.room = Room::club;
    const double here = tailToDirectDb (p);
    p.place = Place::nextRoom;
    const double nextDoor = tailToDirectDb (p);
    std::printf ("  club: tail %.1f dB here, %.1f dB from the next room\n", here, nextDoor);
    CHECK (nextDoor > here + 3.0, "next room: tail %.1f dB, here %.1f", nextDoor, here);
}

/** Where the first reflection arrives after the direct sound, in samples, from an impulse. */
static int firstReflection (const EngineParams& p, double sr)
{
    auto e = make (sr, p);
    Stereo x { std::vector<float> ((size_t) (0.3 * sr)), std::vector<float> ((size_t) (0.3 * sr)) };
    x.l[0] = x.r[0] = 1.0f;
    const auto y = run (*e, x);
    // The direct sound is the impulse itself at 0; look past it for the first clear rise.
    double peak = 0.0;
    for (size_t i = 4; i < y.l.size(); ++i)
        peak = std::max (peak, (double) std::abs (y.l[i]) + std::abs (y.r[i]));
    for (size_t i = 4; i < y.l.size(); ++i)
        if (std::abs (y.l[i]) + std::abs (y.r[i]) > 0.1 * peak)
            return (int) i;
    return -1;
}

static void testReflections()
{
    std::printf ("early reflections from the room\n");
    const double sr = 48000.0;
    EngineParams p = dry();
    p.reflections = 1.0f;
    p.room = Room::club;
    p.distanceM = 2.0f;
    const int nearGap = firstReflection (p, sr);
    const auto g = StageGeometry::of (p, sr);
    float expected = 1e9f;
    for (const auto& r : g.reflections)
        expected = std::min (expected, r.delaySamples);
    std::printf ("  club, 2 m: first reflection after %d samples (geometry: %.0f)\n", nearGap, expected);
    CHECK (std::abs ((float) nearGap - expected) < 20.0f, "first reflection at %d, geometry says %.0f", nearGap, expected);
    p.distanceM = 15.0f;
    const int farGap = firstReflection (p, sr);
    std::printf ("  club, 15 m: after %d samples\n", farGap);
    CHECK (farGap >= 0 && farGap < nearGap, "the gap does not shrink with distance: %d near, %d far", nearGap, farGap);

    // Reflections fall more slowly than the direct sound: further back, the room is a larger share.
    auto share = [&] (float d)
    {
        EngineParams q = p;
        q.distanceM = d;
        auto e = make (sr, q);
        EngineMeters m;
        run (*e, mono (sine (300.0, sr, 0.5, 0.3f)), 256, &m);
        return m.reflectionsPeak / m.directPeak;
    };
    CHECK (share (20.0f) > 2.0f * share (2.0f), "room share %.3f at 2 m, %.3f at 20 m", share (2.0f), share (20.0f));

    // Bigger rooms, later reflections.
    p.distanceM = 3.0f;
    p.room = Room::booth;
    const int booth = firstReflection (p, sr);
    p.room = Room::hall;
    const int hall = firstReflection (p, sr);
    CHECK (booth < hall, "booth's first reflection %d, hall's %d", booth, hall);
}

static void testPlaces()
{
    std::printf ("heard from somewhere else\n");
    auto at = [] (Place place, auto f)
    {
        EngineParams p = dry();
        p.place = place;
        f (p);
        return p;
    };
    auto none = [] (EngineParams&) {};

    // Through a wall: heavier and thicker lets less of the top through; an open door more.
    auto wall = [&] (Wall w, float cm, float door)
    {
        return gainAt (at (Place::nextRoom, [&] (EngineParams& p) { p.wall = w; p.thicknessCm = cm; p.door = door; }), 2000.0);
    };
    const double drywall = wall (Wall::drywall, 12.0f, 0.0f), brick = wall (Wall::brick, 12.0f, 0.0f);
    const double thick = wall (Wall::drywall, 40.0f, 0.0f), open = wall (Wall::drywall, 12.0f, 1.0f);
    std::printf ("  2 kHz through drywall %.1f dB, brick %.1f, thick drywall %.1f, door open %.1f\n", drywall, brick, thick, open);
    CHECK (drywall < -15.0 && brick < drywall - 10.0 && thick < drywall - 6.0 && open > drywall + 10.0, "the wall's 2 kHz losses are out of order");

    const auto outside = at (Place::outside, none);
    const double kick = gainAt (outside, 60.0), mid = gainAt (outside, 1000.0);
    std::printf ("  outside: 60 Hz %.1f dB, 1 kHz %.1f dB\n", kick, mid);
    CHECK (kick > -14.0 && mid < kick - 30.0, "outside the club the lows should get through, the mids not");

    const auto water = at (Place::underwater, none);
    CHECK (gainAt (water, 2500.0) < gainAt (water, 200.0) - 20.0, "underwater keeps too much top");

    const auto phone = at (Place::speaker, none);
    const double low = gainAt (phone, 100.0), presence = gainAt (phone, 1500.0);
    std::printf ("  phone: 100 Hz %.1f dB, 1.5 kHz %.1f dB\n", low, presence);
    CHECK (low < presence - 15.0, "a phone speaker should have no lows");

    // How far in at 0 is right there.
    for (Place place : { Place::nextRoom, Place::outside, Place::underwater, Place::farAway, Place::speaker })
    {
        const auto p = at (place, [] (EngineParams& q) { q.howFarIn = 0.0f; });
        CHECK (std::abs (gainAt (p, 3000.0)) < 0.05, "place %d at How far in 0 changes the sound: %.2f dB", (int) place, gainAt (p, 3000.0));
    }

    // Far away, the buildings answer once, late.
    {
        const double sr = 48000.0;
        auto p = at (Place::farAway, [] (EngineParams& q) { q.slap = 1.0f; });
        auto e = make (sr, p);
        Stereo x { std::vector<float> ((size_t) (0.5 * sr)), std::vector<float> ((size_t) (0.5 * sr)) };
        for (size_t i = 0; i < 480; ++i)
            x.l[i] = x.r[i] = 0.5f * (float) std::sin (2.0 * kPi * 400.0 * (double) i / sr);
        const auto y = run (*e, x);
        const size_t at240 = (size_t) (kSlapMs * 0.001 * sr);
        const double echo = energy (y.l, at240, at240 + 960), before = energy (y.l, at240 - 4800, at240 - 960);
        CHECK (echo > 100.0 * before, "no slap echo at %.0f ms (%.2g against %.2g before)", kSlapMs, echo, before);
    }

    // Outside, the wall buzzes on loud bass, and not on quiet.
    {
        const double sr = 48000.0;
        auto rattle = [&] (float amount, float level)
        {
            auto p = at (Place::outside, [&] (EngineParams& q) { q.rattle = amount; });
            auto e = make (sr, p);
            const auto y = run (*e, mono (sine (55.0, sr, 1.0, level)));
            return toneAmp (y.l, 55.0 * 41.0, sr, 4800) + toneAmp (y.l, 55.0 * 43.0, sr, 4800); // the buzz's upper harmonics
        };
        CHECK (rattle (1.0f, 0.8f) > 20.0 * rattle (0.0f, 0.8f) && rattle (1.0f, 0.8f) > 20.0 * rattle (1.0f, 0.01f) / 0.0125,
               "rattle: %.2g on, %.2g off, %.2g quiet", rattle (1.0f, 0.8f), rattle (0.0f, 0.8f), rattle (1.0f, 0.01f));
    }
}

static double roughness (const std::vector<float>& x, size_t from, size_t to)
{
    double worst = 0.0;
    for (size_t i = from + 2; i < to; ++i)
        worst = std::max (worst, (double) std::abs (x[i] - 2.0f * x[i - 1] + x[i - 2]));
    return worst;
}

static void testNoClicks()
{
    std::printf ("no clicks on any change\n");
    const double sr = 48000.0;
    const auto in = sine (220.0, sr, 1.0, 0.3f);
    struct Change { const char* name; EngineParams from, to; };
    EngineParams base;
    base.reflections = 0.6f;
    base.distanceM = 3.0f;
    auto with = [&] (auto f) { EngineParams p = base; f (p); return p; };
    const Change changes[] = {
        { "angle", base, with ([] (EngineParams& p) { p.angleDeg = 90.0f; }) },
        { "turn behind", base, with ([] (EngineParams& p) { p.angleDeg = 180.0f; }) },
        { "reverb", base, with ([] (EngineParams& p) { p.reverb = 1.0f; }) },
        { "underwater", base, with ([] (EngineParams& p) { p.place = Place::underwater; }) },
        { "distance", base, with ([] (EngineParams& p) { p.distanceM = 25.0f; }) },
        { "width", base, with ([] (EngineParams& p) { p.width = 0.0f; }) },
        { "air", base, with ([] (EngineParams& p) { p.air = 1.0f; p.distanceM = 3.0f; }) },
        { "room", base, with ([] (EngineParams& p) { p.room = Room::hall; }) },
        { "reflections", base, with ([] (EngineParams& p) { p.reflections = 0.0f; }) },
        { "keep level", base, with ([] (EngineParams& p) { p.keepLevel = true; }) },
        { "output", base, with ([] (EngineParams& p) { p.outputDb = -12.0f; }) },
        { "into the next room", base, with ([] (EngineParams& p) { p.place = Place::nextRoom; }) },
        { "next room to underwater", with ([] (EngineParams& p) { p.place = Place::nextRoom; }), with ([] (EngineParams& p) { p.place = Place::underwater; }) },
        { "how far in", with ([] (EngineParams& p) { p.place = Place::outside; p.howFarIn = 0.0f; }), with ([] (EngineParams& p) { p.place = Place::outside; }) },
        { "wall", with ([] (EngineParams& p) { p.place = Place::nextRoom; }), with ([] (EngineParams& p) { p.place = Place::nextRoom; p.wall = Wall::brick; }) },
        { "thickness", with ([] (EngineParams& p) { p.place = Place::nextRoom; }), with ([] (EngineParams& p) { p.place = Place::nextRoom; p.thicknessCm = 50.0f; }) },
        { "door", with ([] (EngineParams& p) { p.place = Place::nextRoom; }), with ([] (EngineParams& p) { p.place = Place::nextRoom; p.door = 1.0f; }) },
        { "speaker", with ([] (EngineParams& p) { p.place = Place::speaker; }), with ([] (EngineParams& p) { p.place = Place::speaker; p.speaker = Speaker::car; }) },
        { "far away", base, with ([] (EngineParams& p) { p.place = Place::farAway; }) },
    };
    for (const auto& c : changes)
    {
        auto e = make (sr, c.from);
        Stereo s = mono (in);
        const size_t switchAt = (size_t) (0.5 * sr);
        EngineMeters m;
        for (size_t done = 0; done < in.size(); done += 128)
        {
            if (done >= switchAt)
                e->setParams (c.to);
            const int len = (int) std::min<size_t> (128, in.size() - done);
            float* ch[] = { s.l.data() + done, s.r.data() + done };
            e->process (ch, 2, len, m);
        }
        const double before = roughness (s.l, switchAt - 4800, switchAt);
        const double after = roughness (s.l, switchAt + (size_t) (0.3 * sr), s.l.size());
        const double during = roughness (s.l, switchAt, switchAt + (size_t) (0.3 * sr));
        CHECK (during < 1.5 * std::max (before, after) + 1e-4, "%s: second difference %.5f during, %.5f / %.5f either side", c.name, during, before, after);
    }
}

static void testRealtimeAndStability()
{
    std::printf ("real-time safety and stability\n");
    const double sr = 48000.0;
    EngineParams p;
    auto e = make (sr, p);
    std::mt19937 rng (7);
    std::uniform_real_distribution<float> u (0.0f, 1.0f), s (-1.0f, 1.0f);
    std::vector<float> l (512), r (512);
    const long before = gAllocations.load();
    for (int b = 0; b < 1000; ++b)
    {
        if (b % 5 == 0)
        {
            p.angleDeg = 180.0f * s (rng);
            p.reverb = u (rng);
            p.distanceM = kMinDistanceM + (kMaxDistanceM - kMinDistanceM) * u (rng);
            p.width = u (rng);
            p.air = u (rng);
            p.room = (Room) ((int) (u (rng) * kNumRooms) % kNumRooms);
            p.reflections = u (rng);
            p.keepLevel = u (rng) > 0.5f;
            p.outputDb = -24.0f + 36.0f * u (rng);
            p.place = (Place) ((int) (u (rng) * kNumPlaces) % kNumPlaces);
            p.howFarIn = u (rng);
            p.wall = (Wall) ((int) (u (rng) * kNumWalls) % kNumWalls);
            p.thicknessCm = kMinThicknessCm + (kMaxThicknessCm - kMinThicknessCm) * u (rng);
            p.door = u (rng);
            p.speaker = (Speaker) ((int) (u (rng) * kNumSpeakers) % kNumSpeakers);
            p.rattle = u (rng);
            p.slap = u (rng);
            e->setParams (p);
        }
        for (int i = 0; i < 512; ++i)
        {
            l[(size_t) i] = 2.0f * s (rng);
            r[(size_t) i] = b % 7 == 0 ? 0.0f : 2.0f * s (rng);
        }
        float* ch[] = { l.data(), r.data() };
        EngineMeters m;
        e->process (ch, b % 4 == 0 ? 1 : 2, b % 3 == 0 ? 1 : 512, m);
        for (float v : l)
        {
            CHECK (std::isfinite (v) && std::abs (v) < 64.0f, "output out of bounds: %f", v);
            if (! std::isfinite (v) || std::abs (v) >= 64.0f)
                break;
        }
    }
    CHECK (gAllocations.load() == before, "the audio path allocated %ld times", gAllocations.load() - before);
}

static void benchmark()
{
    const double sr = 48000.0;
    const auto x = music (sr, 1.0);
    for (Place place : { Place::here, Place::nextRoom })
    {
        EngineParams p;
        p.place = place;
        p.distanceM = 6.0f;
        auto e = make (sr, p);
        std::vector<float> l (512), r (512);
        const int blocks = (int) (10.0 * sr / 512);
        const auto t0 = std::chrono::steady_clock::now();
        EngineMeters m;
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < 512; ++i)
            {
                const size_t j = ((size_t) b * 512 + (size_t) i) % x.l.size();
                l[(size_t) i] = x.l[j];
                r[(size_t) i] = x.r[j];
            }
            float* ch[] = { l.data(), r.data() };
            e->process (ch, 2, 512, m);
        }
        const double seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        std::printf ("benchmark: 10 s of stereo at 48 kHz, %s, in %.1f ms (%.2f %% of one core)\n", place == Place::here ? "right here" : "next room",
                     seconds * 1000.0, seconds / 10.0 * 100.0);
    }
}

int main()
{
    testDryAndLatency();
    testDistance();
    testAngle();
    testReverb();
    testReflections();
    testPlaces();
    testNoClicks();
    testRealtimeAndStability();
    benchmark();

    if (failures > 0)
    {
        std::printf ("%d check(s) FAILED\n", failures);
        return 1;
    }
    std::printf ("All DSP tests passed\n");
    return 0;
}
