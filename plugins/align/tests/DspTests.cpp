// Tide Align — DSP tests and benchmark. Needs no JUCE:
//   c++ -std=c++20 -O2 -I Source -I ../../shared tests/DspTests.cpp -o dsp_tests && ./dsp_tests
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dsp/Analysis.h"
#include "dsp/Engine.h"

#include <atomic>
#include <chrono>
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

static void setup (Engine& e, double sr, const EngineParams& p = {})
{
    e.setParams (p);
    e.prepare (sr);
}

/** Runs a mono track (and key, if given) through the engine; returns the output. */
static std::vector<float> run (Engine& e, const std::vector<float>& track, const std::vector<float>* key,
                               EngineMeters* last = nullptr, int block = 256)
{
    std::vector<float> l = track, r = track;
    std::vector<float> k = key != nullptr ? *key : std::vector<float> (track.size(), 0.0f);
    EngineMeters meters;
    for (size_t done = 0; done < track.size(); done += (size_t) block)
    {
        const int len = (int) std::min ((size_t) block, track.size() - done);
        float* ch[] = { l.data() + done, r.data() + done };
        const float* sc[] = { k.data() + done };
        e.process (ch, 2, key != nullptr ? sc : nullptr, key != nullptr ? 1 : 0, len, meters);
    }
    if (last != nullptr)
        *last = meters;
    return l;
}

static std::vector<float> sine (double hz, double sr, double seconds, float amp = 0.5f)
{
    std::vector<float> x ((size_t) (sr * seconds));
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = amp * (float) std::sin (2.0 * kPi * hz * (double) i / sr);
    return x;
}

/** A drum-like source: hits a quarter of a second apart, each a short noise click on a falling
    low thump, at uneven levels. Two mics on it hear it differently (see mic()). */
static std::vector<float> drums (double sr, double seconds, unsigned seed = 3)
{
    std::mt19937 rng (seed);
    std::uniform_real_distribution<float> u (-1.0f, 1.0f);
    std::vector<float> x ((size_t) (sr * seconds), 0.0f);
    const int spacing = (int) (0.25 * sr);
    for (size_t start = (size_t) (0.01 * sr); start < x.size(); start += (size_t) spacing)
    {
        const float level = 0.4f + 0.3f * std::abs (u (rng));
        double phase = 0.0;
        for (int i = 0; i < (int) (0.2 * sr) && start + (size_t) i < x.size(); ++i)
        {
            const double t = i / sr;
            phase += 2.0 * kPi * (50.0 + 90.0 * std::exp (-t * 30.0)) / sr;
            const float click = t < 0.004 ? u (rng) * (float) std::exp (-t * 900.0) : 0.0f;
            x[start + (size_t) i] += level * ((float) (std::sin (phase) * std::exp (-t * 14.0)) + 0.6f * click);
        }
    }
    return x;
}

/** The source as a second mic hears it: `lagMs` later (fractional, by a long windowed sinc),
    duller (a zero-phase low-pass), maybe turned over, with a little noise of its own. */
static std::vector<float> mic (const std::vector<float>& x, double sr, double lagMs, bool invert, double lowpassHz,
                               float noise = 0.003f)
{
    const double lag = lagMs * 0.001 * sr;
    constexpr int half = 64;
    std::vector<float> y (x.size(), 0.0f);
    for (int i = 0; i < (int) x.size(); ++i)
    {
        const double centre = i - lag;
        double acc = 0.0;
        for (int j = (int) std::floor (centre) - half + 1; j <= (int) std::floor (centre) + half; ++j)
        {
            if (j < 0 || j >= (int) x.size())
                continue;
            const double d = centre - j;
            const double s = std::abs (d) < 1e-9 ? 1.0 : std::sin (kPi * d) / (kPi * d);
            const double w = 0.5 + 0.5 * std::cos (kPi * d / half);
            acc += x[(size_t) j] * s * w;
        }
        y[(size_t) i] = (float) acc;
    }
    // Forwards and backwards, so the dullness adds no delay of its own: the lag is the only one.
    const float a = (float) std::exp (-2.0 * kPi * lowpassHz / sr);
    float state = 0.0f;
    for (auto& v : y)
        v = state = v + a * (state - v);
    state = 0.0f;
    for (auto it = y.rbegin(); it != y.rend(); ++it)
        *it = state = *it + a * (state - *it);
    std::mt19937 rng (11);
    std::uniform_real_distribution<float> u (-1.0f, 1.0f);
    for (auto& v : y)
        v = (invert ? -v : v) + noise * u (rng);
    return y;
}

