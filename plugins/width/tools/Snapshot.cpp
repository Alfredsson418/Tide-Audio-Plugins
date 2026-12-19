// Renders the Tide Width editor to a PNG while it processes simulated audio, and times UI frames.
// Lets you (and coding agents) review UI changes without a DAW:
//   scripts/snapshot.sh width [out.png] [scale] [seconds to time]
// TIDE_SNAPSHOT_PRESET=<index> renders another factory preset; TIDE_REDUCE_TRANSPARENCY=1 the solid fallback.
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

/** A small stereo mix: bass in the centre, a wide detuned pad, a guitar on the left, keys on the
    right, hi-hats spread wide and one synth line partly out of phase. */
struct Music
{
    double t = 0.0;
    juce::Random rng { 7 };
    float hatL = 0.0f, hatR = 0.0f;

    void next (float& l, float& r)
    {
        auto tone = [&] (double hz, int harmonics, float amp, double detune) {
            float v = 0.0f;
            for (int h = 1; h <= harmonics; ++h)
                v += amp / (float) h * (float) std::sin (2.0 * kPi * hz * detune * h * t + hz * h);
            return v;
        };
        const float bass = tone (55.0, 4, 0.30f, 1.0);
        float padL = 0.0f, padR = 0.0f;
        for (double f : { 220.0, 277.18, 329.63, 440.0 })
        {
            padL += tone (f, 3, 0.035f, 1.004);
            padR += tone (f, 3, 0.035f, 0.996);
        }
        const float guitar = tone (196.0, 8, 0.07f, 1.0) + tone (293.66, 8, 0.05f, 1.0);
        const float keys = tone (523.25, 6, 0.05f, 1.0) + tone (783.99, 5, 0.04f, 1.0);
        const float synth = tone (2400.0, 2, 0.03f, 1.0);

        // Hi-hats: separate noise per side, high-passed by a first difference, in sixteenths.
        const float nl = rng.nextFloat() - 0.5f, nr = rng.nextFloat() - 0.5f;
        const float hatEnv = (float) std::exp (-std::fmod (t, 0.125) * 40.0);
        const float hl = (nl - hatL) * 0.25f * hatEnv, hr = (nr - hatR) * 0.25f * hatEnv;
        hatL = nl;
        hatR = nr;

        l = bass + padL + 0.85f * guitar + 0.30f * keys + synth + hl;
        r = bass + padR + 0.25f * guitar + 0.85f * keys - 0.7f * synth + hr;
        t += 1.0 / kSampleRate;
    }
};
} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juce;

    if (const char* reduce = std::getenv ("TIDE_REDUCE_TRANSPARENCY"))
        tide::glass::overrideReducedTransparency (std::string (reduce) == "1");
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile (argc > 1 ? argv[1] : "tide-width-snapshot.png");
    const float scale = argc > 2 ? (float) std::atof (argv[2]) : 2.0f; // 2 = Retina
    const double timedSeconds = argc > 3 ? std::atof (argv[3]) : 1.0;

    tide::width::TideWidthProcessor processor;
    processor.setRateAndBufferSizeDetails (kSampleRate, kBlock);
    processor.prepareToPlay (kSampleRate, kBlock);
    const char* preset = std::getenv ("TIDE_SNAPSHOT_PRESET");
    processor.setCurrentProgram (preset != nullptr ? std::atoi (preset) : 2); // 2, "Master Width"

    std::unique_ptr<juce::AudioProcessorEditor> editorBase (processor.createEditor());
    auto& editor = dynamic_cast<tide::width::TideWidthEditor&> (*editorBase);

    juce::AudioBuffer<float> buffer (2, kBlock);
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
    runAudio (1.6, false, frameMs, frames);         // settle
    runAudio (timedSeconds, true, frameMs, frames); // time UI frames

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
