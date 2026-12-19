// Tide Echo — DSP tests and benchmark. Needs no JUCE:
//   c++ -std=c++20 -O2 -I Source tests/DspTests.cpp -o dsp_tests && ./dsp_tests
// SPDX-License-Identifier: GPL-3.0-or-later

#include "dsp/Engine.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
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

/** Wet only, no filters, no ducking: the bare echo. */
static EngineParams bare()
{
    EngineParams p;
    p.sync = false;
    p.timeMs = 100.0f;
    p.feedback = 0.5f;
    p.lowCutOn = p.highCutOn = false;
    p.mix = 1.0f;
    return p;
}

struct Stereo
{
    std::vector<float> l, r;
};

/** Runs stereo input through a fresh engine in blocks of `block`; optional key signal. */
static Stereo run (const EngineParams& p, Stereo in, double sr = 48000.0, int block = 256, const Stereo* key = nullptr)
{
    Engine e;
    e.prepare (sr);
    e.setParams (p);
    const int n = (int) in.l.size();
    for (int start = 0; start < n; start += block)
    {
        const int len = std::min (block, n - start);
        float* ch[] = { in.l.data() + start, in.r.data() + start };
        const float* kc[] = { key ? key->l.data() + start : nullptr, key ? key->r.data() + start : nullptr };
        EngineMeters m;
        e.process (ch, 2, key ? kc : nullptr, key ? 2 : 0, len, m);
    }
    return in;
}

static Stereo impulse (int n, float left = 1.0f, float right = 1.0f)
{
    Stereo s { std::vector<float> ((size_t) n, 0.0f), std::vector<float> ((size_t) n, 0.0f) };
    s.l[0] = left;
    s.r[0] = right;
    return s;
}

static float rmsDb (const std::vector<float>& x, int from, int to)
{
    double acc = 0.0;
    for (int i = from; i < to; ++i) acc += (double) x[(size_t) i] * x[(size_t) i];
    return (float) (10.0 * std::log10 (acc / (to - from) + 1e-30));
}

/** Checks that an impulse response holds exactly the taps Engine::taps() predicts, and nothing else. */
static void checkMatchesTaps (const EngineParams& p, const Stereo& out, double sr, const char* what)
{
    Engine::Tap taps[64];
    const float seconds = (float) out.l.size() / (float) sr;
    const int count = Engine::taps (p, seconds - 0.001f, taps, 64);
    std::vector<float> expectL (out.l.size(), 0.0f), expectR (out.r.size(), 0.0f);
    for (int i = 0; i < count; ++i)
    {
        const auto at = (size_t) std::lround (taps[i].seconds * sr);
        (taps[i].channel == 0 ? expectL : expectR)[at] += taps[i].gain;
    }
    float worst = 0.0f;
    for (size_t i = 0; i < out.l.size(); ++i)
        worst = std::max ({ worst, std::abs (out.l[i] - expectL[i]), std::abs (out.r[i] - expectR[i]) });
    CHECK (count > 2, "%s: expected several taps, got %d", what, count);
    CHECK (worst < 2.0e-3f, "%s: impulse response differs from the predicted taps by %.4f", what, worst);
}

static void testStereoRepeats()
{
    std::printf ("stereo repeats land where and as loud as predicted\n");
    auto p = bare();
    p.offset = 0.25f; // right at 125 ms
    p.width = 1.0f;
    const auto out = run (p, impulse (48000));
    std::printf ("  L at 100 ms %.3f, 200 ms %.3f; R at 125 ms %.3f\n", out.l[4800], out.l[9600], out.r[6000]);
    checkMatchesTaps (p, out, 48000.0, "stereo");
}

static void testPingPong()
{
    std::printf ("ping-pong alternates L, R, L… with the offset on the right\n");
    auto p = bare();
    p.mode = Mode::pingPong;
    p.offset = -0.2f;
    p.feedback = 0.7f;
    const auto out = run (p, impulse (48000));
    std::printf ("  L 100 ms %.3f, R 180 ms %.3f, L 280 ms %.3f\n", out.l[4800], out.r[8640], out.l[13440]);
    checkMatchesTaps (p, out, 48000.0, "ping-pong");
}

