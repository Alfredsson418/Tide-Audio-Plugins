# Tide Stage: instructions for coding agents

Tide Stage places a sound anywhere around a listener in a room seen from above, near or far, ahead or behind, and hears it from somewhere else. Distance comes from level, air taking the highs, a narrower image, the early reflections of a room, whose gap after the sound shrinks as it moves away, and the room's tail, which stays as loud while the sound fades; behind, the sound loses some top; *Heard from* puts the listener in the next room, outside the club, underwater, far away, or plays the sound on a small speaker. Logic's panners move a sound only left and right, and its reverbs add a room without placing a sound at a distance or behind the listener in it; a sound heard through a wall or water takes a chain of EQ, reverb and automation. The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Stage. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/` | The whole engine (`Engine`): the room's geometry and its image-source reflections (`StageGeometry`, shared with the display), the rooms (`kRooms`), the tail (`Tail`), and the places (`PlaceFilter`, with what each does fully in it: `wallMuffle`, `placeMuffle`, `speakerMuffle`); the delay line comes from `shared/tide_dsp` |
| `Source/ui/` | The room from above, the listener in the middle: the draggable light, the room and its reflection paths, and each place (`StageView`) |

## Rules

- **Identity:** `Tide` / `TdSt`, bundle ID `com.tide.stage`, accent steel. Steel stands apart from every other accent by its low saturation; keep it greyed.
- **No latency:** nothing looks ahead and nothing is oversampled; `getLatencySamples()` is 0. Keep it so: placing a sound must not move it in time.
- **The tail tells the distance.** Each room has its own tail (eight delay lines through a Hadamard matrix), fed from the source after the room's predelay and as loud wherever the sound stands, so further away there is more room and less sound (`testReverb`: at Reverb 50 %, against the direct sound 4 m away, `kTailLevelDb`: the studio 0 dB, a booth less, a hall more). Next room, outside and underwater send it more; far away, none. A change of room starts the engine's second tail while the first rings out: stretching a tail's lines would bend its pitch.
- **Keep level holds the whole sound,** direct, reflections and tail together, at its level 1 m away, from the same tail levels (`testDistance`): turning up only the direct sound's loss would lift the tail with it, and a sound would get louder as it moved away.
- **All the way round.** The angle glides as a direction, so it turns the short way (170 to -170 goes behind). In stereo ahead and behind pan alike; behind, the direct sound loses its top above 2.5 kHz and dips around 4 kHz, where the outer ear shadows it.
- **Right here with nothing on is the input:** at 1 m, ahead, with no reflections, no reverb and no air, the output is the input (`testDryAndLatency`). Air blends in from nothing; a place at How far in 0 is skipped.
- **Places run one after another,** each the input at amount 0, so a change of place crossfades as one amount falls and the next rises (120 ms). A small speaker runs before the stage (it stands on it); the other places after it.
- **The engine and the display share `StageGeometry`:** the display draws the reflections the engine plays. The listener stands in the middle of the room, which grows to keep a sound a metre inside its walls, in both. A change of room fades the reflections out and back in at their new places.
- **Lighting follows where the sound is.** Behind Stage, the direct sound, brighter up close; behind Room, the reflections and the tail; behind Heard from, what gets through to the place (`updateLightLevels` and `updateLights` in `Source/PluginEditor.cpp`). In the display the light swells with the level, the room fills with its tail, and a place's wall or water glows with what gets through.
- **Stable choice lists:** the rooms, places, walls and speakers (`roomNames`, `placeNames`, `wallNames`, `speakerNames`, in the order of their `dsp` enums). Append only.
- **No clicks.** Every control glides over 30 ms; values worked out every 32 samples ramp to their next value sample by sample (`Ramp`), and a place's settings glide too. `testNoClicks` checks each kind of change; extend it when you add one.

## Checks

```sh
scripts/check.sh stage
scripts/snapshot.sh stage out.png                          # a club loop, "Back of the Club"
TIDE_SNAPSHOT_PRESET=9 scripts/snapshot.sh stage out.png   # "Door Ajar": the next room (10 Club Next Door, 11 Underwater, 12 Across the Field, 13 Phone Speaker, 16 Behind You)
```
