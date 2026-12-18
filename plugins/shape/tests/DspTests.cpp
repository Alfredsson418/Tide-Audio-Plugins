// Tide Shape — DSP tests and benchmark. Needs no JUCE:
//   c++ -std=c++20 -O2 -I Source -I ../../shared tests/DspTests.cpp -o dsp_tests && ./dsp_tests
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

    struct Change { const char* name; void (*apply) (EngineParams&); void (*setup) (EngineParams&) = nullptr; };
    auto dynamicBell = [] (EngineParams& p) { p.bands[0].dynamic = true; p.bands[0].thresholdDb = -40.0f; p.bands[0].rangeDb = -12.0f; p.bands[0].attackMs = 5.0f; };
    const Change changes[] = {
        { "gain jump", [] (EngineParams& p) { p.bands[0].gainDb = -18.0f; } },
        { "frequency jump", [] (EngineParams& p) { p.bands[0].freq = 4000.0f; } },
        { "Q jump", [] (EngineParams& p) { p.bands[0].q = 12.0f; } },
        { "band off", [] (EngineParams& p) { p.bands[0].on = false; } },
        { "type change", [] (EngineParams& p) { p.bands[0].type = FilterType::lowPass; p.bands[0].freq = 150.0f; } },
        { "slope change", [] (EngineParams& p) { p.bands[1].slope = 7; } },
        { "phase mode", [] (EngineParams& p) { p.phase = PhaseMode::matched; } },
        { "output jump", [] (EngineParams& p) { p.outputDb = 12.0f; } },
        { "dynamics on", [] (EngineParams& p) { p.bands[0].dynamic = true; p.bands[0].thresholdDb = -40.0f; p.bands[0].rangeDb = -12.0f; p.bands[0].attackMs = 5.0f; } },
        { "dynamics off", [] (EngineParams& p) { p.bands[0].dynamic = false; }, dynamicBell },
        { "range flips to a boost", [] (EngineParams& p) { p.bands[0].rangeDb = 12.0f; }, dynamicBell },
        { "threshold jump", [] (EngineParams& p) { p.bands[0].thresholdDb = 0.0f; }, dynamicBell },
        { "key to an empty side chain", [] (EngineParams& p) { p.bands[0].external = true; }, dynamicBell },
    };

    for (const auto& change : changes)
    {
        EngineParams p;
        p.bands[0] = band (FilterType::bell, 220, 12.0f, 1.0f);
        p.bands[1] = band (FilterType::highPass, 40, 0, 0.71f, 1);
        if (change.setup != nullptr)
            change.setup (p);
        Engine e;
        e.prepare (sr);
        e.setParams (p);

        std::vector<float> out (48000), side (48000, 0.0f);
        const float* sc[] = { side.data() };
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = 0.25f * (float) std::sin (w * (double) i);
        const int half = 24000;
        float* ch[] = { out.data() };
        e.process (ch, 1, half, nullptr, sc, 1);
        const double before = roughness ({ out.begin() + half / 2, out.begin() + half }, 0);
        change.apply (p);
        e.setParams (p);
        float* rest[] = { out.data() + half };
        const float* scRest[] = { side.data() + half };
        e.process (rest, 1, (int) out.size() - half, nullptr, scRest, 1);
        const double during = roughness (out, (size_t) half - 2);
        // The sine's own second difference scales with its level; allow for the level change.
        double peak = 0.0;
        for (size_t i = (size_t) half; i < out.size(); ++i)
            peak = std::max (peak, (double) std::abs (out[i]));
        const double allowed = std::max (before, peak * w * w) * 1.5 + 1e-4;
        CHECK (during <= allowed, "%s: second difference %.4f > %.4f", change.name, during, allowed);
    }
}

/** The level change, in dB, of a sine through the engine, measured over the last half of a second
    of audio. `extra` adds tones to the input, `key` puts tones on the side chain. */
