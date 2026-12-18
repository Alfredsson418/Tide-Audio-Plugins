# Roadmap

Candidates for the next Tide plug-ins. Each one must do something Logic's built-in plug-ins don't, or clearly expand a built-in that has few features. Nothing here is fixed: a name, subtype or accent becomes fixed only when the plug-in is added under `plugins/`. The order follows how much each plug-in can reuse from Press and Shape.

| Plug-in | What it does | Beyond Logic | Lights react to | Builds on | Subtype |
|---|---|---|---|---|---|
| **Tide Gate** | Gate and expander with sidechain, filtered key, hysteresis, hold and lookahead, limited to a band like Press | Noise Gate and Expander work on the full range and show no spectrum; Gate can open only part of the spectrum, with a live display | The gate opening: the accent swells as it opens, amber as it closes down | Press's crossover, detector, sidechain filters and lookahead | `TdGt` |
| **Tide Echo** | Stereo and ping-pong delay with tempo sync, feedback filters and ducking | Stereo Delay and Tape Delay have no ducking; Echo ducks the repeats under the dry signal, with filters you see on a display | Each repeat as it sounds, fading with the feedback | Shape's filters, Press's detector for ducking | `TdEc` |
| **Tide Width** | Stereo tools: mid/side balance, width per band, bass mono, correlation | Direction Mixer and Stereo Spread have no bass mono or width per band | Stereo spread: light spreads across the window with the width | Shape's mid/side split, Press's crossover | `TdWd` |

## Accents

Pick each accent when work starts, and add it to the identity table in [AGENTS.md](AGENTS.md). Taken: amber (gain reduction), violet (key), northern-lights green (Press), coral pink (Shape). Still clearly free: ice blue, cyan, deep blue, moonlight white, crimson and lime yellow.

## Suite work

- **Shared DSP:** when a second plug-in needs the same engine code (Gate and Width both need Press's crossover), move it to a JUCE-free `shared/tide_dsp/` with its own tests instead of copying it.
- **CI:** run `scripts/check.sh` on every push with GitHub Actions on a macOS runner.
- **Releases:** a signed and notarised installer per plug-in, or one for the suite. This needs an Apple Developer ID.
