#!/bin/bash
# Git-root entry point for the zq-commit-gate plugin; the check itself lives with the code.
exec "$(dirname "$0")/../plugin/tools/check.sh" "$@"
