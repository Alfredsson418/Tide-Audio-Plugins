// Tide Carve — DSP tests and benchmark. Needs no JUCE:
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

static Signal noise (float amp, unsigned seed = 1)
{
    auto rng = std::make_shared<std::mt19937> (seed);
    return [=] (int) { return amp * (std::uniform_real_distribution<float> (-1.0f, 1.0f) (*rng)); };
}

/** Runs the engine for `seconds` over a mono track and key (stereo out, both channels alike) and
    returns the left output. A null key means no side chain at all. */
static std::vector<float> run (Engine& e, double sr, double seconds, const Signal& track, const Signal* key,
                               EngineMeters* lastMeters = nullptr, int block = 256)
{
    const int n = (int) (sr * seconds);
    std::vector<float> l ((size_t) n), r ((size_t) n), k ((size_t) n, 0.0f);
    for (int i = 0; i < n; ++i)
    {
        l[(size_t) i] = r[(size_t) i] = track (i);
        if (key != nullptr)
            k[(size_t) i] = (*key) (i);
    }
    EngineMeters meters;
    for (int done = 0; done < n; done += block)
    {
        const int len = std::min (block, n - done);
        float* ch[] = { l.data() + done, r.data() + done };
        const float* sc[] = { k.data() + done };
        e.process (ch, 2, key != nullptr ? sc : nullptr, key != nullptr ? 1 : 0, len, meters);
    }
    if (lastMeters != nullptr)
        *lastMeters = meters;
    return l;
}

/** The level of a tone in x over [from, end), dB relative to `amp`. */
static double toneDb (const std::vector<float>& x, double hz, float amp, double sr, int from)
{
    std::complex<double> acc = 0.0;
    for (size_t i = (size_t) from; i < x.size(); ++i)
        acc += (double) x[i] * std::polar (1.0, -2.0 * kPi * hz * (double) i / sr);
    return 20.0 * std::log10 (2.0 * std::abs (acc) / (double) (x.size() - (size_t) from) / amp);
}

static Engine make (double sr, const EngineParams& p)
{
    Engine e;
    e.prepare (sr);
    e.setParams (p);
    return e;
}

// ---------------------------------------------------------------------------
static void testTransparentWithoutKey()
{
    std::printf ("no key, or a quiet one: the track passes untouched\n");
    const double sr = 48000.0;
    EngineParams p;
    for (int keyCase = 0; keyCase < 2; ++keyCase)
    {
        auto track = noise (0.5f, 3);
        Engine e = make (sr, p);
        auto quiet = sine (1000.0, 0.001f, sr); // -63 dB RMS, far under the threshold
        auto out = run (e, sr, 0.5, track, keyCase == 0 ? nullptr : &quiet);
        auto ref = noise (0.5f, 3);
        bool exact = true;
        for (size_t i = 0; i < out.size(); ++i)
            exact = exact && out[i] == ref ((int) i);
        CHECK (exact, "%s: the output should equal the input", keyCase == 0 ? "no side chain" : "quiet key");
    }
}

static void testCutFollowsKey()
{
    std::printf ("a key cuts the track where the key is loud, by up to the depth\n");
    const double sr = 48000.0;
    EngineParams p;
    p.depthDb = 9.0f;
    p.thresholdDb = -40.0f;

    // A loud 1 kHz key: the track's 1 kHz is cut by the full depth, its 100 Hz and 8 kHz barely.
    for (double hz : { 1000.0, 100.0, 8000.0 })
    {
        Engine e = make (sr, p);
        auto key = sine (1000.0, 0.5f, sr);
        auto out = run (e, sr, 1.0, sine (hz, 0.1f, sr), &key);
        const double db = toneDb (out, hz, 0.1f, sr, (int) sr / 2);
        std::printf ("  key at 1 kHz, track at %5.0f Hz: %+.2f dB\n", hz, db);
        if (hz == 1000.0)
            CHECK (std::abs (db + 9.0) < 0.6, "the key's band should be cut by the depth");
        else
            CHECK (db > -0.5, "bands far from the key should be left alone");
    }

    // Loud noise as the key: the whole range is cut by about the depth, and outside it nothing.
    p.lowHz = 200.0f;
    p.highHz = 10000.0f;
    for (double hz : { 50.0, 400.0, 1500.0, 5000.0, 18000.0 })
    {
        Engine e = make (sr, p);
        auto key = noise (0.9f, 7);
        auto out = run (e, sr, 1.5, sine (hz, 0.1f, sr), &key);
        const double db = toneDb (out, hz, 0.1f, sr, (int) sr);
        std::printf ("  noise key, range 200 Hz to 10 kHz, track at %5.0f Hz: %+.2f dB\n", hz, db);
        if (hz > 300.0 && hz < 7000.0)
            CHECK (std::abs (db + 9.0) < 1.5, "inside the range a broadband key should cut by about the depth");
        else
            CHECK (db > -1.5, "outside the range nothing should be cut");
    }
}

