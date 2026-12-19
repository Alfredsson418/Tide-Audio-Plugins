// Tide Clip — DSP tests and benchmark. Needs no JUCE:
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

static std::unique_ptr<Engine> make (double sr, const EngineParams& p)
{
    auto e = std::make_unique<Engine>();
    e->setParams (p);
    e->prepare (sr);
    return e;
}

static EngineParams clean (int oversampling)
{
    EngineParams p;
    p.ceilingDb = 0.0f;
    p.softness = 0.0f;
    p.oversampling = oversampling;
    return p;
}

/** Runs a mono signal through the engine (stereo, both channels alike); returns the left output. */
static std::vector<float> run (Engine& e, const std::vector<float>& x, EngineMeters* last = nullptr, int block = 256,
                               ChunkSink* sink = nullptr)
{
    std::vector<float> l = x, r = x;
    EngineMeters m;
    for (size_t done = 0; done < x.size(); done += (size_t) block)
    {
        const int len = (int) std::min ((size_t) block, x.size() - done);
        float* ch[] = { l.data() + done, r.data() + done };
        e.process (ch, 2, len, m, sink);
    }
    if (last != nullptr)
        *last = m;
    return l;
}

static std::vector<float> sine (double hz, double sr, double seconds, float amp)
{
    std::vector<float> x ((size_t) (sr * seconds));
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = amp * (float) std::sin (2.0 * kPi * hz * (double) i / sr);
    return x;
}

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

static double db (double v) { return 20.0 * std::log10 (v + 1e-30); }

// ---------------------------------------------------------------------------
static void testCurve()
{
    std::printf ("the curve\n");
    CHECK (clipCurve (0.5f, 0.0f) == 0.5f && clipCurve (3.0f, 0.0f) == 1.0f && clipCurve (-3.0f, 0.0f) == -1.0f, "hard clip");
    for (float k : { 0.1f, 0.3f, 0.7f, 1.0f })
    {
        CHECK (clipCurve (1.0f - k, k) == 1.0f - k, "straight up to the knee (k %.1f)", k);
        CHECK (std::abs (clipCurve (1.0f + k, k) - 1.0f) < 1e-6f, "meets the ceiling at 1 + k (k %.1f)", k);
        CHECK (clipCurve (5.0f, k) == 1.0f && clipCurve (-5.0f, k) == -1.0f, "flat past it (k %.1f)", k);
        // Smooth: the slope never jumps, and the curve never rises past the ceiling or turns back.
        float prev = 0.0f, prevSlope = 1.0f;
        for (int i = 1; i <= 4000; ++i)
        {
            const float x = 2.5f * (float) i / 4000.0f;
            const float y = clipCurve (x, k);
            const float slope = (y - prev) / (2.5f / 4000.0f);
            CHECK (y <= 1.0f + 1e-6f && y >= prev - 1e-7f, "monotonic and below the ceiling at %.3f (k %.1f)", x, k);
            CHECK (std::abs (slope - prevSlope) < 0.01f, "slope jumps at %.3f (k %.1f)", x, k);
            if (std::abs (slope - prevSlope) >= 0.01f)
                break;
            prev = y;
            prevSlope = slope;
        }
    }
}