static double dynamicOutputDb (const EngineParams& p, double sr, double hz, float amp, const std::vector<std::pair<double, float>>& extra = {},
                               const std::vector<std::pair<double, float>>& key = {})
{
    Engine e;
    e.prepare (sr);
    e.setParams (p);
    const int n = (int) sr;
    std::vector<float> x ((size_t) n), sc ((size_t) n, 0.0f);
    for (int i = 0; i < n; ++i)
    {
        x[(size_t) i] = amp * (float) std::sin (2.0 * kPi * hz * i / sr);
        for (auto [f, a] : extra)
            x[(size_t) i] += a * (float) std::sin (2.0 * kPi * f * i / sr);
        for (auto [f, a] : key)
            sc[(size_t) i] += a * (float) std::sin (2.0 * kPi * f * i / sr);
    }
    for (int done = 0; done < n; done += 256)
    {
        float* c[] = { x.data() + done };
        const float* s[] = { sc.data() + done };
        e.process (c, 1, std::min (256, n - done), nullptr, s, 1);
    }
    // The tone's own level: correlate with it, so the other tones don't count.
    std::complex<double> acc = 0.0;
    const int from = n / 2;
    for (int i = from; i < n; ++i)
        acc += (double) x[(size_t) i] * std::polar (1.0, -2.0 * kPi * hz * i / sr);
    return 20.0 * std::log10 (2.0 * std::abs (acc) / (n - from) / amp);
}

static void testDynamicBands()
{
    std::printf ("dynamic bands follow the level in their band\n");
    const double sr = 48000.0;
    EngineParams p;
    p.bands[0] = band (FilterType::bell, 1000, 0.0f, 1.0f);
    auto& b = p.bands[0];
    b.dynamic = true;
    b.thresholdDb = -30.0f;
    b.rangeDb = -12.0f;
    b.ratio = 20.0f;

    const double quiet = dynamicOutputDb (p, sr, 1000, 0.01f); // -43 dB RMS, under the threshold
    const double mid = dynamicOutputDb (p, sr, 1000, 0.05f);   // -29 dB RMS, just over it, inside the knee
    const double loud = dynamicOutputDb (p, sr, 1000, 0.5f);   // far over it: the full range
    std::printf ("  cut: quiet %.2f dB, a little over %.2f dB, loud %.2f dB\n", quiet, mid, loud);
    CHECK (std::abs (quiet) < 0.05, "a quiet band should stay at its static gain");
    CHECK (mid < -0.2 && mid > -6.0, "a little over the threshold should cut a little");
    CHECK (std::abs (loud + 12.0) < 0.3, "a loud band should be cut by the full range");

    const double offBand = dynamicOutputDb (p, sr, 1000, 0.01f, { { 80.0, 0.5f } });
    std::printf ("  quiet 1 kHz under a loud 80 Hz: %.2f dB\n", offBand);
    // The key's band pass falls at 12 dB/oct, so a tone this loud 3.6 octaves away still reaches
    // the threshold, just: it may move the band a little, not much.
    CHECK (offBand > -1.0, "energy outside the band should hardly move it");

    b.rangeDb = 6.0f;
    const double boost = dynamicOutputDb (p, sr, 1000, 0.5f);
    std::printf ("  boost: loud %.2f dB\n", boost);
    CHECK (std::abs (boost - 6.0) < 0.3, "a positive range should boost a loud band");

    b.gainDb = -6.0f;
    b.rangeDb = -6.0f;
    const double both = dynamicOutputDb (p, sr, 1000, 0.5f);
    std::printf ("  -6 dB bell with a -6 dB range, loud: %.2f dB\n", both);
    CHECK (std::abs (both + 12.0) < 0.3, "the move should add to the static gain");
    b.gainDb = 0.0f;
    b.rangeDb = -12.0f;

    EngineParams sh;
    sh.bands[0] = band (FilterType::lowShelf, 200, 0.0f);
    sh.bands[0].dynamic = true;
    sh.bands[0].thresholdDb = -30.0f;
    sh.bands[0].rangeDb = -12.0f;
    sh.bands[0].ratio = 20.0f;
    const double lowTriggered = dynamicOutputDb (sh, sr, 50, 0.01f, { { 60.0, 0.5f } });
    const double highIgnored = dynamicOutputDb (sh, sr, 50, 0.01f, { { 5000.0, 0.5f } });
    std::printf ("  low shelf: 50 Hz under a loud 60 Hz %.2f dB, under a loud 5 kHz %.2f dB\n", lowTriggered, highIgnored);
    CHECK (lowTriggered < -10.0, "a loud low end should cut a dynamic low shelf");
    CHECK (std::abs (highIgnored) < 0.3, "highs should not move a low shelf");

    b.external = true;
    const double silentKey = dynamicOutputDb (p, sr, 1000, 0.5f);
    const double loudKey = dynamicOutputDb (p, sr, 1000, 0.01f, {}, { { 1000.0, 0.5f } });
    std::printf ("  side chain: loud input, silent key %.2f dB; quiet input, loud key %.2f dB\n", silentKey, loudKey);
    CHECK (std::abs (silentKey) < 0.05, "with the side chain as key, the input's level should not matter");
    CHECK (std::abs (loudKey + 12.0) < 0.3, "a loud key should cut the band");
    b.external = false;

    p.phase = PhaseMode::linear;
    const double linear = dynamicOutputDb (p, sr, 1000, 0.5f);
    std::printf ("  linear phase, loud: %.2f dB\n", linear);
    CHECK (std::abs (linear) < 0.1, "linear phase should keep the band static");
}