/** A resonant boom, as an outside kick mic or a port picks up: a peaking biquad (RBJ), causal and
    minimum phase, so it shifts the low end's timing as a real resonance does. */
static void boom (std::vector<float>& x, double sr, double hz, double gainDb, double q)
{
    const double a = std::pow (10.0, gainDb / 40.0), w = 2.0 * kPi * hz / sr, alpha = std::sin (w) / (2.0 * q);
    const double a0 = 1.0 + alpha / a;
    const double b0 = (1.0 + alpha * a) / a0, b1 = -2.0 * std::cos (w) / a0, b2 = (1.0 - alpha * a) / a0;
    const double a1 = b1, a2 = (1.0 - alpha / a) / a0;
    double x1 = 0.0, x2 = 0.0, y1 = 0.0, y2 = 0.0;
    for (auto& v : x)
    {
        const double y = b0 * v + b1 * x1 + b2 * x2 - a1 * y1 - a2 * y2;
        x2 = x1; x1 = v; y2 = y1; y1 = y;
        v = (float) y;
    }
}

/** The phase (radians) and amplitude of a tone in x over [from, end). */
static void tone (const std::vector<float>& x, double hz, double sr, size_t from, double& phase, double& amp)
{
    double re = 0.0, im = 0.0;
    for (size_t i = from; i < x.size(); ++i)
    {
        re += x[i] * std::cos (2.0 * kPi * hz * (double) i / sr);
        im += x[i] * std::sin (2.0 * kPi * hz * (double) i / sr);
    }
    const double n = (double) (x.size() - from);
    phase = std::atan2 (re, im); // 0 for a plain sine
    amp = 2.0 * std::sqrt (re * re + im * im) / n;
}

// ---------------------------------------------------------------------------
static void testLatencyAndWholeDelays()
{
    std::printf ("latency and whole-sample delays\n");
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        Engine e; setup (e, sr);
        const int expected = (int) std::lround (0.01 * sr) + SincTable::kMinDelay;
        CHECK (e.getLatencySamples() == expected, "latency %d, expected %d at %.0f", e.getLatencySamples(), expected, sr);

        for (float delayMs : { 0.0f, 10.0f, -10.0f, 20.0f }) // whole samples at every rate here
        {
            EngineParams p;
            p.delayMs = delayMs;
            Engine d; setup (d, sr, p);
            std::vector<float> impulse ((size_t) (0.05 * sr), 0.0f);
            impulse[10] = 1.0f;
            const auto out = run (d, impulse, nullptr);
            const int at = 10 + d.getLatencySamples() + (int) std::lround (delayMs * 0.001 * sr);
            CHECK (std::abs (out[(size_t) at] - 1.0f) < 1e-5f, "impulse at %d is %f (delay %.0f ms, %.0f Hz)", at, out[(size_t) at], delayMs, sr);
            double rest = 0.0;
            for (size_t i = 0; i < out.size(); ++i)
                if ((int) i != at)
                    rest += std::abs (out[i]);
            CHECK (rest < 1e-4, "a whole-sample delay should be exact, %g elsewhere (delay %.0f ms)", rest, delayMs);
        }
    }
}

static void testFractionalDelay()
{
    std::printf ("fractional delays keep phase and top end\n");
    const double sr = 48000.0;
    for (double samples : { 0.5, 0.25, 37.73 })
    {
        EngineParams p;
        p.delayMs = (float) (samples / sr * 1000.0);
        Engine e; setup (e, sr, p);
        const double expected = e.getLatencySamples() + samples;
        for (double hz : { 1000.0, 15000.0, 19000.0 })
        {
            const auto in = sine (hz, sr, 0.3);
            const auto out = run (e, in, nullptr);
            double ph = 0.0, amp = 0.0;
            tone (out, hz, sr, (size_t) (0.1 * sr), ph, amp);
            const double w = 2.0 * kPi * hz / sr;
            double measured = -ph / w; // delay modulo one period
            const double period = sr / hz;
            measured += std::round ((expected - measured) / period) * period;
            const double ampDb = 20.0 * std::log10 (amp / 0.5);
            const double tolDb = hz > 18000.0 ? 0.5 : 0.1;
            CHECK (std::abs (measured - expected) < 0.01, "%.0f Hz delayed %.4f samples, expected %.4f", hz, measured, expected);
            CHECK (std::abs (ampDb) < tolDb, "%.0f Hz at %.2f samples: %.3f dB", hz, samples, ampDb);
            e.reset();
        }
    }
}

