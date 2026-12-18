# Tide Press

A band-limited sidechain compressor for Logic Pro (AUv2 + AUv3, macOS), part of the **Tide** plug-in suite.

Pick a frequency range and only that range is compressed. The rest of the spectrum passes through untouched. Key it from another track through Logic's **Side Chain** menu, or let it listen to itself. The feature set and workflow take inspiration from the LSP Sidechain Compressor. All DSP and UI code here is original.

## Features

- **Band-limited compression.** Low and high edges, each with a 12, 24 or 48 dB/oct Linkwitz-Riley slope. Switch off an edge to compress everything below or above the other one, or switch off both for a full-band compressor. When nothing is being compressed, the three bands sum to an allpass, so the magnitude response stays flat (the tests check this to within 0.01 dB for every slope combination).
- **External or internal sidechain.** A second input bus makes Logic show its Side Chain menu. *Internal* keys from the plug-in's own input.
- **Sidechain detection filter.** A 24 dB/oct high-pass and low-pass shape what the detector hears (for example, only the kick). *Listen* lets you hear it.
- **Controls:** threshold, ratio (1–20:1), soft knee, attack, release, makeup, lookahead (0–10 ms), parallel mix, peak/RMS detection, stereo link.
- **Glass interface:** the controls float on frosted glass over the spectrum display, in the spirit of macOS's Liquid Glass. Coloured light behind the glass reacts to the audio: amber swells with gain reduction, violet follows the key signal, and sea-glass follows the level in the band, sitting under the band's frequencies. The plug-in draws the glass itself, so it works in every host and on every macOS version. With *Reduce Transparency* on (System Settings → Accessibility → Display), the panels turn solid.
- **Display:**
  - Live output spectrum, with the sidechain spectrum overlaid when it matters.
  - The band is shaded with its real slopes, and an amber curve shows how hard the band is being pressed right now.
  - Drag the edges to set the band, or drag inside it to move it. Cmd/Alt-drag for fine control. Double-click an edge to switch it on or off.
  - A gain-reduction meter with peak hold, and a 6-second history of gain reduction, key level and threshold.
- **Presets:** eight factory presets, which Logic lists as AU factory presets. Save your own with Logic's plug-in settings menu; the full state, including window size, is saved.
- **Every parameter can be automated**, including the band edges, slopes and lookahead.

## Design notes

| Requirement | How it is met |
|---|---|
| Real-time safe | The audio path ([Source/dsp/Engine.h](Source/dsp/Engine.h)) allocates only in `prepare()`. The test suite replaces `operator new` and counts zero allocations over 60 s of processing. Parameters are read with relaxed atomic loads. Meters use lock-free atomics, and the spectrum uses a wait-free SPSC FIFO. The FFT runs on the UI thread, and only while the editor is open. |
| Sample-rate independent | All time constants are computed from the sample rate. Filter cutoffs use prewarped TPT state-variable filters, and lookahead is in milliseconds. The tests measure a 10 ms attack at 44.1, 96 and 192 kHz. |
| Automation | Cutoffs glide in log-frequency over 20 ms, and coefficients update every 32 samples, so sweeping a band edge doesn't zipper. A switched-off edge or filter glides to the edge of the audio range instead of vanishing, so toggling one never clicks. |
| Low CPU | Worst case (48 dB/oct on both edges, both sidechain filters, RMS, lookahead, edges being automated) measures about **0.2 % of one core** for stereo at 48 kHz (Apple-silicon Mac, `-O2`). |
| Latency | The plug-in always reports 10 ms (the maximum lookahead). Lookahead delays the detector, not the audio, so it can be automated without the reported latency changing. Logic compensates for it automatically. Host bypass keeps the same delay, so bypassing never shifts the timing. |

The code is in three layers:

- `Source/dsp/`: the complete engine in plain C++, with no JUCE dependency. It can be unit-tested and benchmarked on its own.
- `Source/`: the JUCE processor, parameters and presets, plus the editor in `Source/ui/`.
- `shared/tide_style/`: the Tide suite's look-and-feel as a JUCE module (palette, SF Pro type, glass material and panels, knobs, segmented switches, power buttons).

## Building