static void testDynamicTimes()
{
    std::printf ("dynamic attack is sample-rate independent\n");
    auto attackMs = [] (double sr)
    {
        EngineParams p;
        p.bands[0] = band (FilterType::bell, 1000, 0.0f, 1.0f);
        p.bands[0].dynamic = true;
        p.bands[0].thresholdDb = -60.0f;
        p.bands[0].rangeDb = -12.0f;
        p.bands[0].ratio = 100.0f;
        p.bands[0].attackMs = 20.0f;
        Engine e;
        e.prepare (sr);
        e.setParams (p);
        const int block = (int) (sr * 0.0005); // half a millisecond
        std::vector<float> x ((size_t) block);
        for (int done = 0; done < (int) sr; done += block)
        {
            for (int i = 0; i < block; ++i)
                x[(size_t) i] = 0.5f * (float) std::sin (2.0 * kPi * 1000.0 * (done + i) / sr);
            float* ch[] = { x.data() };
            e.process (ch, 1, block, nullptr);
            if (e.getDynamicGainDb()[0] <= -12.0f * 0.632f)
                return (done + block) * 1000.0 / sr;
        }
        return -1.0;
    };
    const double a44 = attackMs (44100.0), a96 = attackMs (96000.0), a192 = attackMs (192000.0);
    std::printf ("  44.1k %.2f ms, 96k %.2f ms, 192k %.2f ms\n", a44, a96, a192);
    CHECK (a44 > 2.0 && a44 < 30.0, "attack should take no more than about 20 ms");
    CHECK (std::abs (a96 - a44) < 1.0 && std::abs (a192 - a44) < 1.0, "attack time drifts with the sample rate");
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
                    b.dynamic = u (rng) < 0.5f;
                    b.external = u (rng) < 0.3f;
                    b.thresholdDb = -60.0f + 60.0f * u (rng);
                    b.rangeDb = -24.0f + 48.0f * u (rng);
                    b.ratio = 1.0f + 19.0f * u (rng);
                    b.attackMs = 0.5f + 100.0f * u (rng);
                    b.releaseMs = 5.0f + 1000.0f * u (rng);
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
            const float* sc[] = { r.data(), l.data() }; // a key that differs from the input
            if (block % 400 == 399)
                e.processBypassed (ch, 2, (int) l.size());
            else
                e.process (ch, 2, (int) l.size(), nullptr, sc, block % 3 == 0 ? 1 : 2);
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
    for (int run = 0; run < 4; ++run)
    {
        const auto mode = run == 3 ? PhaseMode::minimum : (PhaseMode) run;
        EngineParams p;
        p.phase = mode;
        p.bands[0] = band (FilterType::highPass, 30, 0, 0.71f, 3);
        p.bands[1] = band (FilterType::lowShelf, 100, 3.0f);
        for (int i = 2; i < 6; ++i)
            p.bands[(size_t) i] = band (FilterType::bell, 200.0f * (float) i, -3.0f, 1.5f);
        p.bands[6] = band (FilterType::highShelf, 9000, 2.0f);
        p.bands[7] = band (FilterType::lowPass, 18000, 0, 0.71f, 3);
        if (run == 3) // dynamic bells and shelves, moving all the time
            for (int i = 1; i < 7; ++i)
            {
                p.bands[(size_t) i].dynamic = true;
                p.bands[(size_t) i].thresholdDb = -40.0f;
                p.bands[(size_t) i].attackMs = 1.0f;
                p.bands[(size_t) i].releaseMs = 20.0f;
            }

        Engine e;
        e.prepare (48000.0);
        e.setParams (p);
        std::vector<float> l (512), r (512);
        for (int i = 0; i < 512; ++i) // a burst every block: the dynamics keep moving
        {
            l[(size_t) i] = i < 64 ? 0.5f * (float) std::sin (i * 0.3) : 0.001f;
            r[(size_t) i] = -l[(size_t) i];
        }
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
        std::printf ("  %-8s %.2f %% of one core\n", run == 3 ? "dynamic" : modeName (mode), 100.0 * secs / 10.0);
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
    testDynamicBands();
    testDynamicTimes();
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
