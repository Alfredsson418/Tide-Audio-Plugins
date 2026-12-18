// Tide Press — DSP tests and benchmark. Needs no JUCE:
//   c++ -std=c++20 -O2 -I Source -I ../../shared tests/DspTests.cpp -o dsp_tests && ./dsp_tests
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dsp/Engine.h"

#include <atomic>
#include <chrono>
#include <complex>
#include <cstdio>
#include <cstdlib>
#include <new>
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

/** Constant-magnitude test signal without DC (the switched-off sidechain HPF still sits at 10 Hz). */
static float square (int i, float amp, int halfPeriod = 24) { return ((i / halfPeriod) & 1) ? -amp : amp; }

static float magnitudeDbAt (const std::vector<float>& ir, double freq, double sr)
{
    std::complex<double> acc = 0.0;
    const double w = -2.0 * kPi * freq / sr;
    for (size_t n = 0; n < ir.size(); ++n)
        acc += (double) ir[n] * std::polar (1.0, w * (double) n);
    return (float) (20.0 * std::log10 (std::abs (acc) + 1e-30));
}

/** Runs a mono impulse through the engine and returns the impulse response with the latency removed. */
static std::vector<float> impulseResponse (EngineParams p, double sr, int length)
{
    Engine e;
    e.prepare (sr);
    e.setParams (p);
    const int lat = e.getLatencySamples();
    std::vector<float> buf ((size_t) (length + lat), 0.0f);
    buf[0] = 1.0f;
    float* ch[] = { buf.data() };
    EngineMeters m;
    e.process (ch, 1, nullptr, 0, (int) buf.size(), m, nullptr);
    return { buf.begin() + lat, buf.end() };
}

static void testCrossoverIsTransparent()
{
    std::printf ("crossover sums flat when uncompressed (all slope combinations)\n");
    const double sr = 48000.0;
    for (int ls = 0; ls < 3; ++ls)
        for (int hs = 0; hs < 3; ++hs)
        {
            EngineParams p;
            p.thresholdDb = 0.0f; // impulse never exceeds it… but use ratio 1 to be explicit
            p.ratio = 1.0f;
            p.lowEdgeHz = 120.0f;
            p.highEdgeHz = 2500.0f;
            p.lowSlope = ls;
            p.highSlope = hs;
            const auto ir = impulseResponse (p, sr, 1 << 15);
            float worst = 0.0f;
            for (double f = 20.0; f < 20000.0; f *= 1.05)
                worst = std::max (worst, std::abs (magnitudeDbAt (ir, f, sr)));
            CHECK (worst < 0.01f, "slopes %d/%d dB/oct deviate %.4f dB from flat", dbPerOctaveForSlope (ls), dbPerOctaveForSlope (hs), worst);
        }
}

