// Tide Digital — DSP tests and benchmark. Needs no JUCE:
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

static EngineParams at (float kbps, int frame = 3)
{
    EngineParams p;
    p.bitrate = kbps;
    p.frame = frame;
    return p;
}

struct Stereo
{
    std::vector<float> l, r;
};

/** Runs x through the engine. With p, sets the parameters before every block, as the plug-in does. */
static Stereo run (Engine& e, Stereo x, int block = 256, FrameSink* sink = nullptr, int channels = 2, const EngineParams* p = nullptr)
{
    for (size_t done = 0; done < x.l.size(); done += (size_t) block)
    {
        if (p != nullptr)
            e.setParams (*p);
        const int len = (int) std::min ((size_t) block, x.l.size() - done);
        float* ch[] = { x.l.data() + done, x.r.data() + done };
        e.process (ch, channels, len, sink);
    }
    return x;
}

static std::vector<float> sine (double hz, double sr, double seconds, float amp)
{
    std::vector<float> x ((size_t) (sr * seconds));
    for (size_t i = 0; i < x.size(); ++i)
        x[i] = amp * (float) std::sin (2.0 * kPi * hz * (double) i / sr);
    return x;
}

/** Something like a track: a chord of rich tones, a hat-like noise burst every 125 ms, and a
    little width from a detuned right channel. */
static Stereo music (double sr, double seconds, bool hats = true)
{
    const size_t n = (size_t) (sr * seconds);
    Stereo s { std::vector<float> (n), std::vector<float> (n) };
    std::mt19937 rng (3);
    std::uniform_real_distribution<float> u (-1.0f, 1.0f);
    const double notes[] = { 110.0, 164.8, 220.0, 277.2, 329.6 };
    const double a = 1.0 - std::exp (-2.0 * kPi * 9000.0 / sr);
    double smooth[4] = {};
    for (size_t i = 0; i < n; ++i)
    {
        const double t = (double) i / sr;
        double l = 0.0, r = 0.0;
        for (double f : notes)
            for (int h = 1; h <= 6; ++h)
            {
                l += 0.04 / h * std::sin (2.0 * kPi * f * h * t);
                r += 0.04 / h * std::sin (2.0 * kPi * f * h * 1.002 * t + 0.3);
            }
        const double beat = std::fmod (t, 0.125);
        // Noise kept under 9 kHz, as in a real mix: white noise past 20 kHz would be cut by
        // the lowpass, which no one hears but every error measure counts.
        double v = u (rng);
        for (auto& st : smooth)
            v = st += a * (v - st);
        const float hat = hats ? (float) (0.3 * std::exp (-beat * 60.0) * v) : 0.0f;
        s.l[i] = (float) l + hat;
        s.r[i] = (float) r + hat;
    }
    return s;
}

static Stereo mono (std::vector<float> x) { return { x, x }; }

static double energy (const std::vector<float>& x, size_t from, size_t to)
{
    double e = 0.0;
    for (size_t i = from; i < std::min (to, x.size()); ++i)
        e += (double) x[i] * x[i];
    return e;
}

