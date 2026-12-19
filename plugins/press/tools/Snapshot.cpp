// Renders the Tide Press editor to a PNG while it processes simulated audio, and times UI frames.
// Lets you (and coding agents) review UI changes without a DAW:
//   scripts/snapshot.sh press [out.png] [scale] [seconds to time]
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

/** A small arrangement: a kick on the side chain, bass + pad + hats on the main input. */
struct Music
{
    double t = 0.0;
    uint32_t seed = 12345;
    float lp = 0.0f;

    float noise() { seed = seed * 1664525u + 1013904223u; return (float) (int32_t) seed * 4.6566e-10f; }

    void next (float& mainL, float& mainR, float& sc)
    {
        const double beat = std::fmod (t, 0.5); // 120 bpm kicks
        const float kickEnv = (float) std::exp (-beat * 18.0);
        const float kick = kickEnv * (float) std::sin (2.0 * kPi * (48.0 + 90.0 * std::exp (-beat * 40.0)) * beat);

        const float bass = 0.35f * (float) std::sin (2.0 * kPi * 55.0 * t) + 0.12f * (float) std::sin (2.0 * kPi * 110.0 * t);
        float pad = 0.0f;
        for (double f : { 220.0, 277.18, 329.63, 440.0, 659.25, 880.0 })
            pad += 0.035f * (float) std::sin (2.0 * kPi * f * t + f);
        lp += 0.05f * (noise() - lp);
        const float hats = (std::fmod (t, 0.25) < 0.03 ? 0.08f : 0.01f) * (noise() - lp);

        mainL = bass + pad + hats + 0.02f * lp;
        mainR = bass + pad * 0.9f + hats * 1.1f + 0.02f * lp;
        sc = 0.9f * kick;
        t += 1.0 / kSampleRate;
    }
};

void setParam (juce::AudioProcessorValueTreeState& s, const char* id, float plainValue)
{
    auto* p = s.getParameter (id);
    jassert (p != nullptr);
    p->setValueNotifyingHost (p->convertTo0to1 (plainValue));
}
} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juce;

    // TIDE_REDUCE_TRANSPARENCY=1 renders the solid fallback used when macOS's Reduce Transparency is on.
    if (const char* reduce = std::getenv ("TIDE_REDUCE_TRANSPARENCY"))
        tide::glass::overrideReducedTransparency (std::string (reduce) == "1");
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile (argc > 1 ? argv[1] : "tide-press-snapshot.png");
    const float scale = argc > 2 ? (float) std::atof (argv[2]) : 2.0f; // 2 = Retina
    const double timedSeconds = argc > 3 ? std::atof (argv[3]) : 1.0; // longer runs are handy under a profiler

    tide::press::TidePressProcessor processor;
    processor.setRateAndBufferSizeDetails (kSampleRate, kBlock);
    processor.prepareToPlay (kSampleRate, kBlock);

    auto& state = processor.state;
    processor.setCurrentProgram (2); // "Kick Clears Pad Lows": external key, band 60-400 Hz
    setParam (state, tide::press::ids::lowFreq, 45.0f);
    setParam (state, tide::press::ids::highFreq, 320.0f);
    // TIDE_SNAPSHOT_HPF=<Hz> also switches on the side chain's high-pass, to show both filters.
    if (const char* hpf = std::getenv ("TIDE_SNAPSHOT_HPF"))
    {
        setParam (state, tide::press::ids::scHpfOn, 1.0f);
        setParam (state, tide::press::ids::scHpfFreq, (float) std::atof (hpf));
    }

    std::unique_ptr<juce::AudioProcessorEditor> editorBase (processor.createEditor());
    auto& editor = dynamic_cast<tide::press::TidePressEditor&> (*editorBase);

    // Buffer layout: main stereo in/out (channels 0-1), side chain stereo (channels 2-3).
    juce::AudioBuffer<float> buffer (4, kBlock);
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
                float l, r, sc;
                music.next (l, r, sc);
                buffer.setSample (0, i, l);
                buffer.setSample (1, i, r);
                buffer.setSample (2, i, sc);
                buffer.setSample (3, i, sc);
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
    runAudio (2.0, false, frameMs, frames); // fill the analyser and history
    runAudio (timedSeconds, true, frameMs, frames); // time UI frames

    // Stop just after a kick so the band is being pressed.
    const double toNextKick = 0.5 - std::fmod (music.t, 0.5) + 0.03;
    double unused = 0.0;
    int unusedFrames = 0;
    runAudio (toNextKick, false, unused, unusedFrames);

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
