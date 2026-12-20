// Renders the Tide Digital editor to a PNG while it processes simulated audio, and times UI frames.
// Lets you (and coding agents) review UI changes without a DAW:
//   scripts/snapshot.sh digital [out.png] [scale] [seconds to time]
// The input is a slow, wide loop: kick, bright hats and a pad chord. TIDE_SNAPSHOT_PRESET=<index>
// renders another factory preset (default 4, "Low Stream"); TIDE_REDUCE_TRANSPARENCY=1 the solid
// fallback.
// SPDX-License-Identifier: GPL-3.0-or-later

#include "PluginEditor.h"
#include "PluginProcessor.h"

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_gui_basics/juce_gui_basics.h>

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <random>
#include <string>

namespace
{
constexpr double kSampleRate = 48000.0;
constexpr int kBlock = 512;
constexpr double kPi = 3.14159265358979323846;
constexpr double kBeat = 60.0 / 126.0; // 126 BPM

/** A loop at 126 BPM: a kick on every beat, a bright hat on the off-beats, and a pad chord of
    rich tones, a little detuned between the channels so it is wide. */
struct Loop
{
    double t = 0.0;
    std::mt19937 rng { 5 };
    std::uniform_real_distribution<float> u { -1.0f, 1.0f };
    float hp = 0.0f;

    void next (float& l, float& r)
    {
        const double inBeat = std::fmod (t, kBeat);
        const double kickPhase = 2.0 * kPi * (45.0 * inBeat + 120.0 / 25.0 * (1.0 - std::exp (-inBeat * 25.0)));
        const float kick = (float) (std::sin (kickPhase) * std::exp (-inBeat * 7.0));
        // Hats: noise with its lows taken off, on the off-beat.
        const float noise = u (rng);
        hp += 0.25f * (noise - hp);
        const double off = std::fmod (t + 0.5 * kBeat, kBeat);
        const float hat = (float) (0.35 * std::exp (-off * 40.0)) * (noise - hp);
        // A minor-seventh pad, swelling with the bar.
        static constexpr double notes[] = { 220.0, 261.6, 329.6, 392.0, 493.9 };
        double pl = 0.0, pr = 0.0;
        for (double f : notes)
            for (int h = 1; h <= 10; ++h)
            {
                pl += std::sin (2.0 * kPi * f * h * t) / (h * h * 0.6 + 0.4);
                pr += std::sin (2.0 * kPi * f * h * 1.003 * t + 0.7 * h) / (h * h * 0.6 + 0.4);
            }
        const float swell = (float) (0.6 + 0.4 * std::sin (2.0 * kPi * t / (4.0 * kBeat)));
        l = 0.7f * kick + hat + 0.05f * swell * (float) pl;
        r = 0.7f * kick + hat + 0.05f * swell * (float) pr;
        t += 1.0 / kSampleRate;
    }
};
} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juce;

    if (const char* reduce = std::getenv ("TIDE_REDUCE_TRANSPARENCY"))
        tide::glass::overrideReducedTransparency (std::string (reduce) == "1");
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile (argc > 1 ? argv[1] : "tide-digital-snapshot.png");
    const float scale = argc > 2 ? (float) std::atof (argv[2]) : 2.0f; // 2 = Retina
    const double timedSeconds = argc > 3 ? std::atof (argv[3]) : 1.0;

    tide::digital::TideDigitalProcessor processor;
    processor.setRateAndBufferSizeDetails (kSampleRate, kBlock);
    processor.prepareToPlay (kSampleRate, kBlock);
    const char* preset = std::getenv ("TIDE_SNAPSHOT_PRESET");
    processor.setCurrentProgram (preset != nullptr ? std::atoi (preset) : 4);

    std::unique_ptr<juce::AudioProcessorEditor> editorBase (processor.createEditor());
    auto& editor = dynamic_cast<tide::digital::TideDigitalEditor&> (*editorBase);

    juce::AudioBuffer<float> buffer (processor.getTotalNumInputChannels(), kBlock);
    juce::MidiBuffer midi;
    Loop loop;
    double simTime = 0.0, nextFrame = 0.0;

    auto runAudio = [&] (double seconds, bool timeFrames, double& frameMs, int& frames)
    {
        const int blocks = (int) (seconds * kSampleRate / kBlock);
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < kBlock; ++i)
            {
                float l, r;
                loop.next (l, r);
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

    double frameMs = 0.0, unused = 0.0;
    int frames = 0, unusedFrames = 0;
    runAudio (2.5, false, unused, unusedFrames);    // fill the stream
    runAudio (timedSeconds, true, frameMs, frames); // time UI frames
    // Stop just after a hat, with the top of the spectrum lit.
    runAudio (std::fmod (2.0 * kBeat - std::fmod (simTime + 0.5 * kBeat, kBeat) + 0.02, kBeat), false, unused, unusedFrames);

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
