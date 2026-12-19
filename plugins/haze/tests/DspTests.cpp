// Tide Haze — DSP tests and benchmark. Needs no JUCE:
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

/** Everything off: the tape as a clean, delayed wire. */
static EngineParams clean()
{
    EngineParams p;
    p.wow = p.flutter = p.saturation = p.hiss = p.wear = p.dropouts = 0.0f;
    return p;
}

template <typename F>
static EngineParams with (F f)
{
    auto p = clean();
    f (p);
    return p;
}

/** Runs a mono signal through the engine (stereo, both channels alike); returns the left output.
    With p, sets the parameters before every block, as the plug-in does. */
static std::vector<float> run (Engine& e, const std::vector<float>& x, int block = 256, ChunkSink* sink = nullptr,
                               const EngineParams* p = nullptr)
{
    std::vector<float> l = x, r = x;
    for (size_t done = 0; done < x.size(); done += (size_t) block)
    {
        if (p != nullptr)
            e.setParams (*p);
        const int len = (int) std::min ((size_t) block, x.size() - done);
        float* ch[] = { l.data() + done, r.data() + done };
        e.process (ch, 2, len, sink);
    }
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

static double rms (const std::vector<float>& x, size_t from)
{
    double e = 0.0;
    for (size_t i = from; i < x.size(); ++i)
        e += (double) x[i] * x[i];
    return std::sqrt (e / (double) (x.size() - from));
}

/** The largest deviation of the frequency from hz, as a share, from the zero crossings of a sine. */
static double maxFrequencyDeviation (const std::vector<float>& y, double hz, double sr, size_t from)
{
    double last = -1.0, worst = 0.0;
    for (size_t i = from + 1; i < y.size(); ++i)
        if (y[i - 1] < 0.0f && y[i] >= 0.0f)
        {
            const double t = (double) (i - 1) + y[i - 1] / (double) (y[i - 1] - y[i]); // interpolated crossing
            if (last >= 0.0)
                worst = std::max (worst, std::abs (sr / (t - last) / hz - 1.0));
            last = t;
        }
    return worst;
}

// ---------------------------------------------------------------------------
static void testCleanAndLatency()
{
    std::printf ("everything off: a clean wire at the reported latency\n");
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        auto e = make (sr, clean());
        const int lat = e->latencySamples();
        CHECK (lat == (int) std::lround (Engine::kCentreMs * 0.001 * sr) + (Engine::kHalfbandTaps - 1) / 2, "%g Hz: latency %d", sr, lat);

        std::vector<float> imp ((size_t) (lat + 400), 0.0f);
        imp[10] = 1.0f;
        const auto y = run (*e, imp);
        size_t peak = 0;
        for (size_t i = 0; i < y.size(); ++i)
            if (std::abs (y[i]) > std::abs (y[peak]))
                peak = i;
        CHECK ((int) peak - 10 == lat, "%g Hz: the impulse comes out %d samples late, not %d", sr, (int) peak - 10, lat);

        auto e2 = make (sr, clean());
        const auto x = sine (1000.0, sr, 0.5, 0.5f);
        const auto z = run (*e2, x);
        double err = 0.0, sig = 0.0;
        for (size_t i = (size_t) lat + 1000; i < z.size(); ++i)
        {
            const double ref = x[i - (size_t) lat];
            sig += ref * ref;
            err += (z[i] - ref) * (z[i] - ref);
        }
        const double snr = 10.0 * std::log10 (sig / err);
        CHECK (snr > 50.0, "%g Hz: everything off is only %.1f dB clean", sr, snr);
    }
}

static void testWowAndFlutter()
{
    std::printf ("wow and flutter: the speed swings as far as they say\n");
    const double sr = 48000.0;
    const auto x = sine (1000.0, sr, 6.0, 0.5f);
    struct Case { const char* name; EngineParams p; double lo, hi; };
    const Case cases[] = {
        { "off", clean(), 0.0, 0.0002 },
        { "wow 50 %", with ([] (EngineParams& p) { p.wow = 0.5f; }), 0.003, 0.0075 },
        { "wow 100 %", with ([] (EngineParams& p) { p.wow = 1.0f; }), 0.007, 0.015 },
        { "flutter 100 %", with ([] (EngineParams& p) { p.flutter = 1.0f; }), 0.0015, 0.005 },
    };
    for (const auto& c : cases)
    {
        auto e = make (sr, c.p);
        const auto y = run (*e, x);
        const double dev = maxFrequencyDeviation (y, 1000.0, sr, (size_t) sr);
        std::printf ("  %-13s the speed swings up to %.2f %%\n", c.name, dev * 100.0);
        CHECK (dev >= c.lo && dev <= c.hi, "%s: %.3f %%, not %.2f to %.2f %%", c.name, dev * 100.0, c.lo * 100.0, c.hi * 100.0);
    }
}