/** Signal to error, in dB, of y against x delayed by d. */
static double snrDb (const std::vector<float>& x, const std::vector<float>& y, int d, size_t from)
{
    double s = 0.0, err = 0.0;
    for (size_t i = from; i < y.size(); ++i)
    {
        const double ref = i >= (size_t) d ? x[i - (size_t) d] : 0.0;
        s += ref * ref;
        err += (y[i] - ref) * (y[i] - ref);
    }
    return 10.0 * std::log10 (s / (err + 1e-30));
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
static double roughness (const std::vector<float>& x, size_t from, size_t to);

// ---------------------------------------------------------------------------
static void testMdct()
{
    std::printf ("MDCT against the direct sum, and perfect reconstruction\n");
    for (int n : { 32, 256, 1024 })
    {
        Mdct m;
        m.prepare (n);
        std::mt19937 rng (n);
        std::uniform_real_distribution<float> u (-1.0f, 1.0f);
        std::vector<float> x ((size_t) (2 * n)), fast ((size_t) n);
        for (auto& v : x)
            v = u (rng);
        m.forward (x.data(), fast.data());
        double err = 0.0, peak = 0.0;
        for (int k = 0; k < n; ++k)
        {
            double ref = 0.0;
            for (int i = 0; i < 2 * n; ++i)
                ref += x[(size_t) i] * std::sin (kPi * (i + 0.5) / (2.0 * n)) * std::cos (kPi / n * (i + 0.5 + n / 2.0) * (k + 0.5));
            ref *= std::sqrt (2.0 / n);
            err = std::max (err, std::abs (ref - fast[(size_t) k]));
            peak = std::max (peak, std::abs (ref));
        }
        CHECK (err < 1.0e-4 * peak, "n %d: fast MDCT is off by %g (peak %g)", n, err, peak);

        // Overlap-adding the inverses of overlapping frames gives the input back.
        const int frames = 6;
        std::vector<float> sig ((size_t) ((frames + 1) * n)), out (sig.size(), 0.0f), y ((size_t) (2 * n)), c ((size_t) n);
        for (auto& v : sig)
            v = u (rng);
        double sigEnergy = 0.0, coeffEnergy = 0.0;
        for (int f = 0; f < frames; ++f)
        {
            m.forward (sig.data() + (size_t) (f * n), c.data());
            for (float v : c)
                coeffEnergy += (double) v * v;
            m.inverse (c.data(), y.data());
            for (int i = 0; i < 2 * n; ++i)
                out[(size_t) (f * n + i)] += y[(size_t) i];
        }
        double rec = 0.0;
        for (size_t i = (size_t) n; i < (size_t) (frames * n); ++i)
        {
            rec = std::max (rec, (double) std::abs (out[i] - sig[i]));
            sigEnergy += (double) sig[i] * sig[i];
        }
        CHECK (rec < 1.0e-4, "n %d: reconstruction is off by %g", n, rec);
        // Orthogonal: the coefficients carry the signal's energy (frames - 1 hops fully covered,
        // plus the half-covered ends).
        const double ratio = coeffEnergy / (sigEnergy * frames / (frames - 1));
        CHECK (ratio > 0.85 && ratio < 1.15, "n %d: coefficients carry %.3f of the energy", n, ratio);
    }
}

static void testLatencyAndTransparency()
{
    std::printf ("fixed latency, and nearly transparent at the top bitrate\n");
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const auto x = music (sr, 2.0);
        int lat = 0;
        for (int f = 0; f < kNumFrames; ++f)
        {
            auto e = make (sr, at (kMaxBitrate, f));
            if (f == 0)
                lat = e->latencySamples();
            CHECK (e->latencySamples() == lat, "%g Hz: latency moves with the frame (%d, not %d)", sr, e->latencySamples(), lat);
            const auto y = run (*e, x);
            const double snr = snrDb (x.l, y.l, lat, (size_t) (0.2 * sr));
            std::printf ("  %g Hz, %d-sample frames: %.1f dB signal to error at %g kbps\n", sr, e->hopSamples (f), snr, (double) kMaxBitrate);
            CHECK (snr > 25.0, "%g Hz frame %d: only %.1f dB signal to error at the top bitrate", sr, f, snr);
            // The output lines up with the input at the reported latency and nowhere else nearby.
            int best = 0;
            double bestSnr = -1.0e9;
            for (int d = lat - 40; d <= lat + 40; ++d)
                if (const double v = snrDb (x.l, y.l, d, (size_t) (0.2 * sr)); v > bestSnr)
                {
                    bestSnr = v;
                    best = d;
                }
            CHECK (best == lat, "%g Hz frame %d: lines up at %d, not %d", sr, f, best, lat);
        }
        CHECK (lat == 2 * hopFor (kNumFrames - 1, sr), "%g Hz: latency %d", sr, lat);
        CHECK (lat / sr < 0.05, "%g Hz: latency %.1f ms", sr, lat / sr * 1000.0);
    }
}