static void testLatencyAndPassband()
{
    std::printf ("latency, the same for every oversampling choice, and a flat pass band\n");
    CHECK (Engine::kLatency == 58, "latency %d, expected 58", Engine::kLatency);
    for (double sr : { 44100.0, 48000.0, 96000.0 })
        for (int os = 0; os < kNumOversampling; ++os)
        {
            auto e = make (sr, clean (os));
            std::vector<float> impulse (2048, 0.0f);
            impulse[100] = 0.25f; // well under the ceiling: nothing is clipped
            const auto out = run (*e, impulse);
            size_t peak = 0;
            double sum = 0.0;
            for (size_t i = 0; i < out.size(); ++i)
            {
                if (std::abs (out[i]) > std::abs (out[peak]))
                    peak = i;
                sum += out[i];
            }
            CHECK ((int) peak == 100 + Engine::kLatency, "%dx at %.0f Hz: the impulse comes out at %d, expected %d", 1 << os, sr, (int) peak - 100, Engine::kLatency);
            CHECK (std::abs (sum - 0.25) < 1e-4, "%dx: DC gain %.5f", 1 << os, sum / 0.25);

            for (double hz : { 100.0, 1000.0, 10000.0, 0.375 * sr })
            {
                auto f = make (sr, clean (os));
                const auto y = run (*f, sine (hz, sr, 0.2, 0.25f));
                const double gain = db (toneAmp (y, hz, sr, 2048) / 0.25);
                const double tol = hz > 0.3 * sr ? 0.2 : 0.05;
                CHECK (std::abs (gain) < tol, "%dx at %.0f Hz: %.0f Hz comes out %.3f dB", 1 << os, sr, hz, gain);
            }
        }
}

static void testCeiling()
{
    std::printf ("the ceiling: never over it with Hard ceiling, about 2 dB at most without\n");
    // Something like a mix: a bass with harmonics to 8 kHz, and a drum hit every quarter second
    // (a noise click on a falling thump). Full-band white noise driven hard rings far more.
    const double sr = 48000.0;
    std::mt19937 rng (3);
    std::uniform_real_distribution<float> u (-1.0f, 1.0f);
    std::vector<float> loud ((size_t) sr);
    for (size_t i = 0; i < loud.size(); ++i)
    {
        const double t = (double) i / sr;
        double bass = 0.0;
        for (int h = 1; 55.0 * h < 8000.0; ++h)
            bass += std::sin (2.0 * kPi * 55.0 * h * t) / h;
        const double hit = std::fmod (t, 0.25);
        const double drum = std::sin (2.0 * kPi * (60.0 + 100.0 * std::exp (-hit * 40.0)) * hit) * std::exp (-hit * 12.0)
                            + (hit < 0.005 ? 0.5 * u (rng) * std::exp (-hit * 600.0) : 0.0);
        loud[i] = (float) (0.3 * bass + 0.6 * drum);
    }
    for (int os = 0; os < kNumOversampling; ++os)
        for (float softness : { 0.0f, 0.5f, 1.0f })
            for (bool hard : { true, false })
            {
                EngineParams p;
                p.driveDb = 12.0f;
                p.ceilingDb = -6.0f;
                p.softness = softness;
                p.oversampling = os;
                p.hardCeiling = hard;
                auto e = make (sr, p);
                EngineMeters m;
                const auto y = run (*e, loud, &m);
                float peak = 0.0f;
                for (size_t i = 4800; i < y.size(); ++i)
                    peak = std::max (peak, std::abs (y[i]));
                const double over = db (peak) + 6.0;
                if (hard || os == 0)
                    CHECK (over < 0.001, "%dx, softness %.1f%s: %.3f dB over the ceiling", 1 << os, softness, hard ? ", hard" : "", over);
                else
                    CHECK (over < 3.0, "%dx, softness %.1f: the filters' ringing reaches %.2f dB over the ceiling", 1 << os, softness, over);
                CHECK (m.clipDb > 6.0f, "the meter should show the clipping (%.1f dB)", m.clipDb);
                if (! hard && os == 2 && softness == 0.0f)
                    std::printf ("  4x, hard knee, Hard ceiling off: %.2f dB over the ceiling\n", over);
            }
}