static void testSaturation()
{
    std::printf ("saturation: harmonics, even ones too, at the same level for quiet signals\n");
    const double sr = 48000.0;
    for (float s : { 0.0f, 0.5f, 1.0f })
    {
        auto e = make (sr, with ([&] (EngineParams& p) { p.saturation = s; }));
        const auto y = run (*e, sine (1000.0, sr, 0.5, 0.5f));
        const size_t from = (size_t) (0.1 * sr);
        const double f1 = db (toneAmp (y, 1000.0, sr, from)), h2 = db (toneAmp (y, 2000.0, sr, from)) - f1,
                     h3 = db (toneAmp (y, 3000.0, sr, from)) - f1;
        std::printf ("  saturation %3.0f %%: fundamental %.1f dB, 2nd %.1f dB, 3rd %.1f dB\n", s * 100.0, f1, h2, h3);
        if (s == 0.0f)
            CHECK (h2 < -80.0 && h3 < -80.0, "no saturation still adds harmonics (%.1f, %.1f dB)", h2, h3);
        else
        {
            CHECK (h3 > (s < 1.0f ? -50.0 : -35.0), "saturation %.0f %% adds too little (3rd at %.1f dB)", s * 100.0, h3);
            CHECK (h2 > -60.0, "saturation %.0f %% adds no even harmonics (2nd at %.1f dB)", s * 100.0, h2);
        }
        // Loud signals are squashed, as tape squashes them, but not by much.
        const double loss = db (0.5) - f1;
        CHECK (loss > -0.3 && loss < (s < 1.0f ? 3.0 : 6.0), "saturation %.0f %% takes %.1f dB off a -6 dB sine", s * 100.0, loss);

        // Quiet signals pass at the level they went in.
        auto q = make (sr, with ([&] (EngineParams& p) { p.saturation = s; }));
        const auto yq = run (*q, sine (1000.0, sr, 0.5, 0.01f));
        CHECK (std::abs (db (toneAmp (yq, 1000.0, sr, from)) - db (0.01)) < 0.3, "saturation %.0f %% changes a quiet level", s * 100.0);
    }
}

static void testWearAndHiss()
{
    std::printf ("wear dulls the top, hiss sits where it says\n");
    const double sr = 48000.0;
    for (float w : { 0.0f, 0.5f })
    {
        auto e = make (sr, with ([&] (EngineParams& p) { p.wear = w; }));
        std::vector<float> x ((size_t) sr);
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = 0.1f * (float) (std::sin (2.0 * kPi * 1000.0 * (double) i / sr) + std::sin (2.0 * kPi * 14000.0 * (double) i / sr));
        const auto y = run (*e, x);
        const size_t from = (size_t) (0.1 * sr);
        const double low = db (toneAmp (y, 1000.0, sr, from)) - db (0.1), high = db (toneAmp (y, 14000.0, sr, from)) - db (0.1);
        std::printf ("  wear %3.0f %% (cut at %.0f Hz): 1 kHz %.1f dB, 14 kHz %.1f dB\n", w * 100.0, (double) wearCutoffHz (w), low, high);
        CHECK (std::abs (low) < 0.5, "wear %.0f %% moves 1 kHz by %.1f dB", w * 100.0, low);
        CHECK (w == 0.0f ? std::abs (high) < 1.0 : high < -9.0, "wear %.0f %%: 14 kHz at %.1f dB", w * 100.0, high);
    }
    for (float h : { 0.0f, 0.25f, 0.75f })
    {
        auto e = make (sr, clean());
        const auto p = with ([&] (EngineParams& q) { q.hiss = h; });
        const auto y = run (*e, std::vector<float> ((size_t) sr, 0.0f), 256, nullptr, &p);
        const double level = db (rms (y, (size_t) (0.2 * sr)));
        std::printf ("  hiss %3.0f %%: %.1f dB rms\n", h * 100.0, level);
        if (h == 0.0f)
            CHECK (rms (y, 0) == 0.0, "hiss off is not silent");
        else
        {
            // Bright, as tape hiss is: little of it below a few hundred hertz.
            std::vector<float> low (y.size());
            float st = 0.0f;
            const float a = 1.0f - (float) std::exp (-2.0 * kPi * 100.0 / sr);
            for (size_t i = 0; i < y.size(); ++i)
                low[i] = st += a * (y[i] - st);
            const double share = db (rms (low, (size_t) (0.2 * sr))) - level;
            CHECK (share < -28.0, "hiss %.0f %%: its lows are only %.1f dB down", h * 100.0, share);
            CHECK (std::abs (level - hissDb (h)) < 2.0, "hiss %.0f %% at %.1f dB, not %.1f dB", h * 100.0, level, (double) hissDb (h));
        }
    }
}

