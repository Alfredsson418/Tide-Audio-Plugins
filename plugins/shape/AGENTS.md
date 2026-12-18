# Tide Shape: instructions for coding agents

Tide Shape is a parametric filter and EQ. The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Shape. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/` | Analog prototypes, minimum/matched IIR and linear-phase FIR: the whole engine |
| `Source/ui/` | EQ display, analyser, band nodes, band strip |

## Rules

- **Identity:** `Tide` / `TdSh`, bundle ID `com.tide.shape`, accent coral pink.
- **Real-time safety in linear phase too.** FIR kernels are designed into buffers allocated in `prepare()`, never on the audio thread.
- **No zipper noise.** Smooth every parameter that changes the sound: filter coefficients glide when frequency, gain or Q change, and a change of type or slope fades the band out and back in. `testNoZipper` checks every kind of change; extend it when you add one.
- **Stable choice lists** include the filter types, slopes, phase modes and channel modes.
- **Latency follows the phase mode only.** Minimum phase and matched report 0; linear phase reports the kernel's half length plus one block (about 90 ms at any sample rate). The user chose this over a constant latency. No other parameter may change the latency. The processor reports changes from the message thread (a timer).
- **Lighting follows the EQ.** Each band glows in its colour with the energy it is shaping, under its strip column and rising from its place on the display into the header; the output panel glows coral with the output level (`updateLights` in `Source/PluginEditor.cpp`).
- **Band colours** (`bandColour()` in `Source/ui/Controls.cpp`) keep clear of amber and violet.
- **Inspiration:** the LSP Filter and Parametric Equalizer feature sets; no LSP code.

## Checks

```sh
scripts/check.sh shape
scripts/snapshot.sh shape out.png
TIDE_SNAPSHOT_MODE=lr scripts/snapshot.sh shape out.png   # or ms: the per-channel view
```
