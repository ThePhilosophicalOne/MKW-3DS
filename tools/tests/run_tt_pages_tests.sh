#!/bin/sh
# Host tests for the Release 2 Time Trial pages. Run from Windows with MSYS2 (Git Bash does not build these):
#   C:\msys64\usr\bin\bash.exe -lc "tools/tests/run_tt_pages_tests.sh"
set -e
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
OUT="${TMPDIR:-/tmp}/mkw-tt-pages-tests"
mkdir -p "$OUT"
g++ -std=gnu++23 -O1 -Wall -Wno-psabi -I"$ROOT/include" \
    "$ROOT/tools/tests/tt_pages.cpp" "$ROOT/src/race_results.cpp" "$ROOT/src/race_flow_draw.cpp" "$ROOT/src/race_flow_pose.cpp" \
    "$ROOT/src/menu_state.cpp" "$ROOT/src/menu_ui.cpp" "$ROOT/src/menu_focus.cpp" "$ROOT/src/menu_transition.cpp" \
    "$ROOT/src/menu_index.cpp" "$ROOT/src/menu_text_motion.cpp" "$ROOT/src/unlocks.cpp" \
    -o "$OUT/tt_pages"
"$OUT/tt_pages"