static void testBudget()
{
    std::printf ("the bit budget is kept, and fewer bits cost more\n");
    const double sr = 48000.0;
    const auto x = music (sr, 1.5);
    double lastSnr = 1.0e9;
    for (float kbps : { 320.0f, 128.0f, 64.0f, 32.0f, 16.0f, 8.0f })
    {
        auto e = make (sr, at (kbps));
        // Check every frame's spend, not just the last.
        struct Sink : FrameSink
        {
            Engine* e = nullptr;
            float worst = 0.0f;
            void pushFrame (const FrameView&) noexcept override { worst = std::max (worst, e->lastFrameBits() / e->frameBudget()); }
        } sink;
        sink.e = e.get();
        const auto y = run (*e, x, 256, &sink);
        const double snr = snrDb (x.l, y.l, e->latencySamples(), (size_t) (0.2 * sr));
        std::printf ("  %3g kbps: %.1f dB signal to error, the fullest frame spends %.2f of its budget\n", (double) kbps, snr, (double) sink.worst);
        CHECK (sink.worst <= 1.001f, "%g kbps: a frame spent %.2f of its budget", (double) kbps, (double) sink.worst);
        CHECK (snr < lastSnr + 0.5, "%g kbps: %.1f dB, better than the bitrate above (%.1f)", (double) kbps, snr, lastSnr);
        lastSnr = snr;
    }
    CHECK (lastSnr < 12.0, "8 kbps still reads %.1f dB: it should be audibly lossy", lastSnr);
}

static void testLowpassFollowsBitrate()
{
    std::printf ("the lowpass follows the bitrate\n");
    const double sr = 48000.0;
    CHECK (lowpassFor (32.0f) < lowpassFor (64.0f) && lowpassFor (64.0f) < lowpassFor (128.0f), "lowpass not rising with bitrate");
    for (float kbps : { 24.0f, 64.0f, 320.0f })
    {
        auto e = make (sr, at (kbps));
        const float cut = lowpassFor (kbps);
        // A tone each side of the cut-off, quiet enough that both are well worth coding.
        std::vector<float> x ((size_t) sr);
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = 0.3f * (float) (std::sin (2.0 * kPi * 0.7 * cut * (double) i / sr) + std::sin (2.0 * kPi * std::min (1.2 * cut, 23000.0) * (double) i / sr));
        const auto y = run (*e, mono (x));
        const size_t from = (size_t) (0.3 * sr);
        const double below = db (toneAmp (y.l, 0.7 * cut, sr, from)), above = db (toneAmp (y.l, std::min (1.2 * cut, 23000.0), sr, from));
        std::printf ("  %3g kbps, cut at %.0f Hz: %.1f dB below it, %.1f dB above\n", (double) kbps, (double) cut, below, above);
        CHECK (below > db (0.3) - 3.0, "%g kbps: the tone below the cut-off lost %.1f dB", (double) kbps, db (0.3) - below);
        if (1.2 * cut < 0.49 * sr)
            CHECK (above < db (0.3) - 40.0, "%g kbps: the tone above the cut-off is still at %.1f dB", (double) kbps, above);
    }
}