You need macOS 12+, Xcode 15+ and CMake 3.22+. CMake downloads JUCE (default tag `9.0.7`) on first configure. To use a JUCE checkout you already have, pass `JUCE_DIR=…`, or `-DTIDE_JUCE_TAG=…` for another release.

```sh
scripts/build.sh                 # Xcode generator, Release, universal binary, then runs the DSP tests
CONFIG=Debug scripts/build.sh
JUCE_DIR=~/src/JUCE scripts/build.sh
```

Outputs, in `build/TidePress_artefacts/Release/`:

- `AU/Tide Press.component`: the AUv2, which is what Logic normally loads.
- `Standalone/Tide Press.app`: a standalone app. It contains the **AUv3** extension in `Contents/PlugIns/`. Launch the app once and macOS registers the extension.

JUCE builds AUv3 only with the Xcode generator. With Ninja or Make you get AUv2 and Standalone.

Never change the four-character codes (`Tide` / `TdPr`), because Logic stores them in sessions. AUv2 and AUv3 share them on purpose, so sessions open with either.

### Quick check without Xcode

`scripts/check.sh` runs the DSP tests, then builds AUv2 and Standalone with CMake and Ninja using only the Command Line Tools. This is the check to run before every commit (see [AGENTS.md](AGENTS.md)).

### Looking at the UI without a DAW

```sh
scripts/snapshot.sh out.png                          # render the editor at Retina scale
TIDE_REDUCE_TRANSPARENCY=1 scripts/snapshot.sh out.png  # the solid, Reduce Transparency look
```

This runs the real processor and editor on a short generated arrangement (a kick keying a bass and pad), writes a PNG, and prints the average cost of a UI frame. On an Apple-silicon Mac a full Retina repaint takes about 13 ms.

### DSP tests without JUCE

```sh
c++ -std=c++20 -O2 -I Source tests/DspTests.cpp -o /tmp/dsp_tests && /tmp/dsp_tests
```

These cover:

- the crossovers summing flat
- band isolation
- the gain curve and knee
- sample-rate independence
- lookahead
- stereo link
- sidechain listen
- zero allocations, and a CPU benchmark

## Validating with auval

```sh
scripts/validate.sh
```

This copies the component to `~/Library/Audio/Plug-Ins/Components`, restarts the AU registrar, and runs `auval -strict -v aufx TdPr Tide`. In Logic, *Plug-in Manager → Reset & Rescan Selection* does the same from the UI.

## Using the Tide style in Tide Shape

The style lives in a JUCE module, so the other plug-ins in the suite share it:

```cmake
juce_add_module(path/to/tide_style)          # e.g. a git submodule of this folder
target_link_libraries(TideShape PRIVATE tide_style)
```

```cpp
#include <tide_style/tide_style.h>
tide::LookAndFeel lnf;               // setLookAndFeel (&lnf) in the editor
tide::Knob knob (param, "Drive");    // or tide::Segmented, tide::PowerButton

tide::glass::Backdrop backdrop;      // capture (background) when it changes
tide::GlassPanel panel (backdrop, "Shape");
panel.setGlassBounds (area);         // controls go in panel.getContentBounds()
```

Put the glass panels in front of the background component and behind the controls. Call `backdrop.capture (background)` whenever the background changes. To animate what shows through the glass, call `backdrop.relight (paintLights)` each frame and repaint the panels: it draws soft light over the last capture without capturing again.

The palette is in [shared/tide_style/style/TideColours.h](shared/tide_style/style/TideColours.h). The colours keep the same meaning in every plug-in: sea-glass is the active value, amber is gain reduction, violet is the sidechain/key.

## Fonts

The UI uses SF Pro when it is installed (Apple's developer download), and otherwise the macOS system UI font, which is also San Francisco. No font is bundled, because Apple's licence does not allow redistributing SF Pro.

## Licence

Tide Press is released under the **GNU GPL v3** (see [LICENSE](LICENSE)).

It is built on JUCE, which is dual-licensed: AGPLv3, or a commercial JUCE licence. Releasing Tide Press under the GPL is compatible with JUCE's AGPLv3 option. To distribute it closed-source you need a commercial JUCE licence and must relicense this code.

No LSP code is included. LSP Plugins (LGPL-3.0) inspired the feature set only.
