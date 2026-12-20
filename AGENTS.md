# Tide suite: instructions for coding agents

This repository holds every plug-in of the **Tide** suite of Audio Units (AUv2 + AUv3, macOS, JUCE, C++20). They are made with Logic Pro in mind: each one must do something Logic's own plug-ins don't, or clearly expand one that has few features (see [ROADMAP.md](ROADMAP.md)). Keep that rationale here and in the roadmap; the READMEs and the GitHub templates name no host. Read [README.md](README.md) for the plug-ins and building. Each plug-in has its own `plugins/<name>/AGENTS.md` with the rules that apply only to it; read it before you change that plug-in.

## Layout

| Path | What lives there | Rule |
|---|---|---|
| `plugins/<name>/Source/dsp/` | The plug-in's audio engine, header-only | Must **not** include JUCE, so it can be tested on its own |
| `plugins/<name>/Source/` | JUCE processor, parameters, presets | Keep it a thin layer over `dsp::Engine` |
| `plugins/<name>/Source/ui/` | Editor components | UI thread only |
| `plugins/<name>/tests/DspTests.cpp` | Engine tests and CPU benchmark, no JUCE needed | Add a test for every DSP change |
| `plugins/<name>/tools/Snapshot.cpp` | Renders the editor to a PNG | |
| `plugins/<name>/CMakeLists.txt` | The plug-in's identity, sources and accent | |
| `shared/tide_style/` | JUCE module with the suite's look, used by every plug-in | Nothing specific to one plug-in goes here |
| `shared/tide_analysis/` | JUCE module with the audio-to-UI sample FIFO and the FFT spectrum analyser, for the plug-ins that draw a spectrum | Link `tide_analysis` (and `juce_dsp`); the FIFO is the only part the audio thread touches |
| `shared/tide_dsp/` | Header-only engine code used by more than one plug-in (the crossover, the EQ design, the gain computer, the FFT, the half-band oversampling, the fractional delay), with its own `tests/` | No JUCE; include as `"tide_dsp/…"` and link `tide_dsp` |
| `scripts/` | Build, check, snapshot, auval; they take plug-in names | |
| `CMakeLists.txt` | JUCE, tide_style, tide_analysis, tide_dsp and options, then every `plugins/*/` | |

## Commit regularly

The user wants a steady history of small commits.

- **Commit after every self-contained change that passes `scripts/check.sh`.** Examples: one fix, one feature, one refactor, one docs update. Don't let unrelated changes pile up in the working tree, and don't wait until the end of a session.
- **One logical change per commit.** If you notice an unrelated problem, finish and commit the current change first, then fix the other one in its own commit. A change to one plug-in and a change to another are two commits.
- **Never commit a broken state.** Run `scripts/check.sh` before every commit that touches code. Docs-only commits don't need it.
- **Message format:** a short imperative subject (at most 72 characters, no trailing period), a blank line, then a body explaining *why*, plus anything a reviewer should know. Say what you verified, and what you couldn't verify (for example "not tried in a host").
- **Branches:** work on a feature branch (`feat/…`, `fix/…`, `docs/…`), never directly on `main` or `dev`. Don't push, merge, rebase published history, or force-push unless the user asks.
- **Pull requests, `dev` before `main`:** a ruleset on GitHub protects `main` and `dev`. Every change reaches them through a pull request; direct pushes, force pushes and deletions are refused, for the user too.
  - When the user asks to merge or push, push the feature branch and open a pull request into `dev` (`gh pr create --base dev`). Merge it only when the user asks.
  - Open a pull request from `dev` into `main` only after the user says they have tried out the plug-ins built from `dev`. A request to merge into `main` before then is a request for a pull request into `dev`: say so, and ask whether they have tested it.
  - Merge with a merge commit, not squash or rebase: feature branches keep their small commits, and `dev` and `main` keep the same history, so the next `dev` to `main` pull request merges cleanly.
  - After a merge, update the local `dev` (or `main`) from GitHub before starting the next branch from it.
- **Never commit:**
  - `build*/` or other build output
  - downloaded JUCE checkouts
  - certificates, credentials, `.env` files, or Apple account details
- Stage files by name (`git add path …`), not with `git add -A`, so stray files stay out.

## Checks

```sh
scripts/check.sh                  # every plug-in: DSP tests + JUCE build (AUv2 + Standalone); JUCE is downloaded if needed
scripts/check.sh press            # only the plug-ins named
JUCE_DIR=/path/to/JUCE scripts/check.sh
```

