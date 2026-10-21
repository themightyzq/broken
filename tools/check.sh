#!/bin/bash
# Entry point at this folder's root (the JUCE root's tools/check.sh and zq-commit-gate call it); the check itself lives with the code.
exec "$(dirname "$0")/../plugin/tools/check.sh" "$@"
