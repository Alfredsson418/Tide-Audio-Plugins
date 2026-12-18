# Tide Press

A band-limited sidechain compressor for Logic Pro (AUv2 + AUv3, macOS), part of the **Tide** plug-in suite. Only the frequency range you pick is compressed; the rest passes untouched. Inspired by the LSP Sidechain Compressor's feature set; all code is original.

![Tide Press in its glass interface: the spectrum with the band, the gain-reduction history, and the Band, Dynamics and Side Chain Filter panels](docs/screenshot.png)

## Features

- **Band:** low and high edges with 12/24/48 dB/oct Linkwitz-Riley slopes. Switch an edge off for low- or high-shelf compression, both off for full-band.
- **Sidechain:** external (Logic's Side Chain menu) or internal, with a high-pass and low-pass on the detector and *Listen* to hear it.
- **Dynamics:** threshold, ratio, knee, attack, release, makeup, lookahead (0–10 ms), mix, peak/RMS, stereo link.
- **Display:** live spectrum with draggable band edges, gain-reduction curve, meter and 6 s history.
- **Glass interface:** controls on frosted glass, lit from behind by the audio: amber for gain reduction, violet for the key, green for the band. With *Reduce Transparency* on, the panels turn solid.
- Factory presets, full automation, constant 10 ms latency, real-time safe, about 0.2 % of one core.

## Building

Needs macOS 12+, Xcode 15+ and CMake 3.22+. JUCE 9.0.7 is downloaded on first configure (or pass `JUCE_DIR=…`).

```sh
scripts/build.sh                    # Xcode: AUv2, AUv3 (inside the Standalone app), tests
scripts/check.sh                    # Command Line Tools only: tests + AUv2 and Standalone build
scripts/snapshot.sh out.png         # render the editor to a PNG and time a UI frame
scripts/validate.sh                 # install the AU and run auval
```

Outputs are in `build/TidePress_artefacts/Release/`. Never change the AU codes (`Tide` / `TdPr`): Logic stores them in sessions.

## Code

- `Source/dsp/`: the audio engine, plain C++ with no JUCE, tested by `tests/DspTests.cpp`.
- `Source/`: JUCE processor, parameters, presets; `Source/ui/`: the editor.
- `shared/tide_style/`: the Tide suite's look as a JUCE module. Each plug-in sets its own accent with `TIDE_ACCENT_COLOUR` (Press: northern-lights green); amber and violet mean the same everywhere.

## Licence

GPL-3.0 (see [LICENSE](LICENSE)). JUCE is used under its AGPLv3 option. SF Pro is used only if installed, never bundled.