static void testThresholdAndDepth()
{
    std::printf ("cut grows with the key's level over the threshold, up to the depth\n");
    const double sr = 48000.0;
    EngineParams p;
    p.thresholdDb = -30.0f;
    p.depthDb = 24.0f;
    double previous = 1.0;
    for (float keyDb : { -40.0f, -27.0f, -20.0f, -12.0f })
    {
        const float amp = std::sqrt (2.0f) * std::pow (10.0f, keyDb / 20.0f); // a sine with this RMS
        Engine e = make (sr, p);
        auto key = sine (2000.0, amp, sr);
        auto out = run (e, sr, 1.0, sine (2000.0, 0.1f, sr), &key);
        const double db = toneDb (out, 2000.0, 0.1f, sr, (int) sr / 2);
        std::printf ("  key %+.0f dB RMS (threshold -30): track %+.2f dB\n", keyDb, db);
        CHECK (db <= previous + 0.05, "more key should never cut less");
        if (keyDb < -35.0f)
            CHECK (std::abs (db) < 0.05, "a key under the threshold should not cut");
        if (keyDb > -15.0f)
            CHECK (std::abs (db - (-30.0 - keyDb)) < 2.0, "well over the threshold the cut should be about the excess");
        previous = db;
    }
}

/** A sine whose RMS is `db` dB. */
static float ampForRms (float db) { return std::sqrt (2.0f) * std::pow (10.0f, db / 20.0f); }

static void testUnmask()
{
    std::printf ("Unmask cuts only as much as the track covers the key, plus the margin\n");
    const double sr = 48000.0;
    EngineParams p;
    p.mode = Mode::unmask;
    p.marginDb = 3.0f;
    p.thresholdDb = -40.0f;
    p.depthDb = 24.0f;
    const float keyDb = -20.0f;
    struct Case { float trackDb, keyDb; double expectedCut; const char* what; };
    const Case cases[] = {
        { -30.0f, keyDb, 0.0, "track 10 dB under the key: nothing to uncover" },
        { -14.0f, keyDb, 9.0, "track 6 dB over the key: 6 dB plus the 3 dB margin" },
        { -2.0f, keyDb, 21.0, "track 18 dB over the key: 18 plus 3" },
        { -2.0f, -60.0f, 0.0, "key under the threshold: no cut, however loud the track" },
    };
    for (const auto& c : cases)
    {
        Engine e = make (sr, p);
        auto key = sine (1000.0, ampForRms (c.keyDb), sr);
        const float amp = ampForRms (c.trackDb);
        EngineMeters m;
        auto out = run (e, sr, 1.0, sine (1000.0, amp, sr), &key, &m);
        const double db = toneDb (out, 1000.0, amp, sr, (int) sr / 2);
        std::printf ("  %s: %+.2f dB\n", c.what, db);
        // As in Key mode, clipping the bell gains that would boost makes big cuts a little deeper.
        CHECK (std::abs (db + c.expectedCut) < 1.5, "expected a cut of %.0f dB, got %+.2f", c.expectedCut, db);
        // The meter reads the track as it came in, before the cut.
        CHECK (std::abs (m.trackDb[16] - c.trackDb) < 1.0, "track meter %.2f dB, expected %.0f", m.trackDb[16], c.trackDb);
    }

    // The depth still caps it, and Key mode on the same material ignores the track.
    p.depthDb = 6.0f;
    {
        Engine e = make (sr, p);
        auto key = sine (1000.0, ampForRms (keyDb), sr);
        auto out = run (e, sr, 1.0, sine (1000.0, ampForRms (-2.0f), sr), &key);
        const double db = toneDb (out, 1000.0, ampForRms (-2.0f), sr, (int) sr / 2);
        CHECK (std::abs (db + 6.0) < 0.6, "the depth should cap an Unmask cut (%+.2f dB)", db);
    }
    p.mode = Mode::key;
    p.depthDb = 24.0f;
    {
        Engine e = make (sr, p);
        auto key = sine (1000.0, ampForRms (keyDb), sr);
        auto out = run (e, sr, 1.0, sine (1000.0, ampForRms (-30.0f), sr), &key);
        const double db = toneDb (out, 1000.0, ampForRms (-30.0f), sr, (int) sr / 2);
        std::printf ("  Key mode, track under the key: %+.2f dB\n", db);
        CHECK (std::abs (db + 20.0) < 1.5, "Key mode should cut by the key's excess (about 20 dB), whatever the track");
    }
}

