# Tide Waver: instructions for coding agents

Tide Waver is a tremolo, auto-pan and harmonic tremolo, locked to the song. The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Waver. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/` | LFO, shapes, gains and the band split: the whole engine. `Engine::wave()` and `gains()` are static so the display draws what the engine plays. The crossover comes from `shared/tide_dsp/` |
| `Source/ui/` | The two-cycle wave display, split into left (or lows) above and right (or highs) below, with its playhead, and the Band panel's display |

## Rules

- **Identity:** `Tide` / `TdPu`, bundle ID `com.tide.waver`, accent lime yellow.
- **Lighting follows the pulse.** Accent light on the left follows the left channel's gain and on the right the right's, so pan sweeps it across and a stereo offset alternates it; in harmonic mode the lows light the left and the highs the right. Scaled by the input level (`updateLights` in `Source/PluginEditor.cpp`).
- **Character: the tremolo lamps.** The bulbs of an optical tremolo, one per channel where its curve is: the left's (or the lows') hangs from the top of the display, the right's (or the highs') stands on the bottom. Each filament glows with the gain the engine applies to its channel now (`paintLamps` in `Source/ui/WaverView.cpp`). White, like a real bulb, so they stand apart from the accent curves. Inside the plot, so nothing live moves under the glass, and left out of the lite build.
- **No latency.** The crossovers are minimum phase; latency stays 0.
- **Locked to the song.** While the host plays, a synced cycle follows the song position (`Transport`); when it stops, the LFO runs on at the synced rate. The tempo and position are not parameters.
- **No clicks.** Square and ramp edges are never shorter than `kMinEdgeMs`; a shape or mode change or a playhead jump crossfades; depth and the offsets glide. `testNoClicks` checks every kind of change; extend it when you add one.
- **Stable choice lists** include the note values (`noteNames()` and `dsp::kNoteBeats`, same order), the shapes and the modes. Append only.

## Checks

```sh
scripts/check.sh waver
scripts/snapshot.sh waver out.png                          # plays at 120 bpm, so the cycle is locked
TIDE_SNAPSHOT_PRESET=5 scripts/snapshot.sh waver out.png   # another factory preset: 5 is harmonic, free running
```
