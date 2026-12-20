// Tide suite — tests for the shared DSP in shared/tide_dsp. Needs no JUCE:
//   c++ -std=c++20 -O2 -I shared shared/tide_dsp/tests/DspTests.cpp -o dsp_tests && ./dsp_tests
// SPDX-License-Identifier: GPL-3.0-or-later

#include "tide_dsp/FractionalDelay.h"
#include "tide_dsp/Dynamics.h"
#include "tide_dsp/EqDesign.h" // with Filters.h: the shared headers must work together
#include "tide_dsp/Fft.h"
#include "tide_dsp/Filters.h"
#include "tide_dsp/Halfband.h"

#include <algorithm>
#include <complex>
#include <cstdio>
#include <vector>

static int failures = 0;
#define CHECK(cond, ...)                                                   \
    do {                                                                   \
        if (! (cond)) { ++failures; std::printf ("  FAIL: " __VA_ARGS__); std::printf ("\n"); } \
    } while (0)

using namespace tide::dsp;

static float magnitudeDbAt (const std::vector<float>& ir, double freq, double sr)
{
    std::complex<double> acc = 0.0;
    const double w = -2.0 * kPi * freq / sr;
    for (size_t n = 0; n < ir.size(); ++n)
        acc += (double) ir[n] * std::polar (1.0, w * (double) n);
    return (float) (20.0 * std::log10 (std::abs (acc) + 1e-30));
}

struct Split
{
    std::vector<float> low, high, sum, allpass;
};

static Split splitImpulse (int slope, double cutoff, double sr, int n = 1 << 14)
{
    LinkwitzRiley xo, ap;
    xo.setSlope (slope);
    ap.setSlope (slope);
    xo.setCutoff (prewarp (cutoff, sr));
    ap.setCutoff (prewarp (cutoff, sr));
    Split s { std::vector<float> ((size_t) n), std::vector<float> ((size_t) n), std::vector<float> ((size_t) n), std::vector<float> ((size_t) n) };
    for (int i = 0; i < n; ++i)
    {
        const float x = i == 0 ? 1.0f : 0.0f;
        float l, h;
        xo.split (x, l, h);
        s.low[(size_t) i] = l;
        s.high[(size_t) i] = h;
        s.sum[(size_t) i] = l + h;
        s.allpass[(size_t) i] = ap.allpass (x);
    }
    return s;
}

static void testCrossoverSumsToAllpass()
{
    std::printf ("Linkwitz-Riley bands sum flat, and allpass() matches their sum\n");
    const double sr = 48000.0;
    for (int slope = 0; slope < kNumCrossoverSlopes; ++slope)
    {
        const auto s = splitImpulse (slope, 1000.0, sr);
        float worstFlat = 0.0f, worstMatch = 0.0f;
        for (double f = 20.0; f < 20000.0; f *= 1.07)
            worstFlat = std::max (worstFlat, std::abs (magnitudeDbAt (s.sum, f, sr)));
        for (size_t i = 0; i < s.sum.size(); ++i)
            worstMatch = std::max (worstMatch, std::abs (s.sum[i] - s.allpass[i]));
        std::printf ("  %2d dB/oct: sum within %.4f dB of flat, allpass() off by %.2g\n", dbPerOctaveForSlope (slope), worstFlat, worstMatch);
        CHECK (worstFlat < 0.01f, "%d dB/oct sum deviates %.4f dB", dbPerOctaveForSlope (slope), worstFlat);
        CHECK (worstMatch < 1.0e-5f, "%d dB/oct allpass() differs from low + high", dbPerOctaveForSlope (slope));
    }
}

static void testMagnitudeHelpers()
{
    std::printf ("magnitude helpers match the filters (the displays rely on them)\n");
    const double sr = 48000.0;
    for (int slope = 0; slope < kNumCrossoverSlopes; ++slope)
    {
        const auto s = splitImpulse (slope, 1000.0, sr);
        float worst = 0.0f;
        for (double f : { 100.0, 300.0, 700.0, 1000.0, 1400.0, 3000.0 }) // below sr / 16
        {
            const float ratio = (float) (f / 1000.0);
            const float lp = 20.0f * std::log10 (LinkwitzRiley::lowpassMagnitude (ratio, slope));
            const float hp = 20.0f * std::log10 (LinkwitzRiley::highpassMagnitude (ratio, slope));
            // Bilinear warping bends the digital response away from the analog one toward Nyquist; stay well below it.
            if (lp > -60.0f) worst = std::max (worst, std::abs (lp - magnitudeDbAt (s.low, f, sr)));
            if (hp > -60.0f) worst = std::max (worst, std::abs (hp - magnitudeDbAt (s.high, f, sr)));
        }
        const float atCutoff = magnitudeDbAt (s.low, 1000.0, sr);
        std::printf ("  %2d dB/oct: helpers within %.2f dB; low band at the cutoff %.2f dB\n", dbPerOctaveForSlope (slope), worst, atCutoff);
        CHECK (worst < 0.5f, "%d dB/oct helpers are %.2f dB off", dbPerOctaveForSlope (slope), worst);
        CHECK (std::abs (atCutoff + 6.02f) < 0.05f, "a Linkwitz-Riley band should be -6 dB at its cutoff");
    }

    Butterworth4<FilterMode::highpass> hp;
    hp.setCutoff (prewarp (200.0, sr));
    std::vector<float> ir (1 << 14);
    for (size_t i = 0; i < ir.size(); ++i) ir[i] = hp.process (i == 0 ? 1.0f : 0.0f);
    const float at = magnitudeDbAt (ir, 200.0, sr), octaveBelow = magnitudeDbAt (ir, 100.0, sr);
    std::printf ("  Butterworth4 high-pass at 200 Hz: %.2f dB at the cutoff, %.1f dB an octave below\n", at, octaveBelow);
    CHECK (std::abs (at + 3.01f) < 0.05f, "Butterworth should be -3 dB at its cutoff");
    CHECK (std::abs (octaveBelow + 24.1f) < 0.5f, "24 dB/oct Butterworth should be about -24 dB an octave below");
}