static void testTempoSync()
{
    std::printf ("tempo sync follows the host tempo\n");
    EngineParams p;
    p.sync = true;
    p.note = 10; // 1/8 dotted
    p.bpm = 120.0f;
    const auto a = Engine::delayTimes (p);
    p.bpm = 90.0f;
    const auto b = Engine::delayTimes (p);
    p.note = 11; // 1/4
    p.bpm = 30.0f;
    const auto c = Engine::delayTimes (p); // 2000 ms
    p.note = 17; // 1/1 at 30 bpm: 8 s, longer than the lines
    const auto d = Engine::delayTimes (p);
    std::printf ("  1/8D @120 %.1f ms, @90 %.1f ms; 1/4 @30 %.0f ms; 1/1 @30 %.0f ms (clamped)\n", a.leftMs, b.leftMs, c.leftMs, d.leftMs);
    CHECK (std::abs (a.leftMs - 375.0f) < 0.01f, "1/8D at 120 bpm should be 375 ms");
    CHECK (std::abs (b.leftMs - 500.0f) < 0.01f, "1/8D at 90 bpm should be 500 ms");
    CHECK (std::abs (c.leftMs - 2000.0f) < 0.01f, "1/4 at 30 bpm should be 2000 ms");
    CHECK (d.leftMs == Engine::kMaxDelayMs, "too long a time must clamp to the line length");
    for (size_t i = 1; i < kNoteBeats.size(); ++i)
        CHECK (kNoteBeats[i] > kNoteBeats[i - 1], "note values must run shortest to longest");
}

static void testSampleRateIndependence()
{
    std::printf ("delay time and duck release are sample-rate independent\n");
    for (double sr : { 44100.0, 96000.0, 192000.0 })
    {
        auto p = bare();
        p.timeMs = 250.0f;
        p.feedback = 0.0f;
        const int n = (int) (sr * 0.4);
        const auto out = run (p, impulse (n), sr);
        int peak = 0;
        for (int i = 1; i < n; ++i)
            if (std::abs (out.l[(size_t) i]) > std::abs (out.l[(size_t) peak])) peak = i;
        const double ms = peak / sr * 1000.0;
        CHECK (std::abs (ms - 250.0) < 0.05, "at %.0f Hz the repeat lands at %.3f ms", sr, ms);
    }

    // Duck release: time for the repeats to come back to -3 dB of the depth after the dry stops.
    auto releaseMs = [] (double sr) {
        auto p = bare();
        p.timeMs = 1.0f;
        p.feedback = 0.0f;
        p.duckDb = 24.0f;
        p.duckThresholdDb = -40.0f;
        p.duckReleaseMs = 200.0f;
        Engine e;
        e.prepare (sr);
        e.setParams (p);
        const int n = (int) (sr * 0.8), stop = (int) (sr * 0.3);
        for (int i = 0; i < n; ++i)
        {
            float l = i < stop ? 0.5f : 0.0f, r = l;
            float* ch[] = { &l, &r };
            EngineMeters m;
            e.process (ch, 2, nullptr, 0, 1, m);
            if (i > stop && m.maxDuckDb < 24.0f / std::exp (1.0f))
                return (i - stop) / sr * 1000.0;
        }
        return -1.0;
    };
    const double r44 = releaseMs (44100.0), r192 = releaseMs (192000.0);
    std::printf ("  duck back to 1/e of 24 dB: 44.1k %.1f ms, 192k %.1f ms\n", r44, r192);
    // The smoothstep curve sits on top of the one-pole, so this is not exactly 200 ms; it must not move with the rate.
    CHECK (r44 > 0.0 && std::abs (r44 - r192) < 1.0, "duck release drifts with sample rate");
}

