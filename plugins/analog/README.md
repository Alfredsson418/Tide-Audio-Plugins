# Tide Analog

Analog media and their wear (Audio Unit, AUv2 + AUv3, for macOS), part of the **Tide** plug-in suite. The wobble, warmth, noise and fading top of an old cassette, reel, record or video tape, with one *Memory* knob that ages them all together. All code is original.

![Tide Analog: the tape-speed trace scrolling past the head with dimmed dropouts, the tone plot with the hiss floor, and the Age, Motion, Tone and Output panels](docs/screenshot.png)

## Features

- **Medium:** Cassette, Reel Tape (steadier and warmer, with a low-end bump), Vinyl, Shellac (a narrow, mono 78) or VHS (more flutter and a deck's hum). Each medium's own colour comes in with Wear.
- **Memory:** ages the recording. Turns every control below up together, each by its own share, so one knob takes a clean copy to a worn one. The controls keep their own settings.
- **Wow:** a slow drift in speed and pitch, up to 1.2 % either way, with a slower wander on top. **Flutter:** a fast wobble, up to 0.3 %.
- **Dropouts:** the level dips and the top goes dull for a moment, where the oxide has worn thin. The same on every render. A switch turns them off, whatever the knob and Memory say.
- **Artefacts:** how often and how hard they happen, with a switch for each kind: **Crinkles** (creased tape: chirps in pitch and stutters in level), **Azimuth** (a crooked head: the top smears between left and right) and **Crackle** (dirt and splices: crackle and clicks). The switches can be automated to bring artefacts in only where you want them.
- **Discs:** for vinyl and shellac, **Warp** (a warped record's slow, lopsided wow, up to 1.5 %), **Rumble** (the turntable's low rumble), **Surface Noise** (a groove's noise, swishing once a turn) and a **Scratch** switch (a click once a turn) take the place of the tape controls.
- **Saturation:** soft and slightly off centre, so it adds even harmonics too, at twice the sample rate. Quiet parts keep their level.
- **Wear:** dulls the high end, from open down to about 2.5 kHz. **Hiss:** bright tape hiss, under the same wear.
- **Output** and **Mix** with the dry signal, lined up.
- **Display:** the speed in cents, scrolling past the medium turning at that speed (cassette or open reels, a video cassette, or a record whose tone arm moves in with Wear), dimmed at each dropout and specked with crackle; the tone Wear leaves, over the hiss floor. Drag the knee of the curve to set Wear (Option-click resets).
- **What Memory does, shown:** a faint arc on each knob out to where Memory takes it, and a lamp that lights at every dropout.
- **Glass interface:** lit from behind with the wobble, the saturation, Memory and the level going out, dimming at each dropout. With *Reduce Transparency* on, the panels turn solid.
- Factory presets: gentle drift for pads, warm tape, an old cassette, a faded memory, an answering machine, a dusty loop, a studio reel, dusty and warped vinyl, an old 78, a rewound VHS, and more.
- Full automation, click-free changes, real-time safe. A fixed latency of 10 ms plus 31 samples (511 samples at 48 kHz).

## Building

Part of the [Tide suite](../../README.md); run the scripts from the repository root.

```sh
scripts/build.sh analog                 # Xcode: AUv2, AUv3 (inside the Standalone app), tests
scripts/check.sh analog                 # Command Line Tools only: tests + AUv2 and Standalone build
scripts/snapshot.sh analog out.png      # render the editor to a PNG and time a UI frame
scripts/validate.sh analog              # install the AU and run auval
```

Outputs are in `build/plugins/analog/TideAnalog_artefacts/Release/`. Never change the AU codes (`Tide` / `TdHz`): hosts store them in sessions.

## Code

- `Source/dsp/`: the audio engine, plain C++ with no JUCE, tested by `tests/DspTests.cpp`; the delay line, oversampling and filters come from [`shared/tide_dsp`](../../shared/tide_dsp).
- `Source/`: JUCE processor, parameters, presets; `Source/ui/`: the editor.
- Shared look: [`shared/tide_style`](../../shared/tide_style), with Analog's accent, champagne.

## Licence

GPL-3.0 (see [LICENSE](../../LICENSE)). JUCE is used under its AGPLv3 option. SF Pro is used only if installed, never bundled.