static void testTimesAreSampleRateIndependent()
{
    std::printf ("attack and release hold at any sample rate\n");
    auto times = [] (double sr)
    {
        EngineParams p;
        p.thresholdDb = -60.0f;
        p.depthDb = 12.0f;
        p.attackMs = 20.0f;
        p.releaseMs = 200.0f;
        Engine e = make (sr, p);
        const int block = (int) (sr * 0.0005);
        std::vector<float> l ((size_t) block), k ((size_t) block);
        double attack = -1.0, release = -1.0;
        EngineMeters m;
        for (int done = 0; done < (int) (sr * 2.0); done += block)
        {
            const bool keyOn = done < (int) sr;
            for (int i = 0; i < block; ++i)
            {
                l[(size_t) i] = 0.0f;
                k[(size_t) i] = keyOn ? 0.5f * (float) std::sin (2.0 * kPi * 1000.0 * (done + i) / sr) : 0.0f;
            }
            float* ch[] = { l.data() };
            const float* sc[] = { k.data() };
            e.process (ch, 1, sc, 1, block, m);
            const float cut = m.cutDb[16]; // the 1 kHz band
            const double t = (done + block) * 1000.0 / sr;
            if (attack < 0.0 && cut <= -12.0f * 0.632f)
                attack = t;
            if (! keyOn && release < 0.0 && cut >= -12.0f * 0.368f)
                release = t - 1000.0;
        }
        return std::pair { attack, release };
    };
    const auto [a44, r44] = times (44100.0);
    const auto [a96, r96] = times (96000.0);
    const auto [a192, r192] = times (192000.0);
    std::printf ("  attack 44.1k %.2f, 96k %.2f, 192k %.2f ms; release %.1f, %.1f, %.1f ms\n", a44, a96, a192, r44, r96, r192);
    CHECK (a44 > 0.0 && a44 < 40.0, "attack should take about 20 ms plus the detector's rise");
    CHECK (std::abs (a96 - a44) < 1.0 && std::abs (a192 - a44) < 1.0, "attack drifts with the sample rate");
    CHECK (std::abs (r96 - r44) < 3.0 && std::abs (r192 - r44) < 3.0, "release drifts with the sample rate");
}

static double roughness (const std::vector<float>& x, size_t from)
{
    double worst = 0.0;
    for (size_t i = from + 2; i < x.size(); ++i)
        worst = std::max (worst, (double) std::abs (x[i] - 2.0f * x[i - 1] + x[i - 2]));
    return worst;
}

