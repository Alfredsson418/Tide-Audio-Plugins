# Roadmap

Candidates for the next Tide plug-ins. Each one must do something Logic's built-in plug-ins don't, or clearly expand a built-in that has few features. Nothing here is fixed: a name, subtype or accent becomes fixed only when the plug-in is added under `plugins/`. The order follows how much each plug-in can reuse from the ones already built.

| Plug-in | What it does | Beyond Logic | Lights react to | Builds on | Subtype |
|---|---|---|---|---|---|
| **Tide Gate** | Gate and expander with sidechain, filtered key, hysteresis, hold and lookahead, limited to a band like Press | Noise Gate and Expander work on the full range and show no spectrum; Gate can open only part of the spectrum, with a live display | The gate opening: the accent swells as it opens, amber as it closes down | Press's crossover, detector, sidechain filters and lookahead | `TdGt` |
| **Tide Width** | Stereo tools: mid/side balance, width per band, bass mono, correlation | Direction Mixer and Stereo Spread have no bass mono or width per band | Stereo spread: light spreads across the window with the width | Shape's mid/side split, Press's crossover | `TdWd` |
| **Tide Pulse** | Tremolo and auto-pan: sine, triangle, square and ramp shapes with smoothing, tempo sync locked to the bar, stereo phase, and a harmonic mode that swings the lows and highs in opposite phase | Tremolo has no harmonic mode and works on the full range; Pulse can pulse one band only, like Press, and shows the wave against the beat | The pulse itself: light swells and dips with the gain, sweeping left and right in auto-pan | Press's crossover, Echo's tempo sync | `TdPu` |
| **Tide Swell** | A volume and filter shape you draw over one beat to four bars (points and curves), repeated in time with the song: sidechain-style pumping without a kick, gated rhythms, swells | Nothing in Logic draws a shape locked to the tempo onto an insert; pumping takes Compressor with a kick on the side chain | The drawn shape as it plays: amber as the volume dips, the accent with the filter as it opens | Echo's tempo sync, Shape's filters, Press's gain-reduction display | `TdSw` |

## Accents

Pick each accent when work starts, and add it to the identity table in [AGENTS.md](AGENTS.md). Taken: amber (gain reduction), violet (key), northern-lights green (Press), coral pink (Shape), ice blue (Echo). Still clearly free: cyan, deep blue, moonlight white, crimson and lime yellow.

## Suite work

- **Shared DSP:** when a second plug-in needs the same engine code (Gate, Width and Pulse all need Press's crossover), move it to a JUCE-free `shared/tide_dsp/` with its own tests instead of copying it.
- **CI:** run `scripts/check.sh` on every push with GitHub Actions on a macOS runner.
- **Releases:** a signed and notarised installer per plug-in, or one for the suite. This needs an Apple Developer ID.
