# Tide Shape

A parametric and dynamic EQ (Audio Unit, AUv2 + AUv3, for macOS), part of the **Tide** plug-in suite. Eight bands of filters, shelves and bells, in minimum-phase, matched or linear-phase mode; bells and shelves can follow the level in their band. Inspired by the LSP Filter and Parametric Equalizer feature sets; all code is original.

![Tide Shape: the EQ display with the analyser, the band curves and the summed curve, a dynamic cut in amber and a dynamic boost, the band strip on its Dynamics page and the output panel](docs/screenshot.png)

## Features

- **Eight bands:** low and high pass, low and high shelf, bell, notch, band pass, all pass. Pass, shelf, band-pass and all-pass filters go from 6 to 96 dB/oct.
- **Phase modes:** *Minimum* (no latency, the classic EQ); *Matched* (no latency, and bells and shelves keep their analog shape near the top of the range); *Linear* (no phase shift, about 90 ms latency). The host re-aligns the track when you switch modes, so set the mode first rather than automating it.
- **Channels:** stereo, or left/right or mid/side with each band on one channel or both.
- **Dynamic bands:** a bell or shelf can move its gain when the level in its band passes a threshold, by up to its range: a negative range cuts as the band gets loud (de-essing, taming boom), a positive one boosts. Ratio, attack and release per band. The key is the band's own input or the side chain, so a band can make room for another track. Minimum and Matched phase only.
- **Display:** live pre/post analyser, each band's curve in its colour, and the summed curve. A dynamic band also shows where its gain is now, amber while it cuts, and its range as a dashed curve.
  - Drag a point to set frequency and gain: Cmd for fine moves, Shift to move along one axis.
  - Scroll over a point to set Q.
  - Double-click a point to switch its band on or off, or double-click empty space to add a band.
  - Option-click resets a band; right-click gives its type and slope.
  - Click the dB scale to change the range.
- **Band strip:** type, frequency, gain, Q, slope and channel per band, and on the Dynamics page threshold, range, ratio, attack, release and key. Drag or scroll a value, double-click to type one.
- Factory presets, every parameter automatable, smooth (click-free) changes, real-time safe, under 1 % of one core.

## Building

Part of the [Tide suite](../../README.md); run the scripts from the repository root.

```sh
scripts/build.sh shape                  # Xcode: AUv2, AUv3 (inside the Standalone app), tests
scripts/check.sh shape                  # Command Line Tools only: tests + AUv2 and Standalone build
scripts/snapshot.sh shape out.png       # render the editor to a PNG and time a UI frame
scripts/validate.sh shape               # install the AU and run auval
```

Outputs are in `build/plugins/shape/TideShape_artefacts/Release/`. Never change the AU codes (`Tide` / `TdSh`): hosts store them in sessions.

Builds are signed automatically for the Mac that built them (ad hoc), which is all a host needs to load them there. Check a build with `codesign -dv --verbose=2 "build/plugins/shape/TideShape_artefacts/Release/AU/Tide Shape.component"`.

## Code

- `Source/dsp/`: the audio engine, plain C++ with no JUCE, tested by `tests/DspTests.cpp`.
- `Source/`: JUCE processor, parameters, presets; `Source/ui/`: the editor.
- Shared look: [`shared/tide_style`](../../shared/tide_style), with Shape's accent, coral pink.

## Licence

GPL-3.0 (see [LICENSE](../../LICENSE)). JUCE is used under its AGPLv3 option. SF Pro is used only if installed, never bundled.
