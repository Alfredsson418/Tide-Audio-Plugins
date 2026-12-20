// Tide Waver — DSP tests and benchmark. Needs no JUCE:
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
#include <string_view>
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

/** A sine of `hz` on both channels. */
static Stereo tone (double hz, int n, double sr = 48000.0, float amp = 0.5f)
{
    Stereo s { std::vector<float> ((size_t) n), std::vector<float> ((size_t) n) };
    for (int i = 0; i < n; ++i)
        s.l[(size_t) i] = s.r[(size_t) i] = amp * (float) std::sin (2.0 * kPi * hz * i / sr);
    return s;
}

/** Runs input through a fresh engine in blocks; `transport` (optional) gets the block's start sample. */
static Stereo run (const EngineParams& p, Stereo in, double sr = 48000.0, int block = 256,
                   const std::function<Transport (int)>& transport = {})
{
    Engine e;
    e.prepare (sr);
    e.setParams (p);
    const int n = (int) in.l.size();
    for (int start = 0; start < n; start += block)
    {
        const int len = std::min (block, n - start);
        if (transport)
            e.setTransport (transport (start));
        float* ch[] = { in.l.data() + start, in.r.data() + start };
        EngineMeters m;
        e.process (ch, 2, len, m);
    }
    return in;
}

/** Linear RMS envelope, one value per millisecond, each over `windowMs`. Use a whole number of
    the tone's cycles, or the envelope swings with the waveform itself. */
static std::vector<float> envelope (const std::vector<float>& x, double sr, double windowMs = 1.0)
{
    const int hop = (int) (sr * 0.001), win = (int) std::lround (sr * 0.001 * windowMs);
    std::vector<float> env;
    // Centred on each millisecond (the start falls back to the first full window), so troughs
    // land at the same time whatever the window length.
    for (int centre = 0; centre + (win - win / 2) <= (int) x.size(); centre += hop)
    {
        const int start = std::max (0, centre - win / 2);
        double acc = 0.0;
        for (int i = 0; i < win; ++i) acc += (double) x[(size_t) (start + i)] * x[(size_t) (start + i)];
        env.push_back ((float) std::sqrt (acc / win));
    }
    return env;
}

static float magnitudeDbAt (const std::vector<float>& ir, double freq, double sr)
{
    std::complex<double> acc = 0.0;
    const double w = -2.0 * kPi * freq / sr;
    for (size_t n = 0; n < ir.size(); ++n)
        acc += (double) ir[n] * std::polar (1.0, w * (double) n);
    return (float) (20.0 * std::log10 (std::abs (acc) + 1e-30));
}

static EngineParams freeSine (float hz = 4.0f, float depthAmount = 1.0f)
{
    EngineParams p;
    p.sync = false;
    p.rateHz = hz;
    p.depth = depthAmount;
    return p;
}

/** Index (ms) of the quietest point of env in [from, to). */
static int trough (const std::vector<float>& env, int from, int to)
{
    int best = from;
    for (int i = from; i < to; ++i)
        if (env[(size_t) i] < env[(size_t) best]) best = i;
    return best;
}

static void testTransparentAtZeroDepth()
{
    std::printf ("depth 0 is an allpass: flat magnitude in every mode, band and split\n");
    const double sr = 48000.0;
    for (int mode = 0; mode < 3; ++mode)
    {
        auto p = freeSine (4.0f, 0.0f);
        p.mode = (Mode) mode;
        p.lowEdgeOn = p.highEdgeOn = true;
        p.lowEdgeHz = 150.0f;
        p.highEdgeHz = 6000.0f;
        p.splitHz = 900.0f;
        Stereo in { std::vector<float> (1 << 15, 0.0f), std::vector<float> (1 << 15, 0.0f) };
        in.l[0] = in.r[0] = 1.0f;
        const auto out = run (p, in, sr);
        float worst = 0.0f;
        for (double f = 20.0; f < 20000.0; f *= 1.05)
            worst = std::max ({ worst, std::abs (magnitudeDbAt (out.l, f, sr)), std::abs (magnitudeDbAt (out.r, f, sr)) });
        CHECK (worst < 0.01f, "mode %d deviates %.4f dB from flat at depth 0", mode, worst);
    }
}

