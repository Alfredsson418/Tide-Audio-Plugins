# Tide Digital

The sound of a lossy codec (Audio Unit, AUv2 + AUv3, for macOS), part of the **Tide** plug-in suite. The swirl, smear and dull top of a low-bitrate MP3, a voice memo or a video call, on any track: its own MDCT codec with a hearing model and a bit budget, not a bitcrusher. Or a speech codec, for the robotic sound of a phone line, and a phone, laptop or car speaker to play it on. All code is original.

![Tide Digital: the spectrum in bands, pale for what goes in and rust for what the codec keeps, the glowing lowpass edge, half a MiniDisc at the top right, the stream of frames, and the Codec, Damage and Output panels](docs/screenshot.png)

## Features

- **Codec:** *Music*, a codec for any sound, as in MP3s and streams, or *Voice*, a speech codec as phones and calls use: it rebuilds the sound from a model of a voice, so it turns buzzy and robotic, and below 14 kbps it is a 3.4 kHz phone line (7 kHz above). Voice is mono, with its own 20 ms frames.
- **Bitrate** (6 to 320 kbps): the bits the codec may spend. A hearing model decides what can go unheard; the fewer the bits, the more it throws away, and the lower the lowpass it can afford, as a real encoder does.
- **Frame:** 3, 5, 11 or 21 ms. Long frames smear the coding noise in time, so it is heard just before a hit (pre-echo); short ones keep hits sharp but sound grainier.
- **Swirl:** throws away more of the quiet detail and lets bands come and go, for the watery sound of a starved stream.
- **Low cut:** takes the lows off before the codec, as a phone line does (from about 300 Hz).
- **Collapse:** drops the stereo width from the top down; at 100 % the output is mono.
- **Loss:** frames lost in bursts, replaced by repeats of the last one and then silence, like a bad connection. The same on every render.
- **Played on:** a phone's, a laptop's or a car's speaker, after the codec.
- **Mix** with the dry signal, lined up, and **Lost** to hear only what the codec throws away.
- **Display:** the spectrum in bands, a pale bar for what goes in and a rust one for what is kept, so the gap is what was thrown away; bands that drop out sparkle. The lowpass is the glowing edge: drag it to set the bitrate (Option-click resets). Up in the corner a MiniDisc spins while frames arrive and skips at each one lost. Underneath, the stream of frames, hollow where one was lost.
- **Glass interface:** lit from behind with what comes through, with what is thrown away (and each lost frame), and with the level going out. With *Reduce Transparency* on, the panels turn solid.
- Factory presets for common sources: a voice memo, a video call, a phone call, a bad connection, an old MP3, an uploaded video, a voice note on a phone, a laptop call, a robot line, a car stereo, and more.
- Full automation, click-free changes (the frame size too), real-time safe. A fixed latency of twice the longest frame: 2048 samples at 44.1 and 48 kHz (about 43 ms at 48 kHz).

## Building

Part of the [Tide suite](../../README.md); run the scripts from the repository root.

```sh
scripts/build.sh digital                 # Xcode: AUv2, AUv3 (inside the Standalone app), tests
scripts/check.sh digital                 # Command Line Tools only: tests + AUv2 and Standalone build
scripts/snapshot.sh digital out.png      # render the editor to a PNG and time a UI frame
scripts/validate.sh digital              # install the AU and run auval
```

Outputs are in `build/plugins/digital/TideDigital_artefacts/Release/`. Never change the AU codes (`Tide` / `TdEr`): hosts store them in sessions.

## Code

- `Source/dsp/`: the audio engine, plain C++ with no JUCE, tested by `tests/DspTests.cpp`; the FFT comes from [`shared/tide_dsp`](../../shared/tide_dsp).
- `Source/`: JUCE processor, parameters, presets; `Source/ui/`: the editor.
- Shared look: [`shared/tide_style`](../../shared/tide_style), with Digital's accent, rust.

## Licence

GPL-3.0 (see [LICENSE](../../LICENSE)). JUCE is used under its AGPLv3 option. SF Pro is used only if installed, never bundled.
