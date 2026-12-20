# Tide Digital: instructions for coding agents

Tide Digital is the sound of a lossy codec: an MDCT, a hearing model and a bit budget decide what to throw away, with swirl, stereo collapse and packet loss on top; or a speech codec, as phones use; then, if chosen, the small speaker it plays on. Logic has Bitcrusher, which only lowers the bit depth and sample rate; nothing makes the swirl, pre-echo and cut-off top of low-bitrate MP3, AAC or a video call. The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Digital. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/` | The whole engine: the MDCT (`Mdct`, on the shared FFT), the Music codec (`Codec`: bands, mask, bit allocation, quantising, loss), the four frame chains (`Engine`), the Voice codec (`VoiceCodec`) and the speakers (`SpeakerModel`) |
| `Source/ui/` | The spectrum in bands, the draggable lowpass edge and the stream of frames (`DigitalView`) |

## Rules

- **Identity:** `Tide` / `TdEr`, bundle ID `com.tide.digital`, accent rust. Rust sits between the reserved amber and red, so it is kept dark and brown, and Digital's own display uses neither of them.
- **Latency is fixed at `Engine::latencySamples()`, twice the longest frame's hop:** 2048 samples at 44.1 and 48 kHz, 4096 at 88.2 and 96 kHz. It depends on the sample rate only. Every shorter frame reads its input from the shared history with the difference as a delay, so changing the frame never moves the track (`testLatencyAndTransparency`).
- **Frames are powers of two near `kHopMs`,** so the frame sizes, and the pre-echo they give, sound the same at every sample rate.
- **Switching frames never clicks:** the new chain runs unheard until both frames over a sample hold real input, then crossfades over the old one.
- **The bit budget is kept:** each frame spends at most the bitrate over its hop, by the same perceptual-entropy estimate the allocation uses (`testBudget`). Fewer bits must always sound worse.
- **Randomness is seeded:** swirl's dropouts and packet loss come from `dsp::Random`, reset with the engine, so the same session renders the same way. Don't reseed it anywhere else (the processor sets the parameters every block).
- **Lost** is the delayed dry minus the coded signal, so kept plus lost is exactly the input. The speaker plays after the codec and is left out of Lost.
- **Two codecs, chosen, not named after products.** Music is the MDCT codec above; Voice (`VoiceCodec`) is a CELP-style speech codec: mono at about 24 kHz, 20 ms frames, a vocal-tract filter as quantised log-area ratios, a pitch repeat and pulses per 5 ms. More bits always sound better in both (`testVoice`). Voice lines up with the same fixed latency (`kVoiceFilterDelay` covers its filters, measured at 44.1, 48 and 96 kHz), so Mix and Lost work; a change of codec crossfades once Voice gives real output. Don't add codecs that would sound alike, such as MP3 against AAC: the dropped Sampler and Glitch types taught that.
- **Played on:** a few fixed speaker models (`SpeakerModel`: range, a box resonance, drive, width), after the codec. A change of device runs the new one unheard for 10 ms, then crossfades.
- **Lighting follows what is thrown away.** Behind Codec, rust with what comes through; behind Damage, a flicker with what is thrown away and a flash for each lost frame; behind Output, the level going out (`updateLightLevels` and `updateLights` in `Source/PluginEditor.cpp`). In the display the lowpass edge glows with the same loss (`DigitalView::paintEdge`), as a cached column drawn 1:1.
- **Character: the MiniDisc.** Half a MiniDisc hangs from the top of the display at the right, behind the bars: it spins while the codec makes frames, stops when it goes quiet, and skips back at each lost frame, its laser flashing rust (`paintDisc` in `Source/ui/DigitalView.cpp`). White and rust only, inside the plot, and left out of the lite build.
- **Stable choice lists:** the frame names (`frameNames`, the same order as `kHopMs`), the codecs (`codecNames`) and the speakers (`speakerNames`), in the order of their `dsp` enums. Append only.
- **No clicks.** Mix glides, listen fades, frame changes crossfade. `testNoClicks` checks each kind of change; extend it when you add one.

## Checks

```sh
scripts/check.sh digital
scripts/snapshot.sh digital out.png                          # a pad, kick and hat loop into "Low Stream"
TIDE_SNAPSHOT_PRESET=6 scripts/snapshot.sh digital out.png   # "Glitch Stream": packet loss
TIDE_SNAPSHOT_PRESET=10 scripts/snapshot.sh digital out.png  # "Phone Call": the low cut
TIDE_SNAPSHOT_PRESET=11 scripts/snapshot.sh digital out.png  # "Voice Note on a Phone": Voice, played on a phone
```
