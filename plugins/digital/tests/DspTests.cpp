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

/** Something like a voice: a glottal pulse train with a gliding pitch, through three formants,
    in syllables, with an "s" (noise) now and then. Mono. */
static std::vector<float> voiceLike (double sr, double seconds)
{
    std::vector<float> x ((size_t) (sr * seconds));
    std::mt19937 rng (11);
    std::uniform_real_distribution<float> u (-1.0f, 1.0f);
    struct Resonator { double b1 = 0, b2 = 0, y1 = 0, y2 = 0; };
    Resonator formants[3];
    const double hz[] = { 700.0, 1200.0, 2600.0 }, bw[] = { 90.0, 110.0, 160.0 };
    for (int i = 0; i < 3; ++i)
    {
        const double r = std::exp (-kPi * bw[i] / sr);
        formants[i].b1 = 2.0 * r * std::cos (2.0 * kPi * hz[i] / sr);
        formants[i].b2 = -r * r;
    }
    double phase = 0.0, peak = 0.0;
    for (size_t i = 0; i < x.size(); ++i)
    {
        const double t = (double) i / sr;
        phase += (120.0 + 25.0 * std::sin (2.0 * kPi * 0.7 * t)) / sr;
        double v = 0.01 * u (rng);
        if (phase >= 1.0)
        {
            phase -= 1.0;
            v += 1.0;
        }
        for (auto& f : formants)
        {
            const double y = v + f.b1 * f.y1 + f.b2 * f.y2;
            f.y2 = f.y1;
            f.y1 = y;
            v = y;
        }
        v *= 0.55 + 0.45 * std::sin (2.0 * kPi * 3.0 * t);
        x[i] = (float) v;
        peak = std::max (peak, std::abs (v));
    }
    for (size_t i = 0; i < x.size(); ++i)
    {
        x[i] = (float) (0.3 * x[i] / peak);
        if (std::fmod ((double) i / sr, 0.4) < 0.08)
            x[i] += 0.05f * u (rng);
    }
    return x;
}

static EngineParams voiceAt (float kbps)
{
    EngineParams p = at (kbps);
    p.codec = CodecType::voice;
    return p;
}

/** The delay, near the latency, at which y best matches x, and the match there. */
static std::pair<int, double> bestAlignment (const std::vector<float>& x, const std::vector<float>& y, int around, size_t from)
{
    int best = around;
    double bestSnr = -1e9;
    for (int d = around - 48; d <= around + 48; ++d)
        if (const double v = snrDb (x, y, d, from); v > bestSnr)
        {
            bestSnr = v;
            best = d;
        }
    return { best, bestSnr };
}

static double highEnergy (const std::vector<float>& x, double hz, double sr, size_t from)
{
    // Steep, so the formants just below don't leak in: 72 dB an octave.
    std::array<Butterworth4<FilterMode::highpass>, 3> hp;
    for (auto& f : hp)
        f.setCutoff (prewarp (hz, sr));
    double e = 0.0;
    for (size_t i = 0; i < x.size(); ++i)
    {
        const float v = hp[2].process (hp[1].process (hp[0].process (x[i])));
        if (i >= from)
            e += (double) v * v;
    }
    return e;
}

static void testVoice()
{
    std::printf ("voice: a speech codec\n");
    for (double sr : { 44100.0, 48000.0, 96000.0 })
    {
        const auto x = voiceLike (sr, 2.0);
        const size_t from = (size_t) (0.5 * sr);
        auto render = [&] (float kbps)
        {
            auto e = make (sr, voiceAt (kbps));
            return run (*e, mono (x));
        };
        const int latency = make (sr, voiceAt (64.0f))->latencySamples();

        // Lined up with everything else, so Mix and Lost work.
        const auto wide = render (64.0f);
        const auto [delay, match] = bestAlignment (x, wide.l, latency, from);
        std::printf ("  %.0f Hz: lined up %+d samples from the latency, %.1f dB at 64 kbps\n", sr, delay - latency, match);
        CHECK (std::abs (delay - latency) <= 3, "voice at %.0f Hz is %+d samples off the latency", sr, delay - latency);

        // One channel, as calls are.
        bool same = true;
        for (size_t i = 0; i < wide.l.size(); ++i)
            same = same && wide.l[i] == wide.r[i];
        CHECK (same, "voice is not mono");

        if (sr != 48000.0)
            continue;
        // Fewer bits, worse: the match falls with the bitrate.
        double last = 1e9;
        for (float kbps : { 320.0f, 64.0f, 24.0f, 12.0f, 6.0f })
        {
            const double m = bestAlignment (x, render (kbps).l, latency, from).second;
            std::printf ("  %3.0f kbps: %.1f dB\n", kbps, m);
            CHECK (m < last + 0.5, "voice at %.0f kbps (%.1f dB) is better than at more bits (%.1f dB)", kbps, m, last);
            last = m;
        }
        // A phone line below 14 kbps, wideband above.
        // The share of each sound's energy above 5 kHz: next to nothing on a phone line, and far
        // more on a wideband one, which reaches 7 kHz.
        auto share = [&] (const std::vector<float>& y) { return 10.0 * std::log10 (highEnergy (y, 5000.0, sr, from) / energy (y, from, y.size()) + 1e-30); };
        const double inShare = share (x), narrow = share (render (8.0f).l), wideShare = share (render (24.0f).l);
        std::printf ("  above 5 kHz: %.1f dB of the input, %.1f dB at 8 kbps, %.1f dB at 24 kbps\n", inShare, narrow, wideShare);
        CHECK (narrow < -45.0 && wideShare > narrow + 30.0, "voice bandwidth: %.1f dB narrow, %.1f dB wide, input %.1f dB", narrow, wideShare, inShare);
    }

    // The bit budget is kept, by the same count the coder uses.
    for (float kbps : { 6.0f, 8.0f, 12.0f, 24.0f, 64.0f, 320.0f })
    {
        VoiceCodec v;
        v.prepare (48000.0);
        const auto x = voiceLike (48000.0, 0.3);
        EngineParams p = voiceAt (kbps);
        for (float s : x)
            v.process (s, p);
        CHECK (v.lastBits() <= v.budgetBits (kbps), "voice at %.0f kbps spends %.0f bits of %.0f", kbps, v.lastBits(), v.budgetBits (kbps));
    }

    // Lost frames are concealed, and the same each run.
    auto lossy = voiceAt (12.0f);
    lossy.loss = 0.3f;
    const auto x = voiceLike (48000.0, 1.0);
    auto a = make (48000.0, lossy), b = make (48000.0, lossy);
    const auto ya = run (*a, mono (x)), yb = run (*b, mono (x));
    CHECK (ya.l == yb.l, "voice loss differs between runs");
    const auto clean = run (*make (48000.0, voiceAt (12.0f)), mono (x));
    CHECK (ya.l != clean.l, "voice loss changes nothing");
}

