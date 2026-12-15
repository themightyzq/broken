Universal ZQ SFX rules (identity, real-time safety, VCS policy, signing, shared agents, shared docs) live in ../CLAUDE.md and apply here. This file only adds what is specific to Broken.

# CLAUDE.md — Broken (JUCE)

## What this is
A JUCE/C++ audio plugin (VST3 + AU + Standalone, macOS Universal: arm64 + x86_64); see README.md for the
one-line attribution. It does sample mangling via waveshaper, FM/AM/Table modulator, LP
stack, resonator, spectral inverter, plus an in-plugin TAPE resample workflow and (v0.35)
`src/dsp/InputVarispeed.h`, the rate-modulated delay-line read head that makes FM work on
live input. v1 scope = the
fixed chain in docs/DESIGN.md §2 plus the Stretcher (shipped v0.10 as STRETCH/FLATTEN);
Diffuser and breakpoint envelopes are out. Two plugins ship from this one codebase: the
instrument (this section, unchanged) and **Broken FX**, the same engine as a stereo
insert effect — see "Two targets" below.
Product name: **Broken** (ZQ SFX); the effect build is **Broken FX**.

## Ownership
- Claude authors and builds everything: `plugin/` (C++/CMake), `docs/`, `tests/`,
  `scripts/`, `CHANGELOG.md`, `README.md`.
- The user is the design authority and the ears: panel review, Reaper integration checks,
  and the final sound judgment against the reference material.
- Historical note: the project began as a modular-environment prototype; `docs/builds/M1.md`
  is the retired path's record. The old "environment files are user-only" clause is retired;
  DSP-NOTES.md §0's legacy-environment conventions remain as documentation of the design's
  origins.

## The spec of record
`docs/DSP-NOTES.md` (math, ranges, coefficients) and `docs/PANEL.md` (controls, defaults,
info text) define the implementation. Code follows docs; if implementation forces a
deviation, the doc is updated FIRST, with the reason, then the code. `docs/RESEARCH.md`
is the evidence base for era claims. For the panel's visual design, the spec of record
remains `ClaudeDesign/design_handoff_broken_ui/README.md` (with its `BEHAVIOR.md`); that
does not change with the note below.

Broken is the baseline for the house visual style (the house UI style guide), and
its UI core now lives in the shared `zqsfx_ui` module (`../zqsfx_ui/`, fetched by tag in
`plugin/CMakeLists.txt`). `plugin/src/plugin/ui/Theme.h`, `BrokenLookAndFeel.h`, and `Controls.h`
are thin adapters. To change a token or a shared control: change it in `zqsfx_ui`, keep its
`TokenTests` green, tag a release, bump `GIT_TAG` here, then prove the panel with
`broken_ui_snapshot` before and after. Broken-only decoration (grime, screws, mirrored K, the
licensed knob strips) stays in this project. The design spec of record above still governs.

## Conventions
- Build: CMake out-of-source in `plugin/build/`; JUCE 8 pinned via FetchContent.
- Pure DSP in `plugin/src/dsp/` stays JUCE-free (unit-testable); JUCE types only in
  `src/plugin/` and `src/cli/`.
- Presets: JSON APVTS state in `plugin/snapshots/`, named `NN-technique-name` — never
  song names.
- Renders: `tests/renders/<fixture>__<snapshot>__vNN.wav`, produced by `broken_cli` at
  48 kHz/24-bit (parity runs at 44.1 k).
- Versioning: git, with a public mirror at `github.com/themightyzq/broken` (`origin`; first repository
  created 2026-09-21, branch `main`) — see the house version-control policy. A **milestone** = a
  P-step passing its gates; tag/note milestones in CHANGELOG.
- No oversampling in the signal chain by default — aliasing is era-correct and deliberate.
- Python scripts (`scripts/make_fixtures.py`, `scripts/analyze.py`) run in a `.venv` that is
  not kept in the tree. Recreate it with `python3 -m venv .venv && .venv/bin/pip install -r
  requirements.lock.txt`, then run them with `.venv/bin/python`.

