# Tide Stage: instructions for coding agents

Tide Stage places a sound on a stage seen from above, near or far, and hears it from somewhere else. Distance comes from level, air taking the highs, a narrower image and the early reflections of a room, whose gap after the sound shrinks as it moves back; *Heard from* puts the listener in the next room, outside the club, underwater, far away, or plays the sound on a small speaker. Logic's panners move a sound only left and right, and its reverbs add a room without placing a sound at a depth in it; a sound heard through a wall or water takes a chain of EQ, reverb and automation. The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Stage. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/` | The whole engine (`Engine`): the stage's geometry and its image-source reflections (`StageGeometry`, shared with the display), the rooms (`kRooms`), and the places (`PlaceFilter`, with what each does fully in it: `wallMuffle`, `placeMuffle`, `speakerMuffle`); the delay line comes from `shared/tide_dsp` |
| `Source/ui/` | The stage from above: the draggable light, the room and its reflection paths, and each place (`StageView`) |

## Rules

- **Identity:** `Tide` / `TdSt`, bundle ID `com.tide.stage`, accent steel. Steel stands apart from every other accent by its low saturation; keep it greyed.
- **No latency:** nothing looks ahead and nothing is oversampled; `getLatencySamples()` is 0. Keep it so: placing a sound must not move it in time.
- **No reverb tail.** The reflections are early only, smeared by two short allpasses per channel; a long tail belongs to the mix's reverb, which Stage sits in front of.
- **Right here with nothing on is the input:** at 1 m, in the middle, with no reflections and no air, the output is the input (`testDryAndLatency`). Air blends in from nothing; a place at How far in 0 is skipped.
- **Places run one after another,** each the input at amount 0, so a change of place crossfades as one amount falls and the next rises (120 ms). A small speaker runs before the stage (it stands on it); the other places after it.
- **The engine and the display share `StageGeometry`:** the display draws the reflections the engine plays. The room grows deeper to hold a sound further back than it is deep, in both.
- **Lighting follows where the sound is.** Behind Stage, the direct sound, brighter up front; behind Room, the reflections; behind Heard from, what gets through to the place (`updateLightLevels` and `updateLights` in `Source/PluginEditor.cpp`). In the display the light swells with the level, and a place's wall or water glows with what gets through.
- **Stable choice lists:** the rooms, places, walls and speakers (`roomNames`, `placeNames`, `wallNames`, `speakerNames`, in the order of their `dsp` enums). Append only.
- **No clicks.** Every control glides over 30 ms; values worked out every 32 samples ramp to their next value sample by sample (`Ramp`), and a place's settings glide too. `testNoClicks` checks each kind of change; extend it when you add one.

## Checks

```sh
scripts/check.sh stage
scripts/snapshot.sh stage out.png                          # a club loop, "Back of the Club"
TIDE_SNAPSHOT_PRESET=9 scripts/snapshot.sh stage out.png   # "Door Ajar": the next room (10 Club Next Door, 11 Underwater, 12 Across the Field, 13 Phone Speaker)
```