static void testModulatedCutoffStaysStable()
{
    std::printf ("cutoff swept every sample stays bounded\n");
    const double sr = 44100.0;
    LinkwitzRiley xo;
    xo.setSlope (2);
    uint32_t seed = 9;
    float peak = 0.0f;
    for (int i = 0; i < (int) sr * 5; ++i)
    {
        const double hz = 60.0 * std::pow (300.0, 0.5 + 0.5 * std::sin (i * 2.0 * kPi * 7.0 / sr)); // 60 Hz to 18 kHz at 7 Hz
        xo.setCutoff (prewarp (hz, sr));
        seed = seed * 1664525u + 1013904223u;
        float l, h;
        xo.split ((float) (int32_t) seed * 4.6566e-10f, l, h);
        peak = std::max ({ peak, std::abs (l), std::abs (h) });
    }
    std::printf ("  peak %.2f\n", peak);
    CHECK (std::isfinite (peak) && peak < 4.0f, "a modulated crossover blew up (peak %.2f)", peak);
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

static void testGainSmootherTimes()
{
    std::printf ("gain smoother times are sample-rate independent\n");
    // Samples for a step to cover 1 - 1/e of the way, in ms.
    auto timeMs = [] (GainSmoother& s, float from, float to, double sr)
    {
        s.state = from;
        const float mark = to + (from - to) * 0.36788f;
        int n = 1;
        while ((to < from ? s.process (to) > mark : s.process (to) < mark) && n < 10000000)
            ++n;
        return n * 1000.0 / sr;
    };
    for (double sr : { 44100.0, 96000.0, 192000.0 })
    {
        GainSmoother s;
        s.setTimes (10.0f, 100.0f, sr);
        const double attack = timeMs (s, 0.0f, -10.0f, sr), release = timeMs (s, -10.0f, 0.0f, sr);
        std::printf ("  %.1f kHz: attack %.3f ms, release %.2f ms\n", sr / 1000.0, attack, release);
        CHECK (std::abs (attack - 10.0) < 0.05, "attack should take 10 ms");
        CHECK (std::abs (release - 100.0) < 0.1, "release should take 100 ms");
    }
}

static double bellDb (FilterType type, PhaseMode mode, double gainDb, double q, double fc, double sr, double hz)
{
    return bandResponseDb (makePrototype (type, gainDb, q, 0), type, mode, fc, sr, hz);
}

static void testBellDesign()
{
    std::printf ("EQ design: bells hit their gain, and a cut undoes a boost\n");
    const double sr = 48000.0;
    for (auto mode : { PhaseMode::minimum, PhaseMode::matched })
    {
        const double at = bellDb (FilterType::bell, mode, 6.0, 2.0, 1000.0, sr, 1000.0);
        const double far = bellDb (FilterType::bell, mode, 6.0, 2.0, 1000.0, sr, 100.0);
        const double flat = bellDb (FilterType::bell, mode, 0.0, 2.0, 1000.0, sr, 1234.0);
        CHECK (std::abs (at - 6.0) < 0.01, "bell should be +6 dB at its frequency (%.3f)", at);
        CHECK (std::abs (far) < 0.1, "bell should be near 0 dB three octaves away (%.3f)", far);
        CHECK (std::abs (flat) < 1e-9, "a 0 dB bell should be flat");
    }

    // The bilinear bell's cut is the inverse of its boost, so the two in series are flat.
    std::array<Coeffs, kMaxSections> boost, cut;
    designBand (makePrototype (FilterType::bell, 9.0, 1.5, 0), FilterType::bell, PhaseMode::minimum, 3000.0, sr, boost);
    designBand (makePrototype (FilterType::bell, -9.0, 1.5, 0), FilterType::bell, PhaseMode::minimum, 3000.0, sr, cut);
    double worst = 0.0;
    for (double hz = 20.0; hz < 20000.0; hz *= 1.1)
    {
        const double w = 2.0 * kPi * hz / sr;
        worst = std::max (worst, std::abs (10.0 * std::log10 (boost[0].magnitudeSquared (w) * cut[0].magnitudeSquared (w))));
    }
    std::printf ("  boost then cut: within %.2g dB\n", worst);
    CHECK (worst < 1e-6, "a cut should undo the same boost");

    // Near the top, matched keeps the analog shape where bilinear squeezes it.
    const double analog = 10.0 * std::log10 (makePrototype (FilterType::bell, 6.0, 1.0, 0).magnitudeSquared (20000.0 / 15000.0));
    const double matched = bellDb (FilterType::bell, PhaseMode::matched, 6.0, 1.0, 15000.0, sr, 20000.0);
    const double bilinear = bellDb (FilterType::bell, PhaseMode::minimum, 6.0, 1.0, 15000.0, sr, 20000.0);
    std::printf ("  15 kHz bell at 20 kHz: analog %.2f, matched %.2f, bilinear %.2f dB\n", analog, matched, bilinear);
    CHECK (std::abs (matched - analog) < std::abs (bilinear - analog), "matched should stay closer to analog near Nyquist");
}

static void testFft()
{
    std::printf ("FFT\n");
    for (int n : { 8, 256, 4096 })
    {
        Fft fft;
        fft.prepare (n);
        // A cosine at bin 3 lands only in bins 3 and n - 3, each with half its sum.
        std::vector<Fft::Complex> x ((size_t) n);
        for (int i = 0; i < n; ++i)
            x[(size_t) i] = (float) std::cos (2.0 * kPi * 3.0 * i / n);
        auto spectrum = x;
        fft.forward (spectrum.data());
        float leak = 0.0f;
        for (int k = 0; k < n; ++k)
            if (k != 3 && k != n - 3)
                leak = std::max (leak, std::abs (spectrum[(size_t) k]));
        CHECK (std::abs (std::abs (spectrum[3]) - 0.5f * (float) n) < 1.0e-3f * (float) n, "n %d: bin 3 is %g, not %g", n, (double) std::abs (spectrum[3]), 0.5 * n);
        CHECK (leak < 1.0e-3f * (float) n, "n %d: %g leaks outside bin 3", n, (double) leak);

        // Round trip, on a signal with every bin in use.
        for (int i = 0; i < n; ++i)
            x[(size_t) i] = Fft::Complex ((float) std::sin (0.37 * i * i), (float) std::cos (1.3 * i));
        auto y = x;
        fft.forward (y.data());
        fft.inverse (y.data());
        float err = 0.0f;
        for (int i = 0; i < n; ++i)
            err = std::max (err, std::abs (y[(size_t) i] - x[(size_t) i]));
        CHECK (err < 1.0e-4f, "n %d: round trip is off by %g", n, (double) err);
    }
}

static void testHalfband()
{
    std::printf ("half-band 2x stage\n");
    for (int taps : { 17, 63, 95 })
    {
        HalfbandStage stage;
        stage.prepare (halfband (taps, 8.0));
        const int d = stage.getCentre();
        // Up and back down: a tone well inside the passband returns unchanged, `centre` later.
        const double f = 0.1; // of the base rate
        const int n = 4000;
        std::vector<float> x ((size_t) n), y ((size_t) n);
        for (int i = 0; i < n; ++i)
            x[(size_t) i] = (float) std::sin (2.0 * kPi * f * i);
        for (int i = 0; i < n; ++i)
        {
            float a, b;
            stage.up (x[(size_t) i], a, b);
            y[(size_t) i] = stage.down2 (a, b);
        }
        float err = 0.0f;
        for (int i = 1000; i < n; ++i)
            err = std::max (err, std::abs (y[(size_t) i] - x[(size_t) (i - d)]));
        CHECK (err < (taps < 30 ? 2.0e-2f : 2.0e-3f), "%d taps: round trip is off by %g at its centre delay %d", taps, (double) err, d);
    }
}

static void testFractionalDelay()
{
    std::printf ("fractional delay line\n");
    FractionalDelay line;
    line.prepare (1000);
    const double f = 0.01; // of the rate: well below where the interpolation dulls
    float wholeErr = 0.0f, fracErr = 0.0f;
    for (int i = 0; i < 3000; ++i)
    {
        if (i > 1200)
        {
            const float whole = line.read (100.0f);
            const float frac = line.read (250.25f);
            wholeErr = std::max (wholeErr, std::abs (whole - (float) std::sin (2.0 * kPi * f * (i - 100))));
            fracErr = std::max (fracErr, std::abs (frac - (float) std::sin (2.0 * kPi * f * (i - 250.25))));
        }
        line.write ((float) std::sin (2.0 * kPi * f * i));
    }
    CHECK (wholeErr < 1.0e-6f, "a whole delay is off by %g", (double) wholeErr);
    CHECK (fracErr < 1.0e-4f, "a fractional delay is off by %g", (double) fracErr);
}

int main()
{
    testCrossoverSumsToAllpass();
    testMagnitudeHelpers();
    testModulatedCutoffStaysStable();
    testGainComputer();
    testGainSmootherTimes();
    testBellDesign();
    testFft();
    testHalfband();
    testFractionalDelay();
    std::printf (failures == 0 ? "\nAll shared DSP tests passed.\n" : "\n%d check(s) failed.\n", failures);
    return failures == 0 ? 0 : 1;
}
