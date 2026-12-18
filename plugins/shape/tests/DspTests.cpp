// Tide Shape — DSP tests and benchmark. Needs no JUCE:
//   c++ -std=c++20 -O2 -I Source tests/DspTests.cpp -o dsp_tests && ./dsp_tests
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dsp/Engine.h"

#include <atomic>
#include <chrono>
#include <complex>
#include <cstdio>
#include <cstdlib>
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

static const char* modeName (PhaseMode m)
{
    return m == PhaseMode::minimum ? "minimum" : (m == PhaseMode::matched ? "matched" : "linear");
}

static double magnitudeDbAt (const std::vector<float>& ir, double freq, double sr)
{
    std::complex<double> acc = 0.0;
    const double w = -2.0 * kPi * freq / sr;
    for (size_t n = 0; n < ir.size(); ++n)
        acc += (double) ir[n] * std::polar (1.0, w * (double) n);
    return 20.0 * std::log10 (std::abs (acc) + 1e-30);
}

static BandParams band (FilterType type, float freq, float gain = 0.0f, float q = 0.71f, int slope = 1)
{
    BandParams b;
    b.on = true;
    b.type = type;
    b.freq = freq;
    b.gainDb = gain;
    b.q = q;
    b.slope = slope;
    return b;
}

/** Mono impulse response of the engine. The latency stays in: a linear-phase response is symmetric
    about it, and a delay doesn't change the magnitude. */
static std::vector<float> impulseResponse (const EngineParams& p, double sr, int length)
{
    Engine e;
    e.prepare (sr);
    e.setParams (p);
    std::vector<float> buf ((size_t) (length + e.getLatencySamples()), 0.0f);
    buf[0] = 1.0f;
    float* ch[] = { buf.data() };
    e.process (ch, 1, (int) buf.size(), nullptr);
    return buf;
}

static double analogDb (const BandParams& b, double hz)
{
    const auto proto = makePrototype (b.type, b.gainDb, b.q, b.slope);
    return 10.0 * std::log10 (std::max (1e-30, proto.magnitudeSquared (hz / b.freq)));
}

// ---------------------------------------------------------------------------
static void testPrototypes()
{
    std::printf ("analog prototypes: corners, gains and slopes\n");
    CHECK (std::abs (analogDb (band (FilterType::bell, 1000, 9.0f, 2.0f), 1000) - 9.0) < 1e-6, "bell gain at fc");
    CHECK (std::abs (analogDb (band (FilterType::lowShelf, 200, -12.0f), 10) + 12.0) < 0.05, "low shelf gain");
    CHECK (std::abs (analogDb (band (FilterType::highShelf, 5000, 6.0f, 0.71f, 4), 20000) - 6.0) < 0.1, "steep high shelf gain");
    for (int s = 0; s < kNumSlopes; ++s)
    {
        // Butterworth: -3 dB at the corner whatever the order; the right roll-off two octaves out.
        const auto lp = band (FilterType::lowPass, 1000, 0, 0.7071f, s);
        CHECK (std::abs (analogDb (lp, 1000) + 3.01) < 0.02, "low-pass %d dB/oct corner: %.2f dB", slopeDbPerOct (s), analogDb (lp, 1000));
        // Butterworth magnitude two octaves out: 1 / (1 + 4^(2n)).
        const double expected = -10.0 * std::log10 (1.0 + std::pow (4.0, slopeDbPerOct (s) / 3.0));
        const double far = analogDb (lp, 4000);
        CHECK (std::abs (far - expected) < 0.01, "low-pass %d dB/oct at 2 octaves: %.2f dB", slopeDbPerOct (s), far);
        const auto hp = band (FilterType::highPass, 1000, 0, 0.7071f, s);
        CHECK (std::abs (analogDb (hp, 250) - expected) < 0.01, "high-pass %d dB/oct slope", slopeDbPerOct (s));
    }
    CHECK (analogDb (band (FilterType::notch, 1000, 0, 4.0f), 1000) < -100.0, "notch depth");
    CHECK (std::abs (analogDb (band (FilterType::bandPass, 1000, 0, 1.0f, 3), 1000)) < 1e-6, "band-pass peak at 0 dB");
    CHECK (std::abs (analogDb (band (FilterType::allPass, 700, 0, 1.0f, 5), 3000)) < 1e-6, "all-pass is flat");
}

