# Tide Stage

Places a sound around you in a room (Audio Unit, AUv2 + AUv3, for macOS), part of the **Tide** plug-in suite. See the room from above, drag the sound round you, ahead, to a side or behind, near or far, and hear it from somewhere else: the next room, outside the club, underwater, far away, or on a small speaker. All code is original.

![Tide Stage: the room from above with the listener in the middle and the sound as a light 16 m ahead in a club, the paths of its first reflections off the walls, and the Stage, Room and Heard from panels](docs/screenshot.png)

## Features

- **Angle** (all the way round) and **Distance** (1 to 40 m): where the sound is. Drag the light in the display, or use the knobs (Option-click on the light puts it back). Behind you the sound turns darker and hollower.
- **Distance** works the way the ear hears it: the level falls (unless **Keep level** holds it), **Air** takes the highs, the image narrows (**Width** sets it up close), the room's reflections follow sooner after the sound, and more of the room's tail is heard than of the sound.
- **Room:** Booth, Studio, Club or Hall. Their walls, floor and ceiling give the early reflections, at their **Reflections** level, and the room rings with its own tail, from a booth's quarter second to a hall's 2.6 s, at its **Reverb** level.
- **Heard from**, with **How far in** to go from right there to fully in the place, to automate into a drop:
  - **Next Room:** through a wall of drywall, wood, brick or glass, as thick as set, with a **Door** that opens to let more through.
  - **Outside:** outside the club, with only the bass and the kick getting through the brick, and the wall **Rattle**-ing on the hits.
  - **Underwater:** muffled, with the water swaying the pitch.
  - **Far Away:** outdoors, with the air taking the highs, the wind carrying the sound in and out, no walls, and a late **Slap** off the buildings behind.
  - **Speaker:** played on a phone, a radio or a car's speakers, standing where the sound is.
- **Display:** the room from above, with you in the middle and rings of distance round you. The sound is a light: bright and sharp up close, softer and wider far off, swelling with the level. The room's walls are drawn around you, with the paths of the first reflections, and the room fills with its tail. Each place shows itself: the wall and its door between you and the sound, the club's brick, the water, open country with buildings behind you, or the speaker.
- **Glass interface:** lit from behind with the sound, with the room's reflections and tail, and with what gets through to the place. With *Reduce Transparency* on, the panels turn solid.
- Factory presets: a lead up front, the back of the club, a pad at the back, a vocal booth, the next room, through brick, a door ajar, the club next door, underwater, across the field, a phone speaker, a kitchen radio, a car stereo, behind you, over the shoulder, and more.
- Full automation, click-free changes, real-time safe. No latency.

## Building

Part of the [Tide suite](../../README.md); run the scripts from the repository root.

```sh
scripts/build.sh stage                 # Xcode: AUv2, AUv3 (inside the Standalone app), tests
scripts/check.sh stage                 # Command Line Tools only: tests + AUv2 and Standalone build
scripts/snapshot.sh stage out.png      # render the editor to a PNG and time a UI frame
scripts/validate.sh stage              # install the AU and run auval
```

Outputs are in `build/plugins/stage/TideStage_artefacts/Release/`. Never change the AU codes (`Tide` / `TdSt`): hosts store them in sessions.

## Code

- `Source/dsp/`: the audio engine, plain C++ with no JUCE, tested by `tests/DspTests.cpp`; the delay line and filters come from [`shared/tide_dsp`](../../shared/tide_dsp).
- `Source/`: JUCE processor, parameters, presets; `Source/ui/`: the editor.
- Shared look: [`shared/tide_style`](../../shared/tide_style), with Stage's accent, steel.

## Licence

GPL-3.0 (see [LICENSE](../../LICENSE)). JUCE is used under its AGPLv3 option. SF Pro is used only if installed, never bundled.