## Definition of verify (per milestone)
1. `cmake --build` clean (no new warnings in project code).
2. `ctest` green (Catch2 unit tests for the touched DSP classes).
3. `broken_cli` renders of the milestone's TEST-PLAN fixtures analyzed by
   `scripts/analyze.py` with the matching expectations profile — numeric PASS, run by
   Claude directly (never trusted from a subagent's report).
4. For anything touching the editor or look-and-feel: `broken_ui_snapshot` renders before and
   after (pixel diff reported), and pluginval on the VST3 (it opens the editor; the unit and
   render gates do not, which is how a crash-on-open once shipped green).
5. CHANGELOG entry with the numbers.

## Definition of done (per feature)
Design entry current → implemented → verified as above → user-facing behavior confirmed
by the user where it's perceptual (panel, feel, sound) → CHANGELOG written.

## Standing principles (adopted)
Verify your own work — don't trust that it worked. Investigate before answering.
Root-cause fixes only. Numbers, not adjectives. Mark conventions verified vs. believed.
Stay in scope; note adjacent issues for follow-up. Delegated diffs get top-tier review;
twice-failed delegations pull up to the top tier.

## Suite routing
- 03 (feature): code + unit tests + CLI render gates. 04 (bug/RCA): red test = failing
  render analysis or unit test. 05/06 (QA/remediation): fixture edge cases + user manual
  attack list. 10/11 (end-user/design review): panel screenshots + Reaper session — the
  panel is the product. 12 (code review): normal code review of `plugin/`. 13
  (dependencies): JUCE version currency + pin policy. 14 (platform parity): 48 k vs
  44.1 k renders, VST3 vs AU vs Standalone, Reaper vs standalone. 16/17/18 as written.

## Two targets: Broken and Broken FX
One codebase (`${BROKEN_PLUGIN_SOURCES}` in `plugin/CMakeLists.txt`) builds two CMake
plugin targets: `Broken` (the instrument, `PLUGIN_CODE Brkn`, `IS_SYNTH TRUE`,
`NEEDS_MIDI_INPUT TRUE`, AU type `aumu`) and `BrokenFX` (the insert effect,
`PLUGIN_CODE BrFx`, no MIDI, `com.zqsfx.brokenfx`). `BrokenFX` is compiled with
`BROKEN_FX=1`; every other target defines it `0` so `#if BROKEN_FX` is never an
undefined-macro `-Wundef` risk. Everything specific to the FX build lives behind that
macro in `src/plugin/PluginProcessor.{h,cpp}`, `Params.h`, `PresetManager.h`,
`PluginEditor.{h,cpp}`, `MangleView.h`, and `EditView.h` — the instrument path (macro
undefined/0) is byte-identical to before the split.

What `BROKEN_FX` changes: `acceptsMidi()` false; the APVTS state type is `"BrokenFX"`
(not `"Broken"`, so the two products' saved states can never cross-load, and the
instrument's legacy `"TurboSynth"` tag migration is instrument-only); `gatherParams()`
forces the engine's source to Input every block regardless of what the (hidden, still
technically automatable) `source.mode` parameter holds; `Params.h` gives the FX build
different DEFAULT VALUES only (never different ids/ranges) — `source.mode` defaults to
Input, `ws.drive` defaults to 0 dB (was 12 dB, the instrument's value and the known
cause of a fresh FX instance being too loud); `PresetManager` points at
the "Broken FX" user folder (`plugin/src/plugin/PresetFolder.h`: `~/Library/Audio/Presets/ZQ SFX/
Broken FX` on macOS, `%APPDATA%/ZQ SFX/Broken FX` on Windows, `~/.config/ZQ SFX/Broken FX`
on Linux, with a one-time copy from the old macOS-style path) and its own `BrokenFXPresets` binary-data
target (`snapshots/fx/`, 15 factory presets as of v0.35 — each lists only the
parameter ids the effect uses). The editor hides PLAY (MangleView) and ENVELOPES
(EditView), plus the source selector (SOURCE is forced to Input) and every control that
only acts on a stopped/looping playback source: the stretch group, noise AMP NZ/PH NZ,
loop/reverse/crossfade in the sample editor, and XFADE/LOOP XFADE (PITCH MIX stays: it
blends PITCH's shifted signal with the live input, v0.35.1). As of v0.35
FX no longer hides TAPE or OSCILLATOR or the waveform/sample-drop display: TAPE gives
`MOD SRC TAPE` something to play and records the FX chain's own stereo output; the
sample slot feeds `MOD SRC SAMPLE` and the waveshaper's FROM SAMPLE (it never becomes
the playback source); OSCILLATOR drives the new `MOD SRC TABLE` source. `EditView`'s
TIME block is titled FLATTEN in FX (STRETCH itself stays hidden). FX uses its own design
size, 1520x979 (was 1420x939), with the same 0.65x-2x resize range as the instrument.
A fresh editor opens at `BrokenEditor::defaultWidth()` (design size scaled to fit 1280x780:
instrument 1158x780, FX 1211x780) rather than the design size; a saved session restores
its own width. `ui::BrokenLookAndFeel` is a subclass of the zqsfx_ui LookAndFeel that
keeps text at >= 9 pt on screen (11 pt for the VT323 LCD face) at any window scale; a new
direct `g.setFont` in a view must go through its `floorPt`/`floored`/`silkFont (this, ...)`/
`lcdFont (this, ...)` helpers. Gate: `broken_ui_snapshot --text-audit` and
`broken_fx_ui_snapshot --text-audit` (both in ctest). Every parameter control is a
`zqsfx::ui::Knob` (its dial takes keyboard focus, arrow and Shift+arrow, and double-click returns
to the parameter default); `--slider-audit` on both snapshot tools (in ctest) walks every
`juce::Slider` in the editor and the pop-out panel and fails on any that is not a house
`zqsfx::ui::Dial` with that behaviour, so a plain `juce::Slider` cannot be added unnoticed.

**House first wave (v0.39, zqsfx_ui v0.7.1).** The header is wordmark left, preset bar centred,
`zqsfx::ui::LogoMark` right (`BrokenEditor::logoH` = 37 design px, 24 px on screen at the 0.65x
floor; brought in front of the grime). The mark and the wordmark open the module's `AboutBox`,
hosted on the editor itself (not on `content`, whose `resized()` fronts the grime); its
`AboutInfo` comes from `BrokenEditor::makeAboutInfo()`. The editor owns an `UpdateNotice` with id
`broken` / `brokenfx`. Every tool that builds an editor must keep the update check off the
network and the real settings folder: `ui_snapshot.cpp`'s `main()` sets `ZQSFX_UPDATE_URL=off` and
`ZQSFX_UPDATE_SETTINGS_DIR` to a temp folder unless the caller set them; set both by hand for
pluginval. Resting displays: `BrokenProcessor::activity` (`zqsfx::ui::ActivityFlag`) notes the
louder of each block's input and output peak; `PeakMeter` and `TunerDisplay` rest on silence or
when hidden (`RestClock` with the flag); `WaveformDisplay`, `CurveEditor`, `HarmonicEditor`,
`OscEditor` are displays of settings and rest only while hidden (`nullptr`); `SampleEditor` keeps
polling and only stops its playhead repaint while resting. Gate: `--house-audit` on both snapshot
tools (ctest). Typing values: `ui::installReadoutParsers` (`ui/ReadoutParse.h`, end of the editor
constructor) gives every Dial a parser in the units its readout shows (a `Knob` `fmt` formatter has
no inverse, so without it "50 %" typed into a 0..1 knob set 1.0); `--slider-audit` fails on any
knob whose typed readout does not come back as the same readout. Both plugins set
`EDITOR_WANTS_KEYBOARD_FOCUS TRUE`. The output meter reads `BrokenProcessor::takeOutputPeak()`
(the loudest peak since its last read, held lock-free by `noteOutputPeak` in `processBlock`) and
does its own 20 dB/s fall; it drains at 4 Hz while resting and once on construction. The two
snapshot tools are built with `ZQSFX_UI_TESTING=1` (RestClock test hooks; never a plugin target).
Release zips: `scripts/package_macos_release.sh`. Version gate:
`plugin/tools/version_gate.sh` (fast check): the CMake version must head a CHANGELOG entry
(`## <date> - vX.Y.Z: ...`) and appear in the README.

Broken FX reports latency: the Input FM stage (`InputVarispeed`) runs at a constant
`D0 - 1` samples in the FX build (2399 at 48 kHz) and the bypass path is delayed to
match (DSP-NOTES §14a). Sample loads, TAPE saves and the Table-mod wavetable reach the
audio thread through lock-free hand-offs (atomic slot pointer, TapeBuffer seqlock,
`dsp::ModTableExchange`); the CLI tools call `syncModTable()` after parameter changes
because they have no message loop.

**True stereo, two engines.** The instrument is mono end to end: one `dsp::Engine`
averages every input channel into `monoIn` and duplicates `monoOut` to every output
channel. The FX build instead holds a second `dsp::Engine` (`engineR`, alongside the
existing `engine` which stays the L/primary channel for the tape/tuner/playhead
accessors), prepared and given the identical `EngineParams` every block. Each channel's
raw input feeds its own engine (channel 1 falls back to channel 0 for a mono input bus);
their outputs write independently to output channels 0 and 1 (a mono output bus
averages the two). Because both engines are constructed identically, parameterised
identically, and never see a note event, they stay sample-coherent: a mono input
produces bit-identical L/R output, and silence on one channel's input stays silence on
that channel's output regardless of what the other channel is doing. Verify with
`broken_fx_check` (console-app gate, `ctest` target) and `broken_fx_ui_snapshot`
(look-and-feel regression gate, same pattern as `broken_ui_snapshot`).

## Tiered-model split for Broken
Architecture, class contracts, Chain/Voice/Tape integration, CMake, and gate reviews stay
top-tier. Sonnet subagents implement well-specified DSP classes/tests, analyzer
extensions, and GUI from PANEL.md.

## Verification tiers

Policy: `~/Projects/_policy/verification-tiers.md`. Commands run from `plugin/`.
- Scoped: `cmake --build build-check --target <program> && ctest --test-dir build-check -R '<test name>' --output-on-failure` (the program and test names: `ctest --test-dir build-check -N`)
- Fast (every commit): `tools/check.sh`. It builds the CTest programs in `build-check/` (Release, nothing installed; Universal, because CMakeLists.txt forces both architectures over the arm64 the script asks for; the program list comes from `ctest -N`, so a new test needs no edit there) and runs CTest. Measured on an idle Mac: about 37 s after a source edit, 45 s after a core-header edit. Before every `dv commit` that changes this folder, the JUCE repo's pre-commit hook runs it (`.dvhooks/pre-commit` at the JUCE root, through `tools/check.sh --hook`; Diversion stops a hook after 60 s), and zq-commit-gate runs it before Claude's `dv` and `git` commits. Its first run builds from scratch (about 6 minutes), so run it once by hand after a fresh clone or after deleting `build-check/`.
- Full (once per done claim): the "Definition of verify" list above, after the last edit, plus `../../tools/verify-bundle.sh --auval --expect-type aumu build/Broken_artefacts/Release` and `--expect-type aufx build/BrokenFX_artefacts/Release`. The play-path gate is in `broken_source_default_check` (a host note-on and the editor's PLAY toggle must both sound on a fresh instance).
- CI: GitHub Actions (`.github/workflows/build.yml`: builds plus ctest) on every push to GitHub. Work in progress is never pushed, so the fast check is the per-commit gate.
