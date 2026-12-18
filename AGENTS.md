# Tide Press: instructions for coding agents

Tide Press is a band-limited sidechain compressor for Logic Pro (AUv2 + AUv3, macOS, JUCE, C++20). It belongs to the Tide plug-in suite. Read [README.md](README.md) for features and building.

## Layout

| Path | What lives there | Rule |
|---|---|---|
| `Source/dsp/` | The whole audio engine, header-only | Must **not** include JUCE, so it can be tested on its own |
| `Source/` | JUCE processor, parameters, presets | Keep it a thin layer over `dsp::Engine` |
| `Source/ui/` | Editor components (spectrum, meters) | UI thread only |
| `shared/tide_style/` | JUCE module shared by the Tide suite (Tide Shape uses it too) | Nothing specific to Press goes here |
| `tests/DspTests.cpp` | Engine tests and CPU benchmark, no JUCE needed | Add a test for every DSP change |
| `scripts/` | Build, check, auval | |

## Commit regularly

The user wants a steady history of small commits.

- **Commit after every self-contained change that passes `scripts/check.sh`.** Examples: one fix, one feature, one refactor, one docs update. Don't let unrelated changes pile up in the working tree, and don't wait until the end of a session.
- **One logical change per commit.** If you notice an unrelated problem, finish and commit the current change first, then fix the other one in its own commit.
- **Never commit a broken state.** Run `scripts/check.sh` before every commit that touches code. Docs-only commits don't need it.
- **Message format:** a short imperative subject (at most 72 characters, no trailing period), a blank line, then a body explaining *why*, plus anything a reviewer should know. Say what you verified, and what you couldn't verify (for example "not tested in Logic").
- **Branches:** work on a feature branch (`feat/…`, `fix/…`, `docs/…`), never directly on `main`. Don't push, merge, rebase published history, or force-push unless the user asks.
- **Never commit:**
  - `build*/` or other build output
  - downloaded JUCE checkouts
  - certificates, credentials, `.env` files, or Apple account details
- Stage files by name (`git add path …`), not with `git add -A`, so stray files stay out.

## Checks

```sh
scripts/check.sh                  # DSP tests + full JUCE build (AUv2 + Standalone); JUCE is downloaded if needed
JUCE_DIR=/path/to/JUCE scripts/check.sh
```

- **UI changes:** look at them before committing. `scripts/snapshot.sh out.png` renders the editor at Retina scale and prints the cost of a UI frame; open the PNG. Check the Reduce Transparency fallback with `TIDE_REDUCE_TRANSPARENCY=1`. Keep a full Retina repaint well under 16 ms: anything redrawn every frame must be cheap, and large gradients or shadows belong in cached images.
- `scripts/build.sh` (Xcode generator) is the only way to build AUv3.
- `scripts/validate.sh` installs the AU into `~/Library/Audio/Plug-Ins/Components` and runs `auval`. That changes the user's system, so ask first.

## Rules that must not be broken

- **Real-time safety.** Nothing reachable from `processBlock` / `Engine::process` may:
  - allocate memory
  - take a lock
  - do I/O or log
  - call into the message thread
  - throw

  `prepare()` is the only place the engine allocates. The allocation-counting test in `tests/DspTests.cpp` must stay at zero.
- **Sample-rate independence.** Express every time and frequency constant in ms or Hz and convert it using the sample rate.
- **Stable identifiers.** Logic stores these in sessions, so never rename or renumber them:
  - parameter IDs (`Source/Parameters.h`)
  - choice-parameter value lists
  - plug-in codes (`Tide` / `TdPr`)
  - `kParameterVersion`

  Add new parameters with new IDs only.
- **Constant latency.** Latency equals the maximum lookahead and must not change with parameter values.
- **Every parameter can be automated.** No hidden state may change the sound.
- **Original code only.** LSP Plugins inspired the feature set, but no LSP code may be copied. The project is GPL-3.0; JUCE is used under its AGPLv3 option.
- **No bundled Apple fonts or artwork.** SF Pro is used only when it is installed on the user's machine.

## Other plug-ins in the Tide suite

Use this file as the template for a new Tide plug-in's AGENTS.md; the sections above apply to all of them. On top of that:

- **Stack:** JUCE 9, C++20, CMake, AUv2 + AUv3, macOS 12+, universal binary, GPL-3.0.
- **Identity:** manufacturer code `Tide`, a unique four-character subtype (Press: `TdPr`), bundle ID `com.tide.<name>`. Fixed once released.
- **Layout:** the same split as Press: a JUCE-free `Source/dsp/` engine with its own tests, a thin JUCE layer, and the editor in `Source/ui/`. Copy `scripts/` and adapt it.
- **Shared style:** use `shared/tide_style` as it is; don't fork it. Changes to it must stay generic and keep the other plug-ins building.
- **Colour:** each plug-in has one accent, set with `TIDE_ACCENT_COLOUR` and `TIDE_ACCENT_SOFT_COLOUR` (Press: northern-lights green). The background is black, amber always means gain reduction, and violet always means the sidechain or key.
- **Look:**
  - Lay controls on `tide::GlassPanel`s over a full-window display.
  - Nothing live moves under the glass. Call `Backdrop::capture` only when the background changes, and `Backdrop::relight` every frame for light that reacts to the audio.
  - Support Reduce Transparency.
  - Make the window resizable with a fixed aspect ratio.
  - Check every UI change with the snapshot tool.

## Style

- Formatting: 4-space indent, braces on their own lines, a space before call parentheses, as in the existing code.
- Put the SPDX licence identifier (`GPL-3.0-or-later`) at the top of every source file.
- Comment *why*, not *what*.
- Keep the README and other docs short: what it does and how to use it. Explanations belong in code comments, not in the docs.
