#!/bin/sh
# Host tests for the Time Trial ghosts and records. Run from Windows with MSYS2 (Git Bash does not build these):
#   C:\msys64\usr\bin\bash.exe -lc "tools/tests/run_tt_tests.sh"
# Optional: MKW_STAFF_DIR=<folder holding Race/TimeAttack> (data/extracted) also checks the 64 disc staff ghosts.
set -e
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${TMPDIR:-/tmp}/mkw-tt-tests"
mkdir -p "$OUT"
g++ -std=gnu++23 -O1 -Wall -Wextra -Wno-psabi -I"$ROOT/include" \
    "$ROOT/tools/tests/time_trial.cpp" "$ROOT/src/time_trial_ghost.cpp" "$ROOT/src/ghost_file.cpp" \
    "$ROOT/src/save_store.cpp" "$ROOT/src/license_mii.cpp" \
    -o "$OUT/time_trial_test"
"$OUT/time_trial_test"
