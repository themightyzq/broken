# Broken / Broken FX

Two plugins built from one codebase, inspired by the 1988 Digidesign
TurboSynth. **Broken** is the instrument: it mangles a loaded sample, an
internal oscillator/noise source, or live audio input into degraded,
industrial textures, with MIDI-triggered 6-voice mono/poly/unison
playback and a "tape" loop that bounces the current output back through
the chain for generational resampling inside the plugin. **Broken FX** is
the same mangling engine (waveshaping, AM/RM/FM modulation, a filter
stack, a resonator, a spectral inverter, delay, bit-depth reduction)
built as a plain stereo insert effect for DAWs and Soundminer's DSP rack:
no MIDI and no playable source selector, always processing the live
input in true stereo (independent left/right channels, not a mono chain
duplicated to both sides). It still keeps a sample slot for modulation
and curve material (drop a file to feed the Sample modulator source and
the waveshaper's FROM SAMPLE), its own oscillator for the Table modulator
source, and TAPE for capturing and reprocessing its own output.

Broken ships 17 factory presets and Broken FX ships 15; both let you
save, rename, and delete your own. AU, VST3, and Standalone, macOS.

## Install

Version 0.39.0 is the current version. Download it from the
[v0.39.0 release](https://github.com/themightyzq/broken/releases/tag/v0.39.0):

| Platform | Broken | Broken FX |
|---|---|---|
| macOS VST3 | `Broken-macOS-VST3.zip` | `BrokenFX-macOS-VST3.zip` |
| macOS AU and Standalone app | `Broken-macOS-AU-Standalone.zip` | `BrokenFX-macOS-AU-Standalone.zip` |
| Windows VST3 | `Broken-Windows-VST3.zip` | `BrokenFX-Windows-VST3.zip` |
| Linux VST3 | `Broken-Linux-VST3.zip` | `BrokenFX-Linux-VST3.zip` |

The macOS files are signed and notarized by Apple (releases up to v0.38.0 were not). The Windows
and Linux files are not code-signed. On macOS, put the `.vst3` in
`~/Library/Audio/Plug-Ins/VST3` and the `.component` (AU, for Logic) in
`~/Library/Audio/Plug-Ins/Components`, then rescan in your DAW.
The standalone apps ask for microphone access the first time they open: Broken uses it for its
Input source, Broken FX for everything it processes.

Alternatively, build from source (below).

Requires macOS 11.0 or later.

## Use

A new instance of Broken opens on white noise (the Noise source with Amp
and Phase noise at 100 %), so a note plays without loading anything.
Saved sessions and presets keep their own source.

Load a sample, or feed Broken live audio, and shape it with the source,
modulator, waveshaper, filter, resonator, spectral inverter, delay, and
envelope sections in the signal chain. One-press tune lock and a
RANDOMIZE button with undo are on the panel for quick exploration. TAPE
records the current output and feeds it back through the chain for
further mangling. Presets save, rename, delete, and overwrite from the
preset bar. User presets are stored in ~/Library/Audio/Presets/ZQ SFX/Broken
on macOS, %APPDATA%/ZQ SFX/Broken on Windows and ~/.config/ZQ SFX/Broken on
Linux (Broken FX: a "Broken FX" folder in the same place).

Broken FX keeps its source fixed to the live input, so it drops the
source selector and PLAY, but insert it on a track or in Soundminer's DSP
rack and it mangles whatever comes in, independently on the left and
right channels. Drop a sample to feed the Sample modulator source and
FROM SAMPLE; TAPE records the effect's own stereo output and feeds it
back in for further mangling.

Click the ZQ SFX mark at the right of the header (or the BROKEN name) for the About box:
version, the delay the plugin reports, credits and licence. When a newer version is out, a
small "!" appears on the mark; Broken checks for that at most once a day, in the background,
and never downloads anything. The About box has a switch to turn the check off. Right-click any
knob (or press Return on it) to type an exact value, in the units it shows ("50" or "50 %",
"2k" or "2000 Hz"). The meters and tuners rest, showing a
dim ZQ SFX mark, while the window is hidden or after 2 seconds of silence, so an idle Broken
does no drawing work while nobody is looking or nothing plays.

## Known limitations

Numbers are measured by the test programs named in brackets (Broken 0.39.0, macOS).

- **Broken FX delays its output by a fixed 2204 samples at 44.1 kHz, 2399 at 48 kHz and 4799
  at 96 kHz (about 50 ms)**, for its live-input FM stage. It reports this to the host, so a
  DAW with delay compensation lines it up, and host bypass keeps exactly the same delay so the
  track never jumps in time (`broken_fx_check` (f), (g), (o): 0 samples differ). The
  instrument reports no delay.
- **The instrument's Input source with FM on adds about 50 ms the host is not told about**
  (2398 samples at 48 kHz, measured with an impulse through `broken_cli`; 0 samples with FM
  off). The delay steps in and out as FM is switched (DSP-NOTES section 14a), and bypassing the
  instrument while FM is on drops it, so the sound moves 50 ms earlier. Broken FX does
  not have this: it keeps the same fixed, reported delay with FM on or off.
- **PITCH on live input adds a delay the host does not compensate**: it sweeps continuously as
  the shifter runs, averaging about 13 ms at +/-1 semitone, 35-60 ms at an octave and up to
  about 760 ms at +48 semitones. At PITCH 0 it adds nothing. Reporting the worst case would
  add 760 ms to every setting, so it is left unreported.
- **Old automation on Mod Source (sessions from v0.34 or earlier, before 2026-09-25):** adding
  the Table source moved the switch's automation values. A VST3 automation lane recorded then
  now plays Sample as Tape and Tape as Table; Osc and Self are unchanged
  (`broken_source_default_check`, M18). Saved sessions and presets are not affected (they store
  the choice itself), nor is AU automation. It cannot be undone without breaking every session
  made since v0.35; re-record the lane.
- **Broken FX clicks when Mod Amount is past about 0.6, and that is its sound**, not a fault: on
  the default preset with a steady 110 Hz tone it makes 0 clicks at 0.3, 23 at 0.6 and 61 at 0.8
  and 1.0, with the knob held still. Keep Mod Amount lower for a clean result.
- **The instrument is mono** (every input channel is mixed down, the output is copied to both
  sides) and plays at most 6 voices. Broken FX is true stereo.
- **Bypassing the instrument cuts its tail**: notes still ringing (up to 10 s) stop at once,
  and notes that arrive while bypassed are dropped.
- **A loaded sample is saved by its path**, not inside the session: moving the file, or
  opening the session on another computer, leaves the slot empty.
- **Dragging a TAPE take out** writes a WAV to `~/Music/ZQ SFX/Broken Takes` (Broken FX:
  `Broken FX Takes`). Nothing empties that folder, so it grows until you clear it. If it cannot
  be made (a sandboxed host), the take goes to the system temporary folder, which macOS clears
  on its own schedule.
- **A sample is limited to 134 million frames** (46.6 minutes at 48 kHz, 23.3 at 96 kHz, mono
  or stereo); a longer file is refused with that reason on the display.
- **Pro Tools is not supported**: ZQ SFX does not build AAX plugins.
- **Linux:** the update check needs a network library the Linux build leaves out, so the "!"
  never appears there.

## Building

```bash
cd plugin
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j 4
```

JUCE and the shared house UI module are fetched automatically by CMake.
This builds both the `Broken` and `BrokenFX` CMake targets, AU, VST3,
and Standalone, as macOS universal binaries (Apple Silicon and Intel).
Built plugins land under `plugin/build/Broken_artefacts/` (the
instrument) and `plugin/build/BrokenFX_artefacts/` (the effect); the
build does not install them automatically, so copy the AU and VST3
bundles to `~/Library/Audio/Plug-Ins/` yourself to load them in a DAW.

## Testing

```bash
ctest --test-dir plugin/build --output-on-failure
```

For plugin-level checks, run pluginval against the built VST3s (`Broken.vst3`
and `Broken FX.vst3`) and auval against the AUs (`aumu Brkn ZQSF` and
`aufx BrFx ZQSF`).

## Licence

GPL-3.0-or-later. See LICENSE. Built with JUCE.

Fonts: Barlow Condensed, VT323 and IBM Plex Mono, embedded through the zqsfx_ui
module, are licensed under the SIL Open Font License 1.1. The licence texts are in
licenses/fonts/. Knob artwork: CC0 filmstrips from the g200kg KnobGallery, shipped
with zqsfx_ui; their gallery ids and authors are in licenses/knobs/PROVENANCE.md.
licenses/README.md lists everything third-party in one place.

ZQ SFX, https://www.zq-sfx.com, connect@zq-sfx.com.
