# Roadmap

Candidates for the next Tide plug-ins. Each one must do something Logic's built-in plug-ins don't, or clearly expand a built-in that has few features. Nothing here is fixed: a name, subtype or accent becomes fixed only when the plug-in is added under `plugins/`. This is the build order, from the top of the table. It puts what Logic lacks most first, and moves each shared piece into `shared/tide_dsp/` just before the next plug-ins use it.

| Plug-in | What it does | Beyond Logic | Lights react to | Builds on | Subtype |
|---|---|---|---|---|---|
| **Tide Haze** | Tape and cassette wear: wow and flutter from a smoothed random and a slow drift, saturation with oversampling, hiss, a high end that dulls with wear, and dropouts. A single *Memory* amount ages all of them together, and each stays its own parameter | Logic's ChromaGlow models tape saturation, but nothing in Logic wobbles the pitch, wears down the top or drops out like an old tape | The wear: the accent wavers with the flutter and dims at each dropout | Echo's fractional delay line (the wow), Clip's oversampling, Shape's filters | `TdHz` |
| **Tide Freeze** | Spectral freeze and blur: catches a moment of a vocal or chord and holds it as a pad, with blur across frequency, a slow drift between held frames and fade-in and fade-out times. *Freeze* is a parameter, so automating it grabs a pad from a chop; a mix brings it under the dry sound | Logic has no spectral freeze or blur; a sustained pad from a sample needs a sampler and hand-set loop points | The held spectrum glows behind the glass, brighter as more is held, and dims as it fades | Shape's FFT | `TdFz` |
| **Tide Chop** | Tempo-synced slicing of the audio coming in: a step pattern of 8 or 16 slices, each one played through, repeated, reversed, at half speed, pitched down or muted, with a short fade on every slice so none clicks. Every step is a parameter, so a pattern can be automated and saved in a preset | Remix FX repeats, reverses and stops audio live and by hand, with no pattern; nothing in Logic sequences what happens to each slice | The pattern: the accent lights the playing step, with the slice's level | Pulse's tempo sync, Echo's delay line | `TdCh` |
| **Tide Stage** | Places a sound on a stage you see from above: drag it left and right and near and far. Distance comes from level, high-frequency loss, a narrower image, pre-delay and early reflections from a small set of room shapes; no reverb tail, so it sits in front of the mix's own reverb | Logic's stereo panners move a sound only left and right, and its reverbs add a room without placing a sound at a depth in it | The sound's place on the stage: a light at its position, bright and sharp up front, softer and wider at the back, swelling with the level | Echo's delay line, Shape's filters, Width's band matrix | `TdSt` |
| **Tide Gate** | Gate and expander with sidechain, filtered key, hysteresis, hold and lookahead, limited to a band like Press | Noise Gate and Expander work on the full range and show no spectrum; Gate can open only part of the spectrum, with a live display | The gate opening: the accent swells as it opens, amber as it closes down | Press's crossover, detector, sidechain filters and lookahead | `TdGt` |
| **Tide Erode** | Lossy-codec sound: its own MDCT engine with coarse quantisation against a simple hearing model, a bitrate budget, a lowpass that follows the bitrate, bin dropout ("swirl"), pre-echo from the frame size, stereo collapse, and packet loss and frame repeats for a glitchy stream. Fixed latency of one frame (about 20–45 ms). A later mode could run the real Opus codec (BSD, built for real time) if the emulation is not convincing | Bitcrusher only lowers the bit depth and sample rate; nothing in Logic makes the swirl, smear and cut-off top of low-bitrate MP3, AAC or a video call | What is thrown away: the accent dims and sparkles where bins drop out, and the cut-off edge glows as it moves down with the bitrate | Shape's FFT | `TdEr` |
| **Tide Choir** | A harmoniser played from MIDI: chords played into it pitch a vocal into a stack on those notes, keeping the voice's formants, with spread, detune and a level per voice. As an AU music effect it takes MIDI in | Logic has a vocoder and Flex Pitch, but nothing pitches one voice into chords played live. Last because clean pitch shifting with formants kept needs research first | The chord: a light per voice at its note, swelling with the vocal | Width's stereo spread | `TdCo` |