static void testBandIsolation()
{
    std::printf ("only the selected band is affected\n");
    const double sr = 48000.0;
    // Drive a sine through the band and a sine outside it, with a hard compressor on an
    // external sidechain that is always far above threshold.
    for (int slope = 0; slope < 3; ++slope)
    {
        EngineParams p;
        p.external = true;
        p.thresholdDb = -60.0f;
        p.ratio = 20.0f;
        p.kneeDb = 0.0f;
        p.attackMs = 0.1f;
        p.lowEdgeHz = 200.0f;
        p.highEdgeHz = 2000.0f;
        p.lowSlope = p.highSlope = slope;

        auto measure = [&] (double freq) {
            Engine e;
            e.prepare (sr);
            e.setParams (p);
            const int n = (int) sr; // 1 s
            std::vector<float> x ((size_t) n), sc ((size_t) n);
            for (int i = 0; i < n; ++i) sc[(size_t) i] = square (i, 0.5f);
            for (int i = 0; i < n; ++i) x[(size_t) i] = 0.25f * (float) std::sin (2.0 * kPi * freq * i / sr);
            float* ch[] = { x.data() };
            const float* sch[] = { sc.data() };
            EngineMeters m;
            e.process (ch, 1, sch, 1, n, m, nullptr);
            double rms = 0.0;
            for (int i = n / 2; i < n; ++i) rms += (double) x[(size_t) i] * x[(size_t) i];
            return (float) (20.0 * std::log10 (std::sqrt (rms / (n / 2)) / (0.25 / std::sqrt (2.0))));
        };

        const float inBand = measure (632.0);   // geometric centre of the band
        const float below = measure (30.0);
        const float above = measure (15000.0);
        std::printf ("  %2d dB/oct: in band %.1f dB, 30 Hz %.2f dB, 15 kHz %.2f dB\n", dbPerOctaveForSlope (slope), inBand, below, above);
        // Shallow 12 dB/oct edges leak more of the neighbouring bands into the centre of a one-decade band.
        CHECK (inBand < (slope == 0 ? -12.0f : -30.0f), "band not compressed enough (%.1f dB)", inBand);
        CHECK (std::abs (below) < (slope == 0 ? 0.6f : 0.1f), "30 Hz changed by %.2f dB", below);
        CHECK (std::abs (above) < (slope == 0 ? 0.6f : 0.1f), "15 kHz changed by %.2f dB", above);
    }
}

static void testGainComputer()
{
    std::printf ("gain computer curve\n");
    GainComputer gc;
    gc.set (-20.0f, 4.0f, 0.0f);
    CHECK (gc.gainDb (-30.0f) == 0.0f, "below threshold should be 0 dB");
    CHECK (std::abs (gc.gainDb (-8.0f) - (-9.0f)) < 1e-4f, "12 dB over at 4:1 should be -9 dB, got %f", gc.gainDb (-8.0f));
    gc.set (-20.0f, 4.0f, 10.0f);
    CHECK (std::abs (gc.gainDb (-25.0f)) < 1e-6f, "knee lower edge should be 0 dB");
    CHECK (std::abs (gc.gainDb (-15.0f) - (-3.75f)) < 1e-4f, "knee upper edge should meet the line");
    float prev = 1.0f;
    for (float l = -40.0f; l < 0.0f; l += 0.1f)
    {
        const float g = gc.gainDb (l);
        CHECK (g <= prev + 1e-6f, "curve must be monotonic");
        prev = g;
    }
}

static void testSampleRateIndependence()
{
    std::printf ("attack time is sample-rate independent\n");
    // Time for the gain reduction to reach 63% of its final value after a sidechain step.
    auto attackTime = [] (double sr) {
        EngineParams p;
        p.external = true;
        p.thresholdDb = -40.0f;
        p.ratio = 20.0f;
        p.kneeDb = 0.0f;
        p.attackMs = 10.0f;
        p.releaseMs = 1000.0f;
        Engine e;
        e.prepare (sr);
        e.setParams (p);
        const int lat = e.getLatencySamples(); // sidechain is delayed by this much at 0 lookahead
        const int n = (int) (sr * 0.2);
        std::vector<float> x ((size_t) n, 0.0f), sc ((size_t) n);
        for (int i = 0; i < n; ++i) sc[(size_t) i] = square (i, 0.5f, (int) (sr / 2000.0));
        float* ch[] = { x.data() };
        const float* sch[] = { sc.data() };
        // Process sample by sample to watch the meter.
        GainComputer gc;
        gc.set (p.thresholdDb, p.ratio, p.kneeDb);
        const float finalGr = -gc.gainDb (20.0f * std::log10 (0.5f));
        for (int i = 0; i < n; ++i)
        {
            float* c1[] = { ch[0] + i };
            const float* s1[] = { sch[0] + i };
            EngineMeters m;
            e.process (c1, 1, s1, 1, 1, m, nullptr);
            if (m.maxGainReductionDb >= 0.632f * finalGr)
                return (i - lat) / sr * 1000.0;
        }
        return -1.0;
    };
    const double a44 = attackTime (44100.0), a96 = attackTime (96000.0), a192 = attackTime (192000.0);
    std::printf ("  44.1k %.3f ms, 96k %.3f ms, 192k %.3f ms\n", a44, a96, a192);
    // Tolerance covers the square-wave test signal's edge ringing through the SC filters.
    CHECK (std::abs (a44 - 10.0) < 0.25 && std::abs (a96 - 10.0) < 0.25 && std::abs (a192 - 10.0) < 0.25, "attack time drifts with sample rate");
}