static void testOversamplingCutsAliasing()
{
    std::printf ("oversampling keeps aliases down\n");
    // A hard-clipped 7 kHz tone at 48 kHz: its 3rd, 5th, ... harmonics above Nyquist fold back
    // onto frequencies that are no harmonic of 7 kHz. Sum everything that is not a harmonic.
    const double sr = 48000.0, hz = 7000.0;
    double aliasDb[kNumOversampling] {};
    for (int os = 0; os < kNumOversampling; ++os)
    {
        EngineParams p = clean (os);
        p.driveDb = 12.0f;
        p.ceilingDb = -3.0f;
        auto e = make (sr, p);
        const auto y = run (*e, sine (hz, sr, 0.5, 0.5f));
        const double fundamental = toneAmp (y, hz, sr, 4800);
        double alias = 0.0;
        for (double f = 100.0; f < 0.45 * sr; f += 100.0)
        {
            const double ratio = f / hz;
            if (std::abs (ratio - std::round (ratio)) < 0.02)
                continue; // a harmonic, or close to one
            const double a = toneAmp (y, f, sr, 4800);
            alias += a * a;
        }
        aliasDb[os] = db (std::sqrt (alias) / fundamental);
    }
    std::printf ("  aliases under the fundamental (Hard ceiling off): off %.1f, 2x %.1f, 4x %.1f, 8x %.1f, 16x %.1f dB\n",
                 aliasDb[0], aliasDb[1], aliasDb[2], aliasDb[3], aliasDb[4]);
    CHECK (aliasDb[0] > -40.0, "without oversampling a hard clip at 7 kHz should alias audibly (%.1f dB)", aliasDb[0]);
    CHECK (aliasDb[2] < aliasDb[0] - 15.0, "4x should cut aliases by 15 dB or more (%.1f vs %.1f)", aliasDb[2], aliasDb[0]);
    for (int os = 1; os < kNumOversampling; ++os)
        CHECK (aliasDb[os] < aliasDb[os - 1] + 1.0, "%dx should alias no more than %dx", 1 << os, 1 << (os - 1));
}

static void testSoftnessIsGentler()
{
    std::printf ("softness takes the edge off\n");
    // The same tone into the same ceiling: a soft knee makes fewer upper harmonics.
    const double sr = 48000.0, hz = 500.0;
    double upper[2] {};
    for (int i = 0; i < 2; ++i)
    {
        EngineParams p = clean (4);
        p.driveDb = 6.0f;
        p.softness = i == 0 ? 0.0f : 0.8f;
        auto e = make (sr, p);
        const auto y = run (*e, sine (hz, sr, 0.5, 0.7f));
        double sum = 0.0;
        for (int h = 7; h <= 30; h += 2)
            sum += std::pow (toneAmp (y, hz * h, sr, 4800), 2.0);
        upper[i] = db (std::sqrt (sum));
    }
    CHECK (upper[1] < upper[0] - 10.0, "a soft knee should cut the 7th harmonic and up by 10 dB or more (hard %.1f, soft %.1f dB)", upper[0], upper[1]);
}

static void testOutputMatchMixListen()
{
    std::printf ("output, match, mix and the clipped listen\n");
    const double sr = 48000.0;
    const auto quiet = sine (1000.0, sr, 0.3, 0.1f); // never clipped
    auto level = [&] (const EngineParams& p, const std::vector<float>& x) {
        auto e = make (sr, p);
        return toneAmp (run (*e, x), 1000.0, sr, 4800);
    };
    {
        EngineParams p = clean (2);
        p.driveDb = 6.0f;
        CHECK (std::abs (db (level (p, quiet) / 0.1) - 6.0) < 0.05, "drive 6 dB, unclipped: +6 dB");
        p.match = true;
        CHECK (std::abs (db (level (p, quiet) / 0.1)) < 0.05, "matched: the drive is taken off again");
        p.outputDb = -4.0f;
        CHECK (std::abs (db (level (p, quiet) / 0.1) + 4.0) < 0.05, "and then the output");
    }
    {
        // Mix 50 %: half the dry (undriven) and half the driven signal.
        EngineParams p = clean (2);
        p.driveDb = 6.0f;
        p.mix = 0.5f;
        const double expected = 0.5 * 0.1 + 0.5 * 0.1 * dbToGain (6.0f);
        CHECK (std::abs (level (p, quiet) / expected - 1.0) < 0.01, "mix 50 %%");
    }
    {
        // Listening to what is clipped: nothing when nothing is; when something is, it is heard
        // at the input's level, and adds to the clipped output, taken down by the drive again, to
        // make the dry input.
        EngineParams p = clean (2);
        p.listenClipped = true;
        CHECK (level (p, quiet) < 1e-4, "nothing clipped, nothing to hear (%.6f)", level (p, quiet));

        const auto loud = sine (200.0, sr, 0.3, 1.0f);
        EngineParams q = clean (2);
        q.ceilingDb = -6.0f;
        q.driveDb = 12.0f;
        q.match = true; // the clipped output taken down by the drive
        auto a = make (sr, q);
        const auto clipped = run (*a, loud);
        q.listenClipped = true;
        q.mix = 0.0f; // listening is all wet, whatever the mix
        auto b = make (sr, q);
        const auto delta = run (*b, loud);
        double err = 0.0;
        for (size_t i = 4800; i < loud.size(); ++i)
            err = std::max (err, (double) std::abs (clipped[i] + delta[i] - loud[i - (size_t) Engine::kLatency]));
        CHECK (err < 0.02, "clipped + what was clipped off = the input (off by %.4f)", err);
    }
}

