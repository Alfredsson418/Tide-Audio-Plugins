# Tide Carve: instructions for coding agents

Tide Carve makes room in a track for a key track (the side chain): 30 bells, a third of an octave apart, each cut the track by as much as the key is loud in that band (Key mode) or by as much as the track covers the key there (Unmask mode). The suite's [AGENTS.md](../../AGENTS.md) applies in full; this file adds only what is specific to Carve. Read [README.md](README.md) for features.

## Layout

| Path | What lives there |
|---|---|
| `Source/dsp/` | The key's and the track's band detectors, the cut per band, the overlap compensation and the bells: the whole engine. The bell design and the gain computer come from `shared/tide_dsp/` |
| `Source/ui/` | The spectrum view, on one level scale: the key, the track in and out, the cut between them, draggable threshold, depth floor and range |

## Rules

- **Identity:** `Tide` / `TdCv`, bundle ID `com.tide.carve`, accent deep blue.
- **Lighting follows the carving.** At each band's place in the window, violet along the bottom of the panels glows with the key's level there and amber along their top with the cut (`updateLights` in `Source/PluginEditor.cpp`).
- **Colours in the view:** violet is the key, amber the cut, and the accent (blue) the track, dashed coming in and solid going out. The blue also shades the range faintly behind the spectrum, the full height of the window, so the glass picks it up where Carve works on the track. Past the range's edges it fades along the bells' skirts, as far as a full cut spills over (`paintGrid`). Keep the range edges and anything else neutral, so blue only ever means the track.
- **Character: the cutting lathe.** A lacquer disc turns behind the spectrum at 33 1/3 rpm. The cutting head rides a carriage across it to the cut's centre of weight in frequency (the rim for the lows, the label for the highs), and its stylus cuts the groove in amber, as deep as the deepest cut; the groove behind it keeps the last revolution, at the radius each moment was cut (`paintLacquer`, cached, and `paintLathe` in `Source/ui/CarveView.cpp`). Kept quiet (`kLatheFade`) under a busy display; inside the plot, and left out of the lite build.
- **No latency.** The bells are minimum phase (matched); latency stays 0.
- **Only cuts.** The overlap compensation (`Engine::buildOverlapInverse`) makes the cascade's cut at each band's centre the one that band asked for; a bell gain that would boost is clipped to 0 dB. Keep it that way: Carve never boosts the track.
- **The track is measured before the cut.** Unmask cuts by the track's level minus the key's; measured after the bells, the cut would lower the level that asked for it and settle at about half (`testUnmask` fails that way). The display's track lines are the same measurement: going out is coming in plus the bells' response.
- **Choice lists:** the modes (`modeNames`, `dsp::Mode`) are stored by index; append only. Key stays the default, so old sessions sound the same.
- **The bands are fixed:** `Engine::bandHz()` is part of the sound, and the display and lights use it. Bands at or above 0.45 of the sample rate are left out.
- **No clicks.** Every setting reaches the bells through the attack and release smoothing, and coefficients glide between sub-blocks. `testNoClicks` checks each kind of change; extend it when you add one.

## Checks

```sh
scripts/check.sh carve
scripts/snapshot.sh carve out.png                          # a voice-like key over a guitar chord
TIDE_SNAPSHOT_PRESET=3 scripts/snapshot.sh carve out.png   # another factory preset
TIDE_SNAPSHOT_PRESET=8 scripts/snapshot.sh carve out.png   # Unmask mode ("Unmask Vocal")
TIDE_SNAPSHOT_NO_KEY=1 scripts/snapshot.sh carve out.png   # no side chain routed: the red status
```
