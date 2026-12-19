# Tide Carve

Makes room in a track for another one, for Logic Pro (AUv2 + AUv3, macOS), part of the **Tide** plug-in suite. Put it on the guitars, choose the vocal in Logic's *Side Chain* menu, and the guitars step back only where the voice is singing and only while it sings. All code is original.

![Tide Carve: the key's level in 30 bands in violet, the cut it carves into the track in amber, and the Key, Cut and Output panels](docs/screenshot.png)

## Features

- **30 bands,** a third of an octave apart from 25 Hz to 20 kHz. Each listens to the key in its band and cuts the track there by as much as the key is over the threshold, down to the depth.
- **Key:** *Threshold* (dB RMS per band), *Attack* and *Release*.
- **Cut:** *Depth*, the deepest cut, and a *Low* to *High* range outside which nothing is cut.
- **It only cuts.** Overlapping bells are compensated, so each band gets the cut it asked for, and the track is never boosted.
- **Display:** the key per band in violet, brighter above the threshold, and the cut hanging from the top in amber. Drag the violet line for the threshold, the amber line for the depth and the blue edges for the range; Option-click resets.
- **Glass interface:** lit from behind at each band's place, violet with the key and amber with the cut. With *Reduce Transparency* on, the panels turn solid.
- Factory presets, full automation, click-free changes, no latency, real-time safe, about 1 % of one core.

## Building

Part of the [Tide suite](../../README.md); run the scripts from the repository root.

```sh
scripts/build.sh carve                  # Xcode: AUv2, AUv3 (inside the Standalone app), tests
scripts/check.sh carve                  # Command Line Tools only: tests + AUv2 and Standalone build
scripts/snapshot.sh carve out.png       # render the editor to a PNG and time a UI frame
scripts/validate.sh carve               # install the AU and run auval
```

Outputs are in `build/plugins/carve/TideCarve_artefacts/Release/`. Never change the AU codes (`Tide` / `TdCv`): Logic stores them in sessions.

## Code

- `Source/dsp/`: the audio engine, plain C++ with no JUCE, tested by `tests/DspTests.cpp`; the bell design and gain computer are shared, from [`shared/tide_dsp`](../../shared/tide_dsp).
- `Source/`: JUCE processor, parameters, presets; `Source/ui/`: the editor.
- Shared look: [`shared/tide_style`](../../shared/tide_style), with Carve's accent, deep blue; amber and violet mean the same everywhere.

## Licence

GPL-3.0 (see [LICENSE](../../LICENSE)). JUCE is used under its AGPLv3 option. SF Pro is used only if installed, never bundled.
