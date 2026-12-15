#!/bin/bash
# Makes the four macOS release zips for Broken and Broken FX and checks every program inside them
# can still run.
#
#   scripts/package_macos_release.sh <plugin-build-dir> <out-dir>
#       <plugin-build-dir> holds Broken_artefacts/Release and BrokenFX_artefacts/Release
#   scripts/package_macos_release.sh --verify <zip>...
#
# Why (audit X4): a zip made the wrong way (for example from a CI artifact) drops the Unix
# "executable" flag, and an app or plugin inside it then cannot start (Unravel v1.6.0). ditto
# keeps the flags. The check unpacks each zip with ditto and tests every file under
# Contents/MacOS with `test -x`, so names with spaces ("Broken FX") are handled.
# Asset names and layout are the ones the ZQ SFX Hub installer expects
# (ZQSFX_AudioTools/installer/products.txt): Broken-macOS-VST3.zip,
# Broken-macOS-AU-Standalone.zip (app at */Standalone/Broken.app), and the same for BrokenFX-*
# (app at */Standalone/Broken FX.app). The zips hold whatever bundles you give them: sign and
# notarise first (../JUCENotarizationTool/sign_and_notarize.sh), then package.
set -euo pipefail

verify() {
  local bad=0 zip
  for zip in "$@"; do
    if [ ! -f "$zip" ]; then echo "FAIL $zip: no such file"; bad=1; continue; fi
    local tmp; tmp="$(mktemp -d)"
    if ! ditto -x -k "$zip" "$tmp" 2>/dev/null; then
      echo "FAIL $zip: does not unpack"; bad=1; rm -rf "$tmp"; continue
    fi
    local programs=0 broken=0 f
    while IFS= read -r -d '' f; do
      programs=$((programs + 1))
      if [ ! -x "$f" ]; then echo "FAIL $zip: ${f#"$tmp"/} is not executable"; broken=1; fi
    done < <(find "$tmp" -path '*/Contents/MacOS/*' -type f ! -name '._*' -print0)
    rm -rf "$tmp"
    if [ "$programs" -eq 0 ]; then echo "FAIL $zip: no program (Contents/MacOS/...) inside"; broken=1; fi
    if [ "$broken" -eq 0 ]; then echo "ok   $zip: $programs program(s) executable"; else bad=1; fi
  done
  return "$bad"
}

if [ "${1:-}" = "--verify" ]; then
  shift
  [ "$#" -gt 0 ] || { echo "usage: $0 --verify <zip>..."; exit 2; }
  verify "$@"
  exit $?
fi

[ "$#" -eq 2 ] || { echo "usage: $0 <plugin-build-dir> <out-dir> | --verify <zip>..."; exit 2; }
build="$1"; out="$2"
mkdir -p "$out"
made=()
stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT

# target dir name | bundle name | zip prefix
for spec in "Broken_artefacts|Broken|Broken" "BrokenFX_artefacts|Broken FX|BrokenFX"; do
  IFS='|' read -r dir name prefix <<<"$spec"
  src="$build/$dir/Release"
  for b in "VST3/$name.vst3" "AU/$name.component" "Standalone/$name.app"; do
    [ -d "$src/$b" ] || { echo "missing $src/$b"; exit 1; }
  done
  vst3_zip="$out/$prefix-macOS-VST3.zip"
  rest_zip="$out/$prefix-macOS-AU-Standalone.zip"
  for z in "$vst3_zip" "$rest_zip"; do
    [ ! -e "$z" ] || { echo "$z already exists: choose an empty out-dir"; exit 1; }
  done
  rm -rf "${stage:?}"/*
  ditto "$src/AU/$name.component" "$stage/AU/$name.component"
  ditto "$src/Standalone/$name.app" "$stage/Standalone/$name.app"
  ditto -c -k --keepParent "$src/VST3/$name.vst3" "$vst3_zip"
  ditto -c -k "$stage" "$rest_zip"
  made+=("$vst3_zip" "$rest_zip")
done

verify "${made[@]}"
echo "made ${#made[@]} zips in $out (unsigned unless the bundles were signed first)"