## Accents

Pick each accent when work starts, and add it to the identity table in [AGENTS.md](AGENTS.md). Reserved for the whole suite (see the Colour rule in AGENTS.md): amber (gain reduction), violet (key) and red (warning). Taken: northern-lights green (Press), coral pink (Shape), ice blue (Echo), lime yellow (Pulse), deep blue (Carve), cyan (Width), moonlight white (Swell), acid green (Clip), magenta (Align). Crimson is not free: it sits between Shape's coral pink and the warning red. Few clearly separate hues are left; check a new accent against every reserved and taken colour.

No clearly separate hue is left, so the planned accents stand apart by lightness and saturation as much as by hue. Each becomes fixed only when its plug-in is added:

| Plug-in | Accent | Kept apart from |
|---|---|---|
| Haze | champagne `#E3CFA0` | amber, by being pale and greyed; Swell's white, by being warm |
| Freeze | deep teal `#1FA090` | Width's cyan and Press's green, by being much darker |
| Chop | wine `#A8326E` | Align's magenta and Shape's coral pink, by being darker |
| Choir | rose quartz `#F4A9C6` | Shape's coral pink, by being pale |
| Gate | olive `#A3A83A` | Pulse's lime, by being darker; amber, which Gate also shows, by hue |
| Stage | steel `#8A9AAE` | everything, by its low saturation; its lights glow fainter than a saturated accent's |

Ruled out: gold and bronze (too near amber), periwinkle (too near violet, and Gate shows the key) and mint (too near Press's green).

## Character

Haze turns two cassette reels at the tape's speed behind its trace, and writes the preset on the tape's label. Each plug-in can get one such touch: an object from its world, which moves with what the plug-in does, so it is never only decoration. It lives in the display, never under the glass, keeps to the reserved colours, and stays cheap enough for the frame budget (anything large goes in a cached layer).

| Plug-in | Touch | What moves it |
|---|---|---|
| Press | An analogue gain-reduction needle in the display's corner, in amber, with a VU's swing and overshoot | The gain reduction |
| Shape | Boosts and cuts lit like a ribbon of glass: ridges catch the light, dips fall into shadow, each in its band's colour | Each band's gain and the energy it shapes |
| Echo | Ripples: each repeat is a ring spreading out from the dry hit, fading as the loop takes it down; ping-pong rings alternate sides | The repeats and the feedback |
| Pulse | A pendulum swinging across the top of the display, at the LFO's rate and shape | The LFO; its side follows the pan |
| Carve | Cuts drawn as grooves chiselled into the display, dark with an amber edge, with a few chips flying off a deep cut | Each band's cut |
| Width | A vectorscope trail like smoke drifting behind the map, fading over a second | The stereo signal itself |
| Swell | A waterline: the volume shape as a tide rising and falling, with moonlight on its surface at the playhead | The volume shape and the playhead |
| Clip | Sparks thrown off the ceiling lines where peaks hit them, in amber | How much is clipped off |
| Align | A vernier scale under the two waveforms: its marks slide into register, and lock when the offset is found | The offset and the match |
| Erode | Lost frames as blocky tiles missing from the display, like a broken video stream, in rust | Lost frames and dropped bands |

## Suite work

- **Shared DSP:** Press's crossover is in `shared/tide_dsp/`, used by Press, Pulse and Width, and ready for Gate; so are its gain computer and smoothing, used by Press, Shape's dynamic bands and Carve, and ready for Gate. Shape's EQ design is there too, used by Shape and Carve. Move more there as other plug-ins need it: Width's band matrix and stereo analysis (Stage), Echo's delay line or Align's windowed-sinc one (Stage, Haze, Chop).
- **Releases:** a signed and notarised installer per plug-in, or one for the suite. This needs an Apple Developer ID.