static void testLowCut()
{
    std::printf ("the low cut, before the codec\n");
    const double sr = 48000.0;
    // Tones an octave under and over the cut, at a bitrate that codes both cleanly.
    for (float cut : { 0.0f, 300.0f })
    {
        auto p = at (320.0f);
        p.lowCutHz = cut;
        auto e = make (sr, p);
        std::vector<float> x ((size_t) sr);
        for (size_t i = 0; i < x.size(); ++i)
            x[i] = 0.25f * (float) (std::sin (2.0 * kPi * 150.0 * (double) i / sr) + std::sin (2.0 * kPi * 1200.0 * (double) i / sr));
        const auto y = run (*e, mono (x));
        const size_t from = (size_t) (0.3 * sr);
        const double low = db (toneAmp (y.l, 150.0, sr, from)) - db (0.25), high = db (toneAmp (y.l, 1200.0, sr, from)) - db (0.25);
        std::printf ("  low cut %3.0f Hz: 150 Hz at %.1f dB, 1200 Hz at %.1f dB\n", (double) cut, low, high);
        CHECK (std::abs (high) < 0.5, "low cut %g: the tone above it moved %.1f dB", (double) cut, high);
        if (cut == 0.0f)
            CHECK (std::abs (low) < 0.5, "off, the low cut still takes %.1f dB off 150 Hz", -low);
        else
            CHECK (low < -20.0, "a 300 Hz low cut leaves 150 Hz at %.1f dB", low);

        // The dry is not filtered: at mix 0 the bass is all there.
        p.mix = 0.0f;
        auto dryE = make (sr, p);
        const auto dry = run (*dryE, mono (x));
        CHECK (std::abs (db (toneAmp (dry.l, 150.0, sr, from)) - db (0.25)) < 0.1, "low cut %g filters the dry", (double) cut);
    }
}

static void testCollapse()
{
    std::printf ("stereo collapse\n");
    const double sr = 48000.0;
    const auto x = music (sr, 1.0);
    for (float c : { 0.0f, 0.5f, 1.0f })
    {
        auto p = at (320.0f);
        p.collapse = c;
        auto e = make (sr, p);
        const auto y = run (*e, x);
        double side = 0.0, total = 0.0;
        for (size_t i = (size_t) (0.2 * sr); i < y.l.size(); ++i)
        {
            side += 0.25 * (y.l[i] - y.r[i]) * (y.l[i] - y.r[i]);
            total += 0.5 * (y.l[i] * y.l[i] + y.r[i] * y.r[i]);
        }
        const double share = side / total;
        std::printf ("  collapse %3.0f %%: side is %.4f of the energy\n", c * 100.0, share);
        if (c == 0.0f)
            CHECK (share > 0.01, "the width is lost with no collapse (%.4f)", share);
        if (c == 1.0f)
            CHECK (share < 1.0e-6, "full collapse leaves side (%.6f)", share);
    }
}

static void testLossAndSwirl()
{
    std::printf ("packet loss and swirl: as much as asked, and the same each run\n");
    const double sr = 48000.0;
    const auto x = music (sr, 3.0);
    struct Count : FrameSink
    {
        int frames = 0, lost = 0;
        float kept = 0.0f;
        void pushFrame (const FrameView& f) noexcept override { ++frames; lost += f.lost ? 1 : 0; kept += f.keptShare; }
    };
    for (float loss : { 0.0f, 0.1f, 0.3f })
    {
        auto p = at (128.0f, 2);
        p.loss = loss;
        auto a = make (sr, p), b = make (sr, p);
        Count count;
        const auto ya = run (*a, x, 256, &count), yb = run (*b, x, 333, nullptr, 2, &p);
        const double share = (double) count.lost / count.frames;
        std::printf ("  loss %2.0f %%: %.1f %% of %d frames lost\n", loss * 100.0, share * 100.0, count.frames);
        CHECK (std::abs (share - loss) < 0.04, "asked for %.0f %% loss, got %.1f %%", loss * 100.0, share * 100.0);
        CHECK (ya.l == yb.l, "loss %.0f %%: two runs differ (and with different blocks)", loss * 100.0);
    }
    double lastKept = 2.0;
    for (float swirl : { 0.0f, 0.5f, 1.0f })
    {
        auto p = at (96.0f);
        p.swirl = swirl;
        auto e = make (sr, p);
        Count count;
        run (*e, x, 256, &count);
        const double kept = (double) count.kept / count.frames;
        std::printf ("  swirl %3.0f %%: %.3f of the energy kept\n", swirl * 100.0, kept);
        CHECK (kept < lastKept, "swirl %.0f %% keeps %.3f, no less than less swirl", swirl * 100.0, kept);
        lastKept = kept;
    }
    // Below 2 kHz no band drops out: there swirl works by throwing away the quiet detail.
    const auto chord = music (sr, 1.0, false);
    double keptLow[2] = {};
    for (int i = 0; i < 2; ++i)
    {
        auto p = at (96.0f);
        p.swirl = (float) i;
        auto e = make (sr, p);
        Count count;
        run (*e, chord, 256, &count);
        keptLow[i] = (double) count.kept / count.frames;
    }
    std::printf ("  under 2 kHz: %.4f kept with no swirl, %.4f with full swirl\n", keptLow[0], keptLow[1]);
    CHECK (keptLow[1] < keptLow[0] - 0.002, "swirl throws away nothing under 2 kHz (%.4f, %.4f)", keptLow[0], keptLow[1]);
}