static void testDigitalModes()
{
    std::printf ("digital modes follow the analog curve (matched stays close up to Nyquist)\n");
    const double sr = 48000.0;
    const BandParams cases[] = {
        band (FilterType::bell, 1000, 9.0f, 1.0f),
        band (FilterType::bell, 14000, 9.0f, 1.0f),
        band (FilterType::bell, 18000, -12.0f, 2.0f),
        band (FilterType::highShelf, 10000, 6.0f),
        band (FilterType::lowShelf, 120, -9.0f, 0.71f, 3),
        band (FilterType::lowPass, 12000, 0, 0.71f, 1),
        band (FilterType::highPass, 40, 0, 0.71f, 7),
        band (FilterType::bandPass, 2000, 0, 2.0f, 1),
        band (FilterType::highShelf, 16000, -10.0f, 1.0f),
        band (FilterType::notch, 15000, 0, 3.0f),
    };
    for (const auto& b : cases)
    {
        const auto proto = makePrototype (b.type, b.gainDb, b.q, b.slope);
        double worstMatched = 0.0, worstMinimumLow = 0.0;
        for (double f = 20.0; f < 0.45 * sr; f *= 1.03)
        {
            const double analog = analogDb (b, f);
            // Deep in a stop band or a notch, dB differences say little about what you hear.
            if (analog < (b.type == FilterType::notch ? -6.0 : -40.0))
                continue;
            worstMatched = std::max (worstMatched, std::abs (bandResponseDb (proto, b.type, PhaseMode::matched, b.freq, sr, f) - analog));
            if (f < 2500.0)
                worstMinimumLow = std::max (worstMinimumLow, std::abs (bandResponseDb (proto, b.type, PhaseMode::minimum, b.freq, sr, f) - analog));
        }
        CHECK (worstMatched < 1.5, "matched type %d at %.0f Hz deviates %.2f dB from analog", (int) b.type, b.freq, worstMatched);
        if (b.freq < 2500.0)
            CHECK (worstMinimumLow < 0.5, "minimum phase type %d at %.0f Hz deviates %.2f dB below 2.5 kHz", (int) b.type, b.freq, worstMinimumLow);
    }

    // The gain at the band frequency is exact in both IIR modes, even close to Nyquist.
    for (auto mode : { PhaseMode::minimum, PhaseMode::matched })
        for (double fc : { 100.0, 3000.0, 15000.0, 20000.0 })
        {
            const auto b = band (FilterType::bell, (float) fc, 6.0f, 1.5f);
            const auto proto = makePrototype (b.type, b.gainDb, b.q, b.slope);
            const double db = bandResponseDb (proto, b.type, mode, fc, sr, fc);
            CHECK (std::abs (db - 6.0) < 0.05, "%s bell at %.0f Hz: %.3f dB at fc", modeName (mode), fc, db);
        }
}

static void testEngineResponse()
{
    std::printf ("engine response matches the design in every mode and sample rate\n");
    for (double sr : { 44100.0, 48000.0, 96000.0, 192000.0 })
        for (auto mode : { PhaseMode::minimum, PhaseMode::matched, PhaseMode::linear })
        {
            EngineParams p;
            p.phase = mode;
            p.bands[0] = band (FilterType::highPass, 30, 0, 0.71f, 3);
            p.bands[1] = band (FilterType::bell, 250, -6.0f, 1.2f);
            p.bands[2] = band (FilterType::bell, 2500, 4.0f, 0.8f);
            p.bands[3] = band (FilterType::highShelf, 8000, 3.0f);
            p.outputDb = -2.0f;
            const auto ir = impulseResponse (p, sr, (int) (sr * 0.5));
            double worst = 0.0;
            for (double f : { 60.0, 120.0, 250.0, 700.0, 2500.0, 5000.0, 9000.0 })
            {
                double expected = -2.0;
                for (int i = 0; i < 4; ++i)
                {
                    const auto proto = makePrototype (p.bands[(size_t) i].type, p.bands[(size_t) i].gainDb, p.bands[(size_t) i].q, p.bands[(size_t) i].slope);
                    expected += bandResponseDb (proto, p.bands[(size_t) i].type, mode, p.bands[(size_t) i].freq, sr, f);
                }
                worst = std::max (worst, std::abs (magnitudeDbAt (ir, f, sr) - expected));
            }
            CHECK (worst < (mode == PhaseMode::linear ? 0.25 : 0.02), "%s at %.0f Hz: %.3f dB from the design", modeName (mode), sr, worst);
        }
}

