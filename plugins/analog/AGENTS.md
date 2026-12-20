# Tide Analog: instructions for coding agents

Tide Analog is tape and cassette wear: saturation, wow and flutter, hiss, a high end that dulls with wear, and dropouts, with one *Memory* knob that ages all of them together. Logic's ChromaGlow models tape saturation, but nothing in Logic wobbles the pitch, wears down the top or drops out like an old tape. The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Analog. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/` | The whole engine (`Engine`), with what Memory does to each control (`MemoryWeights`, `aged`, `Effective`); the fractional delay and the half-band oversampling come from `shared/tide_dsp` |
| `Source/ui/` | The tape-speed trace with its reels and label, and the tone plot with its draggable knee (`AnalogView`) |

## Rules

- **Identity:** `Tide` / `TdHz`, bundle ID `com.tide.analog`, accent champagne. Champagne is pale and cool next to the reserved amber; keep it pale, and use no amber in Analog's display (a dropout is drawn dark, not as gain reduction).
- **Latency is fixed at `Engine::latencySamples()`:** the wow's centre (10 ms) plus the half-band round trip (31 samples): 472 samples at 44.1 kHz, 511 at 48 kHz, 991 at 96 kHz. The dry path is delayed to match, so Mix lines up.
- **Memory never changes a control's own value.** The engine runs on `Effective::of`, and the display draws the same values. Memory alone must sound exactly like the controls set where it takes them (`testDropoutsAndMemory`). Change a weight in `MemoryWeights` only, never in two places.
- **0 % is clean:** with every control at 0 the output is the input, delayed (`testCleanAndLatency`). Saturation and Wear fade in over their first steps rather than switching on a curve that still colours the sound.
- **Switches stop events from starting; they never cut one off.** Dropouts, crinkles and crackle under way run out; azimuth glides. So automating a switch never clicks. With every switch off the artefacts change nothing, to the sample (`testArtefactsAndSwitches`).
- **Randomness is seeded:** the drift, the hiss, the dropouts and the artefacts come from `dsp::Random`, reseeded by `reset()`, so a session renders the same each time. Don't reseed it anywhere else (the processor sets the parameters every block).
- **Lighting follows the wear.** Behind Motion, the accent wavers with how far the tape is off speed; behind Tone, it warms with the saturation; behind Age, it glows with Memory; behind Output, the level going out. All of it dims at each dropout (`updateLightLevels` and `updateLights` in `Source/PluginEditor.cpp`).
- **Show what Memory does.** Each control it ages shows a faint reach arc on its knob out to where Memory takes it (`tide::Knob::setReach`), and the dropout lamp lights at every dropout, Memory's included: a knob at 0 % can still be working.
- **The reels turn with the tape,** at its speed (exaggerated so wow shows), and stop with the transport. Their bodies are in the cached static layer; only the spokes and hub teeth are drawn per frame. The reels and the cassette's label are character touches, left out of the lite build; the dust shows the crackle, so it stays.
- **No clicks.** Every control glides over 30 ms. `testNoClicks` checks each kind of change; extend it when you add one.

## Checks

```sh
scripts/check.sh analog
scripts/snapshot.sh analog out.png                          # a pad, kick and hat loop into "Lost Tape"
TIDE_SNAPSHOT_PRESET=5 scripts/snapshot.sh analog out.png   # "Seasick": deep wow
```
