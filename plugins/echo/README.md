# Tide Echo

A stereo and ping-pong delay (Audio Unit, AUv2 + AUv3, for macOS), part of the **Tide** plug-in suite. The repeats can duck under the dry signal or a side chain, and filters in the feedback loop darken or thin each repeat more than the last. All code is original.

![Tide Echo: the timeline of repeats, left above and right below, with the tape running past its heads, and the Time, Feedback, Ducking and Out panels](docs/screenshot.png)

## Features

- **Time:** synced to the song's tempo (1/64 to 1/1, straight, dotted and triplet) or free from 1 ms to 2.5 s, with an offset for the right channel.
- **Modes:** *Stereo* (each side repeats on its own) or *Ping-Pong* (the repeats bounce left, right, left).
- **Feedback** up to 100 %, with a low cut and high cut inside the loop and a soft limiter that keeps it under control.
- **Ducking:** the repeats drop by up to 40 dB while the input, or the track routed to its side chain, is playing, and come back in the gaps. A history shows the key, the threshold (drag it) and how far the repeats drop.
- **Display:** every repeat on a timeline, as tall as it is loud and lit as it sounds. Drag the first left repeat to set the time and the first right one to set the offset. The Feedback panel shows what the loop filters do to the first four repeats.
- **Repeats you can see:** the tape runs past a playback head for each repeat, which flashes as it sounds.
- **Glass interface:** controls on frosted glass, lit from behind by the repeats in ice blue, amber for ducking and violet for the key. With *Reduce Transparency* on, the panels turn solid.
- Factory presets, full automation, click-free time changes, no latency, real-time safe, about 0.1 % of one core.

## Building

Part of the [Tide suite](../../README.md); run the scripts from the repository root.

```sh
scripts/build.sh echo                   # Xcode: AUv2, AUv3 (inside the Standalone app), tests
scripts/check.sh echo                   # Command Line Tools only: tests + AUv2 and Standalone build
scripts/snapshot.sh echo out.png        # render the editor to a PNG and time a UI frame
scripts/validate.sh echo                # install the AU and run auval
```

Outputs are in `build/plugins/echo/TideEcho_artefacts/Release/`. Never change the AU codes (`Tide` / `TdEc`): hosts store them in sessions.

## Code

- `Source/dsp/`: the audio engine, plain C++ with no JUCE, tested by `tests/DspTests.cpp`.
- `Source/`: JUCE processor, parameters, presets; `Source/ui/`: the editor.
- Shared look: [`shared/tide_style`](../../shared/tide_style), with Echo's accent, ice blue; amber and violet mean the same everywhere.

## Licence

GPL-3.0 (see [LICENSE](../../LICENSE)). JUCE is used under its AGPLv3 option. SF Pro is used only if installed, never bundled.