static void testPolarityAndAllpass()
{
    std::printf ("polarity and the allpass\n");
    const double sr = 48000.0;
    {
        EngineParams p;
        p.invert = true;
        Engine e; setup (e, sr, p);
        std::vector<float> impulse (4800, 0.0f);
        impulse[5] = 1.0f;
        const auto out = run (e, impulse, nullptr);
        CHECK (std::abs (out[(size_t) (5 + e.getLatencySamples())] + 1.0f) < 1e-5f, "inverted impulse");
    }
    {
        EngineParams p;
        p.phase = true;
        p.phaseHz = 300.0f;
        Engine e; setup (e, sr, p);
        std::mt19937 rng (5);
        std::uniform_real_distribution<float> u (-0.5f, 0.5f);
        std::vector<float> noise (48000);
        for (auto& v : noise)
            v = u (rng);
        const auto out = run (e, noise, nullptr);
        double inPow = 0.0, outPow = 0.0;
        for (size_t i = 4800; i < noise.size(); ++i)
        {
            inPow += noise[i - (size_t) e.getLatencySamples()] * noise[i - (size_t) e.getLatencySamples()];
            outPow += out[i] * out[i];
        }
        const double db = 10.0 * std::log10 (outPow / inPow);
        CHECK (std::abs (db) < 0.1, "the allpass changed the level by %.3f dB", db);

        // At its frequency it turns the phase by half a turn.
        e.reset();
        const auto in = sine (300.0, sr, 0.5);
        const auto turned = run (e, in, nullptr);
        double ph = 0.0, amp = 0.0, ph0 = 0.0, amp0 = 0.0;
        tone (turned, 300.0, sr, 9600, ph, amp);
        std::vector<float> delayed (in.size(), 0.0f);
        for (size_t i = (size_t) e.getLatencySamples(); i < in.size(); ++i)
            delayed[i] = in[i - (size_t) e.getLatencySamples()];
        tone (delayed, 300.0, sr, 9600, ph0, amp0);
        double turn = std::remainder (ph - ph0, 2.0 * kPi);
        CHECK (std::abs (std::abs (turn) - kPi) < 0.02, "the allpass turned 300 Hz by %.3f rad, expected pi", turn);
    }
}

// ---------------------------------------------------------------------------
static void testAnalysis()
{
    std::printf ("Analyse finds the offset and the polarity\n");
    struct Case { double sr, lagMs; bool invert; double lowpass; };
    for (const auto& c : { Case { 48000.0, 1.37, false, 3000.0 }, Case { 48000.0, -4.2, true, 1500.0 },
                           Case { 44100.0, 7.5, true, 6000.0 }, Case { 96000.0, 0.31, false, 2500.0 },
                           Case { 48000.0, 0.0104, true, 4000.0 }, Case { 48000.0, -17.0, false, 2000.0 } })
    {
        const auto key = drums (c.sr, 1.5);
        const auto track = mic (key, c.sr, c.lagMs, c.invert, c.lowpass);
        const auto r = analyse (track, key, c.sr);
        const double errorSamples = std::abs (r.delayMs + c.lagMs) * 0.001 * c.sr;
        CHECK (r.valid, "no result at %.0f Hz", c.sr);
        CHECK (errorSamples < 0.1, "lag %.4f ms: found a delay of %.4f ms (%.3f samples off) at %.0f Hz", c.lagMs, r.delayMs, errorSamples, c.sr);
        CHECK (r.invert == c.invert, "polarity wrong for lag %.2f ms", c.lagMs);
        CHECK (r.match > 0.5f, "match only %.2f for lag %.2f ms", r.match, c.lagMs);
        CHECK (! r.outOfRange, "lag %.2f ms reported out of range", c.lagMs);
        CHECK ((int) r.curve.size() == kCurvePoints, "curve size");
        // The curve peaks where the answer is, with the answer's sign.
        int peak = 0;
        for (int p = 1; p < kCurvePoints; ++p)
            if (std::abs (r.curve[(size_t) p]) > std::abs (r.curve[(size_t) peak]))
                peak = p;
        const double peakMs = kMinDelayMs + (double) (kMaxDelayMs - kMinDelayMs) * peak / (kCurvePoints - 1.0);
        CHECK (std::abs (peakMs - r.delayMs) < 0.06, "curve peaks at %.3f ms, the answer is %.3f ms", peakMs, r.delayMs);
        CHECK ((r.curve[(size_t) peak] < 0.0f) == c.invert, "curve peak sign");
    }

    // A mic with a resonant boom: its low end arrives late and smeared. Plain cross-correlation
    // follows the boom; the whitened one still times the click.
    {
        const double sr = 48000.0;
        const auto key = drums (sr, 1.5);
        auto track = mic (key, sr, 0.8, false, 5000.0);
        boom (track, sr, 70.0, 18.0, 1.2);
        const auto r = analyse (track, key, sr);
        const double errorSamples = std::abs (r.delayMs + 0.8) * 0.001 * sr;
        CHECK (r.valid && errorSamples < 0.25, "a booming mic 0.8 ms late: found %.4f ms (%.2f samples off)", r.delayMs, errorSamples);
        CHECK (! r.invert, "a booming mic is not turned over");
    }

    // Beyond the range: the best it can do is the edge, and it says so.
    {
        const double sr = 48000.0;
        const auto key = drums (sr, 1.5);
        const auto r = analyse (mic (key, sr, 14.0, false, 3000.0), key, sr);
        CHECK (r.outOfRange && r.delayMs == kMinDelayMs, "a track 14 ms late is beyond the range; the result should say so (%.2f ms)", r.delayMs);
    }

    // Too little sound to say.
    {
        const double sr = 48000.0;
        const auto key = drums (sr, 0.1);
        const auto r = analyse (mic (key, sr, 1.0, false, 3000.0), key, sr);
        CHECK (! r.valid, "0.1 s should be too little to analyse");
    }
}