struct Chunks : ChunkSink
{
    std::vector<float> cents, drops, peaks;
    int pops = 0;
    void pushChunk (float c, float d, float p, int n) noexcept override
    {
        cents.push_back (c);
        drops.push_back (d);
        peaks.push_back (p);
        pops += n;
    }
    int dips (float belowDb) const
    {
        int n = 0;
        for (size_t i = 1; i < drops.size(); ++i)
            n += drops[i] < belowDb && drops[i - 1] >= belowDb ? 1 : 0;
        return n;
    }
};

static void testDropoutsAndMemory()
{
    std::printf ("dropouts: as often as they say, the same each run; Memory ages everything\n");
    const double sr = 48000.0;
    const double seconds = 20.0;
    const auto x = sine (500.0, sr, seconds, 0.3f);
    for (float d : { 0.0f, 0.5f, 1.0f })
    {
        const auto p = with ([&] (EngineParams& q) { q.dropouts = d; });
        auto a = make (sr, p), b = make (sr, p);
        Chunks ca, cb;
        ca.cents.reserve (4096);
        const auto ya = run (*a, x, 256, &ca), yb = run (*b, x, 333, &cb, &p);
        const double perSecond = ca.dips (-2.0f) / seconds;
        std::printf ("  dropouts %3.0f %%: %.2f dips a second\n", d * 100.0, perSecond);
        CHECK (ya == yb, "dropouts %.0f %%: two runs differ (and with different blocks)", d * 100.0);
        // The dips are in the sound, not only in the display's data.
        double quietest = 0.0;
        const size_t win = (size_t) (0.02 * sr);
        for (size_t at = (size_t) sr; at + win < ya.size(); at += win)
            quietest = std::min (quietest, db (rms (std::vector<float> (ya.begin() + (long) at, ya.begin() + (long) (at + win)), 0)) - db (0.3 / std::sqrt (2.0)));
        CHECK (d == 0.0f ? quietest > -0.5 : quietest < -4.0, "dropouts %.0f %%: the quietest 20 ms is %.1f dB", d * 100.0, quietest);
        // A dropout dulls the top too: a high tone dips further than a low one.
        if (d == 1.0f)
        {
            auto hi = make (sr, p);
            const auto yh = run (*hi, sine (9000.0, sr, seconds, 0.3f));
            double quietHigh = 0.0;
            for (size_t at = (size_t) sr; at + win < yh.size(); at += win)
                quietHigh = std::min (quietHigh, db (rms (std::vector<float> (yh.begin() + (long) at, yh.begin() + (long) (at + win)), 0)) - db (0.3 / std::sqrt (2.0)));
            std::printf ("  the deepest dip: %.1f dB at 500 Hz, %.1f dB at 9 kHz\n", quietest, quietHigh);
            CHECK (quietHigh < quietest - 3.0, "dropouts do not dull the top (%.1f against %.1f dB)", quietHigh, quietest);
        }
        // reset() starts the tape over: the same dropouts again.
        a->reset();
        CHECK (run (*a, x) == ya, "dropouts %.0f %%: after reset() the run differs", d * 100.0);
        // A new dropout waits until the last one (115 ms on average, and its release) is over.
        const double rate = kMaxDropoutsPerSecond * d, expected = rate / (1.0 + rate * 0.16);
        CHECK (std::abs (perSecond - expected) < 0.35 * expected + 0.05, "dropouts %.0f %%: %.2f a second, not about %.2f", d * 100.0, perSecond, expected);
    }

    // Memory alone, with every control at zero, brings each one in by its weight.
    EngineParams m = clean();
    m.memory = 1.0f;
    const auto e = Effective::of (m);
    CHECK (std::abs (e.wow - MemoryWeights::wow) < 1e-6f && std::abs (e.wear - MemoryWeights::wear) < 1e-6f, "Memory does not bring the controls in by their weights");
    CHECK (std::abs (aged (0.4f, 0.0f, 0.7f) - 0.4f) < 1e-6f && aged (1.0f, 1.0f, 0.7f) == 1.0f, "Memory moves what it should leave");
    float last = -1.0f;
    for (float mem = 0.0f; mem <= 1.0f; mem += 0.1f)
    {
        const float v = aged (0.3f, mem, 0.6f);
        CHECK (v >= last, "aged is not rising with Memory");
        last = v;
    }
    auto aging = make (sr, m);
    const auto y = run (*aging, sine (1000.0, sr, 3.0, 0.5f));
    CHECK (maxFrequencyDeviation (y, 1000.0, sr, (size_t) sr) > 0.004, "Memory alone gives no wow");
    // Memory alone sounds exactly like each control set where Memory takes it.
    EngineParams same = clean();
    same.wow = aged (0.0f, 1.0f, MemoryWeights::wow);
    same.flutter = aged (0.0f, 1.0f, MemoryWeights::flutter);
    same.saturation = aged (0.0f, 1.0f, MemoryWeights::saturation);
    same.hiss = aged (0.0f, 1.0f, MemoryWeights::hiss);
    same.wear = aged (0.0f, 1.0f, MemoryWeights::wear);
    same.dropouts = aged (0.0f, 1.0f, MemoryWeights::dropouts);
    same.artefacts = aged (0.0f, 1.0f, MemoryWeights::artefacts);
    auto byMemory = make (sr, m), byHand = make (sr, same);
    const auto probe = sine (700.0, sr, 2.0, 0.3f);
    CHECK (run (*byMemory, probe) == run (*byHand, probe), "Memory alone differs from the controls it stands for");
}

