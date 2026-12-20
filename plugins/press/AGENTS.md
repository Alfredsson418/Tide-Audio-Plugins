# Tide Press: instructions for coding agents

Tide Press is a band-limited sidechain compressor. The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Press. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/` | Detector, lookahead and the three-band engine; the crossover filters and the gain computer are in `shared/tide_dsp/` |
| `Source/ui/` | Spectrum with draggable band edges and side-chain filters, gain-reduction history, meters |

## Rules

- **Identity:** `Tide` / `TdPr`, bundle ID `com.tide.press`, accent northern-lights green.
- **Lighting follows the compression.** Amber behind the dynamics panel glows with the gain reduction; behind the meter it hangs from the top of the glass, brightest in the middle, down to where the needle points, as a meter would, violet behind the side-chain panel with the key level, and green under the band with the level inside it (`updateLights` in `Source/PluginEditor.cpp`).
- **Character: the needle.** The gain-reduction meter is a moving-coil meter on its side, on a glass panel beside the spectrum (nothing live is drawn under it): its pivot on the right, its scale on the response curve's (`SpectrumView::yForReduction`), so the needle's tip is level with the same cut on the curve. An amber needle sprung like a VU (`NeedleBallistics`), an amber mark holding the peak, and the exact peak inside the arc in Nixie tubes, drawn from the suite's font (no bundled typeface) (the suite's `tide::NeedleMeter`). Its face is cached; only the needle and the mark are drawn each frame. It is the plug-in's only gain-reduction meter, so it shows what the audio does and stays in the lite build.
- **Control colours:** the controls that decide the gain reduction (threshold, ratio, knee, attack, release, lookahead, peak/RMS) are amber and the side chain's violet. Makeup and mix stay neutral: makeup turns the track up, and amber means turned down.
- **Constant latency.** Latency equals the maximum lookahead (10 ms) and must not change with parameter values.
- **Inspiration:** the LSP Sidechain Compressor's feature set; no LSP code.

## Checks

```sh
scripts/check.sh press
scripts/snapshot.sh press out.png
```
