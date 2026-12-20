# Tide Align: instructions for coding agents

Tide Align lines up a track with a key track (the side chain), two mics on one source: a fractional delay, a polarity switch and an allpass on the track, and Analyse, which measures the offset and the polarity and writes them into the parameters. The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Align. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/Engine.h` | The windowed-sinc delay, the allpass and polarity, the live match, the capture Analyse reads and the picture of the last hit |
| `Source/dsp/Analysis.h` | Analyse: a whitened (PHAT-β) cross-correlation over the capture. Runs on the message thread, never the audio thread |
| `Source/ui/` | The display (the last hit, the offset strip with its draggable delay) and the Analyse button, result text and match meter |

## Rules

- **Identity:** `Tide` / `TdAl`, bundle ID `com.tide.align`, accent magenta.
- **Latency** is `round(10 ms × sample rate) + SincTable::kMinDelay` samples, fixed for a sample rate: a delay of 0 comes out exactly that late (whole samples are exact). Bypassed, the track still comes out that late (`processBypassed`).
- **Analyse only writes parameters.** It reads the capture on the message thread (freeze, copy, release: the audio thread never waits), and sets *Delay* and *Invert* as host-notified gestures. The sound depends on the parameters alone; the last result is saved with the session only to draw the offset strip again. An offset out of reach changes nothing.
- **The capture keeps only blocks where both tracks are over −50 dBFS,** so Analyse still finds the last hits after the transport stops. Without a key nothing is captured or measured.
- **Whitening matters.** Plain cross-correlation follows a booming mic's low end and gets it wrong (`testAnalysis`, the booming mic case, fails without it); keep the weighting when changing the analysis.
- **Lighting follows the alignment.** Violet behind Analyse glows with the key; magenta behind Time and Match glows with how well the track going out matches the key, brightest in phase, dark when they work against each other (`updateLights` in `Source/PluginEditor.cpp`).
- **Character: the tape measure.** Along the foot of the offset strip, the distance between the two mics: the case at 0 ms, the blade out to the delay with its hook on the delay line, marked every 10 cm of sound (`kSpeedOfSound`) on the strip's scale (`paintTape` in `Source/ui/AlignView.cpp`). Neutral, under the curve and the delay line; inside the plot, and left out of the lite build.
- **Colours in the view:** violet is the key, magenta the track as it goes out and the delay line; the offset curve and the analysed mark stay neutral white; red only for a match below 0 and for problems.
- **No clicks.** Delay changes under 1 ms glide, bigger ones crossfade between two read heads; polarity, the allpass and its frequency fade. `testNoClicks` checks each kind of change; extend it when you add one.

## Checks

```sh
scripts/check.sh align
scripts/snapshot.sh align out.png                          # two kick mics, after Analyse
TIDE_SNAPSHOT_RAW=1 scripts/snapshot.sh align out.png      # before Analyse: the offset and the turned-over track
TIDE_SNAPSHOT_NO_KEY=1 scripts/snapshot.sh align out.png   # no side chain routed: the red status
```