static void testSpeaker()
{
    std::printf ("played on a speaker\n");
    const double sr = 48000.0;
    auto gain = [&] (Device d, double hz)
    {
        EngineParams p = at (320.0f);
        p.speaker = d;
        auto e = make (sr, p);
        const auto y = run (*e, mono (sine (hz, sr, 0.6, 0.05f)));
        return db (toneAmp (y.l, hz, sr, (size_t) (0.3 * sr)) / 0.05);
    };
    const double phoneLow = gain (Device::phone, 100.0), phoneMid = gain (Device::phone, 2500.0);
    const double laptopLow = gain (Device::laptop, 100.0), laptopMid = gain (Device::laptop, 2200.0);
    const double carLow = gain (Device::car, 70.0), carMid = gain (Device::car, 1000.0);
    std::printf ("  phone %.1f / %.1f dB, laptop %.1f / %.1f dB, car %.1f / %.1f dB (low / mid)\n", phoneLow, phoneMid, laptopLow, laptopMid, carLow, carMid);
    CHECK (phoneLow < phoneMid - 30.0, "a phone keeps too much low end");
    CHECK (laptopLow < laptopMid - 15.0 && laptopLow > phoneLow, "a laptop's low end");
    CHECK (carLow > carMid + 5.0, "a car has no boom");
    CHECK (std::abs (gain (Device::off, 1000.0)) < 0.2, "off changes the sound");

    // What is lost stays the codec's: listening to it ignores the speaker.
    EngineParams p = at (48.0f);
    p.listenLost = true;
    const auto x = music (sr, 0.5);
    const auto plain = run (*make (sr, p), x);
    p.speaker = Device::phone;
    const auto played = run (*make (sr, p), x);
    double most = 0.0;
    for (size_t i = 0; i < plain.l.size(); ++i)
        most = std::max (most, (double) std::abs (plain.l[i] - played.l[i]));
    CHECK (most < 1.0e-6, "the speaker changes what is lost, by up to %.2g", most);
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
        { "listen", with ([] (EngineParams& p) { p.collapse = 1.0f; }), with ([] (EngineParams& p) { p.collapse = 1.0f; p.listenLost = true; }) },
        { "music to voice", base, with ([] (EngineParams& p) { p.codec = CodecType::voice; }) },
        { "voice to music", with ([] (EngineParams& p) { p.codec = CodecType::voice; }), base },
        { "voice narrow to wide", with ([] (EngineParams& p) { p.codec = CodecType::voice; p.bitrate = 8.0f; }), with ([] (EngineParams& p) { p.codec = CodecType::voice; p.bitrate = 24.0f; }) },
        { "speaker on", base, with ([] (EngineParams& p) { p.speaker = Device::phone; }) },
        { "speaker changed", with ([] (EngineParams& p) { p.speaker = Device::phone; }), with ([] (EngineParams& p) { p.speaker = Device::car; }) },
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
            p.codec = (CodecType) ((int) (u (rng) * kNumCodecs) % kNumCodecs);
            p.speaker = (Device) ((int) (u (rng) * kNumDevices) % kNumDevices);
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
    for (int f : { 0, 3, -1 })
    {
        // -1: Voice, played on a phone.
        EngineParams p = at (64.0f, std::max (f, 0));
        if (f < 0)
        {
            p.codec = CodecType::voice;
            p.bitrate = 24.0f;
            p.speaker = Device::phone;
        }
        auto e = make (sr, p);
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
        if (f < 0)
            std::printf ("benchmark: 10 s of stereo at 48 kHz, Voice on a phone, in %.1f ms (%.2f %% of one core)\n", seconds * 1000.0, seconds / 10.0 * 100.0);
        else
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
    testVoice();
    testSpeaker();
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