static void testWaveformChunks()
{
    std::printf ("the waveform's chunks\n");
    struct Sink : ChunkSink
    {
        int count = 0;
        float lastIn = 0.0f, lastOut = 0.0f;
        void pushChunk (float in, float out) noexcept override { ++count; lastIn = in; lastOut = out; }
    } sink;
    EngineParams p = clean (1);
    p.driveDb = 6.0f;
    p.ceilingDb = -6.0f;
    auto e = make (44100.0, p);
    run (*e, sine (300.0, 44100.0, 1.0, 0.5f), nullptr, 300, &sink);
    CHECK (std::abs (sink.count - 200) <= 1, "%d chunks a second, expected 200", sink.count);
    CHECK (std::abs (sink.lastIn - 1.0f) < 0.02f, "driven peak %.3f, expected 1", sink.lastIn);
    CHECK (std::abs (sink.lastOut - dbToGain (-6.0f)) < 0.01f, "clipped peak %.3f, expected the ceiling", sink.lastOut);
}

// ---------------------------------------------------------------------------
static double roughness (const std::vector<float>& x, size_t from, size_t to)
{
    double r = 0.0;
    for (size_t i = std::max<size_t> (from, 2); i < std::min (to, x.size()); ++i)
        r = std::max (r, (double) std::abs (x[i] - 2.0f * x[i - 1] + x[i - 2]));
    return r;
}