static void testMixAndListen()
{
    std::printf ("mix and listen to what is lost\n");
    const double sr = 48000.0;
    const auto x = music (sr, 1.0);
    auto p = at (24.0f);
    auto wetE = make (sr, p);
    const auto wet = run (*wetE, x);
    p.listenLost = true;
    auto lostE = make (sr, p);
    const auto lost = run (*lostE, x);
    const int lat = wetE->latencySamples();
    // What is lost and what is kept add up to the delayed input.
    double err = 0.0;
    for (size_t i = (size_t) lat; i < x.l.size(); ++i)
        err = std::max (err, (double) std::abs (wet.l[i] + lost.l[i] - x.l[i - (size_t) lat]));
    CHECK (err < 1.0e-4, "kept plus lost is off the input by %g", err);
    CHECK (energy (lost.l, (size_t) lat, x.l.size()) > 1.0e-3 * energy (x.l, 0, x.l.size()), "nothing is lost at 24 kbps");

    p = at (24.0f);
    p.mix = 0.0f;
    auto dryE = make (sr, p);
    const auto dry = run (*dryE, x);
    CHECK (snrDb (x.l, dry.l, lat, (size_t) lat) > 100.0, "mix 0 is not the delayed dry");
}

static double roughness (const std::vector<float>& x, size_t from, size_t to)
{
    double worst = 0.0;
    for (size_t i = from + 2; i < to; ++i)
        worst = std::max (worst, (double) std::abs (x[i] - 2.0f * x[i - 1] + x[i - 2]));
    return worst;
}

static EngineParams typed (Type t)
{
    EngineParams p = at (192.0f);
    p.type = t;
    if (t == Type::glitch)
        p.skips = p.stutter = 0.0f;
    return p;
}

