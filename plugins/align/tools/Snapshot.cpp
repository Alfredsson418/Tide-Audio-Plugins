// Renders the Tide Align editor to a PNG while it processes simulated audio, and times UI frames.
// Lets you (and coding agents) review UI changes without a DAW:
//   scripts/snapshot.sh align [out.png] [scale] [seconds to time]
// The track is a kick's outside mic, the key its inside mic: 1.8 ms later, duller, booming and
// turned over. Analyse runs before the picture is taken, unless TIDE_SNAPSHOT_RAW=1 (before it).
// TIDE_SNAPSHOT_PRESET=<index> starts from another factory preset, TIDE_SNAPSHOT_NO_KEY=1 with no
// side chain; TIDE_REDUCE_TRANSPARENCY=1 the solid fallback.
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
constexpr double kHitSeconds = 0.5;

/** A kick drum, two mics on it. The inside mic (the key) hears the beater's click and the shell;
    the outside one (the track) hears it later, with less click and more boom, turned over. */
struct Kick
{
    std::vector<float> inside, outside;
    size_t pos = 0;

    Kick()
    {
        const int n = (int) (kHitSeconds * kSampleRate);
        std::vector<float> src ((size_t) n, 0.0f);
        std::mt19937 rng (4);
        std::uniform_real_distribution<float> u (-1.0f, 1.0f);
        double phase = 0.0;
        for (int i = 0; i < n; ++i)
        {
            const double t = i / kSampleRate;
            phase += 2.0 * kPi * (48.0 + 110.0 * std::exp (-t * 35.0)) / kSampleRate;
            const float click = t < 0.003 ? u (rng) * (float) std::exp (-t * 1100.0) : 0.0f;
            src[(size_t) i] = 0.7f * (float) (std::sin (phase) * std::exp (-t * 9.0)) + 0.5f * click;
        }
        inside = src;

        // Outside: 1.8 ms later (a whole number of samples plus a fraction, by linear interpolation:
        // enough for a picture), duller and boomier, turned over.
        const double lag = 0.0018 * kSampleRate;
        outside.assign ((size_t) n, 0.0f);
        float lp = 0.0f, boom = 0.0f, boomV = 0.0f;
        const float a = (float) std::exp (-2.0 * kPi * 1200.0 / kSampleRate);
        const float w = (float) (2.0 * kPi * 62.0 / kSampleRate);
        for (int i = 0; i < n; ++i)
        {
            const double at = i - lag;
            const int j = (int) std::floor (at);
            const float f = (float) (at - j);
            const float x = j >= 0 && j + 1 < n ? (1.0f - f) * src[(size_t) j] + f * src[(size_t) j + 1] : 0.0f;
            lp = x + a * (lp - x);
            boomV += w * (lp - boom) - 0.02f * boomV; // a loose resonance
            boom += w * boomV;
            outside[(size_t) i] = -0.8f * (lp + 0.25f * boom);
        }
    }

    void next (float& track, float& key)
    {
        track = outside[pos];
        key = inside[pos];
        pos = (pos + 1) % inside.size();
    }
};
} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juce;

    if (const char* reduce = std::getenv ("TIDE_REDUCE_TRANSPARENCY"))
        tide::glass::overrideReducedTransparency (std::string (reduce) == "1");
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile (argc > 1 ? argv[1] : "tide-align-snapshot.png");
    const float scale = argc > 2 ? (float) std::atof (argv[2]) : 2.0f; // 2 = Retina
    const double timedSeconds = argc > 3 ? std::atof (argv[3]) : 1.0;
    const bool raw = std::getenv ("TIDE_SNAPSHOT_RAW") != nullptr && std::string (std::getenv ("TIDE_SNAPSHOT_RAW")) == "1";

    tide::align::TideAlignProcessor processor;
    if (const char* noKey = std::getenv ("TIDE_SNAPSHOT_NO_KEY"); noKey != nullptr && std::string (noKey) == "1")
        if (auto* bus = processor.getBus (true, 1))
            bus->enable (false);
    processor.setRateAndBufferSizeDetails (kSampleRate, kBlock);
    processor.prepareToPlay (kSampleRate, kBlock);
    const char* preset = std::getenv ("TIDE_SNAPSHOT_PRESET");
    processor.setCurrentProgram (preset != nullptr ? std::atoi (preset) : 0);

    std::unique_ptr<juce::AudioProcessorEditor> editorBase (processor.createEditor());
    auto& editor = dynamic_cast<tide::align::TideAlignEditor&> (*editorBase);

    // Main input and output on channels 0 and 1, the side chain on 2 and 3.
    juce::AudioBuffer<float> buffer (processor.getTotalNumInputChannels(), kBlock);
    juce::MidiBuffer midi;
    Kick kick;
    double simTime = 0.0, nextFrame = 0.0;

    auto runAudio = [&] (double seconds, bool timeFrames, double& frameMs, int& frames)
    {
        const int blocks = (int) (seconds * kSampleRate / kBlock);
        for (int b = 0; b < blocks; ++b)
        {
            for (int i = 0; i < kBlock; ++i)
            {
                float track, key;
                kick.next (track, key);
                buffer.setSample (0, i, track);
                buffer.setSample (1, i, track);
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

    double frameMs = 0.0, unused = 0.0;
    int frames = 0, unusedFrames = 0;
    runAudio (2.0, false, unused, unusedFrames); // fill the capture
    if (! raw)
    {
        processor.startAnalysis(); // nothing else is processing: it completes at once
        processor.pollAnalysis();
    }
    runAudio (timedSeconds, true, frameMs, frames); // time UI frames
    // Stop just after a hit has been pictured, while the light is up.
    runAudio (std::fmod (2.0 * kHitSeconds - std::fmod (simTime, kHitSeconds) + 0.08, kHitSeconds), false, unused, unusedFrames);

    auto image = editor.createComponentSnapshot (editor.getLocalBounds(), true, scale);
    out.deleteFile();
    juce::FileOutputStream stream (out);
    juce::PNGImageFormat png;
    if (! stream.openedOk() || ! png.writeImageToStream (image, stream))
    {
        std::fprintf (stderr, "Could not write %s\n", out.getFullPathName().toRawUTF8());
        return 1;
    }

    const auto& r = processor.getLastResult();
    std::printf ("Analyse: %s, delay %.3f ms, invert %d, match %.2f\n", r.valid ? "valid" : "no result", r.delayMs, (int) r.invert, r.match);
    std::printf ("Wrote %s (%dx%d)\n", out.getFullPathName().toRawUTF8(), image.getWidth(), image.getHeight());
    std::printf ("UI frame (update + full repaint at %.0fx): %.2f ms average over %d frames\n", scale, frameMs / frames, frames);
    return 0;
}
