#!/usr/bin/env bash
# Host-side unit test of src/xrGame/ik_object_shift.cpp. No engine, no box use, a few seconds.
#   bash ik_shift_unit.sh <path to the engine source tree (the folder holding src/)>
# Copies ik_object_shift.cpp and .h byte for byte into a new temp folder under this folder's runs/, compiles them
# (and sim_ik_guard.h when the tree has it) with g++ against shim/, runs the test. Exit: the test's (0 PASS, 1 FAIL = NaN, 2 bad test), 3 = could not build.
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="${1:?usage: ik_shift_unit.sh <engine tree>}"
B="$HERE/runs/$(date +%Y%m%d-%H%M%S)-$$"; mkdir -p "$B/xrGame" "$B/xrphysics" || exit 3
for f in ik_object_shift.cpp ik_object_shift.h; do
  cp -- "$SRC/src/xrGame/$f" "$B/xrGame/$f" || { echo "missing file $SRC/src/xrGame/$f"; exit 3; }
  echo "$f sha256 $(sha256sum < "$B/xrGame/$f" | cut -d' ' -f1)"
done
cp -- "$HERE/shim/stdafx.h" "$B/xrGame/stdafx.h" || exit 3
DEF=""
if [ -e "$SRC/src/xrGame/sim_ik_guard.h" ]; then
  cp -- "$SRC/src/xrGame/sim_ik_guard.h" "$B/xrGame/" || exit 3
  echo "sim_ik_guard.h sha256 $(sha256sum < "$B/xrGame/sim_ik_guard.h" | cut -d' ' -f1)"; DEF="-DHAVE_SIM_IK_GUARD"
  # the guard must also be USED by the callback, before its Calculate(): else the header alone would pass this test
  awk '/if \(sim_ik_ro\)/ {g = NR} /sim_ik_action\(true, saved/ {a = NR} /return; \/\/ a render-only frame/ {r = NR} /ik->Calculate\(\);/ {c = NR} END {exit !(g && a && r && c && g < a && a < r && r < c)}' "$SRC/src/xrGame/IKLimbsController.cpp" \
    || { echo "IK SHIFT UNIT: FAIL (sim_ik_guard.h exists but IKLimbsController.cpp does not test the render-only frame, ask the guard and return before Calculate())"; exit 1; }
else
  echo "sim_ik_guard.h: not in this tree"
fi
: > "$B/xrGame/pose_extrapolation.h"; : > "$B/xrphysics/mathutils.h"
cp -- "$HERE/ik_shift_unit.cpp" "$B/xrGame/" || exit 3
echo 'ShimDevice Device;' > "$B/xrGame/dev.cpp"; sed -i '1i #include "stdafx.h"' "$B/xrGame/dev.cpp"
( cd "$B/xrGame" && g++ -std=c++17 -O0 $DEF -o ../t ik_object_shift.cpp ik_shift_unit.cpp dev.cpp ) > "$B/build.log" 2>&1 \
  || { echo "BUILD FAILED, see $B/build.log"; tail -5 "$B/build.log"; exit 3; }
"$B/t"; rc=$?; echo "run folder $B"; exit $rc