- **CI** (`.github/workflows/check.yml`) runs `scripts/check.sh` and auval for each plug-in in a job of its own, side by side, for every pull request into `dev` or `main` and again after each merge; *All checks* sums them up. A merge also keeps the built AUv2 components as a download for two weeks. Checks on the way into `dev` reuse compiled files through ccache; the way into `main` builds clean. A change to nothing but docs (Markdown, screenshots, issue forms) skips the builds, except on the way into `main`. Don't merge a pull request whose check is red; a new plug-in is picked up on its own.
- **Compatibility** (`.github/workflows/compat.yml`) builds on each Apple Silicon macOS runner GitHub offers, with the oldest and newest Xcode, and runs `scripts/compat.sh`: auval, both slices present, and no binary needing a newer macOS than the deployment target. Intel Macs are not supported: the builds stay universal, but nothing runs the Intel slice. It runs on pull requests into `main`, weekly and on demand, and puts a table in the run's summary, which the README's badge links to. When the matrix changes (GitHub retires runner images), update the Compatibility table in the README to match. Its *Tried in a host* column is the user's to fill in: change it only when they say they have tried every plug-in on that macOS.
- Run `scripts/check.sh` with no names before committing a change to `shared/`, `scripts/` or the root `CMakeLists.txt`: it must keep every plug-in building.
- **UI changes:** look at them before committing. `scripts/snapshot.sh <name> out.png` renders the editor at Retina scale and prints the cost of a UI frame; open the PNG. Check the Reduce Transparency fallback with `TIDE_REDUCE_TRANSPARENCY=1`. Keep a full Retina repaint well under 16 ms: anything redrawn every frame must be cheap, and large gradients or shadows belong in cached images. A change to `shared/tide_style` is a UI change to every plug-in: snapshot each one.
- **Lite build** (`TIDE_LITE=ON`, see the README): `tide::kLiteBuild` is true, glass falls back to solid and the editors' lights stay off (both through `glass::prefersReducedTransparency()`), and `tide::FrameClock` runs the editor at 30 fps. Anything drawn only for looks, such as a character touch, must be left out when `tide::kLiteBuild` is true; nothing that shows what the audio does may be. Run `TIDE_LITE=ON scripts/check.sh` with no names before committing a change to `shared/tide_style` or to an editor's frame loop.
- `scripts/build.sh` (Xcode generator) is the only way to build AUv3.
- `scripts/validate.sh <name>` installs the AU into `~/Library/Audio/Plug-Ins/Components` and runs `auval`. That changes the user's system, so ask first.

## Rules that must not be broken

- **Real-time safety.** Nothing reachable from `processBlock` / `Engine::process` may:
  - allocate memory
  - take a lock
  - do I/O or log
  - call into the message thread
  - throw

  `prepare()` is the only place an engine allocates. Each plug-in's allocation-counting test must stay at zero.
