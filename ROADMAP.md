# Roadmap

Candidates for the next Tide plug-ins. Each one must do something Logic's built-in plug-ins don't, or clearly expand a built-in that has few features. Nothing here is fixed: a name, subtype or accent becomes fixed only when the plug-in is added under `plugins/`. This is the build order, from the top of the table. It puts what Logic lacks most first, and moves each shared piece into `shared/tide_dsp/` just before the next plug-ins use it.

| Plug-in | What it does | Beyond Logic | Lights react to | Builds on | Subtype |
|---|---|---|---|---|---|
| **Tide Freeze** | Spectral freeze and blur: catches a moment of a vocal or chord and holds it as a pad, with blur across frequency, a slow drift between held frames and fade-in and fade-out times. *Freeze* is a parameter, so automating it grabs a pad from a chop; a mix brings it under the dry sound | Logic has no spectral freeze or blur; a sustained pad from a sample needs a sampler and hand-set loop points | The held spectrum glows behind the glass, brighter as more is held, and dims as it fades | Tone's FFT | `TdFz` |
| **Tide Chop** | Tempo-synced slicing of the audio coming in: a step pattern of 8 or 16 slices, each one played through, repeated, reversed, at half speed, pitched down or muted, with a short fade on every slice so none clicks. Every step is a parameter, so a pattern can be automated and saved in a preset | Remix FX repeats, reverses and stops audio live and by hand, with no pattern; nothing in Logic sequences what happens to each slice | The pattern: the accent lights the playing step, with the slice's level | Waver's tempo sync, Echo's delay line | `TdCh` |
| **Tide Stage** | Places a sound on a stage you see from above: drag it left and right and near and far. Distance comes from level, high-frequency loss, a narrower image, pre-delay and early reflections from a small set of room shapes; no reverb tail, so it sits in front of the mix's own reverb. *Heard from* puts the listener somewhere else, with one *How far in* control from right there to fully inside, to automate into a drop: the next room, through a wall of drywall, wood, brick or glass, as thick as set, with a door that opens to let the highs through; outside the club (only the bass and kick through brick, the wall rattling on the hits); underwater; far outdoors (air taking the highs, a late slap off buildings); or a small speaker in the room (a phone, a radio, a car's). Only places and speakers: what a recording went through belongs to Analog and Digital | Logic's stereo panners move a sound only left and right, and its reverbs add a room without placing a sound at a depth in it; a sound heard through a wall or water takes a chain of EQ, reverb and automation | The sound's place on the stage: a light at its position, bright and sharp up front, softer and wider at the back, swelling with the level; with *Heard from*, the band that gets through glows in the wall or the water | Echo's delay line, Tone's filters, Width's band matrix | `TdSt` |
| **Tide Gate** | Gate and expander with sidechain, filtered key, hysteresis, hold and lookahead, limited to a band like Press | Noise Gate and Expander work on the full range and show no spectrum; Gate can open only part of the spectrum, with a live display | The gate opening: the accent swells as it opens, amber as it closes down | Press's crossover, detector, sidechain filters and lookahead | `TdGt` |
| **Tide Choir** | A harmoniser played from MIDI: chords played into it pitch a vocal into a stack on those notes, keeping the voice's formants, with spread, detune and a level per voice. As an AU music effect it takes MIDI in | Logic has a vocoder and Flex Pitch, but nothing pitches one voice into chords played live. Last because clean pitch shifting with formants kept needs research first | The chord: a light per voice at its note, swelling with the vocal | Width's stereo spread | `TdCo` |

## Accents

Pick each accent when work starts, and add it to the identity table in [AGENTS.md](AGENTS.md). Reserved for the whole suite (see the Colour rule in AGENTS.md): amber (gain reduction), violet (key) and red (warning). Taken: northern-lights green (Press), coral pink (Tone), ice blue (Echo), lime yellow (Waver), deep blue (Duck), cyan (Width), moonlight white (Swell), acid green (Clip), magenta (Align), rust (Digital), champagne (Analog). Rust is kept dark and brown, between the reserved amber and red; champagne pale and greyed, clear of amber. Crimson is not free: it sits between Tone's coral pink and the warning red. Few clearly separate hues are left; check a new accent against every reserved and taken colour.

No clearly separate hue is left, so the planned accents stand apart by lightness and saturation as much as by hue. Each becomes fixed only when its plug-in is added:

| Plug-in | Accent | Kept apart from |
|---|---|---|
| Freeze | deep teal `#1FA090` | Width's cyan and Press's green, by being much darker |
| Chop | wine `#A8326E` | Align's magenta and Tone's coral pink, by being darker |
| Choir | rose quartz `#F4A9C6` | Tone's coral pink, by being pale |
| Gate | olive `#A3A83A` | Waver's lime, by being darker; amber, which Gate also shows, by hue |
| Stage | steel `#8A9AAE` | everything, by its low saturation; its lights glow fainter than a saturated accent's |

