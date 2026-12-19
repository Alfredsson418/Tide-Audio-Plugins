# Tide Width: instructions for coding agents

Tide Width sets the stereo width and position of up to four bands, with a mid/side balance and bass mono, around a map of the stereo field. The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Width. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/` | The crossover tree, the matrix per band (balance, width, pan), bass mono and output: the whole engine. The crossovers come from `shared/tide_dsp/` |
| `Source/StereoFifo.h` | Output frames, audio thread to UI, left and right kept together |
| `Source/ui/StereoAnalyser.*` | The FFT on the UI thread: the frequency × position grid, phase per cell, correlation per band |
| `Source/ui/StereoMap.*` | The map: the field, band brackets, crossovers, bass mono, correlation meters |

## Rules

- **Identity:** `Tide` / `TdWd`, bundle ID `com.tide.width`, accent cyan.
- **Lighting follows the stereo spread.** Lights across the window at the positions the sound comes from, brightest where the energy sits (`updateLights` in `Source/PluginEditor.cpp`, from `StereoAnalyser::columnLevel`). Red (`colours::warning`) means out of phase, on the map and the meters only.
- **No latency.** The crossovers are minimum phase; latency stays 0.
- **Defaults keep the image.** With every band at its default the output is one allpass, the same on both channels: flat in level, left and right still aligned (`testDefaultsKeepTheImage`). Keep each band phase-aligned with the others when you change the tree.
- **No setting changes the topology.** All three crossovers and the bass-mono split always run; bands past the count copy the last band's settings, and bass mono only fades its low side in and out. That is what keeps the band count and the mono switch click-free.
- **Pan keeps the mono sum.** It moves a band across (`Engine::bandMatrix`) instead of turning a side down; `testPanKeepsTheMonoSum` checks it.
- **No clicks.** Settings glide over 20 ms and each band's matrix ramps per sample. `testNoClicks` checks each kind of change; extend it when you add one.
- **UI cost:** scaling the field image up to the map is the largest part of a frame (about 3.5 ms of 12 at Retina). Don't add per-frame work over the whole map.

## Checks

```sh
scripts/check.sh width
scripts/snapshot.sh width out.png                          # a small stereo mix, preset "Master Width"
TIDE_SNAPSHOT_PRESET=8 scripts/snapshot.sh width out.png   # another factory preset ("Side Only")
```