/** RMS of x[from, to) in dB. */
static float rmsDb (const std::vector<float>& x, int from, int to)
{
    double acc = 0.0;
    for (int i = from; i < to; ++i) acc += (double) x[(size_t) i] * x[(size_t) i];
    return (float) (10.0 * std::log10 (acc / (to - from) + 1e-30));
}

/** Runs the engine over generated stereo input with internal sidechain; returns latency. */
template <typename Gen>
static int runStereo (EngineParams p, int n, Gen gen, std::vector<float>& l, std::vector<float>& r, double sr = 48000.0)
{
    Engine e;
    e.prepare (sr);
    e.setParams (p);
    l.resize ((size_t) n);
    r.resize ((size_t) n);
    for (int i = 0; i < n; ++i) gen (i, l[(size_t) i], r[(size_t) i]);
    float* ch[] = { l.data(), r.data() };
    EngineMeters m;
    e.process (ch, 2, nullptr, 0, n, m, nullptr);
    return e.getLatencySamples();
}

static void testLookahead()
{
    std::printf ("lookahead reduces gain before the transient arrives\n");
    // Gain change over the first millisecond of a burst, relative to an uncompressed run
    // (the edges' allpass reshapes a square wave, so compare against a reference).
    auto onsetChangeDb = [] (float lookaheadMs) {
        EngineParams p;
        p.thresholdDb = -30.0f;
        p.ratio = 20.0f;
        p.kneeDb = 0.0f;
        p.attackMs = 0.5f;
        p.lookaheadMs = lookaheadMs;
        p.lowEdgeOn = p.highEdgeOn = false; // full band
        const int n = 4000, onset = 1000;
        auto gen = [&] (int i, float& l, float& r) { l = r = i >= onset ? square (i - onset, 0.5f) : 0.0f; };
        std::vector<float> l, r, refL, refR;
        const int lat = runStereo (p, n, gen, l, r);
        EngineParams ref = p;
        ref.ratio = 1.0f;
        runStereo (ref, n, gen, refL, refR);
        const int from = onset + lat, to = from + 48;
        return rmsDb (l, from, to) - rmsDb (refL, from, to);
    };
    const float noLa = onsetChangeDb (0.0f), withLa = onsetChangeDb (5.0f);
    std::printf ("  first 1 ms of the burst: no lookahead %.1f dB, 5 ms lookahead %.1f dB\n", noLa, withLa);
    CHECK (noLa > -12.0f, "without lookahead the attack should still be ramping at the onset");
    CHECK (withLa < -20.0f, "with lookahead the onset should already be (nearly) fully compressed (steady state: -22.8 dB)");
}