static void testMixAndOutput()
{
    std::printf ("mix and output\n");
    const double sr = 48000.0;
    const auto x = sine (300.0, sr, 0.5, 0.3f);
    auto p = with ([] (EngineParams& q) { q.saturation = 1.0f; q.wow = 1.0f; q.hiss = 1.0f; q.mix = 0.0f; });
    auto e = make (sr, p);
    const auto y = run (*e, x);
    const int lat = e->latencySamples();
    double err = 0.0;
    for (size_t i = (size_t) lat; i < y.size(); ++i)
        err = std::max (err, (double) std::abs (y[i] - x[i - (size_t) lat]));
    CHECK (err < 1.0e-6, "mix 0 is not the dry, delayed (off by %g)", err);

    // Set after prepare(), as a host does: it glides there.
    auto o = make (sr, clean());
    const auto minus6 = with ([] (EngineParams& q) { q.outputDb = -6.0f; });
    const auto yo = run (*o, x, 256, nullptr, &minus6);
    CHECK (std::abs (db (toneAmp (yo, 300.0, sr, (size_t) (0.1 * sr))) - db (0.3) + 6.0) < 0.1, "output -6 dB is not -6 dB");
}


/** Stereo run: returns left and right. */
static std::pair<std::vector<float>, std::vector<float>> runStereo (Engine& e, const std::vector<float>& x, ChunkSink* sink = nullptr,
                                                                  const EngineParams* p = nullptr)
{
    std::vector<float> l = x, r = x;
    for (size_t done = 0; done < x.size(); done += 256)
    {
        if (p != nullptr)
            e.setParams (*p);
        const int len = (int) std::min<size_t> (256, x.size() - done);
        float* ch[] = { l.data() + done, r.data() + done };
        e.process (ch, 2, len, sink);
    }
    return { l, r };
}