- **Sample-rate independence.** Express every time and frequency constant in ms or Hz and convert it using the sample rate.
- **Stable identifiers.** Hosts store these in sessions, so never rename or renumber them:
  - parameter IDs (`Source/Parameters.h`)
  - choice-parameter value lists
  - plug-in codes (manufacturer `Tide`, each plug-in's subtype)
  - bundle IDs and product names
  - `kParameterVersion`

  Add new parameters with new IDs only.
- **Latency** is fixed per plug-in; its AGENTS.md says what it may depend on. Report it from the message thread, never from the audio thread.
- **Every parameter can be automated.** No hidden state may change the sound.
- **Original code only.** LSP Plugins inspired the feature sets, but no LSP code may be copied. The project is GPL-3.0; JUCE is used under its AGPLv3 option.
- **No bundled Apple fonts or artwork.** SF Pro is used only when it is installed on the user's machine.

## Suite conventions

- **Stack:** JUCE 9, C++20, CMake, AUv2 + AUv3, macOS 12+, universal binary, GPL-3.0.
- **Identity:** manufacturer code `Tide`, a unique four-character subtype, bundle ID `com.tide.<name>`, target `Tide<Name>`, product name `Tide <Name>`. The scripts rely on that naming. Fixed once released.

  | Plug-in | Folder | Subtype | Accent |
  |---|---|---|---|
  | Tide Press | `plugins/press` | `TdPr` | northern-lights green |
  | Tide Tone | `plugins/tone` | `TdSh` | coral pink |
  | Tide Echo | `plugins/echo` | `TdEc` | ice blue |
  | Tide Waver | `plugins/waver` | `TdPu` | lime yellow |
  | Tide Duck | `plugins/duck` | `TdCv` | deep blue |
  | Tide Width | `plugins/width` | `TdWd` | cyan |
  | Tide Swell | `plugins/swell` | `TdSw` | moonlight white |
  | Tide Clip | `plugins/clip` | `TdCl` | acid green |
  | Tide Align | `plugins/align` | `TdAl` | magenta |
  | Tide Digital | `plugins/digital` | `TdEr` | rust |
  | Tide Analog | `plugins/analog` | `TdHz` | champagne |
| Tide Stage | `plugins/stage` | `TdSt` | steel |

- **Shared DSP:** when a second plug-in needs engine code another one has, move it to `shared/tide_dsp/` with tests instead of copying it. Run `scripts/check.sh` with no names after changing it.
- **Shared style:** use `shared/tide_style` as it is; don't fork it or copy it into a plug-in. Changes to it must stay generic and keep every plug-in building and looking right.
- **Colour:** each plug-in has one accent, set with `TIDE_ACCENT_COLOUR` and `TIDE_ACCENT_SOFT_COLOUR` in its `CMakeLists.txt`, for its own job. The background is black. These colours are reserved for the whole suite (`shared/tide_style/style/TideColours.h`, listed in the README's Colours section):

  | Colour | Name in code | Means | Never use it for |
  |---|---|---|---|
  | Amber `#F2A83B` | `colours::reduction` | Gain reduction: turned down, cut or ducked | Anything else, including a plug-in's accent |
  | Violet `#B18CF0` | `colours::sidechain` | The side chain or key | Anything else, including a plug-in's accent |
  | Red `#E8664F` | `colours::warning` | Something needs attention: no side-chain bus, out of phase | Decoration, or a normal state |

  No accent may be close enough to one of them to be mistaken for it. When a new meaning is shared by two plug-ins, add it here, to `TideColours.h` and to the README's table, not as a plug-in's own colour.
- **Look:**
  - Lay controls on `tide::GlassPanel`s over a full-window display.
  - **Reactive lighting follows the plug-in's function.** The light behind the glass shows what the plug-in is doing, not just how loud the audio is: a compressor glows with its gain reduction, an EQ with the energy in each band, and so on. Put each light behind the controls it belongs to, in that function's colour (amber for gain reduction, violet for the key, the accent or band colours for the plug-in's own job). Each plug-in's AGENTS.md says what drives its lights; decide this for a new plug-in before building its editor.
  - Nothing live moves under the glass. Call `Backdrop::capture` only when the background changes, and `Backdrop::relight` every frame for light that reacts to the audio.
  - Support Reduce Transparency.
  - Make the window resizable with a fixed aspect ratio.
  - Check every UI change with the snapshot tool.

## Adding a plug-in

1. Start from its entry in [ROADMAP.md](ROADMAP.md), if it has one, and remove it from there once it is added. Copy an existing plug-in's folder to `plugins/<name>` (lower case, one word) and rename its target, product name, bundle ID, subtype, export prefix and accent. Pick a subtype and accent no other plug-in uses, and keep clear of the reserved colours (amber, violet and red).
2. Replace its `Source/`, `tests/` and `tools/` with the new plug-in's, keeping the same split.
3. Rewrite its `AGENTS.md` (only what is specific to it: purpose, latency, what drives its lighting, extra rules) and `README.md`, and keep its one-line `CLAUDE.md`.
4. Add it to the table above, to the plug-in lists in the issue forms (`.github/ISSUE_TEMPLATE/`), and as a cell in the root README, in the group for what it does (Dynamics, EQ, Time and modulation, Stereo and space; start a new group when none fits): screenshot, name and one line, two plug-ins per row.
5. `scripts/check.sh` picks it up on its own.

## Style

- Formatting: 4-space indent, braces on their own lines, a space before call parentheses, as in the existing code.
- Put the SPDX licence identifier (`GPL-3.0-or-later`) at the top of every source file.
- Comment *why*, not *what*.
- Keep the READMEs and other docs short: what it does and how to use it. Explanations belong in code comments, not in the docs.