static void testFeedbackFilters()
{
    std::printf ("each repeat is filtered once more than the one before\n");
    auto p = bare();
    p.timeMs = 200.0f;
    p.feedback = 0.9f;
    p.highCutOn = true;
    p.highCutHz = 2000.0f;
    p.lowCutOn = true;
    p.lowCutHz = 100.0f;

    // Level of repeat n of a steady tone burst, relative to the dry burst.
    auto repeatDb = [&] (double freq, int repeat) {
        const double sr = 48000.0;
        const int n = (int) (sr * 1.2), burst = (int) (sr * 0.1);
        Stereo in { std::vector<float> ((size_t) n, 0.0f), std::vector<float> ((size_t) n, 0.0f) };
        for (int i = 0; i < burst; ++i)
            in.l[(size_t) i] = in.r[(size_t) i] = 0.5f * (float) std::sin (2.0 * kPi * freq * i / sr);
        const auto out = run (p, in, sr);
        const int from = (int) (sr * 0.2 * repeat) + burst / 4, to = from + burst / 2;
        return rmsDb (out.l, from, to) - rmsDb (in.l, burst / 4, burst / 4 + burst / 2);
    };

    const float mid1 = repeatDb (500.0, 1), mid3 = repeatDb (500.0, 3);
    const float top1 = repeatDb (6000.0, 1), top3 = repeatDb (6000.0, 3);
    const float low1 = repeatDb (40.0, 1);
    // Expected: H(6 kHz) of a 2 kHz Butterworth low-pass is -19.1 dB per pass, plus the feedback (-0.9 dB per repeat).
    const float lpPass = 20.0f * std::log10 (Svf::lowpassMagnitude (3.0f));
    std::printf ("  500 Hz: 1st %.1f dB, 3rd %.1f dB; 6 kHz: 1st %.1f dB, 3rd %.1f dB (%.1f dB per pass); 40 Hz 1st %.1f dB\n",
                 mid1, mid3, top1, top3, lpPass, low1);
    CHECK (std::abs (mid1) < 0.5f, "500 Hz should pass the first repeat almost untouched (%.2f dB)", mid1);
    CHECK (std::abs (mid3 - 2.0f * gainToDb (0.9f)) < 1.0f, "500 Hz third repeat should only lose the feedback (%.2f dB)", mid3);
    CHECK (std::abs (top1 - lpPass) < 1.5f, "6 kHz first repeat should lose one filter pass");
    CHECK (std::abs (top3 - (3.0f * lpPass + 2.0f * gainToDb (0.9f))) < 3.0f, "6 kHz third repeat should lose three passes");
    CHECK (low1 < -6.0f, "40 Hz should be cut by the low cut (%.1f dB)", low1);
}

static void testDucking()
{
    std::printf ("ducking pulls the repeats down under the dry signal or the key\n");
    auto p = bare();
    p.timeMs = 50.0f;
    p.feedback = 0.8f;
    p.duckDb = 20.0f;
    p.duckThresholdDb = -30.0f;
    p.duckReleaseMs = 100.0f;
    p.mix = 0.5f; // dry and wet both at unity

    const double sr = 48000.0;
    const int n = (int) (sr * 2.0), stop = (int) sr;
    Stereo in { std::vector<float> ((size_t) n, 0.0f), std::vector<float> ((size_t) n, 0.0f) };
    for (int i = 0; i < stop; ++i)
        in.l[(size_t) i] = in.r[(size_t) i] = 0.25f * (float) std::sin (2.0 * kPi * 440.0 * i / sr);

    auto undDucked = p;
    undDucked.duckDb = 0.0f;
    const auto plain = run (undDucked, in, sr);
    const auto ducked = run (p, in, sr);

    // While the dry plays (it is 18 dB over the threshold: full depth), the repeats sit 20 dB lower.
    // Compare the output minus the dry: that is the wet signal alone.
    auto wetDb = [&] (const Stereo& out, int from, int to) {
        std::vector<float> wet ((size_t) n);
        for (int i = 0; i < n; ++i) wet[(size_t) i] = out.l[(size_t) i] - in.l[(size_t) i];
        return rmsDb (wet, from, to);
    };
    const float during = wetDb (ducked, stop / 2, stop) - wetDb (plain, stop / 2, stop);
    const float after = wetDb (ducked, stop + (int) (0.6 * sr), stop + (int) (0.7 * sr)) - wetDb (plain, stop + (int) (0.6 * sr), stop + (int) (0.7 * sr));
    std::printf ("  while playing %.1f dB, 600 ms after it stops %.2f dB\n", during, after);
    CHECK (std::abs (during + 20.0f) < 0.5f, "repeats should be 20 dB down while the dry plays");
    CHECK (std::abs (after) < 0.5f, "repeats should come back once the dry stops");

    // External key: the dry no longer ducks; a loud key does.
    p.external = true;
    Stereo key { std::vector<float> ((size_t) n, 0.0f), std::vector<float> ((size_t) n, 0.0f) };
    const auto selfOnly = run (p, in, sr, 256, &key);
    const float silentKey = wetDb (selfOnly, stop / 2, stop) - wetDb (plain, stop / 2, stop);
    for (int i = 0; i < n; ++i) key.l[(size_t) i] = key.r[(size_t) i] = 0.5f * (float) std::sin (2.0 * kPi * 100.0 * i / sr);
    const auto keyed = run (p, in, sr, 256, &key);
    const float loudKey = wetDb (keyed, stop / 2, stop) - wetDb (plain, stop / 2, stop);
    std::printf ("  external: silent key %.2f dB, loud key %.1f dB\n", silentKey, loudKey);
    CHECK (std::abs (silentKey) < 0.1f, "with an external key the dry signal must not duck");
    CHECK (std::abs (loudKey + 20.0f) < 0.5f, "a loud key should duck by the full depth");
}