static void testFlatWhenOff()
{
    std::printf ("all bands off is bit-transparent (IIR) or a pure delay (linear)\n");
    for (auto mode : { PhaseMode::minimum, PhaseMode::matched, PhaseMode::linear })
    {
        EngineParams p;
        p.phase = mode;
        for (auto& b : p.bands)
            b = band (FilterType::bell, 1000, 12.0f), b.on = false;
        Engine e;
        e.prepare (48000.0);
        e.setParams (p);
        const int lat = e.getLatencySamples();
        std::mt19937 rng (1);
        std::uniform_real_distribution<float> dist (-0.5f, 0.5f);
        std::vector<float> in (20000), out;
        for (auto& v : in) v = dist (rng);
        out = in;
        float* ch[] = { out.data() };
        e.process (ch, 1, (int) out.size(), nullptr);
        double worst = 0.0;
        for (size_t i = (size_t) lat; i < in.size(); ++i)
            worst = std::max (worst, (double) std::abs (out[i] - in[i - (size_t) lat]));
        CHECK (worst < (mode == PhaseMode::linear ? 1e-4 : 0.0) || (mode != PhaseMode::linear && worst == 0.0),
               "%s: off is not transparent (%.2g)", modeName (mode), worst);
    }
}

static void testLinearPhase()
{
    std::printf ("linear phase: symmetric impulse response centred on the reported latency\n");
    for (double sr : { 48000.0, 96000.0 })
    {
        EngineParams p;
        p.phase = PhaseMode::linear;
        p.bands[0] = band (FilterType::bell, 800, 9.0f, 3.0f);
        p.bands[1] = band (FilterType::lowPass, 6000, 0, 0.71f, 5);
        Engine e;
        e.prepare (sr);
        e.setParams (p);
        const int lat = e.getLatencySamples();
        std::vector<float> buf ((size_t) (2 * lat + 10), 0.0f);
        buf[0] = 1.0f;
        float* ch[] = { buf.data() };
        e.process (ch, 1, (int) buf.size(), nullptr);

        int peak = 0;
        for (int i = 0; i < (int) buf.size(); ++i)
            if (std::abs (buf[(size_t) i]) > std::abs (buf[(size_t) peak]))
                peak = i;
        CHECK (peak == lat, "%.0f Hz: peak at %d, latency %d", sr, peak, lat);
        double asym = 0.0;
        for (int k = 1; k < lat - 300; ++k)
            asym = std::max (asym, (double) std::abs (buf[(size_t) (lat + k)] - buf[(size_t) (lat - k)]));
        CHECK (asym < 1e-4, "%.0f Hz: impulse response not symmetric (%.2g)", sr, asym);
    }
}

/** Largest second difference of the output: a click shows up as a spike far above a sine's. */
static double roughness (const std::vector<float>& x, size_t from)
{
    double worst = 0.0;
    for (size_t i = from + 2; i < x.size(); ++i)
        worst = std::max (worst, (double) std::abs (x[i] - 2.0f * x[i - 1] + x[i - 2]));
    return worst;
}

static void testNoZipper()
{
    std::printf ("parameter jumps, type changes and switching bands are click-free\n");
    const double sr = 48000.0;
    const double w = 2.0 * kPi * 220.0 / sr;

    struct Change { const char* name; void (*apply) (EngineParams&); };
    const Change changes[] = {
        { "gain jump", [] (EngineParams& p) { p.bands[0].gainDb = -18.0f; } },
        { "frequency jump", [] (EngineParams& p) { p.bands[0].freq = 4000.0f; } },
        { "Q jump", [] (EngineParams& p) { p.bands[0].q = 12.0f; } },
        { "band off", [] (EngineParams& p) { p.bands[0].on = false; } },
        { "type change", [] (EngineParams& p) { p.bands[0].type = FilterType::lowPass; p.bands[0].freq = 150.0f; } },
        { "slope change", [] (EngineParams& p) { p.bands[1].slope = 7; } },
        { "phase mode", [] (EngineParams& p) { p.phase = PhaseMode::matched; } },
        { "output jump", [] (EngineParams& p) { p.outputDb = 12.0f; } },
    };

    for (const auto& change : changes)
    {
        EngineParams p;
        p.bands[0] = band (FilterType::bell, 220, 12.0f, 1.0f);
        p.bands[1] = band (FilterType::highPass, 40, 0, 0.71f, 1);
        Engine e;
        e.prepare (sr);
        e.setParams (p);

        std::vector<float> out (48000);
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = 0.25f * (float) std::sin (w * (double) i);
        const int half = 24000;
        float* ch[] = { out.data() };
        e.process (ch, 1, half, nullptr);
        const double before = roughness ({ out.begin() + half / 2, out.begin() + half }, 0);
        change.apply (p);
        e.setParams (p);
        float* rest[] = { out.data() + half };
        e.process (rest, 1, (int) out.size() - half, nullptr);
        const double during = roughness (out, (size_t) half - 2);
        // The sine's own second difference scales with its level; allow for the level change.
        double peak = 0.0;
        for (size_t i = (size_t) half; i < out.size(); ++i)
            peak = std::max (peak, (double) std::abs (out[i]));
        const double allowed = std::max (before, peak * w * w) * 1.5 + 1e-4;
        CHECK (during <= allowed, "%s: second difference %.4f > %.4f", change.name, during, allowed);
    }
}

