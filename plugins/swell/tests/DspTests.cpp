// Tide Swell — DSP tests and benchmark. Needs no JUCE:
//   c++ -std=c++20 -O2 -I Source -I ../../shared tests/DspTests.cpp -o dsp_tests && ./dsp_tests
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dsp/Engine.h"

#include <atomic>
#include <chrono>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <functional>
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
using Signal = std::function<float (int)>;

static Signal sine (double hz, float amp, double sr)
{
    return [=] (int i) { return amp * (float) std::sin (2.0 * kPi * hz * i / sr); };
}

static Lane lane (std::initializer_list<Point> points)
{
    Lane l;
    l.count = (int) points.size();
    int i = 0;
    for (const auto& p : points)
        l.points[(size_t) i++] = p;
    return l;
}

/** Off for the first half of the cycle, full for the second: a gate. */
static Lane gate() { return lane ({ { 0.0f, 0.0f, 0.0f }, { 0.5f, 0.0f, 0.0f }, { 0.5f, 1.0f, 0.0f }, { 1.0f, 1.0f, 0.0f } }); }

struct Song
{
    bool playing = true;
    double startPpq = 0.0;
    float bpm = 120.0f;
};

/** Runs the engine over a mono signal (on both channels) and returns the left output. While the
    song plays, each block gets the song position at its start. */
static std::vector<float> run (Engine& e, double sr, double seconds, const Signal& in, const Song& song,
                               int block = 256, std::vector<float>* rightOut = nullptr)
{
    const int n = (int) (sr * seconds);
    std::vector<float> l ((size_t) n), r ((size_t) n);
    for (int i = 0; i < n; ++i)
        l[(size_t) i] = r[(size_t) i] = in (i);
    EngineMeters m;
    for (int done = 0; done < n; done += block)
    {
        Transport t;
        t.playing = song.playing;
        t.bpm = song.bpm;
        t.ppq = song.startPpq + done / sr * song.bpm / 60.0;
        e.setTransport (t);
        float* ch[] = { l.data() + done, r.data() + done };
        e.process (ch, 2, std::min (block, n - done), m);
    }
    if (rightOut != nullptr)
        *rightOut = r;
    return l;
}

static Engine make (double sr, const EngineParams& p)
{
    Engine e;
    e.prepare (sr);
    e.setParams (p);
    return e;
}

/** The level of a tone in x over [from, end), dB relative to `amp`. */
static double toneDb (const std::vector<float>& x, double hz, float amp, double sr, int from)
{
    std::complex<double> acc = 0.0;
    for (size_t i = (size_t) from; i < x.size(); ++i)
        acc += (double) x[i] * std::polar (1.0, -2.0 * kPi * hz * (double) i / sr);
    return 20.0 * std::log10 (2.0 * std::abs (acc) / (double) (x.size() - (size_t) from) / amp);
}

/** Seconds at which x first rises through 0.5 after `from`, or -1. */
static double riseTime (const std::vector<float>& x, double sr, int from)
{
    for (size_t i = (size_t) from + 1; i < x.size(); ++i)
        if (x[i - 1] < 0.5f && x[i] >= 0.5f)
            return (double) i / sr;
    return -1.0;
}

// ---------------------------------------------------------------------------
static void testShapeReading()
{
    std::printf ("shapes read in time order, wrap around and bend\n");
    // Out of order on purpose: automation can move one point past another.
    const auto s = SortedLane::from (lane ({ { 0.75f, 0.0f, 0.0f }, { 0.25f, 1.0f, 0.0f } }));
    CHECK (std::abs (s.valueAt (0.5) - 0.5f) < 1e-6f, "halfway down from 0.25 to 0.75: %.3f", s.valueAt (0.5));
    CHECK (std::abs (s.valueAt (0.0) - 0.5f) < 1e-6f, "halfway up the wrapping segment: %.3f", s.valueAt (0.0));
    CHECK (std::abs (s.valueAt (3.25) - 1.0f) < 1e-6f, "any cycle reads the same");
    CHECK (s.slot[0] == 1 && s.slot[1] == 0, "sorted points should remember their slots (%d, %d)", s.slot[0], s.slot[1]);
    const auto bent = SortedLane::from (lane ({ { 0.0f, 0.0f, 1.0f }, { 1.0f, 1.0f, 0.0f } }));
    CHECK (bent.valueAt (0.5) < 0.1f, "curve 1 should start slowly (%.3f at the middle)", bent.valueAt (0.5));
    const auto eased = SortedLane::from (lane ({ { 0.0f, 0.0f, -1.0f }, { 1.0f, 1.0f, 0.0f } }));
    CHECK (eased.valueAt (0.5) > 0.9f, "curve -1 should start fast (%.3f at the middle)", eased.valueAt (0.5));
    const auto one = SortedLane::from (lane ({ { 0.4f, 0.3f, 0.0f } }));
    CHECK (one.valueAt (0.9) == 0.3f, "a single point is a constant");
}