Ruled out: gold and bronze (too near amber), periwinkle (too near violet, and Gate shows the key) and mint (too near Press's green).

## Character

A plug-in whose display feels empty, as Analog's did, gets one touch of character: a piece of studio gear that does the plug-in's job, as Analog has cassette reels and Press a gain-reduction meter. It moves with what the plug-in does, so it is never only decoration; a fine object that is not studio gear does not count. It lives in the display, never under the glass, keeps to the reserved colours, stays cheap enough for the frame budget (anything large goes in a cached layer), and is left out of the lite build.

| Plug-in | Studio object | What moves it | Status |
|---|---|---|---|
| Analog | Two cassette reels behind the trace, the preset on the tape's label; with its types (below), open reels for reel tape, a record on a turning platter with its tone arm for vinyl and shellac, a video cassette for VHS | The tape's or the record's speed, with its wow; they stop with the transport; the tone arm moves in as the top end dulls | Done for cassette |
| Press | A moving-coil gain-reduction meter on its side beside the spectrum, level with the curve, the peak in Nixie tubes | The gain reduction | Done |
| Tone | Not found yet: a ribbon of light, a prism, graphic-EQ faders and tuning forks were tried and turned down | | Open |
| Echo | A tape echo's loop running past a row of playback heads, one at each repeat | Each head lights as its repeat sounds and dims with the feedback | Done |
| Waver | The bulbs of an optical tremolo, one per channel, in white | Each channel's gain | Done |
| Duck | A moving-coil meter beside the spectrum, as Press's, of how much is ducked; a lathe was tried and was too much | The share of the track's energy cut away | Done |
| Width | None: the stereo map already fills the display | | Not needed |
| Swell | A motorised fader near the shape's right edge, on its scale | The volume being played | Done |
| Clip | None: the waveform and the curve already fill the display | | Not needed |
| Align | A tape measure along the offset strip, pulled out from 0 to the delay, marked every 10 cm | The delay | Done |
| Stage | The listener's microphone on a stand, its capsule turning towards the sound; only if the stage view feels empty | Where the sound is | Planned |
| Digital | Half a MiniDisc, the lossy format, hanging from the top right behind the spectrum; with its types (below), a sampler's pads and small backlit screen, and a CD in a player's tray | Frames arriving spin the disc; each lost one makes it skip. A pad lights on each hit, the screen shows the bits and rate; the CD's laser jumps back at each skip | Done for codec |

## Growing the plug-ins

Analog and Digital say what they emulate, so each gets a *Type*: a new choice parameter, appended, whose first entry is what the plug-in does today, so old sessions sound the same. A type changes the engine and the character object; presets then pick a type and set the controls.

- **Analog: recordings on analog media and how they wear.** Not analog gear (consoles, tubes, transformers): that is saturation, and would make it a vague colour box. Types: *Cassette* (today), *Reel tape* (cleaner and warmer, less wow, a low-end bump), *Vinyl* (crackle and pops, rumble, a slow warp's wow, the top end dulling towards the label), *Shellac* (a narrow band, heavy surface noise) and *VHS* (tape wear with a video deck's hum and flutter). Memory still ages whichever type is chosen. Presets such as "Worn Cassette", "Dusty Vinyl", "Studio Reel" and "Rewound VHS".
- **Digital: what digital media and coding do to a sound.** Types: *Codec* (today: MP3, a voice memo, a video call), *Sampler* (fewer bits and a lower rate with the aliasing left in, the gritty 12-bit sampler sound, named after no product) and *Glitch* (a skipping CD, buffer stutters, dropped packets).

## Suite work

- **Shared DSP:** Press's crossover is in `shared/tide_dsp/`, used by Press, Waver and Width, and ready for Gate; so are its gain computer and smoothing, used by Press, Tone's dynamic bands and Duck, and ready for Gate. Tone's EQ design is there too, used by Tone and Duck, Tone's FFT, used by Tone and Digital, and Clip's half-band oversampling and Echo's fractional delay, both used by Analog too; the delay is ready for Stage and Chop. Move more there as other plug-ins need it: Width's band matrix and stereo analysis (Stage), or Align's windowed-sinc delay where Stage or Chop need a cleaner one.
- **Your own presets:** save, rename, overwrite and delete presets from each plug-in's own preset menu, listed under the factory ones, not only through the host's menu. Kept as files in a Tide folder in the user's Library, so they work in every host and session, and can be copied to another Mac. A shared part in `shared/tide_style` (the menu, the dialogs and the files), so every plug-in gets it at once.
- **Releases:** a workflow that builds the plug-ins when a version tag is pushed to `main` and attaches them to a GitHub Release, in place of the two-week downloads from the check. Then a signed and notarised installer per plug-in, or one for the suite, which needs an Apple Developer ID kept in the repository's secrets.
