# Tide Digital: instructions for coding agents

Tide Digital is what digital media and coding do to a sound, by type. *Codec* is a lossy codec: an MDCT, a hearing model and a bit budget decide what to throw away, with swirl, stereo collapse and packet loss on top. *Sampler* is an old sampler: few bits, its own rate, a driven converter and the aliasing left in. *Glitch* is a skipping CD, a starved buffer and dropped packets. Logic has Bitcrusher, which only lowers the bit depth and sample rate; nothing makes the swirl, pre-echo and cut-off top of low-bitrate MP3, AAC or a video call, an old sampler's filters and drive, or a stream that skips. The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Digital. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/` | The whole engine: the MDCT (`Mdct`, on the shared FFT), the codec (`Codec`: bands, mask, bit allocation, quantising, loss), the `Sampler`, the `Glitch`, and the chains that run them (`Engine`: one per codec frame, one for the sampler, one for the glitch) |
| `Source/ui/` | The spectrum in bands, the draggable edge (the codec's lowpass or the sampler's Nyquist), the stream of frames and the type's object (`DigitalView`) |

## Rules

- **Identity:** `Tide` / `TdEr`, bundle ID `com.tide.digital`, accent rust. Rust sits between the reserved amber and red, so it is kept dark and brown, and Digital's own display uses neither of them.
- **Latency is fixed at `Engine::latencySamples()`, twice the longest frame's hop:** 2048 samples at 44.1 and 48 kHz, 4096 at 88.2 and 96 kHz. It depends on the sample rate only. Every shorter frame reads its input from the shared history with the difference as a delay, so changing the frame never moves the track (`testLatencyAndTransparency`).
- **Frames are powers of two near `kHopMs`,** so the frame sizes, and the pre-echo they give, sound the same at every sample rate.
- **Switching frames or types never clicks:** the new chain runs unheard until both frames over a sample hold real input, then crossfades over the old one. The sampler and glitch run before their chain's MDCT, which hands their output back whole, so every type has the same latency.
- **Codec is what Digital always was:** a codec render, audio and display, must stay bitwise identical to the engine before types. Keep the sampler and glitch out of the codec chains.
- **A glitch with nothing on is the input,** to the sample, delayed (`testTypes`); it draws from its `dsp::Random` only when something can happen. Every jump it makes crossfades over 2 ms.
- **The bit budget is kept:** each frame spends at most the bitrate over its hop, by the same perceptual-entropy estimate the allocation uses (`testBudget`). Fewer bits must always sound worse.
- **Randomness is seeded:** swirl's dropouts, packet loss and the glitches come from `dsp::Random`, reset with their chain, so the same session renders the same way. Don't reseed it anywhere else (the processor sets the parameters every block).
- **Lost** is the delayed dry minus the coded signal, so kept plus lost is exactly the input.
- **Lighting follows what is thrown away.** Behind the first panel (Codec, Sampler or Glitch), rust with what comes through; behind the second (Damage or Grit), a flicker with what is thrown away and a flash for each lost frame or glitched slice; behind Output, the level going out (`updateLightLevels` and `updateLights` in `Source/PluginEditor.cpp`). In the display the lowpass edge glows with the same loss (`DigitalView::paintEdge`), as a cached column drawn 1:1.
- **Character follows the type.** For the codec, half a MiniDisc hangs from the top of the display at the right, behind the bars: it spins while the codec makes frames, stops when it goes quiet, and skips back at each lost frame, its laser flashing rust (`paintDisc`). For the sampler, a sampler's top in the same corner: a backlit screen with the bits and rate, and pads that light on hits (`paintSampler`). For the glitch, a CD in its tray, its laser jumping back towards the centre at each glitch (`paintCd`). White and rust only, inside the plot, and left out of the lite build.
- **Stable choice lists:** the frame names (`frameNames`, the same order as `kHopMs`) and the types (`typeNames`, the order of `dsp::Type`). Append only.
- **No clicks.** Mix glides, listen fades, frame changes crossfade. `testNoClicks` checks each kind of change; extend it when you add one.

## Checks

```sh
scripts/check.sh digital
scripts/snapshot.sh digital out.png                          # a pad, kick and hat loop into "Low Stream"
TIDE_SNAPSHOT_PRESET=6 scripts/snapshot.sh digital out.png   # "Glitch Stream": packet loss
TIDE_SNAPSHOT_PRESET=10 scripts/snapshot.sh digital out.png  # "Phone Call": the low cut
TIDE_SNAPSHOT_PRESET=11 scripts/snapshot.sh digital out.png  # "12-bit Drums": the sampler (12 Crunchy Sampler, 13 Toy Keyboard)
TIDE_SNAPSHOT_PRESET=14 scripts/snapshot.sh digital out.png  # "Skipping CD": the glitch (15 Buffer Stutter, 16 Broken Stream)
```