static void testTremoloDepthAndRate()
{
    std::printf ("tremolo swings by the depth, at the rate, sample-rate independent\n");
    for (double sr : { 44100.0, 96000.0, 192000.0 })
    {
        const auto out = run (freeSine (5.0f, 0.5f), tone (1000.0, (int) (sr * 1.0), sr), sr);
        const auto env = envelope (out.l, sr);
        float lo = 1.0f, hi = 0.0f;
        for (size_t i = 200; i < env.size(); ++i) lo = std::min (lo, env[i]), hi = std::max (hi, env[i]);
        // Period: distance between successive troughs (5 Hz: 200 ms).
        const int t1 = trough (env, 200, 400), t2 = trough (env, t1 + 100, t1 + 300);
        const float swingDb = 20.0f * std::log10 (hi / lo);
        std::printf ("  %.0f Hz: swing %.2f dB (expected 6.02), period %d ms\n", sr, swingDb, t2 - t1);
        CHECK (std::abs (swingDb - 6.02f) < 0.3f, "depth 50 %% should swing between full and half level");
        CHECK (std::abs (t2 - t1 - 200) <= 1, "5 Hz should repeat every 200 ms at %.0f Hz", sr);
    }
}

static void testTempoLock()
{
    std::printf ("synced, the cycle follows the song position\n");
    const double sr = 48000.0;
    EngineParams p;
    p.sync = true;
    p.note = 8; // 1/4: one cycle per beat, 500 ms at 120 bpm
    p.depth = 1.0f;
    CHECK (Engine::cycleBeats (p) == 1.0f, "note 8 should be a quarter note");

    // The sine's trough is three quarters into the cycle. Start the song at beat 10.0 or 10.5.
    auto troughAfterStart = [&] (double startPpq, float phase) {
        auto q = p;
        q.phase = phase;
        const auto out = run (q, tone (1000.0, (int) sr, sr), sr, 256, [&] (int sample) {
            return Transport { true, startPpq + sample / sr * 2.0, 120.0f };
        });
        const auto env = envelope (out.l, sr);
        return trough (env, 20, 520);
    };
    const int a = troughAfterStart (10.0, 0.0f), b = troughAfterStart (10.5, 0.0f), c = troughAfterStart (10.0, 0.25f);
    std::printf ("  trough after the start: at beat 10.0 %d ms, at 10.5 %d ms, with 90° phase %d ms\n", a, b, c);
    CHECK (std::abs (a - 375) <= 2, "from a downbeat the trough should be 0.75 beats (375 ms) in");
    CHECK (std::abs (b - 125) <= 2, "from half a beat in, the trough should be 0.25 beats (125 ms) in");
    CHECK (std::abs (c - 250) <= 2, "a quarter-cycle phase offset should move the trough a quarter beat earlier");
}

static void testStereoAndPan()
{
    std::printf ("stereo offset moves the right channel; pan keeps the power\n");
    const double sr = 48000.0;
    auto p = freeSine (4.0f, 1.0f);
    p.stereo = 0.5f;
    const auto out = run (p, tone (1000.0, (int) sr, sr), sr);
    const auto l = envelope (out.l, sr), r = envelope (out.r, sr);
    const int tl = trough (l, 200, 450), tr = trough (r, 200, 450);
    std::printf ("  180°: left trough at %d ms, right at %d ms (a 4 Hz cycle is 250 ms)\n", tl, tr);
    CHECK (std::abs (std::abs (tl - tr) - 125) <= 2, "half a cycle apart should be 125 ms apart");

    float worst = 0.0f;
    for (double ph = 0.0; ph < 1.0; ph += 0.01)
    {
        const auto gl = Engine::gains (Mode::pan, Shape::sine, ph, 0.0f, 0.01f, 1.0f, 0);
        const auto gr = Engine::gains (Mode::pan, Shape::sine, ph, 0.0f, 0.01f, 1.0f, 1);
        worst = std::max (worst, std::abs (gl[0] * gl[0] + gr[0] * gr[0] - 2.0f));
    }
    const auto centre = Engine::gains (Mode::pan, Shape::sine, 0.3, 0.0f, 0.01f, 0.0f, 0);
    CHECK (worst < 1.0e-5f, "pan should keep left² + right² at 2 (off by %g)", worst);
    CHECK (std::abs (centre[0] - 1.0f) < 1.0e-6f, "pan at depth 0 should leave the gain at 1");

    // Pan ignores the stereo offset: the editor greys the knob out, so it must not change the sound.
    auto pan = freeSine (4.0f, 1.0f);
    pan.mode = Mode::pan;
    const auto plain = run (pan, tone (1000.0, (int) sr / 2, sr), sr);
    pan.stereo = 0.5f;
    const auto offset = run (pan, tone (1000.0, (int) sr / 2, sr), sr);
    float diff = 0.0f;
    for (size_t i = 0; i < plain.l.size(); ++i)
        diff = std::max ({ diff, std::abs (plain.l[i] - offset.l[i]), std::abs (plain.r[i] - offset.r[i]) });
    CHECK (diff < 1.0e-6f, "pan should ignore the stereo offset (output differs by %g)", diff);
}

