# Tide Clip

An oversampled clipper (Audio Unit, AUv2 + AUv3, for macOS), part of the **Tide** plug-in suite. Push drums, a bus or a master into a ceiling and the peaks are cut off instead of turned down, so it gets louder without a limiter's pumping. From a hard, edgy clip to a soft, round knee. All code is original.

![Tide Clip: the waveform with the clipped-off peaks in amber over the green output and the dashed ceiling, the curve with its knee, and the Drive, Clip and Output panels](docs/screenshot.png)

## Features

- **Drive** pushes the track into the **Ceiling**; every dB over it is clipped off. The output never goes above the ceiling (see *Hard ceiling*).
- **Softness:** 0 % is a hard clip, flat at the ceiling. Higher, the curve bends into the ceiling gradually, rounder and with fewer high harmonics.
- **Oversampling:** off, 2x, 4x, 8x or 16x. Clipping makes harmonics above the audible range; oversampling stops them folding back as harsh aliasing (a hard-clipped 7 kHz tone: −18 dB of aliases off, −48 dB at 4x, −70 dB at 16x). Off is grittier, on purpose if you like.
- **Hard ceiling:** with oversampling, the filters can ring up to about 2 dB past the ceiling when driven hard. On, a last clip catches that, at the cost of some aliasing.
- **Output**, **Mix** for parallel clipping, **Match** to turn the output down by the drive (hear the clipping at the same level), and **Clipped** to hear only what is cut off.
- **Display:** the last three seconds, with what goes in in amber and what comes out in green over it, so the amber left showing is what was clipped. Drag the dashed ceiling. Beside it the curve, with the knee shaded; drag it sideways for the softness. Option-click resets.
- **Glass interface:** lit from behind, green with how hard the track is driven and with what comes out, amber with how much is clipped off. With *Reduce Transparency* on, the panels turn solid.
- Factory presets, full automation, click-free changes (oversampling too), real-time safe. A fixed latency of 58 samples, whatever the oversampling.

## Building

Part of the [Tide suite](../../README.md); run the scripts from the repository root.

```sh
scripts/build.sh clip                  # Xcode: AUv2, AUv3 (inside the Standalone app), tests
scripts/check.sh clip                  # Command Line Tools only: tests + AUv2 and Standalone build
scripts/snapshot.sh clip out.png       # render the editor to a PNG and time a UI frame
scripts/validate.sh clip               # install the AU and run auval
```

Outputs are in `build/plugins/clip/TideClip_artefacts/Release/`. Never change the AU codes (`Tide` / `TdCl`): hosts store them in sessions.

## Code

- `Source/dsp/`: the audio engine, plain C++ with no JUCE, tested by `tests/DspTests.cpp`; smoothing and delay come from [`shared/tide_dsp`](../../shared/tide_dsp).
- `Source/`: JUCE processor, parameters, presets; `Source/ui/`: the editor.
- Shared look: [`shared/tide_style`](../../shared/tide_style), with Clip's accent, acid green; amber means gain reduction everywhere, here what is clipped off.

## Licence

GPL-3.0 (see [LICENSE](../../LICENSE)). JUCE is used under its AGPLv3 option. SF Pro is used only if installed, never bundled.
