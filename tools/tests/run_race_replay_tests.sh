#!/bin/sh
# Host tests for the Time Trial replays and race-HUD rules (MSYS2 g++).
# Windows: C:\msys64\usr\bin\bash.exe -lc "sh tools/tests/run_race_replay_tests.sh"
# OUT (optional): folder for the test binaries, default build/host-tests.
set -e
ROOT=$(cd "$(dirname "$0")/../.." && pwd)
OUT=${OUT:-$ROOT/build/host-tests}
mkdir -p "$OUT"
CXX=${CXX:-g++}
FLAGS="-std=c++20 -O1 -Wall -Wextra -Werror -ffp-contract=off -I$ROOT/include"
$CXX $FLAGS "$ROOT/tools/tests/race_replay.cpp" "$ROOT/src/race_replay.cpp" -o "$OUT/race_replay"
"$OUT/race_replay"