static void testHarmonicAndBand()
{
    std::printf ("harmonic mode swings lows against highs; the band limits what moves\n");
    const double sr = 48000.0;
    const int n = (int) sr;
    auto swingDb = [&] (const EngineParams& p, double hz, double windowMs) {
        const auto env = envelope (run (p, tone (hz, n, sr), sr).l, sr, windowMs);
        float lo = 1.0f, hi = 0.0f;
        for (size_t i = 200; i < env.size(); ++i) lo = std::min (lo, env[i]), hi = std::max (hi, env[i]);
        return 20.0f * std::log10 (hi / std::max (lo, 1.0e-6f));
    };

    auto h = freeSine (4.0f, 1.0f);
    h.mode = Mode::harmonic;
    h.splitHz = 800.0f;
    const auto lowEnv = envelope (run (h, tone (100.0, n, sr), sr).l, sr, 10.0); // one 100 Hz cycle
    const auto highEnv = envelope (run (h, tone (6400.0, n, sr), sr).l, sr);
    const int tLow = trough (lowEnv, 200, 450), tHigh = trough (highEnv, 200, 450);
    std::printf ("  harmonic: 100 Hz trough at %d ms, 6.4 kHz at %d ms\n", tLow, tHigh);
    CHECK (std::abs (std::abs (tLow - tHigh) - 125) <= 3, "lows and highs should dip half a cycle apart");

    auto b = freeSine (4.0f, 1.0f);
    b.lowEdgeOn = true;
    b.lowEdgeHz = 1000.0f;
    const float outside = swingDb (b, 80.0, 25.0), inside = swingDb (b, 8000.0, 1.0); // 2 and 8 cycles
    std::printf ("  band from 1 kHz up: 80 Hz swings %.2f dB, 8 kHz %.1f dB\n", outside, inside);
    CHECK (outside < 0.2f, "a tone below the band should hardly move");
    CHECK (inside > 30.0f, "a tone in the band should be chopped at full depth");
}

static void testShapes()
{
    std::printf ("shapes stay in range, and the square's edges are never shorter than 2 ms\n");
    for (int s = 0; s < 5; ++s)
        for (float smooth : { 0.0f, 0.5f, 1.0f })
        {
            float lo = 2.0f, hi = -2.0f;
            for (double ph = -1.0; ph < 2.0; ph += 0.0005)
            {
                const float v = Engine::wave ((Shape) s, ph, smooth, 0.008f);
                lo = std::min (lo, v);
                hi = std::max (hi, v);
            }
            CHECK (lo >= -1.0001f && hi <= 1.0001f && hi - lo > 1.9f, "shape %d smooth %.1f spans [%.3f, %.3f]", s, smooth, lo, hi);
        }

    // A square at 20 Hz has a 50 ms cycle: a 2 ms edge is 0.04 of it. The steepest step between
    // samples at 48 kHz must be no bigger than a 2 ms raised cosine allows (pi/2 per edge length).
    const double sr = 48000.0, hz = 20.0;
    const float minEdge = (float) (Engine::kMinEdgeMs * 0.001 * hz);
    float steepest = 0.0f, last = Engine::wave (Shape::square, 0.0, 0.0f, minEdge);
    for (int i = 1; i < (int) sr; ++i)
    {
        const float v = Engine::wave (Shape::square, i * hz / sr, 0.0f, minEdge);
        steepest = std::max (steepest, std::abs (v - last));
        last = v;
    }
    const float allowed = (float) (kPi / (Engine::kMinEdgeMs * 0.001 * sr)) * 1.01f; // full swing of 2 over 96 samples
    std::printf ("  square at 20 Hz: steepest step %.4f per sample (2 ms edge allows %.4f)\n", steepest, allowed);
    CHECK (steepest <= allowed, "the square's edges are shorter than 2 ms");
}