static void testArtefactsAndSwitches()
{
    std::printf ("artefacts: each does its part, and each switch turns its part off\n");
    const double sr = 48000.0;
    const auto x = sine (1000.0, sr, 10.0, 0.3f);
    auto none = [] (EngineParams& q) { q.crinkles = q.azimuth = q.crackle = false; };

    // Everything off but the amount: the same as a clean tape, to the sample.
    {
        auto a = make (sr, clean()), b = make (sr, with ([&] (EngineParams& q) { q.artefacts = 1.0f; none (q); }));
        CHECK (runStereo (*a, x) == runStereo (*b, x), "artefacts with every switch off still change the sound");
        auto c = make (sr, clean()), d = make (sr, with ([] (EngineParams& q) { q.dropouts = 1.0f; q.dropoutsOn = false; }));
        CHECK (run (*c, x) == run (*d, x), "dropouts switched off still change the sound");
        auto m = make (sr, with ([] (EngineParams& q) { q.memory = 1.0f; q.dropoutsOn = false; }));
        Chunks cm;
        run (*m, x, 256, &cm);
        CHECK (cm.dips (-2.0f) == 0, "Memory still adds dropouts with them switched off (%d)", cm.dips (-2.0f));

        // Switched off in the middle of a dip: it lets go within the release.
        auto mid = make (sr, with ([] (EngineParams& q) { q.dropouts = 1.0f; }));
        Chunks cd;
        const auto loop = sine (500.0, sr, 0.2, 0.3f);
        size_t played = 0;
        while (cd.drops.empty() || cd.drops.back() > -6.0f) // play until one is under way
        {
            run (*mid, loop, 256, &cd);
            played += loop.size();
            if (played > (size_t) (sr * 30.0))
                break;
        }
        auto off = with ([] (EngineParams& q) { q.dropouts = 1.0f; q.dropoutsOn = false; });
        Chunks after;
        run (*mid, sine (500.0, sr, 0.5, 0.3f), 256, &after, &off);
        const float tail = *std::min_element (after.drops.begin() + 15, after.drops.end());
        CHECK (! cd.drops.empty() && cd.drops.back() <= -6.0f && tail > -0.1f, "switched off mid-dip, it still dips %.1f dB 150 ms on", tail);
    }

    // Crinkles: chirps in pitch, as often as they say.
    {
        auto e = make (sr, with ([&] (EngineParams& q) { q.artefacts = 1.0f; none (q); q.crinkles = true; }));
        Chunks c;
        const double seconds = 40.0;
        const auto y = run (*e, sine (1000.0, sr, seconds, 0.3f), 256, &c);
        // One event per run of chunks off pitch, however its chirp falls across them.
        int chirps = 0;
        size_t lastOff = 0;
        for (size_t i = 0; i < c.cents.size(); ++i)
            if (std::abs (c.cents[i]) > 8.0f)
            {
                chirps += chirps == 0 || i - lastOff > 5 ? 1 : 0;
                lastOff = i;
            }
        const double perSecond = chirps / seconds;
        std::printf ("  crinkles: %.2f a second\n", perSecond);
        CHECK (std::abs (perSecond - kMaxCrinklesPerSecond) < 0.3 * kMaxCrinklesPerSecond, "crinkles: %.2f a second", perSecond);
        // And the level stutters through them.
        double quietest = 0.0;
        const size_t win = (size_t) (0.004 * sr);
        for (size_t at = (size_t) sr; at + win < y.size(); at += win)
            quietest = std::min (quietest, db (rms (std::vector<float> (y.begin() + (long) at, y.begin() + (long) (at + win)), 0)) - db (0.3 / std::sqrt (2.0)));
        CHECK (quietest < -3.0, "crinkles do not stutter the level (quietest 4 ms at %.1f dB)", quietest);
    }

    // Azimuth: the channels part, the top more than the bottom; with one channel, nothing.
    {
        const auto mixTone = [&] {
            std::vector<float> m ((size_t) (sr * 4.0));
            for (size_t i = 0; i < m.size(); ++i)
                m[i] = 0.2f * (float) (std::sin (2.0 * kPi * 200.0 * (double) i / sr) + std::sin (2.0 * kPi * 12000.0 * (double) i / sr));
            return m;
        }();
        auto e = make (sr, with ([&] (EngineParams& q) { q.artefacts = 1.0f; none (q); q.azimuth = true; }));
        const auto [l, r] = runStereo (*e, mixTone);
        std::vector<float> side (l.size());
        for (size_t i = 0; i < l.size(); ++i)
            side[i] = 0.5f * (l[i] - r[i]);
        const size_t from = (size_t) sr;
        const double lowSide = db (toneAmp (side, 200.0, sr, from)) - db (0.2), highSide = db (toneAmp (side, 12000.0, sr, from)) - db (0.2);
        std::printf ("  azimuth: the side carries 200 Hz at %.1f dB, 12 kHz at %.1f dB\n", lowSide, highSide);
        CHECK (highSide > -20.0 && lowSide < -24.0, "azimuth: side at 200 Hz %.1f dB, at 12 kHz %.1f dB", lowSide, highSide);
    }

    // Crackle: pops on silence, at the rate they say, and none when switched off.
    for (bool on : { true, false })
    {
        auto e = make (sr, with ([&] (EngineParams& q) { q.artefacts = 1.0f; none (q); q.crackle = on; }));
        Chunks c;
        const auto y = run (*e, std::vector<float> ((size_t) (sr * 10.0), 0.0f), 256, &c);
        double loudest = 0.0;
        for (float v : y)
            loudest = std::max (loudest, (double) std::abs (v));
        const double perSecond = c.pops / 10.0;
        std::printf ("  crackle %s: %.1f pops a second, loudest %.1f dB\n", on ? "on " : "off", perSecond, db (loudest));
        if (on)
            CHECK (std::abs (perSecond - (kMaxCracklePerSecond + kMaxClicksPerSecond)) < 6.0 && db (loudest) > -30.0 && db (loudest) < -10.0,
                   "crackle: %.1f pops a second, loudest %.1f dB", perSecond, db (loudest));
        else
            CHECK (loudest == 0.0 && c.pops == 0, "crackle off still pops");
    }
}


