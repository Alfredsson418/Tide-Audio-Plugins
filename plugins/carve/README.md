# Tide Carve

Makes room in a track for another one, (Audio Unit, AUv2 + AUv3, for macOS), part of the **Tide** plug-in suite. Put it on the guitars, route the vocal to its side chain, and the guitars step back only where the voice is singing and only while it sings. All code is original.

![Tide Carve: the key's spectrum in violet, the track in blue coming in (dashed) and going out (solid), the cut between them in amber, and the Key, Cut and Output panels](docs/screenshot.png)

## Features

- **30 bands,** a third of an octave apart from 25 Hz to 20 kHz. Each listens to the key and the track in its band and cuts the track there, down to the depth.
- **Two modes:** *Key* cuts by as much as the key is over the threshold, whatever the track has there. *Unmask* cuts only as much as the track covers the key, plus a *Margin*: where the key already stands out, the track is left alone.
- **Key:** *Threshold* (dB RMS per band), *Attack* and *Release*.
- **Cut:** the mode, *Depth* (the deepest cut), *Margin* (Unmask: how far the key should end up over the track), and a *Low* to *High* range outside which nothing is cut.
- **It only cuts.** Overlapping bells are compensated, so each band gets the cut it asked for, and the track is never boosted.
- **Display:** everything on one level scale. The key in violet, brighter above the threshold; the track in blue, dashed as it comes in and solid as it goes out; the cut as the amber area between them. Behind it, a lathe cuts a record of the carving: the head moves to where Carve cuts, and the groove shows how deep. Drag the violet line for the threshold, the dotted amber floor (the deepest the track can go) for the depth and the edges for the range; Option-click resets.
- **Glass interface:** lit from behind at each band's place, violet with the key and amber with the cut. With *Reduce Transparency* on, the panels turn solid.
- Factory presets, full automation, click-free changes, no latency, real-time safe, about 1.2 % of one core.

## Building

Part of the [Tide suite](../../README.md); run the scripts from the repository root.

```sh
scripts/build.sh carve                  # Xcode: AUv2, AUv3 (inside the Standalone app), tests
scripts/check.sh carve                  # Command Line Tools only: tests + AUv2 and Standalone build
scripts/snapshot.sh carve out.png       # render the editor to a PNG and time a UI frame
scripts/validate.sh carve               # install the AU and run auval
```

Outputs are in `build/plugins/carve/TideCarve_artefacts/Release/`. Never change the AU codes (`Tide` / `TdCv`): hosts store them in sessions.

## Code

- `Source/dsp/`: the audio engine, plain C++ with no JUCE, tested by `tests/DspTests.cpp`; the bell design and gain computer are shared, from [`shared/tide_dsp`](../../shared/tide_dsp).
- `Source/`: JUCE processor, parameters, presets; `Source/ui/`: the editor.
- Shared look: [`shared/tide_style`](../../shared/tide_style), with Carve's accent, deep blue; amber and violet mean the same everywhere.

## Licence

GPL-3.0 (see [LICENSE](../../LICENSE)). JUCE is used under its AGPLv3 option. SF Pro is used only if installed, never bundled.
