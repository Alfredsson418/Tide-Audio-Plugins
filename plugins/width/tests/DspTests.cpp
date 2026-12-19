// Tide Width — DSP tests and benchmark. Needs no JUCE:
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
using Complex = std::complex<double>;

struct Stereo
{
    std::vector<float> l, r;
};

/** A tone of `hz` with amplitude `left` on the left and `right` on the right (negative = inverted). */
static Stereo tone (double hz, float left, float right, double sr, double seconds)
{
    const int n = (int) (sr * seconds);
    Stereo s { std::vector<float> ((size_t) n), std::vector<float> ((size_t) n) };
    for (int i = 0; i < n; ++i)
    {
        const auto v = (float) std::sin (2.0 * kPi * hz * i / sr);
        s.l[(size_t) i] = left * v;
        s.r[(size_t) i] = right * v;
    }
    return s;
}

static void run (Engine& e, Stereo& s, int block = 256)
{
    const int n = (int) s.l.size();
    for (int done = 0; done < n; done += block)
    {
        float* ch[] = { s.l.data() + done, s.r.data() + done };
        e.process (ch, 2, std::min (block, n - done));
    }
}

/** The complex amplitude of a tone in x over its second half (after the filters settle). */
static Complex phasor (const std::vector<float>& x, double hz, double sr)
{
    Complex acc = 0.0;
    const size_t from = x.size() / 2;
    for (size_t i = from; i < x.size(); ++i)
        acc += (double) x[i] * std::polar (1.0, -2.0 * kPi * hz * (double) i / sr);
    return 2.0 * acc / (double) (x.size() - from);
}

static double db (double v) { return 20.0 * std::log10 (std::max (v, 1e-12)); }

static Engine make (double sr, const EngineParams& p)
{
    Engine e;
    e.setParams (p);
    e.prepare (sr);
    return e;
}

/** Output level (dB) of each channel for a tone `left`/`right` at `hz`. */
static std::pair<double, double> levels (const EngineParams& p, double hz, float left, float right, double sr = 48000.0)
{
    Engine e = make (sr, p);
    auto s = tone (hz, left, right, sr, 1.0);
    run (e, s);
    return { db (std::abs (phasor (s.l, hz, sr))), db (std::abs (phasor (s.r, hz, sr))) };
}

static const double kTestHz[] = { 30.0, 90.0, 150.0, 400.0, 1500.0, 3000.0, 6000.0, 12000.0, 19000.0 };

// ---------------------------------------------------------------------------
static void testDefaultsKeepTheImage()
{
    std::printf ("at the defaults every band count keeps level and image (only an allpass)\n");
    for (double sr : { 44100.0, 96000.0 })
        for (int bands = 1; bands <= kMaxBands; ++bands)
        {
            EngineParams p;
            p.numBands = bands;
            double worstLevel = 0.0, worstPhase = 0.0;
            for (double hz : kTestHz)
            {
                Engine e = make (sr, p);
                auto s = tone (hz, 0.5f, 0.2f, sr, 0.5); // a source left of centre
                run (e, s);
                const auto l = phasor (s.l, hz, sr), r = phasor (s.r, hz, sr);
                worstLevel = std::max ({ worstLevel, std::abs (db (std::abs (l) / 0.5)), std::abs (db (std::abs (r) / 0.2)) });
                worstPhase = std::max (worstPhase, std::abs (std::arg (l / r)));
            }
            CHECK (worstLevel < 0.05, "%.0f Hz, %d bands: level off by %.3f dB", sr, bands, worstLevel);
            CHECK (worstPhase < 0.01, "%.0f Hz, %d bands: left and right drift %.4f rad apart", sr, bands, worstPhase);
        }
}