static void testTypes()
{
    std::printf ("sampler and glitch types\n");
    const double sr = 48000.0;
    const auto x = music (sr, 2.0);
    const size_t from = (size_t) (0.3 * sr);

    // A glitch with nothing on is the input, delayed by the same latency.
    {
        auto e = make (sr, typed (Type::glitch));
        const int d = e->latencySamples();
        const auto y = run (*e, x);
        CHECK (snrDb (x.l, y.l, d, from) > 90.0 && snrDb (x.r, y.r, d, from) > 90.0, "glitch with nothing on: SNR %.1f / %.1f dB",
               snrDb (x.l, y.l, d, from), snrDb (x.r, y.r, d, from));
    }

    // The sampler lines up with the dry too.
    {
        EngineParams p = typed (Type::sampler);
        p.bits = kMaxBits;
        p.rateHz = kMaxRateHz;
        p.aliasing = 1.0f;
        p.drive = 0.0f;
        auto e = make (sr, p);
        const int d = e->latencySamples();
        const auto y = run (*e, x);
        const double on = snrDb (x.l, y.l, d, from), off = snrDb (x.l, y.l, d + 16, from);
        CHECK (on > 60.0 && on > off + 30.0, "16-bit sampler at the full rate: SNR %.1f dB aligned, %.1f dB off by 16", on, off);
    }

    // Fewer bits, more noise: about 6 dB a bit.
    auto bitsSnr = [&] (float bits)
    {
        EngineParams p = typed (Type::sampler);
        p.bits = bits;
        p.rateHz = kMaxRateHz;
        p.aliasing = 1.0f;
        p.drive = 0.0f;
        auto e = make (sr, p);
        const auto in = sine (997.0, sr, 1.0, 0.5f);
        const auto y = run (*e, mono (in));
        return snrDb (in, y.l, e->latencySamples(), from);
    };
    const double s4 = bitsSnr (4.0f), s8 = bitsSnr (8.0f), s12 = bitsSnr (12.0f);
    CHECK (s4 > 12.0 && s4 < 30.0 && s8 > s4 + 18.0 && s12 > s8 + 18.0 && s12 < 80.0, "bits: SNR %.1f / %.1f / %.1f dB at 4 / 8 / 12 bits", s4, s8, s12);

    // At a low rate, a high tone folds down; the filters keep most of it out.
    auto alias = [&] (float aliasing)
    {
        EngineParams p = typed (Type::sampler);
        p.bits = kMaxBits;
        p.rateHz = 8000.0f;
        p.aliasing = aliasing;
        p.drive = 0.0f;
        auto e = make (sr, p);
        const auto y = run (*e, mono (sine (7000.0, sr, 1.0, 0.5f)));
        return db (toneAmp (y.l, 1000.0, sr, from));
    };
    const double folded = alias (1.0f), filtered = alias (0.0f);
    CHECK (folded > -20.0 && filtered < folded - 15.0, "aliasing: the 1 kHz fold of 7 kHz at %.1f dB left in, %.1f dB filtered", folded, filtered);

    // The display hears what the sampler threw away, and where its Nyquist is.
    {
        struct Sink : FrameSink
        {
            float kept = 1.0f, cutoff = 0.0f;
            int frames = 0, lost = 0;
            void pushFrame (const FrameView& f) noexcept override { kept = f.keptShare; cutoff = f.cutoffHz; ++frames; lost += f.lost ? 1 : 0; }
        } sink;
        EngineParams p = typed (Type::sampler);
        p.bits = 4.0f;
        p.rateHz = 11000.0f;
        auto e = make (sr, p);
        run (*e, x, 256, &sink);
        CHECK (sink.frames > 0 && sink.kept < 0.99f && std::abs (sink.cutoff - 5500.0f) < 50.0f, "sampler display: kept %.3f, edge %.0f Hz", sink.kept, sink.cutoff);

        Sink glitchSink;
        EngineParams g = typed (Type::glitch);
        g.skips = 1.0f;
        auto ge = make (sr, g);
        run (*ge, x, 256, &glitchSink);
        CHECK (glitchSink.lost > 0 && glitchSink.cutoff == 0.0f, "glitch display: %d of %d frames glitched", glitchSink.lost, glitchSink.frames);
    }

    // A rate change glides: the sample-and-hold's steps are rougher at some rates than others, so
    // the glide is judged against the roughest rate it passes through, held still.
    {
        const auto in = sine (440.0, sr, 1.0, 0.3f);
        EngineParams p = typed (Type::sampler);
        p.aliasing = 0.0f;
        double steady = 0.0;
        for (float hz = 6000.0f; hz <= 26001.0f; hz *= 1.05f)
        {
            p.rateHz = hz;
            auto e = make (sr, p);
            const auto y = run (*e, mono (in));
            steady = std::max (steady, roughness (y.l, (size_t) (0.5 * sr), y.l.size()));
        }
        p.rateHz = 26000.0f;
        auto e = make (sr, p);
        Stereo y = mono (in);
        for (size_t done = 0; done < in.size(); done += 128)
        {
            if (done >= (size_t) (0.5 * sr))
                p.rateHz = 6000.0f;
            const int len = (int) std::min<size_t> (128, in.size() - done);
            float* ch[] = { y.l.data() + done, y.r.data() + done };
            e->setParams (p);
            e->process (ch, 2, len);
        }
        const double gliding = roughness (y.l, (size_t) (0.4 * sr), y.l.size());
        CHECK (gliding < 1.3 * steady, "sampler rate change: second difference %.4f, %.4f at the roughest steady rate", gliding, steady);
    }

    // Glitches are seeded, change the sound, and every jump is faded.
    {
        EngineParams p = typed (Type::glitch);
        p.skips = 1.0f;
        p.stutter = 1.0f;
        p.loss = 0.3f;
        p.glitchMs = 40.0f;
        auto a = make (sr, p);
        auto b = make (sr, p);
        const auto in = sine (440.0, sr, 2.0, 0.3f);
        const auto ya = run (*a, mono (in)), yb = run (*b, mono (in));
        CHECK (ya.l == yb.l, "glitch renders differ");
        CHECK (snrDb (in, ya.l, a->latencySamples(), from) < 10.0, "glitch changes too little: SNR %.1f dB", snrDb (in, ya.l, a->latencySamples(), from));
        const double rough = roughness (ya.l, from, ya.l.size());
        CHECK (rough < 0.02, "a glitch jump clicks: second difference %.4f", rough);
        int silent = 0;
        const size_t win = (size_t) (0.005 * sr);
        for (size_t i = from; i + win < ya.l.size(); i += win)
            silent += energy (ya.l, i, i + win) < 1e-6 ? 1 : 0;
        CHECK (silent > 10, "packet loss drops too little: %d silent 5 ms windows", silent);
    }
}

