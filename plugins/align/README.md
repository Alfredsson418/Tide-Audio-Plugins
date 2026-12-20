# Tide Align

Lines up two mics on one source (Audio Unit, AUv2 + AUv3, for macOS), part of the **Tide** plug-in suite. Put it on one mic, route the other to its side chain, play both and press **Analyse**: it measures how late or early this track is and whether it is turned over, and sets the delay and the polarity for you. For a kick in and out, a snare top and bottom, a DI and an amp. All code is original.

![Tide Align: the last hit on the key in violet with the track lined up over it in magenta, the offset strip with its peak and the tape measure, and the Analyse, Time, Phase and Match panels](docs/screenshot.png)

## Features

- **Analyse** listens to the last 1.5 s where both tracks sound, so it works even after the transport stops. It finds the offset to a fraction of a sample and the polarity, then writes them into *Delay* and *Invert*. They are ordinary parameters: automate them, edit them, undo them.
- **Delay** from 10 ms earlier to 20 ms later, shown in milliseconds, samples and the distance sound travels in that time. Fractional delays keep the top end (a 32-tap windowed-sinc interpolator).
- **Invert** the polarity.
- **Phase:** an allpass that turns the low end's phase against the top without changing the level, for pairs that no single delay lines up everywhere.
- **Display:** the last hit on the key with this track as it goes out over it, each scaled to its own peak, so you can see the first swings line up. Below it, the offset strip shows how alike the two are at every delay: up is in phase, down turned over. Along its foot, a tape measure runs out from 0 to the delay, marked every 10 cm. Drag the line on it to set the delay (it snaps to the analysed peak), Option-click to reset, double-click to go back to the analysed delay.
- **Match:** how alike the two are right now, from −1 (against each other) to +1 (in phase).
- **Glass interface:** lit from behind, violet with the key and magenta as the track lines up with it, brightest in phase. With *Reduce Transparency* on, the panels turn solid.
- Factory presets, full automation, click-free changes, real-time safe. A fixed latency of 10 ms (and 15 samples) lets it move a track earlier; bypassed, it keeps that latency.

## Building

Part of the [Tide suite](../../README.md); run the scripts from the repository root.

```sh
scripts/build.sh align                  # Xcode: AUv2, AUv3 (inside the Standalone app), tests
scripts/check.sh align                  # Command Line Tools only: tests + AUv2 and Standalone build
scripts/snapshot.sh align out.png       # render the editor to a PNG and time a UI frame
scripts/validate.sh align               # install the AU and run auval
```

Outputs are in `build/plugins/align/TideAlign_artefacts/Release/`. Never change the AU codes (`Tide` / `TdAl`): hosts store them in sessions.

## Code

- `Source/dsp/`: the audio engine and Analyse, plain C++ with no JUCE, tested by `tests/DspTests.cpp`; the allpass and smoothing are shared, from [`shared/tide_dsp`](../../shared/tide_dsp).
- `Source/`: JUCE processor, parameters, presets; `Source/ui/`: the editor.
- Shared look: [`shared/tide_style`](../../shared/tide_style), with Align's accent, magenta; amber and violet mean the same everywhere.

## Licence

GPL-3.0 (see [LICENSE](../../LICENSE)). JUCE is used under its AGPLv3 option. SF Pro is used only if installed, never bundled.