static void testWidthPerBand()
{
    std::printf ("width scales the side of its own band only\n");
    EngineParams p;
    p.numBands = 3; // crossovers 150 Hz, 1.5 kHz
    p.bands[1].width = 0.0f;
    p.bands[2].width = 2.0f;
    for (double hz : { 30.0, 500.0, 5000.0 })
    {
        const auto [sideL, sideR] = levels (p, hz, 0.25f, -0.25f); // pure side, -12 dB
        const auto [midL, midR] = levels (p, hz, 0.25f, 0.25f);    // pure mid
        const double ref = db (0.25);
        std::printf ("  %5.0f Hz: side %+.1f dB, mid %+.2f dB\n", hz, sideL - ref, midL - ref);
        if (hz == 30.0)
            CHECK (std::abs (sideL - ref) < 0.1 && std::abs (sideR - ref) < 0.1, "band 1 (width 100 %%) should not change");
        if (hz == 500.0) // LR4 lets about -30 dB of the neighbours through, even mid-band
            CHECK (sideL < ref - 26.0, "band 2 at width 0 should be mono");
        if (hz == 5000.0)
            CHECK (std::abs (sideL - (ref + 6.02)) < 0.1, "band 3 at 200 %% should double the side");
        CHECK (std::abs (midL - ref) < 0.05 && std::abs (midR - ref) < 0.05, "width should never change the mid");
    }
}

static void testBandsPastTheCount()
{
    std::printf ("bands past the count follow the last band in use\n");
    EngineParams p;
    p.numBands = 2;
    p.bands[1].width = 0.0f;
    p.bands[2].width = 2.0f; // unused: band 2's setting should apply up here
    p.bands[3].width = 2.0f;
    const auto [l, r] = levels (p, 10000.0, 0.25f, -0.25f);
    CHECK (l < -52.0 && r < -52.0, "a side tone at 10 kHz should follow band 2's width 0 (got %.1f dB)", l);
}

static void testPanKeepsTheMonoSum()
{
    std::printf ("pan moves a band's content across without changing the mono sum\n");
    EngineParams p;
    p.numBands = 2;
    p.bands[1].pan = 1.0f; // everything above 150 Hz all the way right
    {
        const auto [l, r] = levels (p, 2000.0, 0.5f, 0.0f); // a left-only tone moves right
        std::printf ("  left-only tone, pan right: L %+.1f dB, R %+.1f dB\n", l, r);
        CHECK (l < -60.0 && std::abs (r - db (0.5)) < 0.05, "fully panned, the left side should land on the right");
    }
    {
        const auto [l, r] = levels (p, 30.0, 0.5f, 0.0f); // well below the crossover nothing moves
        std::printf ("  left-only tone at 30 Hz, band 2 panned right: L %+.2f dB, R %+.1f dB\n", l, r);
        CHECK (std::abs (l - db (0.5)) < 0.05 && r < -40.0, "band 1 should stay where it was");
    }
    // The mono sum of a wide tone is the same for any pan.
    std::mt19937 rng (3);
    std::uniform_real_distribution<float> u (-1.0f, 1.0f);
    for (int t = 0; t < 8; ++t)
    {
        p.bands[1].pan = u (rng);
        p.bands[1].width = 1.0f + u (rng);
        const float a = u (rng), b = u (rng);
        Engine e = make (48000.0, p);
        auto s = tone (3000.0, a, b, 48000.0, 0.5);
        run (e, s);
        const auto l = phasor (s.l, 3000.0, 48000.0), r = phasor (s.r, 3000.0, 48000.0);
        const double sumDb = db (std::abs (l + r)) - db (std::abs (a + b));
        CHECK (std::abs (a + b) < 0.05 || std::abs (sumDb) < 0.05, "pan %.2f, width %.2f: the mono sum moved %.3f dB",
               p.bands[1].pan, p.bands[1].width, sumDb);
    }
}

static void testBalance()
{
    std::printf ("mid/side balance turns one down, never the other up\n");
    EngineParams p;
    p.balance = 0.5f;
    CHECK (std::abs (levels (p, 1000.0, 0.25f, 0.25f).first - db (0.125)) < 0.05, "balance 0.5 should halve the mid");
    CHECK (std::abs (levels (p, 1000.0, 0.25f, -0.25f).first - db (0.25)) < 0.05, "balance 0.5 should leave the side");
    p.balance = -1.0f;
    CHECK (levels (p, 1000.0, 0.25f, -0.25f).first < -100.0, "balance -1 should leave only the mid");
    CHECK (std::abs (levels (p, 1000.0, 0.25f, 0.25f).first - db (0.25)) < 0.05, "balance -1 should keep the mid");
}

