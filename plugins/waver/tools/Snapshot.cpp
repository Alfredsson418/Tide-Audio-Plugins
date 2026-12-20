// Renders the Tide Waver editor to a PNG while it processes simulated audio, and times UI frames.
// Lets you (and coding agents) review UI changes without a DAW:
//   scripts/snapshot.sh waver [out.png] [scale] [seconds to time]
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
constexpr double kBpm = 120.0;

/** A sustained pad with a low note under it: tremolo shows best on something that holds. */
struct Music
{
    double t = 0.0;

    void next (float& l, float& r)
    {
        float pad = 0.0f;
        for (double f : { 220.0, 277.18, 329.63, 440.0 })
            pad += 0.06f * (float) (std::sin (2.0 * kPi * f * t) + 0.3 * std::sin (2.0 * kPi * 2.0 * f * t + f));
        const float bass = 0.2f * (float) std::sin (2.0 * kPi * 55.0 * t);
        l = pad + bass;
        r = 0.9f * pad + bass;
        t += 1.0 / kSampleRate;
    }
};

/** A host that is playing at 120 bpm from bar 1, so the snapshot shows the cycle locked to the song. */
struct PlayingHost : juce::AudioPlayHead
{
    double seconds = 0.0;

    juce::Optional<PositionInfo> getPosition() const override
    {
        PositionInfo info;
        info.setBpm (kBpm);
        info.setIsPlaying (true);
        info.setTimeInSeconds (seconds);
        info.setPpqPosition (seconds * kBpm / 60.0);
        return info;
    }
};
} // namespace

int main (int argc, char* argv[])
{
    juce::ScopedJuceInitialiser_GUI juce;

    // TIDE_REDUCE_TRANSPARENCY=1 renders the solid fallback used when macOS's Reduce Transparency is on.
    if (const char* reduce = std::getenv ("TIDE_REDUCE_TRANSPARENCY"))
        tide::glass::overrideReducedTransparency (std::string (reduce) == "1");
    const juce::File out = juce::File::getCurrentWorkingDirectory().getChildFile (argc > 1 ? argv[1] : "tide-waver-snapshot.png");
    const float scale = argc > 2 ? (float) std::atof (argv[2]) : 2.0f; // 2 = Retina
    const double timedSeconds = argc > 3 ? std::atof (argv[3]) : 1.0;  // longer runs are handy under a profiler

    tide::waver::TideWaverProcessor processor;
    PlayingHost host;
    processor.setPlayHead (&host);
    processor.setRateAndBufferSizeDetails (kSampleRate, kBlock);
    processor.prepareToPlay (kSampleRate, kBlock);

    // TIDE_SNAPSHOT_PRESET=<index> renders another factory preset (5, "Harmonic Shimmer", shows harmonic mode free running).
    const char* preset = std::getenv ("TIDE_SNAPSHOT_PRESET");
    processor.setCurrentProgram (preset != nullptr ? std::atoi (preset) : 8); // 8, "Stereo Flutter": two curves, locked
    // TIDE_SNAPSHOT_PHASE / TIDE_SNAPSHOT_STEREO=<degrees> set Phase and Stereo on top of the preset.
    for (auto [env, id] : { std::pair { "TIDE_SNAPSHOT_PHASE", tide::waver::ids::phase }, std::pair { "TIDE_SNAPSHOT_STEREO", tide::waver::ids::stereo } })
        if (const char* value = std::getenv (env))
            if (auto* param = processor.state.getParameter (id))
                param->setValueNotifyingHost (param->convertTo0to1 ((float) std::atof (value)));

    std::unique_ptr<juce::AudioProcessorEditor> editorBase (processor.createEditor());
    auto& editor = dynamic_cast<tide::waver::TideWaverEditor&> (*editorBase);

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
            host.seconds = simTime;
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
    runAudio (1.0, false, frameMs, frames);         // settle
    runAudio (timedSeconds, true, frameMs, frames); // time UI frames
    double unused = 0.0;
    int unusedFrames = 0;
    runAudio (0.45, false, unused, unusedFrames);   // stop part-way through the display's cycles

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