static void testFlatShapeIsTransparent()
{
    std::printf ("a flat shape at full volume with the filter off leaves the audio untouched\n");
    EngineParams p; // both lanes default to full, the filter is off
    Engine e = make (48000.0, p);
    auto in = sine (440.0, 0.5f, 48000.0);
    const auto out = run (e, 48000.0, 1.0, in, {});
    bool exact = true;
    for (size_t i = 0; i < out.size(); ++i)
        exact = exact && out[i] == in ((int) i);
    CHECK (exact, "the output should equal the input");
}

static void testGateLandsOnTheBeat()
{
    std::printf ("a gate opens on the half beat at any tempo and sample rate\n");
    for (double sr : { 44100.0, 96000.0 })
        for (float bpm : { 90.0f, 120.0f, 174.0f })
        {
            EngineParams p;
            p.volume = gate();
            p.length = 2; // one beat
            Engine e = make (sr, p);
            const Song song { true, 0.0, bpm };
            const auto out = run (e, sr, 2.0, [] (int) { return 1.0f; }, song);
            const double beat = 60.0 / bpm;
            // The second beat: closed in its first half, open in its second, opening at its middle.
            const auto at = [&] (double beats) { return out[(size_t) (beats * beat * sr)]; };
            const double opens = riseTime (out, sr, (int) (1.1 * beat * sr)) / beat;
            CHECK (at (1.25) < 1e-3f && at (1.75) > 0.999f, "%.0f Hz, %.0f bpm: closed %.4f, open %.4f", sr, bpm, at (1.25), at (1.75));
            CHECK (std::abs (opens - 1.5) * beat < 0.0005, "%.0f Hz, %.0f bpm: opens %.2f ms off the half beat", sr, bpm,
                   (opens - 1.5) * beat * 1000.0);
        }
}

static void testFollowsTheSong()
{
    std::printf ("the shape follows the song position, offset and depth, and runs on when stopped\n");
    const double sr = 48000.0;
    EngineParams p;
    p.volume = gate();
    p.length = 2;

    // Starting mid-song, half a beat in: open straight away.
    {
        Engine e = make (sr, p);
        const auto out = run (e, sr, 0.1, [] (int) { return 1.0f; }, { true, 7.6, 120.0f });
        CHECK (out[(size_t) (0.02 * sr)] > 0.999f, "at beat 7.6 the gate should be open (%.3f)", out[(size_t) (0.02 * sr)]);
    }
    // An offset of a quarter cycle opens the gate a quarter beat later.
    {
        p.offset = 0.25f;
        Engine e = make (sr, p);
        const auto out = run (e, sr, 1.0, [] (int) { return 1.0f; }, {});
        const double opens = riseTime (out, sr, (int) (0.05 * sr)) / 0.5; // in beats at 120 bpm
        CHECK (std::abs (opens - 0.75) < 0.002, "an offset of 0.25 should open at 0.75 of the beat (%.3f)", opens);
        p.offset = 0.0f;
    }
    // Depth: the lowest point only turns the volume down that far.
    {
        p.depth = 0.5f;
        Engine e = make (sr, p);
        const auto out = run (e, sr, 1.0, [] (int) { return 1.0f; }, {});
        CHECK (std::abs (out[(size_t) (0.6 * sr)] - 0.5f) < 1e-3f, "depth 50 %% should leave half the level (%.3f)", out[(size_t) (0.6 * sr)]);
        p.depth = 1.0f;
    }
    // Stopped: the gate keeps opening twice a second at 120 bpm, one beat a cycle.
    {
        Engine e = make (sr, p);
        const auto out = run (e, sr, 3.0, [] (int) { return 1.0f; }, { false, 0.0, 120.0f });
        int rises = 0;
        for (size_t i = 1; i < out.size(); ++i)
            rises += out[i - 1] < 0.5f && out[i] >= 0.5f;
        CHECK (rises == 6, "stopped, the gate should open twice a second (%d times in 3 s)", rises);
    }
}