static void testBassMono()
{
    std::printf ("bass mono folds the side below its frequency and leaves the rest\n");
    for (double sr : { 44100.0, 192000.0 })
    {
        EngineParams p;
        p.monoOn = true;
        p.monoHz = 120.0f;
        const auto low = levels (p, 30.0, 0.25f, -0.25f, sr).first;
        const auto high = levels (p, 1000.0, 0.25f, -0.25f, sr).first;
        const auto mid = levels (p, 30.0, 0.25f, 0.25f, sr).first;
        const double ref = db (0.25);
        std::printf ("  %.0f kHz: side at 30 Hz %+.1f dB, at 1 kHz %+.2f dB; mid at 30 Hz %+.2f dB\n",
                     sr / 1000.0, low - ref, high - ref, mid - ref);
        CHECK (low < ref - 30.0, "the side two octaves under the mono frequency should be gone");
        CHECK (std::abs (high - ref) < 0.1, "the side above the mono frequency should stay");
        CHECK (std::abs (mid - ref) < 0.05, "bass mono should keep the mid");
    }
}

static void testCrossoversAreSampleRateIndependent()
{
    std::printf ("a band's edges are at the same frequency at any sample rate\n");
    EngineParams p;
    p.numBands = 2;
    p.crossoverHz[0] = 1000.0f;
    p.bands[1].width = 0.0f;
    // A side tone at the crossover: LR4 is -6 dB there, so the band at width 0 leaves -6 dB.
    double first = 0.0;
    for (double sr : { 44100.0, 96000.0, 192000.0 })
    {
        const double v = levels (p, 1000.0, 0.25f, -0.25f, sr).first - db (0.25);
        std::printf ("  %.1f kHz: side at the crossover %+.2f dB\n", sr / 1000.0, v);
        if (sr == 44100.0)
            first = v;
        CHECK (std::abs (v + 6.02) < 0.1, "LR4 should be -6 dB at the crossover");
        CHECK (std::abs (v - first) < 0.1, "the crossover moved with the sample rate");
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
    std::printf ("every setting can jump without a click\n");
    const double sr = 48000.0;
    struct Change { const char* name; void (*apply) (EngineParams&); };
    const Change changes[] = {
        { "width jump", [] (EngineParams& p) { p.bands[1].width = 2.0f; } },
        { "pan jump", [] (EngineParams& p) { p.bands[1].pan = -1.0f; } },
        { "crossover jump", [] (EngineParams& p) { p.crossoverHz[0] = 1000.0f; } },
        { "band count change", [] (EngineParams& p) { p.numBands = 1; } },
        { "balance jump", [] (EngineParams& p) { p.balance = 1.0f; } },
        { "mono on", [] (EngineParams& p) { p.monoOn = true; p.monoHz = 500.0f; } },
        { "mono frequency jump", [] (EngineParams& p) { p.monoHz = 20.0f; } },
        { "output jump", [] (EngineParams& p) { p.outputDb = 12.0f; } },
    };
    for (const auto& change : changes)
    {
        EngineParams p;
        p.numBands = 3;
        p.bands[0].width = 0.5f;
        p.bands[2].width = 1.5f;
        p.monoHz = 300.0f;
        Engine e = make (sr, p);
        // A wide two-tone signal, near the crossovers.
        const int n = 24000, half = 12000;
        Stereo s { std::vector<float> ((size_t) n), std::vector<float> ((size_t) n) };
        const double w1 = 2.0 * kPi * 220.0 / sr, w2 = 2.0 * kPi * 330.0 / sr;
        for (int i = 0; i < n; ++i)
        {
            s.l[(size_t) i] = 0.3f * (float) std::sin (w1 * i);
            s.r[(size_t) i] = 0.3f * (float) std::sin (w2 * i);
        }
        float* ch[] = { s.l.data(), s.r.data() };
        e.process (ch, 2, half);
        const double before = std::max (roughness (s.l, half / 2, half), roughness (s.r, half / 2, half));
        change.apply (p);
        e.setParams (p);
        float* rest[] = { s.l.data() + half, s.r.data() + half };
        e.process (rest, 2, n - half);
        const double during = std::max (roughness (s.l, half - 2, n), roughness (s.r, half - 2, n));
        // Output +12 dB and width 200 % legitimately make the waveform up to 4x steeper.
        const double allowed = before * 4.5 + 1e-4;
        CHECK (during <= allowed, "%s: second difference %.5f > %.5f", change.name, during, allowed);
    }
}

static void testStabilityAndRealtime()
{
    std::printf ("random automation at several sample rates: stable, no allocation\n");
    for (double sr : { 22050.0, 44100.0, 96000.0, 192000.0 })
    {
        Engine e;
        e.prepare (sr);
        std::mt19937 rng (5);
        std::uniform_real_distribution<float> u (0.0f, 1.0f);
        std::vector<float> l (300), r (300);
        bool finite = true;
        float peak = 0.0f;
        const long before = gAllocations.load();
        for (int block = 0; block < 2000; ++block)
        {
            if (block % 7 == 0)
            {
                EngineParams p;
                p.numBands = 1 + (int) (u (rng) * 3.99f);
                for (auto& f : p.crossoverHz)
                    f = 20.0f * std::pow (1000.0f, u (rng)); // also out of order
                for (auto& b : p.bands)
                {
                    b.width = 2.0f * u (rng);
                    b.pan = 2.0f * u (rng) - 1.0f;
                }
                p.balance = 2.0f * u (rng) - 1.0f;
                p.monoOn = u (rng) > 0.5f;
                p.monoHz = 20.0f * std::pow (25.0f, u (rng));
                p.outputDb = -12.0f + 24.0f * u (rng);
                e.setParams (p);
            }
            for (size_t i = 0; i < l.size(); ++i)
            {
                l[i] = u (rng) - 0.5f;
                r[i] = u (rng) - 0.5f;
            }
            float* ch[] = { l.data(), r.data() };
            e.process (ch, 1 + (block % 5 != 0), (int) l.size());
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
    std::printf ("benchmark: stereo, 48 kHz, four bands and bass mono, settings moving\n");
    EngineParams p;
    p.numBands = 4;
    p.monoOn = true;
    Engine e = make (48000.0, p);
    std::vector<float> l (512), r (512);
    std::mt19937 rng (2);
    std::uniform_real_distribution<float> u (-0.5f, 0.5f);
    const int blocks = 48000 * 10 / 512;
    double secs = 0.0;
    for (int b = 0; b < blocks; ++b)
    {
        for (size_t i = 0; i < l.size(); ++i)
        {
            l[i] = u (rng);
            r[i] = u (rng);
        }
        p.bands[1].width = 1.0f + u (rng); // keeps every glide busy
        p.crossoverHz[1] = 1500.0f * (1.0f + u (rng));
        e.setParams (p);
        float* ch[] = { l.data(), r.data() };
        const auto t0 = std::chrono::steady_clock::now();
        e.process (ch, 2, 512);
        secs += std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    }
    std::printf ("  %.2f %% of one core\n", 100.0 * secs / 10.0);
}

int main()
{
    testDefaultsKeepTheImage();
    testWidthPerBand();
    testBandsPastTheCount();
    testPanKeepsTheMonoSum();
    testBalance();
    testBassMono();
    testCrossoversAreSampleRateIndependent();
    testNoClicks();
    testStabilityAndRealtime();
    benchmark();
    std::printf (failures == 0 ? "\nAll DSP tests passed.\n" : "\n%d check(s) failed.\n", failures);
    return failures == 0 ? 0 : 1;
}
