# Tide Press: instructions for coding agents

Tide Press is a band-limited sidechain compressor. The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Press. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/` | Detector, lookahead and the three-band engine; the crossover filters and the gain computer are in `shared/tide_dsp/` |
| `Source/ui/` | Spectrum with draggable band edges and side-chain filters, gain-reduction history, meters |

## Rules

- **Identity:** `Tide` / `TdPr`, bundle ID `com.tide.press`, accent northern-lights green.
- **Lighting follows the compression.** Amber behind the dynamics panel and meter glows with the gain reduction, violet behind the side-chain panel with the key level, and green under the band with the level inside it (`updateLights` in `Source/PluginEditor.cpp`).
- **Character: the needle.** A faint moving-coil meter fills the spectrum's background: its scale is in the cached static layer, and a muted amber needle, sprung like a VU (`NeedleBallistics` in `Source/ui/Meters.cpp`), swings with the gain reduction under the curves (`paintNeedle` in `Source/ui/SpectrumView.cpp`). It stays inside the plot, so nothing live moves under the glass.
- **Constant latency.** Latency equals the maximum lookahead (10 ms) and must not change with parameter values.
- **Inspiration:** the LSP Sidechain Compressor's feature set; no LSP code.

## Checks

```sh
scripts/check.sh press
scripts/snapshot.sh press out.png
```
