# Tide Waver

A tremolo, auto-pan and harmonic tremolo (Audio Unit, AUv2 + AUv3, for macOS), part of the **Tide** plug-in suite. The cycle locks to the song, and it can move just one band of the spectrum. All code is original.

![Tide Waver: two cycles of the left and right gain against the beat, left above and right below, with a tremolo lamp for each, and the Rate, Shape and Band panels](docs/screenshot.png)

## Features

- **Modes:** *Tremolo* moves the level, *Pan* moves it between left and right at constant power, *Harmonic* moves the lows and highs in turn, like a vintage amp.
- **Rate:** synced to the song's tempo (1/32 to 4 bars, straight, dotted and triplet) or free from 0.05 to 20 Hz. While the song plays, the cycle follows the song position, so it lands on the beat wherever you start.
- **Shapes:** sine, triangle, square, ramp up (a pump on the beat) and ramp down, with *Smooth* to round the edges. Even a hard square fades over 2 ms, so it never clicks.
- **Phase** sets where in the beat the cycle starts; **Stereo** runs the right channel ahead, up to 180° (not in Pan, which already moves the channels in opposite directions).
- **Band:** low and high edges (24 dB/oct) limit the effect to one range, so only the lows pump or only the highs shimmer.
- **Display:** two cycles of the gain against the beat with a playhead, left (or the lows) above a centre line and right (or the highs) below it, a tremolo lamp for each glowing with its gain, and the band with the harmonic split.
- **Glass interface:** controls on frosted glass, lit from behind in lime yellow by the pulse itself, left and right. With *Reduce Transparency* on, the panels turn solid.
- Factory presets, full automation, click-free changes, no latency, real-time safe, about 0.15 % of one core.

## Building

Part of the [Tide suite](../../README.md); run the scripts from the repository root.

```sh
scripts/build.sh waver                  # Xcode: AUv2, AUv3 (inside the Standalone app), tests
scripts/check.sh waver                  # Command Line Tools only: tests + AUv2 and Standalone build
scripts/snapshot.sh waver out.png       # render the editor to a PNG and time a UI frame
scripts/validate.sh waver               # install the AU and run auval
```

Outputs are in `build/plugins/waver/TideWaver_artefacts/Release/`. Never change the AU codes (`Tide` / `TdPu`): hosts store them in sessions.

## Code

- `Source/dsp/`: the audio engine, plain C++ with no JUCE, tested by `tests/DspTests.cpp`; the crossover is shared, from [`shared/tide_dsp`](../../shared/tide_dsp).
- `Source/`: JUCE processor, parameters, presets; `Source/ui/`: the editor.
- Shared look: [`shared/tide_style`](../../shared/tide_style), with Waver's accent, lime yellow; amber and violet mean the same everywhere.

## Licence

GPL-3.0 (see [LICENSE](../../LICENSE)). JUCE is used under its AGPLv3 option. SF Pro is used only if installed, never bundled.