static double roughness (const std::vector<float>& x, size_t from, size_t to)
{
    double worst = 0.0;
    for (size_t i = from + 2; i < to; ++i)
        worst = std::max (worst, (double) std::abs (x[i] - 2.0f * x[i - 1] + x[i - 2]));
    return worst;
}

/** Runs x through the engine, firing `fire` once at sample `at` (split there, as the processor does). */
template <typename Fire>
static std::vector<float> runWith (Engine& e, const std::vector<float>& x, size_t at, Fire fire, ChunkSink* sink = nullptr)
{
    std::vector<float> l = x, r = x;
    auto block = [&] (size_t from, size_t to)
    {
        for (size_t done = from; done < to; done += 256)
        {
            const int len = (int) std::min<size_t> (256, to - done);
            float* ch[] = { l.data() + done, r.data() + done };
            e.process (ch, 2, len, sink);
        }
    };
    block (0, at);
    fire (e);
    block (at, x.size());
    return l;
}

static void testNotes()
{
    std::printf ("notes: each fires on its sample, whatever the switches say\n");
    const double sr = 48000.0;
    using T = Engine::Trigger;
    auto quiet = [] (EngineParams& q) { q.dropoutsOn = q.crinkles = q.azimuth = q.crackle = false; };

    // A click, on silence, starts on the sample it was fired on.
    {
        auto e = make (sr, with (quiet));
        const size_t at = 12345;
        Chunks c;
        const auto y = runWith (*e, std::vector<float> ((size_t) sr, 0.0f), at, [] (Engine& en) { en.trigger (T::click, 1.0f); }, &c);
        CHECK (c.pops == 1, "a click note shows as %d pops", c.pops);
        size_t first = y.size();
        double loudest = 0.0;
        for (size_t i = 0; i < y.size(); ++i)
        {
            if (y[i] != 0.0f && first == y.size())
                first = i;
            loudest = std::max (loudest, (double) std::abs (y[i]));
        }
        // It goes onto the tape's output, so it comes out on the sample it was fired.
        CHECK (first == at, "a click fired at %zu starts at %zu", at, first);
        CHECK (db (loudest) > -16.0 && db (loudest) < -8.0, "a full-velocity click peaks at %.1f dB", db (loudest));
    }

    // A crinkle chirps the pitch, even with artefacts at 0 and crinkles off.
    {
        auto e = make (sr, with (quiet));
        const auto x = sine (1000.0, sr, 1.0, 0.3f);
        const size_t at = 24000;
        const auto y = runWith (*e, x, at, [] (Engine& en) { en.trigger (T::crinkle, 1.0f); });
        const double before = maxFrequencyDeviation (std::vector<float> (y.begin(), y.begin() + (long) at), 1000.0, sr, 2000);
        const double after = maxFrequencyDeviation (y, 1000.0, sr, at);
        std::printf ("  crinkle note: speed off by %.3f %% before, %.2f %% after\n", before * 100.0, after * 100.0);
        CHECK (before < 0.0002 && after > 0.01, "crinkle note: %.3f %% before, %.2f %% after", before * 100.0, after * 100.0);
    }

    // One fired during another waits for it, rather than jumping the read point: no click.
    {
        const auto x = sine (300.0, sr, 0.5, 0.3f);
        auto once = make (sr, with (quiet)), twice = make (sr, with (quiet));
        const size_t at = 4800;
        const auto a1 = runWith (*once, x, at, [] (Engine& en) { en.trigger (T::crinkle, 1.0f); });
        std::vector<float> l = x, r = x;
        size_t done = 0;
        auto block = [&] (size_t to)
        {
            for (; done < to; done += std::min<size_t> (64, to - done))
            {
                float* ch[] = { l.data() + done, r.data() + done };
                twice->process (ch, 2, (int) std::min<size_t> (64, to - done));
            }
        };
        block (at);
        twice->trigger (T::crinkle, 1.0f);
        block (at + 240); // 5 ms in: the first is under way
        twice->trigger (T::crinkle, 1.0f);
        block (x.size());
        const double one = roughness (a1, 0, a1.size()), two = roughness (l, 0, l.size());
        CHECK (two < 1.5 * one, "a crinkle fired during another clicks (%.4f against %.4f)", two, one);
    }

    // A dropout holds while the note does, deeper with velocity, even with dropouts switched
    // off, and lets go after it.
    {
        auto e = make (sr, with (quiet));
        Chunks c;
        const auto x = sine (500.0, sr, 0.3, 0.3f);
        run (*e, x, 256, &c);
        e->trigger (T::dropout, 1.0f);
        Chunks held;
        run (*e, sine (500.0, sr, 0.5, 0.3f), 256, &held);
        e->release (T::dropout);
        Chunks after;
        run (*e, sine (500.0, sr, 0.5, 0.3f), 256, &after);
        const float deepest = *std::min_element (held.drops.begin(), held.drops.end());
        const float stillDown = held.drops.back();
        const float tail = *std::min_element (after.drops.begin() + 15, after.drops.end());
        std::printf ("  held dropout: %.1f dB at its deepest, %.1f dB as it ends, %.2f dB 150 ms after release\n", deepest, stillDown, tail);
        CHECK (deepest < -25.0f && stillDown < -25.0f && tail > -0.1f, "held dropout: %.1f / %.1f / %.2f dB", deepest, stillDown, tail);

        // Two notes held: it stays down until both are up; all notes off lets go of both.
        e->trigger (T::dropout, 0.5f);
        e->trigger (T::dropout, 0.5f);
        e->release (T::dropout);
        Chunks one;
        run (*e, sine (500.0, sr, 0.3, 0.3f), 256, &one);
        e->releaseAll();
        Chunks none;
        run (*e, sine (500.0, sr, 0.3, 0.3f), 256, &none);
        CHECK (one.drops.back() < -6.0f && *std::min_element (none.drops.begin() + 15, none.drops.end()) > -0.1f,
               "held dropouts: %.1f dB with one note still down, %.1f after all notes off", one.drops.back(), none.drops.back());
    }
}