static void testNoClicks()
{
    std::printf ("parameter jumps and a key that starts at once are click-free\n");
    const double sr = 48000.0;
    const double w = 2.0 * kPi * 440.0 / sr;
    struct Change { const char* name; void (*apply) (EngineParams&); };
    const Change changes[] = {
        { "key starts", [] (EngineParams&) {} },
        { "depth jump", [] (EngineParams& p) { p.depthDb = 24.0f; } },
        { "threshold jump", [] (EngineParams& p) { p.thresholdDb = -60.0f; } },
        { "range jump", [] (EngineParams& p) { p.lowHz = 2000.0f; } },
        { "output jump", [] (EngineParams& p) { p.outputDb = 12.0f; } },
        { "to Unmask", [] (EngineParams& p) { p.mode = Mode::unmask; } },
        { "to Unmask, margin 12 dB", [] (EngineParams& p) { p.mode = Mode::unmask; p.marginDb = 12.0f; p.depthDb = 24.0f; } },
    };
    for (int c = 0; c < (int) std::size (changes); ++c)
    {
        EngineParams p;
        p.thresholdDb = -40.0f;
        Engine e = make (sr, p);
        const int n = 48000, half = 24000;
        std::vector<float> out ((size_t) n), key ((size_t) n);
        for (int i = 0; i < n; ++i)
        {
            out[(size_t) i] = 0.25f * (float) std::sin (w * i);
            // The first case switches the key on halfway; the others keep it on throughout.
            key[(size_t) i] = (c > 0 || i >= half) ? 0.5f * (float) std::sin (2.0 * kPi * 440.0 * 1.01 * i / sr) : 0.0f;
        }
        EngineMeters m;
        float* ch[] = { out.data() };
        const float* sc[] = { key.data() };
        e.process (ch, 1, sc, 1, half, m);
        const double before = roughness ({ out.begin() + half / 2, out.begin() + half }, 0);
        changes[c].apply (p);
        e.setParams (p);
        float* rest[] = { out.data() + half };
        const float* scRest[] = { key.data() + half };
        e.process (rest, 1, scRest, 1, n - half, m);
        const double during = roughness (out, (size_t) half - 2);
        double peak = 0.0;
        for (size_t i = (size_t) half; i < out.size(); ++i)
            peak = std::max (peak, (double) std::abs (out[i]));
        const double allowed = std::max (before, peak * w * w) * 1.5 + 1e-4;
        CHECK (during <= allowed, "%s: second difference %.5f > %.5f", changes[c].name, during, allowed);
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
        std::vector<float> l (300), r (300), k (300);
        bool finite = true;
        const long before = gAllocations.load();
        EngineMeters m;
        for (int block = 0; block < 2000; ++block)
        {
            if (block % 9 == 0)
            {
                EngineParams p;
                p.thresholdDb = -60.0f * u (rng);
                p.depthDb = 24.0f * u (rng);
                p.attackMs = 1.0f + 99.0f * u (rng);
                p.releaseMs = 10.0f + 990.0f * u (rng);
                p.lowHz = 20.0f * std::pow (1000.0f, u (rng));
                p.highHz = 20.0f * std::pow (1000.0f, u (rng));
                p.outputDb = -12.0f + 24.0f * u (rng);
                p.mode = u (rng) < 0.5f ? Mode::key : Mode::unmask;
                p.marginDb = -6.0f + 18.0f * u (rng);
                e.setParams (p);
            }
            for (size_t i = 0; i < l.size(); ++i)
            {
                l[i] = u (rng) - 0.5f;
                r[i] = u (rng) - 0.5f;
                k[i] = (block / 50) % 2 == 0 ? 1.8f * (u (rng) - 0.5f) : 0.0f;
            }
            float* ch[] = { l.data(), r.data() };
            const float* sc[] = { k.data(), r.data() };
            e.process (ch, 2, sc, 1 + block % 2, (int) l.size(), m);
            for (size_t i = 0; i < l.size(); ++i)
                finite = finite && std::isfinite (l[i]) && std::isfinite (r[i]);
        }
        const long allocations = gAllocations.load() - before;
        CHECK (finite, "%.0f Hz: non-finite output", sr);
        CHECK (allocations == 0, "%.0f Hz: %ld allocations on the audio path", sr, allocations);
        std::printf ("  %.1f kHz: %d of %d bands in use\n", sr / 1000.0, e.getNumActiveBands(), kNumBands);
    }
}

static void benchmark()
{
    std::printf ("benchmark: stereo, 48 kHz, every band moving\n");
    EngineParams p;
    p.thresholdDb = -50.0f;
    p.lowHz = 20.0f;
    p.highHz = 20000.0f;
    p.attackMs = 2.0f;
    p.releaseMs = 30.0f;
    Engine e = make (48000.0, p);
    std::vector<float> l (512), r (512), k (512);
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
            k[i] = (b % 8) < 4 ? u (rng) : 0.0f; // the key comes and goes, so every band keeps moving
        }
        float* ch[] = { l.data(), r.data() };
        const float* sc[] = { k.data() };
        const auto t0 = std::chrono::steady_clock::now();
        e.process (ch, 2, sc, 1, 512, m);
        secs += std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    }
    std::printf ("  %.2f %% of one core\n", 100.0 * secs / 10.0);
}

int main()
{
    testTransparentWithoutKey();
    testCutFollowsKey();
    testThresholdAndDepth();
    testUnmask();
    testTimesAreSampleRateIndependent();
    testNoClicks();
    testStabilityAndRealtime();
    benchmark();
    std::printf (failures == 0 ? "\nAll DSP tests passed.\n" : "\n%d check(s) failed.\n", failures);
    return failures == 0 ? 0 : 1;
}