static void testAnalysisThroughEngine()
{
    std::printf ("capture, Analyse, apply: the track lines up\n");
    const double sr = 48000.0;
    const auto key = drums (sr, 2.0, 9);
    const auto track = mic (key, sr, 2.3, true, 2500.0);

    Engine e; setup (e, sr);
    EngineMeters before, after;
    run (e, track, &key, &before);
    CHECK (e.captureFill() > 0.99f, "the capture should be full, is %.2f", e.captureFill());

    CHECK (e.tryFreezeCapture(), "nothing is processing, so the capture freezes at once");
    std::vector<float> t, k;
    e.copyCapture (t, k);
    e.releaseCapture();
    const auto r = analyse (t, k, sr);
    CHECK (r.valid && std::abs (r.delayMs + 2.3f) < 0.01f && r.invert, "from the capture: %.3f ms, invert %d", r.delayMs, (int) r.invert);

    EngineParams p;
    p.delayMs = r.delayMs;
    p.invert = r.invert;
    e.setParams (p);
    run (e, track, &key, &after);
    CHECK (before.matchValid && after.matchValid, "the meter should have both signals");
    CHECK (after.match > 0.5f && after.match > before.match + 0.4f, "match %.2f before, %.2f after lining up", before.match, after.match);
}

static void testCapture()
{
    std::printf ("the capture keeps only sound, and freezes\n");
    const double sr = 48000.0;
    const auto key = drums (sr, 0.5);
    const auto track = mic (key, sr, 1.0, false, 3000.0);
    {
        Engine e; setup (e, sr);
        const std::vector<float> silence ((size_t) sr, 0.0f);
        run (e, silence, &silence);
        CHECK (e.captureFill() == 0.0f, "silence should not be captured (%.3f)", e.captureFill());
        run (e, track, nullptr);
        CHECK (e.captureFill() == 0.0f, "nothing is captured without a key (%.3f)", e.captureFill());
        run (e, track, &key);
        const float fill = e.captureFill();
        CHECK (fill > 0.05f && fill < 0.34f, "half a second of hits fills a little of the capture (%.3f)", fill);

        CHECK (e.tryFreezeCapture(), "freeze");
        run (e, track, &key);
        CHECK (e.captureFill() == fill, "frozen, the capture must not change (%.3f -> %.3f)", fill, e.captureFill());
        e.releaseCapture();
        run (e, track, &key);
        CHECK (e.captureFill() > fill, "released, it fills again");
    }
}

