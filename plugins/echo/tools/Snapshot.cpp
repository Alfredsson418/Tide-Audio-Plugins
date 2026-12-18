// Renders the Tide Echo editor to a PNG while it processes simulated audio, and times UI frames.
// Lets you (and coding agents) review UI changes without a DAW:
//   scripts/snapshot.sh echo [out.png] [scale] [seconds to time]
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
constexpr double kBar = 2.0; // 120 bpm, the tempo the processor falls back to without a host

/** A short plucked phrase at the start of every bar, then a gap for the repeats to fill. */
struct Music
{
    double t = 0.0;

    void next (float& l, float& r)
    {
        const double inBar = std::fmod (t, kBar);
        float x = 0.0f;
        const double notes[] { 0.0, 0.25, 0.5, 0.75 };
        const double pitches[] { 440.0, 523.25, 659.25, 587.33 };
        for (int i = 0; i < 4; ++i)
            if (const double age = inBar - notes[i]; age >= 0.0 && age < 0.6)
            {
                const double env = std::exp (-age * 9.0) * std::min (1.0, age * 400.0);
                x += (float) (0.3 * env * (std::sin (2.0 * kPi * pitches[i] * t) + 0.3 * std::sin (4.0 * kPi * pitches[i] * t)));
            }
        l = x;
        r = 0.9f * x;
        t += 1.0 / kSampleRate;
    }
};
} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juce;

    // TIDE_REDUCE_TRANSPARENCY=1 renders the solid fallback used when macOS's Reduce Transparency is on.
    if (const char* reduce = std::getenv ("TIDE_REDUCE_TRANSPARENCY"))
        tide::glass::overrideReducedTransparency (std::string (reduce) == "1");
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile (argc > 1 ? argv[1] : "tide-echo-snapshot.png");
    const float scale = argc > 2 ? (float) std::atof (argv[2]) : 2.0f; // 2 = Retina
    const double timedSeconds = argc > 3 ? std::atof (argv[3]) : 1.0;  // longer runs are handy under a profiler

    tide::echo::TideEchoProcessor processor;
    processor.setRateAndBufferSizeDetails (kSampleRate, kBlock);
    processor.prepareToPlay (kSampleRate, kBlock);
    // TIDE_SNAPSHOT_PRESET=<index> renders another factory preset (3, "Slapback", shows the free-time grid).
    const char* preset = std::getenv ("TIDE_SNAPSHOT_PRESET");
    processor.setCurrentProgram (preset != nullptr ? std::atoi (preset) : 4); // 4, "Vocal Throw, Ducked": 1/4 ping-pong, ducking on

    std::unique_ptr<juce::AudioProcessorEditor> editorBase (processor.createEditor());
    auto& editor = dynamic_cast<tide::echo::TideEchoEditor&> (*editorBase);

    // Buffer layout: main stereo in/out (channels 0-1), side chain stereo (channels 2-3, silent).
    juce::AudioBuffer<float> buffer (4, kBlock);
    juce::MidiBuffer midi;
    Music music;
    double simTime = 0.0, nextFrame = 0.0;

    auto runAudio = [&] (double seconds, bool timeFrames, double& frameMs, int& frames)
    {
        const int blocks = (int) (seconds * kSampleRate / kBlock);
        for (int b = 0; b < blocks; ++b)
        {
            buffer.clear();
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
    runAudio (2.0, false, frameMs, frames);         // fill the delay lines and the light history
    runAudio (timedSeconds, true, frameMs, frames); // time UI frames

    // Stop in the gap after a phrase, while the repeats ring out.
    const double toGap = kBar - std::fmod (music.t, kBar) + 1.3;
    double unused = 0.0;
    int unusedFrames = 0;
    runAudio (toGap, false, unused, unusedFrames);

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