static void testRouting()
{
    std::printf ("mid/side and left/right placement\n");
    const double sr = 48000.0;
    auto run = [&] (EngineParams p, std::vector<float>& l, std::vector<float>& r)
    {
        Engine e;
        e.prepare (sr);
        e.setParams (p);
        float* ch[] = { l.data(), r.data() };
        e.process (ch, 2, (int) l.size(), nullptr);
    };
    std::mt19937 rng (7);
    std::uniform_real_distribution<float> dist (-0.5f, 0.5f);
    std::vector<float> mono (8192);
    for (auto& v : mono) v = dist (rng);

    // A side-only cut on a mono signal changes nothing.
    {
        EngineParams p;
        p.channels = ChannelMode::midSide;
        p.bands[0] = band (FilterType::lowShelf, 300, -15.0f);
        p.bands[0].placement = Placement::second;
        auto l = mono, r = mono;
        run (p, l, r);
        double worst = 0.0;
        for (size_t i = 0; i < l.size(); ++i)
            worst = std::max ({ worst, (double) std::abs (l[i] - mono[i]), (double) std::abs (r[i] - mono[i]) });
        CHECK (worst < 1e-6, "side band touched a mono signal (%.2g)", worst);
    }
    // A left-only band leaves the right channel alone and changes the left.
    {
        EngineParams p;
        p.channels = ChannelMode::leftRight;
        p.bands[0] = band (FilterType::bell, 1000, 10.0f);
        p.bands[0].placement = Placement::first;
        auto l = mono, r = mono;
        run (p, l, r);
        double right = 0.0, left = 0.0;
        for (size_t i = 0; i < l.size(); ++i)
        {
            right = std::max (right, (double) std::abs (r[i] - mono[i]));
            left = std::max (left, (double) std::abs (l[i] - mono[i]));
        }
        CHECK (right == 0.0 && left > 0.05, "left-only band: right changed %.2g, left changed %.2g", right, left);
    }
    // In stereo mode, placement is ignored: both channels get the band.
    {
        EngineParams p;
        p.bands[0] = band (FilterType::bell, 1000, 10.0f);
        p.bands[0].placement = Placement::first;
        auto l = mono, r = mono;
        run (p, l, r);
        double diff = 0.0;
        for (size_t i = 0; i < l.size(); ++i)
            diff = std::max (diff, (double) std::abs (l[i] - r[i]));
        CHECK (diff == 0.0, "stereo mode treated the channels differently");
    }
}

