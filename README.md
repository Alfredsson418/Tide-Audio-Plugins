# Tide

[![Check](https://github.com/Alfredsson418/Tide-Audio-Plugins/actions/workflows/check.yml/badge.svg?branch=main)](https://github.com/Alfredsson418/Tide-Audio-Plugins/actions/workflows/check.yml?query=branch%3Amain)
[![Compatibility](https://github.com/Alfredsson418/Tide-Audio-Plugins/actions/workflows/compat.yml/badge.svg?branch=main)](https://github.com/Alfredsson418/Tide-Audio-Plugins/actions/workflows/compat.yml?query=branch%3Amain)

A suite of Audio Unit plug-ins (AUv2 + AUv3) for macOS. They share one look: controls on frosted glass, lit from behind by whatever the plug-in is doing (the compressor glows with its gain reduction, the EQ with each band's energy), and each plug-in has its own accent colour.

## Plug-ins

<!-- Grouped by what the plug-ins do, two per row: add a new <td> to the last row of its group, or start a new <tr> when it is full. -->

### Dynamics

<table>
  <tr>
    <td width="50%" valign="top">
      <a href="plugins/press/README.md"><img src="plugins/press/docs/screenshot.png" alt="Tide Press" width="100%"></a>
      <h4><a href="plugins/press/README.md">Tide Press</a></h4>
      Band-limited sidechain compressor: only the range you pick is compressed.
    </td>
    <td width="50%" valign="top">
      <a href="plugins/clip/README.md"><img src="plugins/clip/docs/screenshot.png" alt="Tide Clip" width="100%"></a>
      <h4><a href="plugins/clip/README.md">Tide Clip</a></h4>
      Oversampled clipper, hard to soft, for loud drums and masters without a limiter's pumping.
    </td>
  </tr>
</table>

### EQ

<table>
  <tr>
    <td width="50%" valign="top">
      <a href="plugins/tone/README.md"><img src="plugins/tone/docs/screenshot.png" alt="Tide Tone" width="100%"></a>
      <h4><a href="plugins/tone/README.md">Tide Tone</a></h4>
      Eight-band parametric and dynamic EQ, minimum, matched or linear phase.
    </td>
    <td width="50%" valign="top">
      <a href="plugins/duck/README.md"><img src="plugins/duck/docs/screenshot.png" alt="Tide Duck" width="100%"></a>
      <h4><a href="plugins/duck/README.md">Tide Duck</a></h4>
      Makes room in a track for a key track: 30 bands each cut by as much as the key is loud there.
    </td>
  </tr>
</table>

### Time and modulation

<table>
  <tr>
    <td width="50%" valign="top">
      <a href="plugins/echo/README.md"><img src="plugins/echo/docs/screenshot.png" alt="Tide Echo" width="100%"></a>
      <h4><a href="plugins/echo/README.md">Tide Echo</a></h4>
      Stereo and ping-pong delay whose repeats duck under the dry signal or a side chain.
    </td>
    <td width="50%" valign="top">
      <a href="plugins/waver/README.md"><img src="plugins/waver/docs/screenshot.png" alt="Tide Waver" width="100%"></a>
      <h4><a href="plugins/waver/README.md">Tide Waver</a></h4>
      Tremolo, auto-pan and harmonic tremolo, locked to the song, on one band or all of it.
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <a href="plugins/swell/README.md"><img src="plugins/swell/docs/screenshot.png" alt="Tide Swell" width="100%"></a>
      <h4><a href="plugins/swell/README.md">Tide Swell</a></h4>
      Volume and filter shapes drawn over a beat to four bars, for pumping, gates and swells in time with the song.
    </td>
    <td width="50%" valign="top">
      <a href="plugins/align/README.md"><img src="plugins/align/docs/screenshot.png" alt="Tide Align" width="100%"></a>
      <h4><a href="plugins/align/README.md">Tide Align</a></h4>
      Lines up two mics on one source: Analyse measures the offset and polarity and sets them, to a fraction of a sample.
    </td>
  </tr>
</table>

### Stereo and space

<table>
  <tr>
    <td width="50%" valign="top">
      <a href="plugins/width/README.md"><img src="plugins/width/docs/screenshot.png" alt="Tide Width" width="100%"></a>
      <h4><a href="plugins/width/README.md">Tide Width</a></h4>
      Width and position per band, bass mono and correlation, around a map of where each sound sits.
    </td>
    <td width="50%" valign="top">
      <a href="plugins/stage/README.md"><img src="plugins/stage/docs/screenshot.png" alt="Tide Stage" width="100%"></a>
      <h4><a href="plugins/stage/README.md">Tide Stage</a></h4>
      Places a sound near or far, ahead or behind you in a room, with its reflections and tail, or hears it from the next room, outside the club, underwater or on a small speaker.
    </td>
  </tr>
</table>

### Character

<table>
  <tr>
    <td width="50%" valign="top">
      <a href="plugins/digital/README.md"><img src="plugins/digital/docs/screenshot.png" alt="Tide Digital" width="100%"></a>
      <h4><a href="plugins/digital/README.md">Tide Digital</a></h4>
      The sound of a lossy codec: low bitrates, swirl, pre-echo and packet loss, from its own MDCT and hearing model.
    </td>
    <td width="50%" valign="top">
      <a href="plugins/analog/README.md"><img src="plugins/analog/docs/screenshot.png" alt="Tide Analog" width="100%"></a>
      <h4><a href="plugins/analog/README.md">Tide Analog</a></h4>
      Tape and cassette wear: wow, flutter, saturation, hiss, dropouts and artefacts, aged together with one Memory knob.
    </td>
  </tr>
</table>

## Colours

Each plug-in has its own accent colour for its own job. Three colours mean the same thing in every plug-in:

| Colour | Means |
|---|---|
| Amber | Gain reduction: how much is turned down, cut or ducked |
| Violet | The side chain, or key |
| Red | Something needs attention: no side chain, or out of phase |

## Compatibility

Every plug-in ships as AUv2 and AUv3, for Apple Silicon Macs on macOS 12 or later. *Built for* is the lowest macOS the binaries ask for. *Validated in CI* means the [Compatibility](https://github.com/Alfredsson418/Tide-Audio-Plugins/actions/workflows/compat.yml?query=branch%3Amain) workflow builds the suite on that macOS with the oldest and newest Xcode and runs Apple's auval on the AUv2; its badge above shows the latest result. *Tried in a host* means every plug-in has been used in a host on that macOS, AUv3 included.

| macOS | Built for | Validated in CI | Tried in a host |
|---|---|---|---|
| 26 Tahoe | ✅ | ✅ | ➖ |
| 15 Sequoia | ✅ | ✅ | ➖ |
| 14 Sonoma | ✅ | ➖ | ➖ |
| 13 Ventura | ✅ | ➖ | ➖ |
| 12 Monterey | ✅ | ➖ | ➖ |

Intel Macs: the plug-ins are built as universal binaries, but not tested or supported.

## Building

Needs macOS 12+, Xcode 15+ and CMake 3.22+. JUCE 9.0.7 is downloaded once on first configure (or pass `JUCE_DIR=…`).

```sh
scripts/build.sh [press tone …]        # Xcode: AUv2, AUv3 (inside the Standalone app), tests; default all
scripts/check.sh [press tone …]        # Command Line Tools only: tests + AUv2 and Standalone build
scripts/snapshot.sh <plugin> out.png    # render an editor to a PNG and time a UI frame
scripts/validate.sh <plugin>            # install the AU and run auval
```

Outputs are in `build/plugins/<plugin>/Tide<Plugin>_artefacts/Release/`.

### Lite builds

For slower Macs, the lite build drops the eye candy and keeps everything else. The controls, the sound, the meters and every display that shows what the audio is doing stay the same.

| Dropped | Instead |
|---|---|
| Glass blur | Solid panels |
| Reactive lights behind the panels | None |
| Decorative character touches | None |
| Live displays at 60 fps | 30 fps |

```sh
TIDE_LITE=ON scripts/build.sh [press tone …]      # builds into build-lite/
TIDE_LITE=ON scripts/validate.sh <plugin>          # install the lite AU and run auval
```

A lite build has the same plug-in codes and parameters as the full one, so sessions open in either. Because of that, only one of the two can be installed at a time: installing one replaces the other.

## Code

- `plugins/<plugin>/`: one plug-in. `Source/dsp/` is its audio engine, plain C++ with no JUCE, tested by `tests/DspTests.cpp`; `Source/` is the JUCE layer and `Source/ui/` the editor.
- `shared/tide_dsp/`: engine code shared by more than one plug-in (the Linkwitz-Riley crossover, the EQ design, the gain computer and its smoothing), plain C++ with its own tests.
- `shared/tide_style/`: the suite's look as a JUCE module. Each plug-in sets its own accent with `TIDE_ACCENT_COLOUR`; the shared colours are listed under [Colours](#colours).
- `scripts/`: build and check scripts that take plug-in names.

Planned plug-ins are in [ROADMAP.md](ROADMAP.md). To add one, see [AGENTS.md](AGENTS.md#adding-a-plug-in).

## Licence

GPL-3.0 (see [LICENSE](LICENSE)). JUCE is used under its AGPLv3 option. SF Pro is used only if installed, never bundled.
