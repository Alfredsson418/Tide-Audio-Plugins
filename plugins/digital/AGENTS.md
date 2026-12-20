# Tide Digital: instructions for coding agents

Tide Digital is the sound of a lossy codec: an MDCT, a hearing model and a bit budget decide what to throw away, with swirl, stereo collapse and packet loss on top. Logic has Bitcrusher, which only lowers the bit depth and sample rate; nothing makes the swirl, pre-echo and cut-off top of low-bitrate MP3, AAC or a video call. The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Digital. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/` | The whole engine: the MDCT (`Mdct`, on the shared FFT), the codec (`Codec`: bands, mask, bit allocation, quantising, loss) and the four frame chains (`Engine`) |
| `Source/ui/` | The spectrum in bands, the draggable lowpass edge and the stream of frames (`DigitalView`) |

## Rules

- **Identity:** `Tide` / `TdEr`, bundle ID `com.tide.digital`, accent rust. Rust sits between the reserved amber and red, so it is kept dark and brown, and Digital's own display uses neither of them.
- **Latency is fixed at `Engine::latencySamples()`, twice the longest frame's hop:** 2048 samples at 44.1 and 48 kHz, 4096 at 88.2 and 96 kHz. It depends on the sample rate only. Every shorter frame reads its input from the shared history with the difference as a delay, so changing the frame never moves the track (`testLatencyAndTransparency`).
- **Frames are powers of two near `kHopMs`,** so the frame sizes, and the pre-echo they give, sound the same at every sample rate.
- **Switching frames never clicks:** the new chain runs unheard until both frames over a sample hold real input, then crossfades over the old one.
- **The bit budget is kept:** each frame spends at most the bitrate over its hop, by the same perceptual-entropy estimate the allocation uses (`testBudget`). Fewer bits must always sound worse.
- **Randomness is seeded:** swirl's dropouts and packet loss come from `dsp::Random`, reset with the engine, so the same session renders the same way. Don't reseed it anywhere else (the processor sets the parameters every block).
- **Lost** is the delayed dry minus the coded signal, so kept plus lost is exactly the input.
- **Lighting follows what is thrown away.** Behind Codec, rust with what comes through; behind Damage, a flicker with what is thrown away and a flash for each lost frame; behind Output, the level going out (`updateLightLevels` and `updateLights` in `Source/PluginEditor.cpp`). In the display the lowpass edge glows with the same loss (`DigitalView::paintEdge`), as a cached column drawn 1:1.
- **Character: the MiniDisc.** Half a MiniDisc hangs from the top of the display at the right, behind the bars: it spins while the codec makes frames, stops when it goes quiet, and skips back at each lost frame, its laser flashing rust (`paintDisc` in `Source/ui/DigitalView.cpp`). White and rust only, inside the plot, and left out of the lite build.
- **Stable choice list:** the frame names (`frameNames`, the same order as `kHopMs`). Append only.
- **No clicks.** Mix glides, listen fades, frame changes crossfade. `testNoClicks` checks each kind of change; extend it when you add one.

## Checks

```sh
scripts/check.sh digital
scripts/snapshot.sh digital out.png                          # a pad, kick and hat loop into "Low Stream"
TIDE_SNAPSHOT_PRESET=6 scripts/snapshot.sh digital out.png   # "Glitch Stream": packet loss
TIDE_SNAPSHOT_PRESET=10 scripts/snapshot.sh digital out.png  # "Phone Call": the low cut
```