static void testStabilityAndRealtime()
{
    std::printf ("random automation: stable output, no allocation on the audio thread\n");
    for (double sr : { 44100.0, 96000.0 })
    {
        Engine e;
        e.prepare (sr);
        std::mt19937 rng (42);
        std::uniform_real_distribution<float> u (0.0f, 1.0f);
        std::vector<float> l (333), r (333);
        bool finite = true;
        float peak = 0.0f;

        const long before = gAllocations.load();
        for (int block = 0; block < 3000; ++block)
        {
            if (block % 7 == 0)
            {
                EngineParams p;
                p.phase = (PhaseMode) ((block / 500) % 3);
                p.channels = (ChannelMode) ((block / 210) % 3);
                for (auto& b : p.bands)
                {
                    b.on = u (rng) < 0.7f;
                    b.type = (FilterType) (int) (u (rng) * 7.99f);
                    b.freq = 20.0f * std::pow (1000.0f, u (rng));
                    b.gainDb = -24.0f + 48.0f * u (rng);
                    b.q = 0.1f * std::pow (400.0f, u (rng));
                    b.slope = (int) (u (rng) * 7.99f);
                    b.placement = (Placement) (int) (u (rng) * 2.99f);
                }
                p.outputDb = -12.0f + 24.0f * u (rng);
                e.setParams (p);
            }
            for (size_t i = 0; i < l.size(); ++i)
            {
                l[i] = 0.2f * (u (rng) - 0.5f);
                r[i] = 0.2f * (u (rng) - 0.5f);
            }
            float* ch[] = { l.data(), r.data() };
            if (block % 400 == 399)
                e.processBypassed (ch, 2, (int) l.size());
            else
                e.process (ch, 2, (int) l.size(), nullptr);
            for (size_t i = 0; i < l.size(); ++i)
            {
                finite = finite && std::isfinite (l[i]) && std::isfinite (r[i]);
                peak = std::max ({ peak, std::abs (l[i]), std::abs (r[i]) });
            }
        }
        const long allocations = gAllocations.load() - before;

        // Stable filters ring down once the input stops; unstable ones don't.
        float tail = 0.0f;
        for (int block = 0; block < (int) (3.0 * sr / 333.0); ++block)
        {
            std::fill (l.begin(), l.end(), 0.0f);
            std::fill (r.begin(), r.end(), 0.0f);
            float* ch[] = { l.data(), r.data() };
            e.process (ch, 2, (int) l.size(), nullptr);
            tail = 0.0f;
            for (size_t i = 0; i < l.size(); ++i)
                tail = std::max ({ tail, std::abs (l[i]), std::abs (r[i]) });
        }
        CHECK (finite, "%.0f Hz: non-finite output", sr);
        CHECK (tail < 1e-5f, "%.0f Hz: output did not decay (peak %.1f, tail %.2g)", sr, peak, tail);
        CHECK (allocations == 0, "%.0f Hz: %ld allocations on the audio path", sr, allocations);
    }
}

static void testBypassKeepsTime()
{
    std::printf ("bypass in linear phase is delayed by the latency\n");
    EngineParams p;
    p.phase = PhaseMode::linear;
    p.bands[0] = band (FilterType::bell, 1000, 6.0f);
    Engine e;
    e.prepare (48000.0);
    e.setParams (p);
    const int lat = e.getLatencySamples();
    std::vector<float> buf ((size_t) (lat + 100), 0.0f);
    buf[10] = 1.0f;
    float* ch[] = { buf.data() };
    e.processBypassed (ch, 1, (int) buf.size());
    CHECK (buf[(size_t) (lat + 10)] == 1.0f, "bypassed impulse not at the latency");
}

static void benchmark()
{
    std::printf ("benchmark: 8 bands, stereo, 48 kHz\n");
    for (auto mode : { PhaseMode::minimum, PhaseMode::matched, PhaseMode::linear })
    {
        EngineParams p;
        p.phase = mode;
        p.bands[0] = band (FilterType::highPass, 30, 0, 0.71f, 3);
        p.bands[1] = band (FilterType::lowShelf, 100, 3.0f);
        for (int i = 2; i < 6; ++i)
            p.bands[(size_t) i] = band (FilterType::bell, 200.0f * (float) i, -3.0f, 1.5f);
        p.bands[6] = band (FilterType::highShelf, 9000, 2.0f);
        p.bands[7] = band (FilterType::lowPass, 18000, 0, 0.71f, 3);

        Engine e;
        e.prepare (48000.0);
        e.setParams (p);
        std::vector<float> l (512, 0.1f), r (512, -0.1f);
        float* ch[] = { l.data(), r.data() };
        const int blocks = 48000 * 10 / 512;
        const auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < blocks; ++b)
        {
            if (b % 8 == 0) // keep a band moving: the worst case for both paths
            {
                p.bands[3].freq = 600.0f + 400.0f * (float) std::sin (b * 0.01);
                e.setParams (p);
            }
            e.process (ch, 2, 512, nullptr);
        }
        const double secs = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        std::printf ("  %-8s %.2f %% of one core\n", modeName (mode), 100.0 * secs / 10.0);
    }
}

int main()
{
    testPrototypes();
    testDigitalModes();
    testEngineResponse();
    testFlatWhenOff();
    testLinearPhase();
    testNoZipper();
    testRouting();
    testStabilityAndRealtime();
    testBypassKeepsTime();
    benchmark();

    if (failures > 0)
    {
        std::printf ("%d check(s) failed\n", failures);
        return 1;
    }
    std::printf ("all tests passed\n");
    return 0;
}
