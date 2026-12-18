# Roadmap

Candidates for the next Tide plug-ins. Each one must do something Logic's built-in plug-ins don't, or clearly expand a built-in that has few features. Nothing here is fixed: a name, subtype or accent becomes fixed only when the plug-in is added under `plugins/`. The order follows how much each plug-in can reuse from the ones already built.

| Plug-in | What it does | Beyond Logic | Lights react to | Builds on | Subtype |
|---|---|---|---|---|---|
| **Tide Gate** | Gate and expander with sidechain, filtered key, hysteresis, hold and lookahead, limited to a band like Press | Noise Gate and Expander work on the full range and show no spectrum; Gate can open only part of the spectrum, with a live display | The gate opening: the accent swells as it opens, amber as it closes down | Press's crossover, detector, sidechain filters and lookahead | `TdGt` |
| **Tide Width** | Stereo tools: mid/side balance, width per band, bass mono, correlation | Direction Mixer and Stereo Spread have no bass mono or width per band | Stereo spread: light spreads across the window with the width | Shape's mid/side split, Press's crossover | `TdWd` |
| **Tide Carve** | Makes room for a key track: about 30 dynamic bells across the spectrum each cut the track by as much as the key is loud in that band, with depth, threshold, attack, release and a frequency range. Bells, so no latency | Compressor's side chain ducks the whole track and Press one band; nothing in Logic follows the key's spectrum across many bands at once | Violet where the key is loud, amber where the track is cut, each at its place on the spectrum | Press's side chain and detector, Shape's bells and analyser | `TdCv` |
| **Tide Swell** | A volume and filter shape you draw over one beat to four bars (points and curves), repeated in time with the song: sidechain-style pumping without a kick, gated rhythms, swells | Nothing in Logic draws a shape locked to the tempo onto an insert; pumping takes Compressor with a kick on the side chain | The drawn shape as it plays: amber as the volume dips, the accent with the filter as it opens | Echo's and Pulse's tempo sync, Shape's filters, Press's gain-reduction display | `TdSw` |
| **Tide Erode** | Lossy-codec sound: its own MDCT engine with coarse quantisation against a simple hearing model, a bitrate budget, a lowpass that follows the bitrate, bin dropout ("swirl"), pre-echo from the frame size, stereo collapse, and packet loss and frame repeats for a glitchy stream. Fixed latency of one frame (about 20–45 ms). A later mode could run the real Opus codec (BSD, built for real time) if the emulation is not convincing | Bitcrusher only lowers the bit depth and sample rate; nothing in Logic makes the swirl, smear and cut-off top of low-bitrate MP3, AAC or a video call | What is thrown away: the accent dims and sparkles where bins drop out, and the cut-off edge glows as it moves down with the bitrate | Shape's FFT | `TdEr` |

## Additions to existing plug-ins

| Plug-in | Addition | Beyond Logic | Lights react to | Builds on |
|---|---|---|---|---|
| **Tide Shape** | Dynamic bands: a bell or shelf can cut or boost only when its band crosses a threshold, with range, ratio, attack and release per band. Minimum and matched phase only: linear phase designs its FIR kernels ahead of time, and a moving gain would mean redesigning them all the time | Logic has no dynamic EQ: Channel EQ and Linear Phase EQ are static, and Multipressor's bands are fixed and broad | A dynamic band's light turns amber while it cuts, and stays in its colour while it boosts | Press's detector, Shape's bands and analyser |

New parameters get new IDs. Shape has no side-chain input today; adding one changes its bus layout, so decide that before release (or keep dynamic bands keyed by their own signal).

## Accents

Pick each accent when work starts, and add it to the identity table in [AGENTS.md](AGENTS.md). Taken: amber (gain reduction), violet (key), northern-lights green (Press), coral pink (Shape), ice blue (Echo), lime yellow (Pulse). Still clearly free: cyan, deep blue, moonlight white and crimson.

## Suite work

- **Shared DSP:** Press's crossover is in `shared/tide_dsp/`, used by Press and Pulse, and ready for Gate and Width. Move more there as other plug-ins need it: Press's detector (Gate, Carve and Shape's dynamic bands), Shape's bells and analyser (Carve), Shape's mid/side split (Width).
- **CI:** run `scripts/check.sh` on every push with GitHub Actions on a macOS runner.
- **Releases:** a signed and notarised installer per plug-in, or one for the suite. This needs an Apple Developer ID.
