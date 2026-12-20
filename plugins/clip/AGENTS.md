# Tide Clip: instructions for coding agents

Tide Clip is an oversampled clipper: drive into a ceiling, a knee from hard to soft, oversampling up to 16x, output, match, mix, and a listen to what is clipped off. Logic has Clip Distortion (a coloured distortion) and limiters, but no clean, oversampled clipper for loudness. The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Clip. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/` | The whole engine: the curve (`clipCurve`), the five oversampling chains (built from the half-band stages in `shared/tide_dsp/Halfband.h`), drive, output, mix and the clipped listen |
| `Source/ui/` | The waveform (driven in amber, output in green, draggable ceiling) and the curve (drag for softness) |

## Rules

- **Identity:** `Tide` / `TdCl`, bundle ID `com.tide.clip`, accent acid green.
- **Latency is fixed at `Engine::kLatency` (58 samples) at every sample rate and every oversampling choice:** each chain is padded to the 16x one, so automating the oversampling never moves the track. The stage lengths in `kStageTaps` keep every round trip a whole number of base-rate samples; keep that when changing them (`testLatencyAndPassband` checks it).
- **Switching oversampling never clicks:** the new chain runs unheard until its filters are full, then crossfades over the old one. Every chain keeps its own state.
- **The ceiling:** the clip happens at the oversampled rate; the filters on the way down can ring up to about 2 dB past it. *Hard ceiling* adds a last clip at the base rate that guarantees it, and gives back some aliasing. Don't make that clip unconditional: it undoes what the oversampling is for (`testOversamplingCutsAliasing`).
- **Clipped listen** is heard at the input's level (divided by the drive), so it can never be louder than the dry track.
- **Lighting follows the clipping.** Green behind Drive glows with the driven level going into the clipper, amber behind Clip with how much is clipped off, and green behind Output with the level going out (`updateLights` in `Source/PluginEditor.cpp`). In the display, amber heat lights along both ceiling lines and the curve's dot glows with the same levels (`ClipView::paintGlow`). The heat bands are cached images drawn 1:1, since each costs about 1 ms per million pixels at Retina scale: keep them narrow.
- **Colours in the view:** amber is what is clipped (the driven input showing above the output, the ceiling, the knee); green the output and the curve.
- **Stable choice list:** the oversampling names (`oversamplingNames`, the same order as the chains). Append only.
- **No clicks.** Gains glide, the knee glides, listen fades. `testNoClicks` checks each kind of change; extend it when you add one.

## Checks

```sh
scripts/check.sh clip
scripts/snapshot.sh clip out.png                          # a club loop into "Drum Bus Punch"
TIDE_SNAPSHOT_PRESET=6 scripts/snapshot.sh clip out.png   # "Gritty Square": driven hard, no oversampling
```
