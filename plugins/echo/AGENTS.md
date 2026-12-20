# Tide Echo: instructions for coding agents

Tide Echo is a stereo and ping-pong delay with tempo sync, filters in the feedback loop and ducking. The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Echo. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/` | Fractional delay lines, loop filters, limiter, ducker: the whole engine. `Engine::taps()` predicts the repeats for the display |
| `Source/ui/` | The repeats timeline (draggable first repeats), the feedback filter curve, the ducking history (draggable threshold) |

## Rules

- **Identity:** `Tide` / `TdEc`, bundle ID `com.tide.echo`, accent ice blue.
- **Lighting follows the repeats.** Each repeat lights the glass below its place on the timeline as it sounds, in ice blue, as loud as the input was when it went in minus what the loop has taken off; the Out panel glows with the wet level; amber behind the Ducking panel swells with the ducking, violet with the key when the side chain is the key (`updateLights` in `Source/PluginEditor.cpp`).
- **Character: rings on water.** Each repeat is a faint ring spreading from the dry hit through its foot on the timeline, left repeats in the top half and right ones in the bottom, so ping-pong alternates sides. A ring fades with the loop, brightens with its repeat's light, and flashes as the repeat starts, only if the output really rose (`EngineMeters::maxWetRiseDb`) (`paintPond` in `Source/ui/EchoView.cpp`). It stays inside the plot, so nothing live moves under the glass.
- **No latency.** The dry signal passes straight through; latency stays 0.
- **No clicks.** Small time changes glide (two one-pole stages), jumps over 30 ms crossfade; gains, filter switches and the mode fade. `testNoZipper` checks every kind of change; extend it when you add one.
- **Stable choice lists** include the note values (`noteNames()` and `dsp::kNoteBeats`, same order), the modes and the key sources. Append only.
- **Tempo** comes from the host's play head on the audio thread; it is not a parameter.
- **Original code:** no LSP code, as everywhere in the suite.

## Checks

```sh
scripts/check.sh echo
scripts/snapshot.sh echo out.png
TIDE_SNAPSHOT_PRESET=3 scripts/snapshot.sh echo out.png   # another factory preset: 3 shows the free-time grid
```
