// Renders the Tide Carve editor to a PNG while it processes simulated audio, and times UI frames.
// Lets you (and coding agents) review UI changes without a DAW:
//   scripts/snapshot.sh carve [out.png] [scale] [seconds to time]
// TIDE_SNAPSHOT_PRESET=<index> renders another factory preset, TIDE_SNAPSHOT_NO_KEY=1 with no side chain; TIDE_REDUCE_TRANSPARENCY=1 the solid fallback.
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

/** The track: a strummed guitar chord, held. The key: a voice-like tone that sings in phrases,
    rich in harmonics through the middle of the spectrum, with a little vibrato. */
struct Music
{
    double t = 0.0, voicePhase = 0.0;

    void next (float& l, float& r, float& key)
    {
        float chord = 0.0f;
        for (double f : { 82.41, 123.47, 164.81, 207.65, 246.94, 329.63 })
            for (int h = 1; h <= 6; ++h)
                chord += 0.05f / (float) h * (float) std::sin (2.0 * kPi * f * h * t + f * h);
        l = chord;
        r = 0.92f * chord;

        const double vibrato = 1.0 + 0.006 * std::sin (2.0 * kPi * 5.5 * t);
        voicePhase += 2.0 * kPi * 233.0 * vibrato / kSampleRate;
        const double phrase = std::fmod (t, 2.0);
        const float envelope = phrase < 1.4 ? (float) std::sin (kPi * phrase / 1.4) : 0.0f;
        float voice = 0.0f;
        for (int h = 1; h <= 18; ++h)
        {
            // A rough vowel: harmonics near 700 Hz and 1.2 kHz stand out.
            const double hz = 233.0 * h;
            const double formant = std::exp (-std::pow ((hz - 700.0) / 300.0, 2.0)) + 0.6 * std::exp (-std::pow ((hz - 1200.0) / 400.0, 2.0)) + 0.05;
            voice += (float) (formant / h * std::sin (voicePhase * h));
        }
        key = 0.35f * envelope * voice;
        t += 1.0 / kSampleRate;
    }
};
} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juce;

    if (const char* reduce = std::getenv ("TIDE_REDUCE_TRANSPARENCY"))
        tide::glass::overrideReducedTransparency (std::string (reduce) == "1");
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile (argc > 1 ? argv[1] : "tide-carve-snapshot.png");
    const float scale = argc > 2 ? (float) std::atof (argv[2]) : 2.0f; // 2 = Retina
    const double timedSeconds = argc > 3 ? std::atof (argv[3]) : 1.0;

    tide::carve::TideCarveProcessor processor;
    // TIDE_SNAPSHOT_NO_KEY=1: as if the host had not routed a side chain (the bus is off).
    if (const char* noKey = std::getenv ("TIDE_SNAPSHOT_NO_KEY"); noKey != nullptr && std::string (noKey) == "1")
        if (auto* bus = processor.getBus (true, 1))
            bus->enable (false);
    processor.setRateAndBufferSizeDetails (kSampleRate, kBlock);
    processor.prepareToPlay (kSampleRate, kBlock);
    const char* preset = std::getenv ("TIDE_SNAPSHOT_PRESET");
    processor.setCurrentProgram (preset != nullptr ? std::atoi (preset) : 1); // 1, "Vocal Over Guitars"

    std::unique_ptr<juce::AudioProcessorEditor> editorBase (processor.createEditor());
    auto& editor = dynamic_cast<tide::carve::TideCarveEditor&> (*editorBase);

    // Main input and output on channels 0 and 1, the side chain on 2 and 3.
    juce::AudioBuffer<float> buffer (processor.getTotalNumInputChannels(), kBlock);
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
                float l, r, key;
                music.next (l, r, key);
                buffer.setSample (0, i, l);
                buffer.setSample (1, i, r);
                for (int c = 2; c < buffer.getNumChannels(); ++c)
                    buffer.setSample (c, i, key);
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
    double unused = 0.0;
    int unusedFrames = 0;
    // Stop in the middle of a phrase, where the key is loud.
    runAudio (std::fmod (4.0 - std::fmod (simTime, 2.0) + 0.7, 2.0), false, unused, unusedFrames);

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