static void testMixAndWidth()
{
    std::printf ("mix 0 is the dry signal exactly; width 0 makes the repeats mono\n");
    auto p = bare();
    p.mix = 0.0f;
    const int n = 9600;
    Stereo in { std::vector<float> ((size_t) n), std::vector<float> ((size_t) n) };
    uint32_t seed = 7;
    for (int i = 0; i < n; ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        in.l[(size_t) i] = (float) (int32_t) seed * 4.6566e-10f * 0.5f;
        in.r[(size_t) i] = 0.3f * in.l[(size_t) i];
    }
    const auto dry = run (p, in);
    float worst = 0.0f;
    for (int i = 0; i < n; ++i) worst = std::max (worst, std::abs (dry.l[(size_t) i] - in.l[(size_t) i]));
    CHECK (worst == 0.0f, "mix 0 must pass the dry signal untouched (off by %g)", worst);

    p.mix = 1.0f;
    p.width = 0.0f;
    const auto mono = run (p, in);
    worst = 0.0f;
    for (int i = 0; i < n; ++i) worst = std::max (worst, std::abs (mono.l[(size_t) i] - mono.r[(size_t) i]));
    CHECK (worst < 1.0e-6f, "width 0 should give identical channels (off by %g)", worst);

    float d, w;
    Engine::mixGains (0.5f, d, w);
    CHECK (d == 1.0f && w == 1.0f, "50 %% mix should keep dry and wet at unity");
}

