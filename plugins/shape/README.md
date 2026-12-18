# Tide Shape

A parametric filter and EQ for Logic Pro (AUv2 + AUv3, macOS), part of the **Tide** plug-in suite. Eight bands of filters, shelves and bells, in minimum-phase, matched or linear-phase mode. Inspired by the LSP Filter and Parametric Equalizer feature sets; all code is original.

![Tide Shape: the EQ display with the analyser, the band curves and the summed curve, the band strip and the output panel](docs/screenshot.png)

## Features

- **Eight bands:** low and high pass, low and high shelf, bell, notch, band pass, all pass. Pass, shelf, band-pass and all-pass filters go from 6 to 96 dB/oct.
- **Phase modes:** *Minimum* (no latency, the classic EQ); *Matched* (no latency, and bells and shelves keep their analog shape near the top of the range); *Linear* (no phase shift, about 90 ms latency). Logic re-aligns the track when you switch modes, so set the mode first rather than automating it.
- **Channels:** stereo, or left/right or mid/side with each band on one channel or both.
- **Display:** live pre/post analyser, each band's curve in its colour, and the summed curve.
  - Drag a point to set frequency and gain: Cmd for fine moves, Shift to move along one axis.
  - Scroll over a point to set Q.
  - Double-click a point to switch its band on or off, or double-click empty space to add a band.
  - Option-click resets a band; right-click gives its type and slope.
  - Click the dB scale to change the range.
- **Band strip:** type, frequency, gain, Q, slope and channel per band. Drag or scroll a value, double-click to type one.
- Factory presets, every parameter automatable, smooth (click-free) changes, real-time safe, under 1 % of one core.

## Building

Needs macOS 12+, Xcode 15+ and CMake 3.22+. JUCE 9.0.7 is downloaded on first configure (or pass `JUCE_DIR=…`).

```sh
scripts/build.sh                    # Xcode: AUv2, AUv3 (inside the Standalone app), tests
scripts/check.sh                    # Command Line Tools only: tests + AUv2 and Standalone build
scripts/snapshot.sh out.png         # render the editor to a PNG and time a UI frame
scripts/validate.sh                 # install the AU and run auval
```

Outputs are in `build/TideShape_artefacts/Release/`. Never change the AU codes (`Tide` / `TdSh`): Logic stores them in sessions.

Builds are signed automatically for the Mac that built them (ad hoc), which is all Logic needs to load them there. Check a build with `codesign -dv --verbose=2 "build/TideShape_artefacts/Release/AU/Tide Shape.component"`.

## Code

- `Source/dsp/`: the audio engine, plain C++ with no JUCE, tested by `tests/DspTests.cpp`.
- `Source/`: JUCE processor, parameters, presets; `Source/ui/`: the editor.
- `shared/tide_style/`: the Tide suite's look, a verbatim copy of Tide Press's module. `scripts/sync-style.sh` refreshes it. Shape's accent is coral pink.

## Licence

GPL-3.0 (see [LICENSE](LICENSE)). JUCE is used under its AGPLv3 option. SF Pro is used only if installed, never bundled.
