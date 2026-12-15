#!/bin/bash
# Version gate (fast tier): the version in plugin/CMakeLists.txt (what hosts and the About box
# show) must also head an entry in CHANGELOG.md ("## <date> - v<x.y.z>: <title>") and be
# mentioned in README.md. A release that bumps one and forgets the others fails here.
# Usage: plugin/tools/version_gate.sh [project-root]   (default: this script's project,
# Project_TurboSynth). Exit 0 = they agree.
set -u
root="${1:-$(cd "$(dirname "$0")/../.." && pwd)}"
fail=0
bad() { echo "version gate: $1"; fail=1; }

v=$(sed -n 's/^project(Broken VERSION \([0-9][0-9.]*\) .*/\1/p' "$root/plugin/CMakeLists.txt")
[ -n "$v" ] || { echo "version gate: no project(Broken VERSION x.y.z ...) in plugin/CMakeLists.txt"; exit 1; }

# Whole version only: 0.39.0 must not be satisfied by 0.39.01, 10.39.0 or 0.39.0.1.
ve=$(printf '%s' "$v" | sed 's/\./\\./g')
grep -qE "^## .* - v$ve:" "$root/CHANGELOG.md" 2>/dev/null || bad "CHANGELOG.md has no \"## <date> - v$v: ...\" heading"
grep -qE "(^|[^0-9.])$ve([^0-9.]|\.([^0-9]|$)|$)" "$root/README.md" 2>/dev/null || bad "README.md never mentions $v"

if [ "$fail" -ne 0 ]; then exit 1; fi
echo "version gate: $v agrees in plugin/CMakeLists.txt, CHANGELOG.md and README.md"
