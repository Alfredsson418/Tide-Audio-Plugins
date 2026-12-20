# Tide Swell: instructions for coding agents

Tide Swell plays a volume shape and a filter shape that you draw over one sixteenth to four bars, repeated in time with the song. The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Swell. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/` | The shapes (`SortedLane`), the phase locked to the song, the gain, the state-variable filter and output: the whole engine |
| `Source/ui/ShapeView.*` | The shape editor: both lanes, points and curves, the depth line, the playhead |
| `Source/ui/FilterSpectrum.*` | The Filter panel's display: input and output spectra (`tide_analysis`) and the filter's response now |

## Rules

- **Identity:** `Tide` / `TdSw`, bundle ID `com.tide.swell`, accent moonlight white.
- **Lighting follows the shapes.** Amber along the top of the panels, at the playhead, as the volume dips (scaled by the input level, so silence stays dark), and the accent along the bottom as the filter opens (`updateLights` in `Source/PluginEditor.cpp`).
- **Character: the motorised fader.** A console fader near the plot's right edge, on the plot's scale and under the shapes: its cap rides to the gain the engine applies now, as automation moves a real one (`paintFader` in `Source/ui/ShapeView.cpp`). Neutral grey and white, so amber keeps meaning what is turned down. Inside the plot, and left out of the lite build.
- **The plot is the song's time.** Its grid and beat numbers stay on the beats; Offset slides both shapes later along it, wrapping round (`displayTime` and `shapeTime` in `ShapeView`). Draw, hit-test and snap through them, so a point is dragged where it is seen.
- **No latency.** The engine reads the shape a little ahead (`lead`) instead of delaying the audio, so a gate edge still lands on the beat; latency stays 0.
- **Locked to the song.** While the host plays, the phase comes from its position in beats, so the shape lands in the same place wherever playback starts (`testFollowsTheSong`, `testGateLandsOnTheBeat`). When it stops, the shape runs free at the last tempo.
- **The shapes are parameters.** Each lane has a point count and eight time, value and curve parameters; slots past the count are ignored. Points may cross under automation, so the engine sorts them every block and never assumes order. Never add shape state outside the parameters.
- **No clicks.** Vertical edges are rounded over `kEdgeMs`; depth, mix, filter type, range and output glide over 20 ms. `testNoClicks` checks each kind of change; extend it when you add one.
- **Choice lists:** the lengths (`lengthNames`) and filter types are stored by index; append only.

## Checks

```sh
scripts/check.sh swell
scripts/snapshot.sh swell out.png                                                 # a pad and bass at 120 bpm, preset "Default"
TIDE_SNAPSHOT_PRESET=8 TIDE_SNAPSHOT_LANE=filter scripts/snapshot.sh swell out.png  # another preset ("Wobble 1/8"), the filter lane
TIDE_SNAPSHOT_OFFSET=25 scripts/snapshot.sh swell out.png                         # the shapes slid a quarter of the cycle
```