static void testScope()
{
    std::printf ("the picture of the last hit\n");
    for (double sr : { 44100.0, 96000.0 })
    {
        Engine e; setup (e, sr);
        std::vector<float> t, k;
        CHECK (! e.readScope (t, k), "no hit yet");
        const auto key = drums (sr, 0.6);
        run (e, key, &key);
        CHECK (e.readScope (t, k), "a hit should have been taken");
        CHECK ((int) k.size() == e.getScopeLength(), "scope length");
        int onset = -1;
        for (int i = 0; i < (int) k.size() && onset < 0; ++i)
            if (std::abs (k[(size_t) i]) > 0.05f)
                onset = i;
        const int pre = e.getScopePre();
        CHECK (onset >= pre - (int) (0.002 * sr) && onset <= pre + (int) (0.001 * sr), "the hit starts at %d, the picture's 0 is %d", onset, pre);
        // Track and key both come out at a delay of 0 ms: the same here.
        double diff = 0.0;
        for (size_t i = 0; i < k.size(); ++i)
            diff += std::abs (t[i] - k[i]);
        CHECK (diff < 1e-3 * (double) k.size(), "a track that is its own key lines up in the picture (%g)", diff);
    }
}

static void testMatchMeter()
{
    std::printf ("the match meter\n");
    const double sr = 48000.0;
    const auto key = drums (sr, 1.0);
    for (bool invert : { false, true })
    {
        EngineParams p;
        p.invert = invert;
        Engine e; setup (e, sr, p);
        EngineMeters m;
        run (e, key, &key, &m);
        CHECK (m.matchValid && std::abs (m.match - (invert ? -1.0f : 1.0f)) < 0.01f, "own key%s: match %.3f", invert ? " inverted" : "", m.match);
    }
    {
        Engine e; setup (e, sr);
        EngineMeters m;
        const std::vector<float> silence ((size_t) sr, 0.0f);
        run (e, key, &silence, &m);
        CHECK (! m.matchValid, "a silent key says nothing");
    }
}

// ---------------------------------------------------------------------------
/** The largest second difference over [from, to): a click shows as a spike. */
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
    const auto in = sine (1000.0, sr, 1.0);
    const double baseline = 0.5 * std::pow (2.0 * kPi * 1000.0 / sr, 2.0);

    struct Change { const char* name; EngineParams from, to; };
    EngineParams base;
    auto with = [&] (auto f) { EngineParams p = base; f (p); return p; };
    const Change changes[] = {
        { "small delay change", base, with ([] (EngineParams& p) { p.delayMs = 0.3f; }) },
        { "delay jump", base, with ([] (EngineParams& p) { p.delayMs = 8.0f; }) },
        { "delay jump earlier", with ([] (EngineParams& p) { p.delayMs = 15.0f; }), with ([] (EngineParams& p) { p.delayMs = -9.0f; }) },
        { "invert", base, with ([] (EngineParams& p) { p.invert = true; }) },
        { "phase in", base, with ([] (EngineParams& p) { p.phase = true; }) },
        { "phase sweep", with ([] (EngineParams& p) { p.phase = true; p.phaseHz = 80.0f; }), with ([] (EngineParams& p) { p.phase = true; p.phaseHz = 1500.0f; }) },
    };
    for (const auto& c : changes)
    {
        Engine e; setup (e, sr, c.from);
        std::vector<float> l = in, r = in;
        EngineMeters m;
        const size_t switchAt = (size_t) (0.4 * sr);
        for (size_t done = 0; done < in.size(); done += 128)
        {
            if (done >= switchAt)
                e.setParams (c.to);
            const int len = (int) std::min<size_t> (128, in.size() - done);
            float* ch[] = { l.data() + done, r.data() + done };
            e.process (ch, 2, nullptr, 0, len, m);
        }
        const double rough = roughness (l, switchAt - 64, switchAt + (size_t) (0.2 * sr));
        CHECK (rough < 2.0 * baseline, "%s: second difference %.4f, a clean tone has %.4f", c.name, rough, baseline);
    }
}