static void testFilterFollowsShape()
{
    std::printf ("the filter shape moves the cutoff from Low to High\n");
    const double sr = 48000.0;
    struct Case { FilterType type; float value; double hz; bool passes; };
    for (const auto& c : { Case { FilterType::lowpass, 0.0f, 5000.0, false }, Case { FilterType::lowpass, 1.0f, 2000.0, true },
                           Case { FilterType::highpass, 1.0f, 1000.0, false }, Case { FilterType::highpass, 0.0f, 5000.0, true } })
    {
        EngineParams p;
        p.filterOn = true;
        p.filterType = c.type;
        p.lowHz = 200.0f;
        p.highHz = 10000.0f;
        p.filter = lane ({ { 0.0f, c.value, 0.0f } });
        Engine e = make (sr, p);
        const double db = toneDb (run (e, sr, 0.5, sine (c.hz, 0.25f, sr), {}), c.hz, 0.25f, sr, (int) (0.25 * sr));
        std::printf ("  %s, shape at %.0f (cutoff %.0f Hz), tone at %.0f Hz: %+.1f dB\n", c.type == FilterType::lowpass ? "low-pass" : "high-pass",
                     c.value, Engine::cutoffFor (p, c.value), c.hz, db);
        if (c.passes)
            CHECK (std::abs (db) < 2.0, "the tone should pass");
        else
            CHECK (db < -30.0, "the tone should be filtered out");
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
    std::printf ("edges are rounded, and every setting can jump without a click\n");
    const double sr = 48000.0;
    const double w = 2.0 * kPi * 440.0 / sr;
    const float amp = 0.25f;
    const double smooth = amp * w * w; // a clean sine's own second difference

    // A hard gate is rounded to a few milliseconds.
    {
        EngineParams p;
        p.volume = gate();
        p.length = 0; // a sixteenth: many edges
        Engine e = make (sr, p);
        const auto out = run (e, sr, 1.0, sine (440.0, amp, sr), {});
        const double r = roughness (out, 100, out.size());
        CHECK (r < 2.5 * smooth, "gate edges: second difference %.5f, a clean sine has %.5f", r, smooth);
    }

    struct Change { const char* name; void (*apply) (EngineParams&); };
    const Change changes[] = {
        { "depth jump", [] (EngineParams& p) { p.depth = 1.0f; } },
        { "shape jump", [] (EngineParams& p) { p.volume = lane ({ { 0.0f, 0.0f, 0.0f } }); } },
        { "length change", [] (EngineParams& p) { p.length = 6; } },
        { "offset jump", [] (EngineParams& p) { p.offset = 0.5f; } },
        { "filter on", [] (EngineParams& p) { p.filterOn = true; } },
        { "filter type", [] (EngineParams& p) { p.filterType = FilterType::highpass; } },
        { "filter range jump", [] (EngineParams& p) { p.highHz = 300.0f; } },
        { "filter shape jump", [] (EngineParams& p) { p.filter = lane ({ { 0.0f, 0.0f, 0.0f } }); } },
        { "output jump", [] (EngineParams& p) { p.outputDb = 12.0f; } },
    };
    for (int song = 0; song < 2; ++song)
        for (const auto& change : changes)
        {
            EngineParams p;
            p.volume = lane ({ { 0.0f, 0.6f, 0.0f }, { 0.5f, 1.0f, 0.5f } }); // a gentle swell
            p.depth = 0.3f;
            p.filterOn = change.apply != changes[4].apply;
            p.lowHz = 400.0f;
            p.highHz = 3000.0f;
            p.filter = lane ({ { 0.0f, 0.3f, 0.0f }, { 0.5f, 0.8f, 0.0f } });
            Engine e = make (sr, p);
            const int n = 48000, half = 24000;
            std::vector<float> x ((size_t) n);
            for (int i = 0; i < n; ++i)
                x[(size_t) i] = amp * (float) std::sin (w * i);
            EngineMeters m;
            Transport t { song == 1, 0.0, 120.0f };
            e.setTransport (t);
            float* ch[] = { x.data() };
            e.process (ch, 1, half, m);
            const double before = roughness (x, half / 2, half);
            change.apply (p);
            e.setParams (p);
            if (song == 1)
                t.ppq = 37.3; // and the playhead jumps at the same moment
            e.setTransport (t);
            float* rest[] = { x.data() + half };
            e.process (rest, 1, n - half, m);
            const double during = roughness (x, half - 2, n);
            // Output +12 dB legitimately makes the waveform four times steeper.
            const double allowed = std::max (before, smooth) * 4.5 + 1e-4;
            CHECK (during <= allowed, "%s%s: second difference %.5f > %.5f", change.name, song == 1 ? " with a playhead jump" : "",
                   during, allowed);
        }
}

static void testStabilityAndRealtime()
{
    std::printf ("random automation at several sample rates: stable, no allocation\n");
    for (double sr : { 22050.0, 44100.0, 96000.0, 192000.0 })
    {
        Engine e;
        e.prepare (sr);
        std::mt19937 rng (9);
        std::uniform_real_distribution<float> u (0.0f, 1.0f);
        std::vector<float> l (300), r (300);
        bool finite = true;
        float peak = 0.0f;
        EngineMeters m;
        double ppq = 0.0;
        const long before = gAllocations.load();
        for (int block = 0; block < 3000; ++block)
        {
            if (block % 7 == 0)
            {
                EngineParams p;
                p.length = (int) (u (rng) * 6.99f);
                p.offset = u (rng);
                p.depth = u (rng);
                for (auto* l2 : { &p.volume, &p.filter })
                {
                    l2->count = 1 + (int) (u (rng) * 7.99f);
                    for (auto& pt : l2->points)
                        pt = { u (rng), u (rng), 2.0f * u (rng) - 1.0f };
                }
                p.filterOn = u (rng) > 0.3f;
                p.filterType = u (rng) > 0.5f ? FilterType::highpass : FilterType::lowpass;
                p.lowHz = 20.0f * std::pow (1000.0f, u (rng));
                p.highHz = 20.0f * std::pow (1000.0f, u (rng));
                p.resonance = u (rng);
                p.outputDb = -12.0f + 24.0f * u (rng);
                e.setParams (p);
            }
            if (block % 97 == 0)
                ppq = 64.0 * u (rng); // the playhead jumps
            e.setTransport ({ (block / 200) % 2 == 0, ppq, 60.0f + 120.0f * u (rng) });
            ppq += 300.0 / sr * 2.0;
            for (size_t i = 0; i < l.size(); ++i)
            {
                l[i] = u (rng) - 0.5f;
                r[i] = u (rng) - 0.5f;
            }
            float* ch[] = { l.data(), r.data() };
            e.process (ch, 1 + (block % 3 != 0), (int) l.size(), m);
            for (size_t i = 0; i < l.size(); ++i)
            {
                finite = finite && std::isfinite (l[i]) && std::isfinite (r[i]);
                peak = std::max ({ peak, std::abs (l[i]), std::abs (r[i]) });
            }
        }
        const long allocations = gAllocations.load() - before;
        CHECK (finite && peak < 40.0f, "%.0f Hz: unstable output (peak %.1f)", sr, peak);
        CHECK (allocations == 0, "%.0f Hz: %ld allocations on the audio path", sr, allocations);
    }
}

static void benchmark()
{
    std::printf ("benchmark: stereo, 48 kHz, eight-point shapes on both lanes, filter on\n");
    EngineParams p;
    for (auto* l : { &p.volume, &p.filter })
    {
        l->count = kMaxPoints;
        for (int i = 0; i < kMaxPoints; ++i)
            l->points[(size_t) i] = { (float) i / kMaxPoints, (float) (i % 2), 0.3f };
    }
    p.filterOn = true;
    p.length = 1;
    Engine e = make (48000.0, p);
    std::vector<float> l (512), r (512);
    std::mt19937 rng (2);
    std::uniform_real_distribution<float> u (-0.5f, 0.5f);
    EngineMeters m;
    const int blocks = 48000 * 10 / 512;
    double secs = 0.0;
    for (int b = 0; b < blocks; ++b)
    {
        for (size_t i = 0; i < l.size(); ++i)
        {
            l[i] = u (rng);
            r[i] = u (rng);
        }
        float* ch[] = { l.data(), r.data() };
        const auto t0 = std::chrono::steady_clock::now();
        e.process (ch, 2, 512, m);
        secs += std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    }
    std::printf ("  %.2f %% of one core\n", 100.0 * secs / 10.0);
}

int main()
{
    testShapeReading();
    testFlatShapeIsTransparent();
    testGateLandsOnTheBeat();
    testFollowsTheSong();
    testFilterFollowsShape();
    testNoClicks();
    testStabilityAndRealtime();
    benchmark();
    std::printf (failures == 0 ? "\nAll DSP tests passed.\n" : "\n%d check(s) failed.\n", failures);
    return failures == 0 ? 0 : 1;
}