static void testNoClicks()
{
    std::printf ("parameter jumps and playhead moves crossfade or glide instead of clicking\n");
    // As in Tide Echo: a click is a step, which shows as a large second difference. A 110 Hz
    // sine at 0.4 has at most 8e-5; the LFO's own gentle sweep stays far below 1e-3.
    const double sr = 48000.0;
    const int block = 128, n = (int) (sr * 1.0), jump = (int) (sr * 0.5) / block * block;
    constexpr float kLimit = 1.0e-3f;
    auto sine = [&] (int i) {
        const double fadeIn = std::min (1.0, i / (0.05 * sr));
        return 0.4f * (float) (std::sin (2.0 * kPi * 110.0 * i / sr) * fadeIn * fadeIn * (3.0 - 2.0 * fadeIn));
    };

    struct Change { const char* name; void (*apply) (EngineParams&, double& ppqOffset); };
    const Change changes[] {
        { "depth", [] (EngineParams& p, double&) { p.depth = 1.0f; } },
        { "shape", [] (EngineParams& p, double&) { p.shape = Shape::square; } },
        { "mode", [] (EngineParams& p, double&) { p.mode = Mode::pan; } },
        { "harmonic", [] (EngineParams& p, double&) { p.mode = Mode::harmonic; } },
        { "phase", [] (EngineParams& p, double&) { p.phase = 0.5f; } },
        { "stereo", [] (EngineParams& p, double&) { p.stereo = 0.5f; } },
        { "note", [] (EngineParams& p, double&) { p.note = 2; } },
        { "sync off", [] (EngineParams& p, double&) { p.sync = false; p.rateHz = 9.0f; } },
        { "band", [] (EngineParams& p, double&) { p.lowEdgeOn = true; p.lowEdgeHz = 2000.0f; } },
        { "playhead", [] (EngineParams&, double& ppq) { ppq += 0.37; } },
    };
    for (const auto& change : changes)
    {
        EngineParams p;
        p.depth = 0.5f;
        p.note = 8;
        double ppqOffset = 0.0;
        Engine e;
        e.prepare (sr);
        std::vector<float> l ((size_t) block), r ((size_t) block);
        float y1 = 0.0f, y2 = 0.0f, worst = 0.0f;
        for (int start = 0; start < n; start += block)
        {
            if (start == jump)
                change.apply (p, ppqOffset);
            e.setParams (p);
            e.setTransport ({ true, start / sr * 2.0 + ppqOffset, 120.0f });
            for (int i = 0; i < block; ++i) l[(size_t) i] = r[(size_t) i] = sine (start + i);
            float* ch[] = { l.data(), r.data() };
            EngineMeters m;
            e.process (ch, 2, block, m);
            for (int i = 0; i < block; ++i)
            {
                const float y = l[(size_t) i] + r[(size_t) i];
                if (start + i > (int) (0.1 * sr))
                    worst = std::max (worst, std::abs (y - 2.0f * y1 + y2));
                y2 = y1;
                y1 = y;
            }
        }
        std::printf ("  %-9s second difference %.5f\n", change.name, worst);
        CHECK (worst < kLimit, "%s: a jump clicks (second difference %.5f)", change.name, worst);
    }
}

static void testNoAllocationsAndCpu()
{
    std::printf ("no allocations on the audio path; CPU cost\n");
    const double sr = 48000.0;
    EngineParams p;
    p.mode = Mode::harmonic;
    p.shape = Shape::square;
    p.depth = 0.8f;
    p.stereo = 0.25f;
    p.lowEdgeOn = p.highEdgeOn = true;

    Engine e;
    e.prepare (sr);
    const int block = 256, seconds = 60;
    std::vector<float> l (block), r (block);
    uint32_t seed = 1;
    auto noise = [&] { seed = seed * 1664525u + 1013904223u; return (float) (int32_t) seed * 4.6566e-10f * 0.3f; };

    const long before = gAllocations.load();
    float acc = 0.0f;
    const auto t0 = std::chrono::steady_clock::now();
    const int blocks = (int) (seconds * sr / block);
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < block; ++i) { l[(size_t) i] = noise(); r[(size_t) i] = noise(); }
        p.splitHz = 800.0f + 400.0f * (float) std::sin (b * 0.01); // keep automation moving
        e.setParams (p);
        e.setTransport ({ true, b * block / sr * 2.0, 120.0f });
        float* ch[] = { l.data(), r.data() };
        EngineMeters m;
        e.process (ch, 2, block, m);
        acc += l[0] + r[block - 1];
    }
    const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    const long allocs = gAllocations.load() - before;
    std::printf ("  %d s of stereo audio in %.3f s → %.2f%% of one core (allocations: %ld)\n", seconds, secs, 100.0 * secs / seconds, allocs);
    CHECK (allocs == 0, "process() allocated %ld times", allocs);
    CHECK (std::isfinite (acc), "output went non-finite");
}

int main()
{
    testTransparentAtZeroDepth();
    testTremoloDepthAndRate();
    testTempoLock();
    testStereoAndPan();
    testHarmonicAndBand();
    testShapes();
    testNoClicks();
    testNoAllocationsAndCpu();
    std::printf (failures == 0 ? "\nAll DSP tests passed.\n" : "\n%d check(s) failed.\n", failures);
    return failures == 0 ? 0 : 1;
}