static void testListenAndStereo()
{
    std::printf ("stereo link and listen\n");
    EngineParams p;
    p.thresholdDb = -30.0f;
    p.ratio = 20.0f;
    p.kneeDb = 0.0f;
    p.lowEdgeOn = p.highEdgeOn = false;
    const int n = 9600;
    auto gen = [] (int i, float& l, float& r) { l = square (i, 0.5f); r = square (i, 0.001f); }; // loud left, quiet right
    std::vector<float> l, r, refL, refR;
    EngineParams ref = p;
    ref.ratio = 1.0f;
    runStereo (ref, n, gen, refL, refR);

    p.link = 0.0f;
    runStereo (p, n, gen, l, r);
    const float unlinkedL = rmsDb (l, n / 2, n) - rmsDb (refL, n / 2, n);
    const float unlinkedR = rmsDb (r, n / 2, n) - rmsDb (refR, n / 2, n);
    p.link = 1.0f;
    runStereo (p, n, gen, l, r);
    const float linkedR = rmsDb (r, n / 2, n) - rmsDb (refR, n / 2, n);
    std::printf ("  unlinked: L %.1f dB, R %.2f dB; linked: R %.1f dB\n", unlinkedL, unlinkedR, linkedR);
    CHECK (unlinkedL < -20.0f, "loud channel should be compressed");
    CHECK (std::abs (unlinkedR) < 0.01f, "unlinked: quiet channel should be untouched");
    CHECK (std::abs (linkedR - unlinkedL) < 0.5f, "linked: quiet channel should get the loud channel's reduction");

    p.listen = true;
    p.scLpfOn = true;
    p.scLpfHz = 100.0f; // a 1 kHz square through a 100 Hz, 24 dB/oct LPF is mostly removed
    runStereo (p, n, gen, l, r);
    const float listenDb = rmsDb (l, n / 2, n) - rmsDb (refL, n / 2, n);
    std::printf ("  listen through 100 Hz LPF: %.1f dB\n", listenDb);
    CHECK (listenDb < -30.0f && listenDb > -120.0f, "listen should output the filtered sidechain");
}

static void testNoAllocationsAndCpu()
{
    std::printf ("no allocations on the audio path; CPU cost\n");
    const double sr = 48000.0;
    EngineParams p;
    p.external = true;
    p.lowSlope = p.highSlope = 2; // worst case: LR8 both edges
    p.scHpfOn = p.scLpfOn = true;
    p.rms = true;
    p.lookaheadMs = 5.0f;

    struct Sink : AnalyzerSink
    {
        float acc = 0.0f;
        void pushAnalysis (const float* o, const float* s, int n) noexcept override { for (int i = 0; i < n; ++i) acc += o[i] + s[i]; }
    } sink;

    Engine e;
    e.prepare (sr);
    const int block = 256, seconds = 60;
    std::vector<float> l (block), r (block), sl (block), sr2 (block);
    uint32_t seed = 1;
    auto noise = [&] { seed = seed * 1664525u + 1013904223u; return (float) (int32_t) seed * 4.6566e-10f * 0.3f; };

    const long before = gAllocations.load();
    const auto t0 = std::chrono::steady_clock::now();
    const int blocks = (int) (seconds * sr / block);
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < block; ++i) { l[(size_t) i] = noise(); r[(size_t) i] = noise(); sl[(size_t) i] = noise(); sr2[(size_t) i] = noise(); }
        p.lowEdgeHz = 100.0f + 50.0f * (float) std::sin (b * 0.01); // keep automation moving
        e.setParams (p);
        float* ch[] = { l.data(), r.data() };
        const float* sch[] = { sl.data(), sr2.data() };
        EngineMeters m;
        e.process (ch, 2, sch, 2, block, m, &sink);
    }
    const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    const long allocs = gAllocations.load() - before;
    std::printf ("  %d s of stereo audio in %.3f s → %.2f%% of one core (allocations: %ld)\n", seconds, secs, 100.0 * secs / seconds, allocs);
    CHECK (allocs == 0, "process() allocated %ld times", allocs);
    CHECK (std::isfinite (sink.acc), "output went non-finite");
}

int main()
{
    testCrossoverIsTransparent();
    testBandIsolation();
    testGainComputer();
    testSampleRateIndependence();
    testLookahead();
    testListenAndStereo();
    testNoAllocationsAndCpu();
    std::printf (failures == 0 ? "\nAll DSP tests passed.\n" : "\n%d check(s) failed.\n", failures);
    return failures == 0 ? 0 : 1;
}