static void testNoClicks()
{
    std::printf ("no clicks on any change\n");
    const double sr = 48000.0;
    const auto in = sine (440.0, sr, 1.0, 0.3f);
    struct Change { const char* name; EngineParams from, to; };
    const EngineParams base = at (192.0f);
    auto with = [&] (auto f) { EngineParams p = base; f (p); return p; };
    const Change changes[] = {
        { "bitrate", base, with ([] (EngineParams& p) { p.bitrate = 48.0f; }) },
        { "frame shorter", base, with ([] (EngineParams& p) { p.frame = 0; }) },
        { "frame longer", with ([] (EngineParams& p) { p.frame = 1; }), base },
        { "collapse", base, with ([] (EngineParams& p) { p.collapse = 1.0f; }) },
        { "low cut on", base, with ([] (EngineParams& p) { p.lowCutHz = 300.0f; }) },
        { "low cut moved", with ([] (EngineParams& p) { p.lowCutHz = 60.0f; }), with ([] (EngineParams& p) { p.lowCutHz = kMaxLowCutHz; }) },
        // On the antiphase signal below, full collapse leaves silence: mix and listen then jump
        // between silence and the whole signal, where a missing glide would show.
        { "mix", with ([] (EngineParams& p) { p.collapse = 1.0f; }), with ([] (EngineParams& p) { p.collapse = 1.0f; p.mix = 0.0f; }) },
        { "codec to sampler", base, with ([] (EngineParams& p) { p.type = Type::sampler; p.aliasing = 0.0f; }) },
        { "sampler to glitch", with ([] (EngineParams& p) { p.type = Type::sampler; p.aliasing = 0.0f; }), with ([] (EngineParams& p) { p.type = Type::glitch; p.skips = p.stutter = 0.0f; }) },
        { "glitch to codec", with ([] (EngineParams& p) { p.type = Type::glitch; p.skips = p.stutter = 0.0f; }), base },
        { "listen", with ([] (EngineParams& p) { p.collapse = 1.0f; }), with ([] (EngineParams& p) { p.collapse = 1.0f; p.listenLost = true; }) },
    };
    for (const auto& c : changes)
    {
        auto e = make (sr, c.from);
        Stereo s = mono (in);
        if (c.from.collapse > 0.0f)
            for (auto& v : s.r)
                v = -v;
        const size_t switchAt = (size_t) (0.5 * sr);
        for (size_t done = 0; done < in.size(); done += 128)
        {
            if (done >= switchAt)
                e->setParams (c.to);
            const int len = (int) std::min<size_t> (128, in.size() - done);
            float* ch[] = { s.l.data() + done, s.r.data() + done };
            e->process (ch, 2, len);
        }
        const double before = roughness (s.l, switchAt - 4800, switchAt);
        const double after = roughness (s.l, switchAt + (size_t) (0.25 * sr), switchAt + (size_t) (0.35 * sr));
        const double during = roughness (s.l, switchAt, switchAt + (size_t) (0.25 * sr));
        // The listen is quiet on a well-coded sine: judge it against the sine's own roughness.
        const double floor = roughness (in, 1000, 5800);
        CHECK (during < 1.3 * std::max ({ before, after, floor }) + 1e-3, "%s: second difference %.4f during, %.4f / %.4f either side", c.name, during, before, after);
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
    struct Sink : FrameSink { void pushFrame (const FrameView&) noexcept override {} } sink;
    const long before = gAllocations.load();
    for (int b = 0; b < 800; ++b)
    {
        if (b % 5 == 0)
        {
            p.bitrate = kMinBitrate + (kMaxBitrate - kMinBitrate) * u (rng);
            p.frame = (int) (u (rng) * kNumFrames) % kNumFrames;
            p.swirl = u (rng);
            p.collapse = u (rng);
            p.loss = 0.5f * u (rng);
            p.mix = u (rng);
            p.listenLost = u (rng) > 0.8f;
            p.lowCutHz = u (rng) > 0.5f ? kMaxLowCutHz * u (rng) : 0.0f;
            p.type = (Type) ((int) (u (rng) * kNumTypes) % kNumTypes);
            p.bits = kMinBits + (kMaxBits - kMinBits) * u (rng);
            p.rateHz = kMinRateHz + (kMaxRateHz - kMinRateHz) * u (rng);
            p.aliasing = u (rng);
            p.drive = u (rng);
            p.glitchMs = kMinGlitchMs + (kMaxGlitchMs - kMinGlitchMs) * u (rng);
            p.skips = u (rng);
            p.stutter = u (rng);
            e->setParams (p);
        }
        for (int i = 0; i < 512; ++i)
        {
            l[(size_t) i] = 2.0f * s (rng);
            r[(size_t) i] = b % 7 == 0 ? 0.0f : 2.0f * s (rng);
        }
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
    const auto x = music (sr, 1.0);
    for (int f : { 0, 3 })
    {
        auto e = make (sr, at (64.0f, f));
        std::vector<float> l (512), r (512);
        const int blocks = (int) (10.0 * sr / 512);
        const auto t0 = std::chrono::steady_clock::now();
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < 512; ++i)
            {
                const size_t j = ((size_t) b * 512 + (size_t) i) % x.l.size();
                l[(size_t) i] = x.l[j];
                r[(size_t) i] = x.r[j];
            }
            float* ch[] = { l.data(), r.data() };
            e->process (ch, 2, 512);
        }
        const double seconds = std::chrono::duration<double> (std::chrono::steady_clock::now() - t0).count();
        std::printf ("benchmark: 10 s of stereo at 48 kHz, %d-sample frames, in %.1f ms (%.2f %% of one core)\n", e->hopSamples (f), seconds * 1000.0, seconds / 10.0 * 100.0);
    }
}

int main()
{
    testMdct();
    testLatencyAndTransparency();
    testBudget();
    testLowpassFollowsBitrate();
    testLowCut();
    testCollapse();
    testLossAndSwirl();
    testMixAndListen();
    testTypes();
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
