// Renders the Tide Shape editor to a PNG while it processes simulated audio, and times UI frames.
// Lets you (and coding agents) review UI changes without a DAW:
//   scripts/snapshot.sh shape [out.png] [scale] [seconds to time]
// TIDE_SNAPSHOT_MODE=lr|ms shows the channel split, dyn the dynamics page; TIDE_REDUCE_TRANSPARENCY=1
// the solid fallback.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>

namespace
{
constexpr double kSampleRate = 48000.0;
constexpr int kBlock = 512;
constexpr double kPi = 3.14159265358979323846;

/** A small mix: kick, bass, a chord pad, hats and some air, so every part of the spectrum moves. */
struct Music
{
    double t = 0.0;
    uint32_t seed = 12345;
    float lp = 0.0f, pink = 0.0f;

    float noise() { seed = seed * 1664525u + 1013904223u; return (float) (int32_t) seed * 4.6566e-10f; }

    void next (float& left, float& right)
    {
        const double beat = std::fmod (t, 0.5); // 120 bpm
        const float kick = (float) std::exp (-beat * 14.0) * (float) std::sin (2.0 * kPi * (50.0 + 80.0 * std::exp (-beat * 40.0)) * beat);
        const float bass = 0.22f * (float) std::sin (2.0 * kPi * 55.0 * t) + 0.08f * (float) std::sin (2.0 * kPi * 110.0 * t);
        float pad = 0.0f;
        for (double f : { 220.0, 277.18, 329.63, 440.0, 659.25, 880.0, 1318.5 })
            pad += 0.03f * (float) std::sin (2.0 * kPi * f * t + f);
        const float n = noise();
        lp += 0.05f * (n - lp);
        pink = 0.97f * pink + 0.03f * n;
        const float hats = (std::fmod (t, 0.25) < 0.04 ? 0.10f : 0.015f) * (n - lp);

        left = 0.6f * kick + bass + pad + hats + 0.05f * pink;
        right = 0.6f * kick + bass + pad * 0.85f + hats * 1.2f + 0.05f * pink;
        t += 1.0 / kSampleRate;
    }
};

void setParam (juce::AudioProcessorValueTreeState& s, const juce::String& id, float plainValue)
{
    auto* p = s.getParameter (id);
    jassert (p != nullptr);
    p->setValueNotifyingHost (p->convertTo0to1 (plainValue));
}
} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juce;

    if (const char* reduce = std::getenv ("TIDE_REDUCE_TRANSPARENCY"))
        tide::glass::overrideReducedTransparency (std::string (reduce) == "1");
    const std::string mode = std::getenv ("TIDE_SNAPSHOT_MODE") != nullptr ? std::getenv ("TIDE_SNAPSHOT_MODE") : "";

    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile (argc > 1 ? argv[1] : "tide-shape-snapshot.png");
    const float scale = argc > 2 ? (float) std::atof (argv[2]) : 2.0f; // 2 = Retina
    const double timedSeconds = argc > 3 ? std::atof (argv[3]) : 1.0;

    tide::shape::TideShapeProcessor processor;
    processor.setRateAndBufferSizeDetails (kSampleRate, kBlock);
    processor.prepareToPlay (kSampleRate, kBlock);

    // A typical mix-bus shape: high-pass, low shelf, a cut, a presence lift, air, with band 8 off.
    using F = tide::shape::ids::Field;
    auto& state = processor.state;
    auto band = [&] (int b, int type, float freq, float gain, float q, int slope = 1)
    {
        setParam (state, tide::shape::ids::band (b, F::on), 1.0f);
        setParam (state, tide::shape::ids::band (b, F::type), (float) type);
        setParam (state, tide::shape::ids::band (b, F::freq), freq);
        setParam (state, tide::shape::ids::band (b, F::gain), gain);
        setParam (state, tide::shape::ids::band (b, F::q), q);
        setParam (state, tide::shape::ids::band (b, F::slope), (float) slope);
    };
    band (0, 1, 35.0f, 0.0f, 0.71f, 3);
    band (1, 2, 110.0f, 3.0f, 0.71f);
    band (2, 4, 320.0f, -4.5f, 1.6f);
    band (4, 4, 2600.0f, 3.5f, 0.9f);
    band (6, 3, 11000.0f, 2.5f, 0.71f);
    if (mode == "lr" || mode == "ms")
    {
        setParam (state, tide::shape::ids::channels, mode == "lr" ? 1.0f : 2.0f);
        setParam (state, tide::shape::ids::band (6, F::placement), 2.0f);
        setParam (state, tide::shape::ids::band (2, F::placement), 1.0f);
    }

    if (mode == "dyn")
    {
        // The dynamics page: the low-mid cut ducks with the music, the presence lift rises with it.
        auto dynamic = [&] (int b, float threshold, float range)
        {
            setParam (state, tide::shape::ids::band (b, F::dynamic), 1.0f);
            setParam (state, tide::shape::ids::band (b, F::threshold), threshold);
            setParam (state, tide::shape::ids::band (b, F::range), range);
        };
        dynamic (2, -48.0f, -8.0f);
        dynamic (4, -50.0f, 5.0f);
        state.state.setProperty ("stripPage", 1, nullptr);
    }

    std::unique_ptr<juce::AudioProcessorEditor> editorBase (processor.createEditor());
    auto& editor = dynamic_cast<tide::shape::TideShapeEditor&> (*editorBase);
    editor.selectBand (4);

    // Every bus's channels, as a host passes them: main on 0 and 1, the side chain (silent) after.
    juce::AudioBuffer<float> buffer (juce::jmax (processor.getTotalNumInputChannels(), processor.getTotalNumOutputChannels()), kBlock);
    buffer.clear();
    juce::MidiBuffer midi;
    Music music;
    double simTime = 0.0, nextFrame = 0.0;

    auto runAudio = [&] (double seconds, bool timeFrames, double& frameMs, int& frames)
    {
        const int blocks = (int) (seconds * kSampleRate / kBlock);
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < kBlock; ++i)
            {
                float l, r;
                music.next (l, r);
                buffer.setSample (0, i, l);
                buffer.setSample (1, i, r);
            }
            processor.processBlock (buffer, midi);
            simTime += kBlock / kSampleRate;

            while (simTime >= nextFrame)
            {
                const auto t0 = std::chrono::steady_clock::now();
                editor.advanceFrame (nextFrame);
                if (timeFrames)
                {
                    // A full repaint at the output scale approximates what the screen does each frame.
                    auto img = editor.createComponentSnapshot (editor.getLocalBounds(), true, scale);
                    frameMs += std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
                    ++frames;
                }
                nextFrame += 1.0 / 60.0;
            }
        }
    };

    double frameMs = 0.0;
    int frames = 0;
    runAudio (2.0, false, frameMs, frames); // fill the analyser
    runAudio (timedSeconds, true, frameMs, frames);

    auto image = editor.createComponentSnapshot (editor.getLocalBounds(), true, scale);
    out.deleteFile();
    juce::FileOutputStream stream (out);
    juce::PNGImageFormat png;
    if (! stream.openedOk() || ! png.writeImageToStream (image, stream))
    {
        std::fprintf (stderr, "Could not write %s\n", out.getFullPathName().toRawUTF8());
        return 1;
    }

    std::printf ("Wrote %s (%dx%d)\n", out.getFullPathName().toRawUTF8(), image.getWidth(), image.getHeight());
    std::printf ("UI frame (update + full repaint at %.0fx): %.2f ms average over %d frames\n", scale, frameMs / frames, frames);
    return 0;
}
