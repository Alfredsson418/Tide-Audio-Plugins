# Tide Width

Stereo width and position per band, around a map of the stereo field, (Audio Unit, AUv2 + AUv3, for macOS), part of the **Tide** plug-in suite. You see where each sound sits, from left to right and from the lows to the highs, then narrow, widen or move a range of it, fold the bass to mono and watch what would cancel on mono speakers. All code is original.

![Tide Width: the stereo field as a map, bright where the energy sits, with three bands as brackets, the bass-mono area hatched, each band's correlation on the right, and the Bands and Stereo panels](docs/screenshot.png)

## Features

- **Stereo map:** left to right is the position, bottom to top the frequency, brightness the energy. Content that stays out of phase (it would cancel in mono) turns red.
- **Up to 4 bands,** each with *Width* (0 % mono, 100 % unchanged, 200 % twice the side) and *Pan*. Pan moves a band across instead of turning one side down, so the mono sum never changes.
- **On the map:** each band is a bracket over its frequencies. Drag its edges for the width, its middle to move it, and the lines between bands for the crossovers; Option-click resets.
- **Stereo:** *Mid / Side* balance turns the centre or the sides down; *Bass mono* folds everything below *Mono Below* to mono; *Output*.
- **Correlation:** per band beside the map and for the whole signal in the header, red below zero.
- **Glass interface:** lit from behind across the window where the sound sits, so a narrow mix lights the middle and a wide one the whole width. With *Reduce Transparency* on, the panels turn solid.
- Mono, mono-to-stereo (pan still places each band) and stereo tracks. Factory presets, full automation, click-free changes, no latency, real-time safe, well under 1 % of one core.

## Building

Part of the [Tide suite](../../README.md); run the scripts from the repository root.

```sh
scripts/build.sh width                  # Xcode: AUv2, AUv3 (inside the Standalone app), tests
scripts/check.sh width                  # Command Line Tools only: tests + AUv2 and Standalone build
scripts/snapshot.sh width out.png       # render the editor to a PNG and time a UI frame
scripts/validate.sh width               # install the AU and run auval
```

Outputs are in `build/plugins/width/TideWidth_artefacts/Release/`. Never change the AU codes (`Tide` / `TdWd`): hosts store them in sessions.

## Code

- `Source/dsp/`: the audio engine, plain C++ with no JUCE, tested by `tests/DspTests.cpp`; the crossovers are shared, from [`shared/tide_dsp`](../../shared/tide_dsp).
- `Source/`: JUCE processor, parameters, presets; `Source/ui/`: the analyser and the editor.
- Shared look: [`shared/tide_style`](../../shared/tide_style), with Width's accent, cyan.

## Licence

GPL-3.0 (see [LICENSE](../../LICENSE)). JUCE is used under its AGPLv3 option. SF Pro is used only if installed, never bundled.