static void testRealtimeAndStability()
{
    std::printf ("real-time safety and stability\n");
    const double sr = 48000.0;
    Engine e; setup (e, sr);
    const auto key = drums (sr, 1.0);
    const auto track = mic (key, sr, 1.0, false, 3000.0);
    std::vector<float> l (512), r (512), k (512);
    EngineMeters m;
    std::mt19937 rng (2);
    std::uniform_real_distribution<float> u (0.0f, 1.0f);

    const long before = gAllocations.load();
    for (int b = 0; b < 400; ++b)
    {
        EngineParams p;
        p.delayMs = kMinDelayMs + (kMaxDelayMs - kMinDelayMs) * u (rng);
        p.invert = u (rng) > 0.5f;
        p.phase = u (rng) > 0.5f;
        p.phaseHz = kMinPhaseHz + (kMaxPhaseHz - kMinPhaseHz) * u (rng);
        if (b % 7 == 0)
            e.setParams (p);
        for (int i = 0; i < 512; ++i)
        {
            const size_t at = ((size_t) b * 512 + (size_t) i) % key.size();
            l[(size_t) i] = r[(size_t) i] = 4.0f * track[at]; // loud, to make sure nothing blows up
            k[(size_t) i] = key[at];
        }
        float* ch[] = { l.data(), r.data() };
        const float* sc[] = { k.data() };
        e.process (ch, 2, sc, 1, b % 3 == 0 ? 1 : 512, m);
        if (b == 200)
        {
            e.tryFreezeCapture();
            e.releaseCapture();
        }
        for (float v : l)
            CHECK (std::isfinite (v) && std::abs (v) < 20.0f, "output out of bounds: %f", v);
    }
    CHECK (gAllocations.load() == before, "the audio path allocated %ld times", gAllocations.load() - before);

    // Mono track, stereo key, and the bypass path, also without allocating.
    const long before2 = gAllocations.load();
    {
        float* ch[] = { l.data() };
        const float* sc[] = { k.data(), k.data() };
        e.process (ch, 1, sc, 2, 512, m);
        e.processBypassed (ch, 1, 512);
    }
    CHECK (gAllocations.load() == before2, "mono and bypass allocated");
}

static void testBypassKeepsLatency()
{
    std::printf ("bypass keeps the latency\n");
    const double sr = 48000.0;
    EngineParams p;
    p.delayMs = 5.0f;
    p.invert = true;
    Engine e; setup (e, sr, p);
    std::vector<float> impulse (2400, 0.0f);
    impulse[3] = 1.0f;
    float* ch[] = { impulse.data() };
    e.processBypassed (ch, 1, (int) impulse.size());
    CHECK (std::abs (impulse[(size_t) (3 + e.getLatencySamples())] - 1.0f) < 1e-6f, "bypassed, the track comes out after the latency, untouched");
}

static void benchmark()
{
    const double sr = 48000.0;
    EngineParams p;
    p.delayMs = 1.37f;
    p.phase = true;
    Engine e; setup (e, sr, p);
    const auto key = drums (sr, 1.0);
    std::vector<float> l (512), r (512), k (512);
    EngineMeters m;
    const int blocks = (int) (10.0 * sr / 512);
    const auto t0 = std::chrono::steady_clock::now();
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < 512; ++i)
            l[(size_t) i] = r[(size_t) i] = k[(size_t) i] = key[((size_t) b * 512 + (size_t) i) % key.size()];
        float* ch[] = { l.data(), r.data() };
        const float* sc[] = { k.data() };
        e.process (ch, 2, sc, 1, 512, m);
    }
    const double seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    std::printf ("benchmark: 10 s of stereo at 48 kHz with a key in %.1f ms (%.2f %% of one core)\n", seconds * 1000.0, seconds / 10.0 * 100.0);

    const auto track = mic (key, sr, 1.0, false, 3000.0);
    std::vector<float> longKey, longTrack;
    for (int i = 0; i < 2; ++i)
    {
        longKey.insert (longKey.end(), key.begin(), key.end());
        longTrack.insert (longTrack.end(), track.begin(), track.end());
    }
    longKey.resize ((size_t) (1.5 * sr));
    longTrack.resize ((size_t) (1.5 * sr));
    const auto a0 = std::chrono::steady_clock::now();
    analyse (longTrack, longKey, sr);
    std::printf ("benchmark: Analyse over 1.5 s at 48 kHz in %.1f ms\n",
                 std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - a0).count());
}

int main()
{
    testLatencyAndWholeDelays();
    testFractionalDelay();
    testPolarityAndAllpass();
    testAnalysis();
    testAnalysisThroughEngine();
    testCapture();
    testScope();
    testMatchMeter();
    testNoClicks();
    testRealtimeAndStability();
    testBypassKeepsLatency();
    benchmark();

    if (failures > 0)
    {
        std::printf ("%d check(s) FAILED\n", failures);
        return 1;
    }
    std::printf ("All DSP tests passed\n");
    return 0;
}