static void testNoClicks()
{
    std::printf ("no clicks on any change\n");
    const double sr = 48000.0;
    const auto in = sine (1000.0, sr, 1.0, 0.3f);
    struct Change { const char* name; EngineParams from, to; };
    const EngineParams base = clean (2);
    auto with = [&] (auto f) { EngineParams p = base; f (p); return p; };
    const Change changes[] = {
        { "drive", base, with ([] (EngineParams& p) { p.driveDb = 12.0f; }) },
        { "ceiling", with ([] (EngineParams& p) { p.driveDb = 6.0f; }), with ([] (EngineParams& p) { p.driveDb = 6.0f; p.ceilingDb = -12.0f; }) },
        { "softness", with ([] (EngineParams& p) { p.driveDb = 9.0f; }), with ([] (EngineParams& p) { p.driveDb = 9.0f; p.softness = 1.0f; }) },
        { "oversampling up", base, with ([] (EngineParams& p) { p.oversampling = 4; }) },
        { "oversampling off", base, with ([] (EngineParams& p) { p.oversampling = 0; }) },
        { "output", base, with ([] (EngineParams& p) { p.outputDb = -12.0f; }) },
        { "match", with ([] (EngineParams& p) { p.driveDb = 6.0f; }), with ([] (EngineParams& p) { p.driveDb = 6.0f; p.match = true; }) },
        { "mix", with ([] (EngineParams& p) { p.driveDb = 6.0f; }), with ([] (EngineParams& p) { p.driveDb = 6.0f; p.mix = 0.0f; }) },
        { "listen", with ([] (EngineParams& p) { p.driveDb = 12.0f; }), with ([] (EngineParams& p) { p.driveDb = 12.0f; p.listenClipped = true; }) },
    };
    for (const auto& c : changes)
    {
        auto e = make (sr, c.from);
        std::vector<float> l = in, r = in;
        EngineMeters m;
        const size_t switchAt = (size_t) (0.5 * sr);
        for (size_t done = 0; done < in.size(); done += 128)
        {
            if (done >= switchAt)
                e->setParams (c.to);
            const int len = (int) std::min<size_t> (128, in.size() - done);
            float* ch[] = { l.data() + done, r.data() + done };
            e->process (ch, 2, len, m);
        }
        // What the steady signal does on either side of the change, against what the change adds.
        const double before = roughness (l, switchAt - 4800, switchAt);
        const double after = roughness (l, switchAt + (size_t) (0.1 * sr), switchAt + (size_t) (0.2 * sr));
        const double during = roughness (l, switchAt, switchAt + (size_t) (0.1 * sr));
        CHECK (during < 1.3 * std::max (before, after) + 1e-3, "%s: second difference %.4f during, %.4f / %.4f either side", c.name, during, before, after);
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
    EngineMeters m;
    struct Sink : ChunkSink { void pushChunk (float, float) noexcept override {} } sink;
    const long before = gAllocations.load();
    for (int b = 0; b < 600; ++b)
    {
        if (b % 5 == 0)
        {
            p.driveDb = kMaxDriveDb * u (rng);
            p.ceilingDb = kMinCeilingDb * u (rng);
            p.softness = u (rng);
            p.oversampling = (int) (u (rng) * kNumOversampling) % kNumOversampling;
            p.outputDb = 12.0f * u (rng) - 6.0f;
            p.match = u (rng) > 0.5f;
            p.mix = u (rng);
            p.listenClipped = u (rng) > 0.8f;
            e->setParams (p);
        }
        for (int i = 0; i < 512; ++i)
            l[(size_t) i] = r[(size_t) i] = 2.0f * s (rng);
        float* ch[] = { l.data(), r.data() };
        e->process (ch, b % 4 == 0 ? 1 : 2, b % 3 == 0 ? 1 : 512, m, &sink);
        for (float v : l)
        {
            // Everything is bounded by the drive and output settings: at most the input times both.
            CHECK (std::isfinite (v) && std::abs (v) < 2.0f * dbToGain (kMaxDriveDb + 6.0f), "output out of bounds: %f", v);
            if (! std::isfinite (v))
                break;
        }
    }
    CHECK (gAllocations.load() == before, "the audio path allocated %ld times", gAllocations.load() - before);
}

static void benchmark()
{
    const double sr = 48000.0;
    for (int os : { 0, 2, 4 })
    {
        EngineParams p;
        p.driveDb = 9.0f;
        p.oversampling = os;
        auto e = make (sr, p);
        std::vector<float> l (512), r (512);
        EngineMeters m;
        const auto x = sine (110.0, sr, 1.0, 0.8f);
        const int blocks = (int) (10.0 * sr / 512);
        const auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < 512; ++i)
                l[(size_t) i] = r[(size_t) i] = x[((size_t) b * 512 + (size_t) i) % x.size()];
            float* ch[] = { l.data(), r.data() };
            e->process (ch, 2, 512, m);
        }
        const double seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        std::printf ("benchmark: 10 s of stereo at 48 kHz, %dx, in %.1f ms (%.2f %% of one core)\n", 1 << os, seconds * 1000.0, seconds / 10.0 * 100.0);
    }
}

int main()
{
    testCurve();
    testLatencyAndPassband();
    testCeiling();
    testOversamplingCutsAliasing();
    testSoftnessIsGentler();
    testOutputMatchMixListen();
    testWaveformChunks();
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