static void testNoZipper()
{
    std::printf ("parameter jumps glide or crossfade instead of clicking\n");
    // A low sine through the echo; every parameter jumps mid-way. A click is a sudden step in the
    // signal, which shows up as a large second difference; level changes and smooth fades barely
    // move it. A 110 Hz sine at 0.4 has a second difference of at most 8e-5, and the dry plus
    // the repeats stay below 2.0, so anything near 1e-3 is a step.
    const double sr = 48000.0;
    const int n = (int) (sr * 1.5), block = 128, jump = (int) (sr * 0.75) / block * block;
    auto sine = [&] (int i) {
        // Faded in, so the onset itself is no step that echoes back.
        const double fadeIn = std::min (1.0, i / (0.1 * sr));
        return 0.4f * (float) (std::sin (2.0 * kPi * 110.0 * i / sr) * fadeIn * fadeIn * (3.0 - 2.0 * fadeIn));
    };
    constexpr float kLimit = 1.0e-3f;
    // The ducker's 5 ms attack is a fast fade by design, as in any compressor; an instant
    // 40 dB step would measure about 0.5.
    constexpr float kDuckLimit = 0.02f;

    struct Change { const char* name; void (*apply) (EngineParams&); };
    const Change changes[] {
        { "time jump", [] (EngineParams& p) { p.timeMs = 900.0f; } },
        { "time nudge", [] (EngineParams& p) { p.timeMs = 320.0f; } }, // glides
        { "sync", [] (EngineParams& p) { p.sync = true; p.note = 17; } },
        { "offset", [] (EngineParams& p) { p.offset = 0.5f; } },
        { "mode", [] (EngineParams& p) { p.mode = Mode::pingPong; } },
        { "feedback", [] (EngineParams& p) { p.feedback = 0.95f; } },
        { "mix", [] (EngineParams& p) { p.mix = 1.0f; } },
        { "width", [] (EngineParams& p) { p.width = 0.0f; } },
        { "low cut", [] (EngineParams& p) { p.lowCutOn = true; p.lowCutHz = 1000.0f; } },
        { "high cut", [] (EngineParams& p) { p.highCutOn = true; p.highCutHz = 200.0f; } },
        { "duck", [] (EngineParams& p) { p.duckDb = 40.0f; p.duckThresholdDb = -60.0f; } },
    };
    for (const auto& change : changes)
    {
        auto p = bare();
        p.mix = 0.5f;
        p.timeMs = 300.0f;
        p.offset = 0.1f; // the channels differ, so width and mode changes are audible
        Engine e;
        e.prepare (sr);
        std::vector<float> l ((size_t) block), r ((size_t) block);
        float y1 = 0.0f, y2 = 0.0f, worst = 0.0f, before = 0.0f;
        for (int start = 0; start < n; start += block)
        {
            if (start == jump)
            {
                before = worst;
                change.apply (p);
            }
            e.setParams (p);
            for (int i = 0; i < block; ++i) l[(size_t) i] = r[(size_t) i] = sine (start + i);
            float* ch[] = { l.data(), r.data() };
            EngineMeters m;
            e.process (ch, 2, nullptr, 0, block, m);
            for (int i = 0; i < block; ++i)
            {
                const float y = l[(size_t) i] + r[(size_t) i];
                if (start + i > (int) (0.7 * sr)) // past the first repeats arriving out of silence
                    worst = std::max (worst, std::abs (y - 2.0f * y1 + y2));
                y2 = y1;
                y1 = y;
            }
        }
        std::printf ("  %-10s second difference %.5f (before the jump %.5f)\n", change.name, worst, before);
        const float limit = std::string_view (change.name) == "duck" ? kDuckLimit : kLimit;
        CHECK (worst < limit, "%s: a jump clicks (second difference %.5f)", change.name, worst);
    }
}

static void testStableAtFullFeedback()
{
    std::printf ("full feedback stays bounded\n");
    auto p = bare();
    p.feedback = 1.0f;
    p.timeMs = 37.0f;
    p.mode = Mode::pingPong;
    const double sr = 48000.0;
    const int n = (int) (sr * 10.0);
    Stereo in { std::vector<float> ((size_t) n), std::vector<float> ((size_t) n) };
    uint32_t seed = 3;
    for (int i = 0; i < n; ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        in.l[(size_t) i] = in.r[(size_t) i] = (float) (int32_t) seed * 4.6566e-10f; // full-scale noise for 10 s
    }
    const auto out = run (p, in, sr);
    float peak = 0.0f;
    bool finite = true;
    for (int i = 0; i < n; ++i)
    {
        finite = finite && std::isfinite (out.l[(size_t) i]) && std::isfinite (out.r[(size_t) i]);
        peak = std::max ({ peak, std::abs (out.l[(size_t) i]), std::abs (out.r[(size_t) i]) });
    }
    std::printf ("  output peak after 10 s of full-scale noise: %.2f\n", peak);
    CHECK (finite, "output went non-finite");
    CHECK (peak <= 2.0f + 1.0e-3f, "the limiter should keep the repeats within 2.0 (got %.2f)", peak);
}

/** The largest wet rise (dB) in each block of a run. */
static std::vector<float> wetRises (const EngineParams& p, Stereo in, int block = 256)
{
    Engine e;
    e.prepare (48000.0);
    e.setParams (p);
    std::vector<float> rises;
    for (int start = 0; start < (int) in.l.size(); start += block)
    {
        const int len = std::min (block, (int) in.l.size() - start);
        float* ch[] = { in.l.data() + start, in.r.data() + start };
        EngineMeters m;
        e.process (ch, 2, nullptr, 0, len, m);
        rises.push_back (m.maxWetRiseDb);
    }
    return rises;
}

