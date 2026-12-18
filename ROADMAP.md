# Roadmap

Candidates for the next Tide plug-ins. Nothing here is fixed. A name, subtype or accent becomes fixed only when the plug-in is added under `plugins/`. The order follows how much each plug-in can reuse from Press and Shape.

## Next: dynamics built on Press

| Plug-in | What it does | Lights react to | Builds on | Subtype |
|---|---|---|---|---|
| **Tide Gate** | Gate and expander with sidechain, filtered key, hysteresis, hold and lookahead | The gate opening: the accent swells as it opens, amber as it closes down | Press's detector, sidechain filters and lookahead | `TdGt` |
| **Tide Limit** | Lookahead brickwall limiter with true-peak ceiling and oversampling | Gain reduction in amber, strongest at the ceiling | Press's gain computer and lookahead; new true-peak detector | `TdLm` |
| **Tide Split** | Multiband compressor: up to four bands, each with its own dynamics | Each band's gain reduction, in amber behind its own panel and under its range on the display | Press's Linkwitz-Riley crossover and dynamics, Shape's band colours | `TdSp` |

## Then: combining Press and Shape

| Plug-in | What it does | Lights react to | Builds on | Subtype |
|---|---|---|---|---|
| **Tide Swell** | Dynamic EQ: bells and shelves that cut or boost when their band crosses a threshold, with optional external key | Each band's dynamic gain change, in its colour, amber when it cuts | Shape's filters and display, Press's detector | `TdSw` |
| **Tide Gauge** | Loudness and spectrum meter: LUFS momentary, short-term and integrated, true peak, correlation | Distance from a loudness target: calm below it, the accent at it, amber above it | Shape's analyser and FFT | `TdGa` |

## Later: time and colour

| Plug-in | What it does | Lights react to | Builds on | Subtype |
|---|---|---|---|---|
| **Tide Echo** | Stereo and ping-pong delay with tempo sync, feedback filters and ducking | Each repeat as it sounds, fading with the feedback | Shape's filters, Press's detector for ducking | `TdEc` |
| **Tide Fathom** | Algorithmic reverb with pre-delay, size, damping and ducking | The tail: the glow blooms with the input and decays with the reverb | Shape's filters; new reverb engine | `TdFa` |
| **Tide Drive** | Saturation and soft clipping with oversampling, per band or full-range | The amount of drive applied, hotter as it pushes harder | Press's crossover; new waveshapers and oversampling | `TdDr` |
| **Tide Width** | Stereo tools: mid/side balance, width, bass mono, correlation | Stereo spread: light spreads across the window with the width | Shape's mid/side split | `TdWd` |

## Accents

Pick each accent when work starts, and add it to the identity table in [AGENTS.md](AGENTS.md). Taken: amber (gain reduction), violet (key), northern-lights green (Press), coral pink (Shape). Still clearly free: ice blue, cyan, deep blue, moonlight white, crimson and lime yellow.

## Suite work

- **Shared DSP:** when a second plug-in needs the same engine code (Gate, Limit and Split all need Press's detector and crossover), move it to a JUCE-free `shared/tide_dsp/` with its own tests instead of copying it.
- **CI:** run `scripts/check.sh` on every push with GitHub Actions on a macOS runner.
- **Releases:** a signed and notarised installer per plug-in, or one for the suite. This needs an Apple Developer ID.
