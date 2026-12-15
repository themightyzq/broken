# JUCE patches this project carries

JUCE fixes we need before a JUCE release has them. The build applies them to its own JUCE copy
(inside the build folder) when it configures. The JUCE sources this project versions are never
edited.

## What is here

| File | What it is |
|---|---|
| `0001-vst3-oversized-block-b69af86191.patch` | JUCE commit `b69af86191` ("VST3 Client: Fix out-of-bounds write when the host exceeds the prepared block size", JUCE `develop`, 2026-11-27), stored with LF line endings |
| `.gitattributes` | Tells git never to change the patch's line endings. A Windows checkout would otherwise add carriage returns, and `git apply` rejects a patch whose blank context lines hold only one. The patch also applies if they are added some other way, because its blank context lines keep their leading space and `git apply` runs with `--ignore-whitespace` |
| `ApplyJucePatches.cmake` | Applies every `*.patch` here; skips one already applied; stops the configure if one cannot be applied, then proves each is in |
| `JucePatches.cmake` | `zq_apply_juce_patches(<dir>)` for a fetched JUCE, `zq_add_patched_juce_subdirectory(<dir>)` for a JUCE submodule, `zq_add_vst3_oversize_test()` |
| `test/` | The `juce_vst3_oversized_block` test: a tiny stereo VST3 that halves the signal (never installed or shipped) and a host for it. And `patch_folder_check.cmake`, the `juce_patch_folder` test: the scripts on a stand-in JUCE (an empty patch folder configures; a JUCE change re-configures by itself and re-makes the mirror) |

## The oversized-block fix (0001)

A VST3 host announces the largest block it will send (say 512 samples). Unpatched JUCE sizes its
working buffers to that, then copies whatever the host actually sends into them without
checking. A host that sends 4096 writes past the end of those buffers and can crash itself. The
patch makes the plug-in refuse such a block: the host gets the audio back untouched, as our AU
versions already do. Background: `ZQSFX_AudioTools/docs/archive/vst3-oversized-block-crash-2026-12-04.md`
in the ZQ SFX workspace.

`juce_vst3_oversized_block` (macOS, under Guard Malloc) checks that the test VST3, built with this
project's JUCE, processes 512-sample blocks, refuses blocks of 513, 1024 and 4096 samples without
writing out of bounds, and still processes 512-sample blocks afterwards. On unpatched JUCE it
crashes or reports the oversized block as processed.

## When to delete this

When the project moves to a JUCE release that includes `b69af86191`, delete the `.patch` file in
the same change (the script would find the fix already there and skip it; if the release changed
the surrounding code instead, configure stops with "does not apply"). `ApplyJucePatches.cmake`
works with no patches. Keep `juce_vst3_oversized_block`: it checks the released fix the same way.
`juce_patch_folder` proves the build still configures with the folder empty.
When the folder holds no patches and no test, remove it and its lines in `CMakeLists.txt`.

An existing build folder notices by itself (it re-configures on its next build) when a patch here
is added, changed or deleted, when these scripts change, and, for a JUCE submodule, when JUCE's
`CMakeLists.txt` or the submodule's commit changes; the mirrored JUCE is then made again from
scratch, so files the new JUCE deleted do not linger.

Two cases still need a fresh build folder (or the old one deleted), both for a fetched JUCE
(FetchContent or CPM), whose own download is the one patched: moving it to another JUCE version
while it holds a patch (the fetch tries to carry the patched files across and can fail), and
changing a patch it already holds (the old version is in, so the new one does not apply).