static void testWetRiseMeter()
{
    std::printf ("the wet rise meter jumps when a repeat starts and stays low on a held sound\n");
    // A 20 ms burst: its repeat arrives at 100 ms, block 18 of 256 samples.
    auto p = bare();
    p.feedback = 0.0f;
    Stereo burst { std::vector<float> (48000, 0.0f), std::vector<float> (48000, 0.0f) };
    for (int i = 0; i < 960; ++i)
        burst.l[(size_t) i] = burst.r[(size_t) i] = 0.5f * (float) std::sin (2.0 * 3.14159265 * 220.0 * i / 48000.0);
    const auto rises = wetRises (p, burst);
    float before = 0.0f, at = 0.0f;
    for (size_t b = 0; b < rises.size(); ++b)
    {
        auto& into = (b + 1) * 256 <= 4800 ? before : at; // block 18 already holds sample 4800
        into = std::max (into, rises[b]);
    }
    std::printf ("  before the repeat %.1f dB, at it %.1f dB\n", before, at);
    CHECK (before < 0.1f, "rise before any repeat: %.1f dB", before);
    CHECK (at > 12.0f, "a repeat out of silence should rise by more than 12 dB, got %.1f", at);

    // A held tone, echoed with feedback: once the repeats have built up, no more rises.
    p.feedback = 0.5f;
    Stereo tone { std::vector<float> (96000), std::vector<float> (96000) };
    for (int i = 0; i < 96000; ++i)
        tone.l[(size_t) i] = tone.r[(size_t) i] = 0.3f * (float) std::sin (2.0 * 3.14159265 * 220.0 * i / 48000.0);
    const auto held = wetRises (p, tone);
    float late = 0.0f;
    for (size_t b = held.size() / 2; b < held.size(); ++b)
        late = std::max (late, held[b]);
    std::printf ("  held tone after 1 s %.1f dB\n", late);
    CHECK (late < 3.0f, "a held tone should not rise, got %.1f dB", late);
}

static void testNoAllocationsAndCpu()
{
    std::printf ("no allocations on the audio path; CPU cost\n");
    const double sr = 48000.0;
    EngineParams p;
    p.feedback = 0.8f;
    p.mode = Mode::pingPong;
    p.external = true;
    p.duckDb = 12.0f;
    p.offset = 0.1f;

    Engine e;
    e.prepare (sr);
    const int block = 256, seconds = 60;
    std::vector<float> l (block), r (block), kl (block), kr (block);
    uint32_t seed = 1;
    auto noise = [&] { seed = seed * 1664525u + 1013904223u; return (float) (int32_t) seed * 4.6566e-10f * 0.3f; };

    const long before = gAllocations.load();
    float acc = 0.0f;
    const auto t0 = std::chrono::steady_clock::now();
    const int blocks = (int) (seconds * sr / block);
    for (int b = 0; b < blocks; ++b)
    {
        for (int i = 0; i < block; ++i) { l[(size_t) i] = noise(); r[(size_t) i] = noise(); kl[(size_t) i] = noise(); kr[(size_t) i] = noise(); }
        p.sync = false;
        p.timeMs = 300.0f + 50.0f * (float) std::sin (b * 0.01); // keep automation moving
        p.highCutHz = 4000.0f + 2000.0f * (float) std::sin (b * 0.013);
        e.setParams (p);
        float* ch[] = { l.data(), r.data() };
        const float* kc[] = { kl.data(), kr.data() };
        EngineMeters m;
        e.process (ch, 2, kc, 2, block, m);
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
    testStereoRepeats();
    testPingPong();
    testTempoSync();
    testSampleRateIndependence();
    testFeedbackFilters();
    testDucking();
    testMixAndWidth();
    testNoZipper();
    testStableAtFullFeedback();
    testWetRiseMeter();
    testNoAllocationsAndCpu();
    std::printf (failures == 0 ? "\nAll DSP tests passed.\n" : "\n%d check(s) failed.\n", failures);
    return failures == 0 ? 0 : 1;
}
