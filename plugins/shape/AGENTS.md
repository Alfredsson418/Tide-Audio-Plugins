# Tide Shape: instructions for coding agents

Tide Shape is a parametric and dynamic EQ. The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Shape. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/` | Minimum/matched IIR bands, linear-phase FIR and the dynamic bands' detectors: the whole engine. The analog prototypes and their digital designs (`EqDesign.h`), the gain computer and smoothing come from `shared/tide_dsp/` |
| `Source/ui/` | EQ display, analyser, band nodes, band strip |

## Rules

- **Identity:** `Tide` / `TdSh`, bundle ID `com.tide.shape`, accent coral pink.
- **Real-time safety in linear phase too.** FIR kernels are designed into buffers allocated in `prepare()`, never on the audio thread.
- **No zipper noise.** Smooth every parameter that changes the sound: filter coefficients glide when frequency, gain or Q change, and a change of type or slope fades the band out and back in. `testNoZipper` checks every kind of change; extend it when you add one.
- **Dynamic bands** work in minimum phase and matched only: linear phase designs its kernels ahead of time, so a band stays static there. Each band's key is its own input before any band has shaped it, or the side chain (an optional bus, mono or stereo). The move adds to the band's static gain.
- **Stable choice lists** include the filter types, slopes, phase modes, channel modes and keys. New band fields go at the end of `ids::bandFields`, and new factory presets at the end of the list.
- **Latency follows the phase mode only.** Minimum phase and matched report 0; linear phase reports the kernel's half length plus one block (about 90 ms at any sample rate). The user chose this over a constant latency. No other parameter may change the latency. The processor reports changes from the message thread (a timer).
- **Lighting follows the EQ.** Each band glows in its colour with the energy it is shaping, under its strip column and rising from its place on the display into the header; a dynamic band turns amber while it cuts. The output panel glows coral with the output level (`updateLights` in `Source/PluginEditor.cpp`).
- **Band colours** (`bandColour()` in `Source/ui/Controls.cpp`) sweep from yellow to ice blue and keep clear of the suite's reserved colours (amber, violet, the warning red) and of Shape's coral pink. A dynamic band turns amber while it cuts, so no band may already look amber.
- **Inspiration:** the LSP Filter and Parametric Equalizer feature sets; no LSP code.

## Checks

```sh
scripts/check.sh shape
scripts/snapshot.sh shape out.png
TIDE_SNAPSHOT_MODE=lr scripts/snapshot.sh shape out.png   # or ms: the per-channel view; dyn: the dynamics page
```