static void testNoClicks()
{
    std::printf ("no clicks on any change\n");
    const double sr = 48000.0;
    const auto in = sine (440.0, sr, 1.0, 0.3f);
    struct Change { const char* name; EngineParams from, to; };
    const Change changes[] = {
        { "wow", clean(), with ([] (EngineParams& p) { p.wow = 1.0f; }) },
        { "flutter", clean(), with ([] (EngineParams& p) { p.flutter = 1.0f; }) },
        { "saturation", clean(), with ([] (EngineParams& p) { p.saturation = 1.0f; }) },
        { "wear", clean(), with ([] (EngineParams& p) { p.wear = 1.0f; }) },
        { "output", clean(), with ([] (EngineParams& p) { p.outputDb = -12.0f; }) },
        { "mix", with ([] (EngineParams& p) { p.wear = 1.0f; }), with ([] (EngineParams& p) { p.wear = 1.0f; p.mix = 0.0f; }) },
        { "azimuth on", with ([] (EngineParams& p) { p.artefacts = 1.0f; p.crinkles = p.crackle = p.azimuth = false; }),
          with ([] (EngineParams& p) { p.artefacts = 1.0f; p.crinkles = p.crackle = false; }) },
        { "azimuth off", with ([] (EngineParams& p) { p.artefacts = 1.0f; p.crinkles = p.crackle = false; }),
          with ([] (EngineParams& p) { p.artefacts = 1.0f; p.crinkles = p.crackle = p.azimuth = false; }) },
    };
    for (const auto& c : changes)
    {
        auto e = make (sr, c.from);
        std::vector<float> l = in, r = in;
        const size_t switchAt = (size_t) (0.5 * sr);
        for (size_t done = 0; done < in.size(); done += 128)
        {
            e->setParams (done >= switchAt ? c.to : c.from);
            const int len = (int) std::min<size_t> (128, in.size() - done);
            float* ch[] = { l.data() + done, r.data() + done };
            e->process (ch, 2, len);
        }
        const double before = roughness (l, switchAt - 4800, switchAt);
        const double after = roughness (l, switchAt + (size_t) (0.2 * sr), switchAt + (size_t) (0.3 * sr));
        const double during = roughness (l, switchAt, switchAt + (size_t) (0.2 * sr));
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
    struct Sink : ChunkSink { void pushChunk (float, float, float, int) noexcept override {} } sink;
    const long before = gAllocations.load();
    for (int b = 0; b < 800; ++b)
    {
        if (b % 5 == 0)
        {
            p.memory = u (rng);
            p.wow = u (rng);
            p.flutter = u (rng);
            p.saturation = u (rng);
            p.hiss = u (rng);
            p.wear = u (rng);
            p.dropouts = u (rng);
            p.artefacts = u (rng);
            p.dropoutsOn = u (rng) < 0.8f;
            p.crinkles = u (rng) < 0.7f;
            p.azimuth = u (rng) < 0.7f;
            p.crackle = u (rng) < 0.7f;
            p.outputDb = 24.0f * u (rng) - 18.0f;
            p.mix = u (rng);
            e->setParams (p);
        }
        for (int i = 0; i < 512; ++i)
            l[(size_t) i] = r[(size_t) i] = 2.0f * s (rng);
        if (b % 7 == 0)
            e->trigger ((Engine::Trigger) (b % 3), u (rng));
        if (b % 11 == 0)
            e->release (Engine::Trigger::dropout);
        float* ch[] = { l.data(), r.data() };
        e->process (ch, b % 4 == 0 ? 1 : 2, b % 3 == 0 ? 1 : 512, &sink);
        for (float v : l)
        {
            CHECK (std::isfinite (v) && std::abs (v) < 16.0f, "output out of bounds: %f", v);
            if (! std::isfinite (v) || std::abs (v) >= 16.0f)
                break;
        }
    }
    CHECK (gAllocations.load() == before, "the audio path allocated %ld times", gAllocations.load() - before);
}

static void benchmark()
{
    const double sr = 48000.0;
    EngineParams p;
    p.memory = 0.5f;
    p.dropouts = 0.5f;
    auto e = make (sr, p);
    std::vector<float> l (512), r (512);
    const auto x = sine (110.0, sr, 1.0, 0.5f);
    const int blocks = (int) (10.0 * sr / 512);
    const auto t0 = std::chrono::steady_clock::now();
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < 512; ++i)
            l[(size_t) i] = r[(size_t) i] = x[((size_t) b * 512 + (size_t) i) % x.size()];
        float* ch[] = { l.data(), r.data() };
        e->process (ch, 2, 512);
    }
    const double seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
    std::printf ("benchmark: 10 s of stereo at 48 kHz in %.1f ms (%.2f %% of one core)\n", seconds * 1000.0, seconds / 10.0 * 100.0);
}

int main()
{
    testCleanAndLatency();
    testWowAndFlutter();
    testSaturation();
    testWearAndHiss();
    testDropoutsAndMemory();
    testMixAndOutput();
    testArtefactsAndSwitches();
    testNotes();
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
