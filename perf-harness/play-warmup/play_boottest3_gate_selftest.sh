#!/usr/bin/env bash
# Stub test of the claim and title gate in play_boottest3.sh (the functions are cut out of the real script's bytes).
#   nice -n 19 bash tools/play_boottest3_gate_selftest.sh [<path to play_boottest3.sh>]
# No engine, no claim, no box use: fixtures in a new folder under tools/selftest-runs/ (kept; nothing is deleted).
set -u
S=${1:-"$(cd "$(dirname "$0")" && pwd)/play_boottest3.sh"}
[ -r "$S" ] || { echo "missing $S"; exit 2; }
D="$(cd "$(dirname "$0")" && pwd)/selftest-runs/gate-$(date +%Y%m%d-%H%M%S)-$$"; mkdir -p "$D" || exit 2
eval "$(sed -n '/^excl_clear() {$/,/^}$/p; /^title_clear() {$/,/^}$/p' "$S")"
declare -F excl_clear >/dev/null && declare -F title_clear >/dev/null || { echo "FAIL: the gate functions are not in $S"; exit 1; }
ok=0; n=0
chk() { n=$((n+1)); if [ "$2" = "$3" ]; then ok=$((ok+1)); echo "ok   $1 (rc $2)"; else echo "FAIL $1 (rc $2, want $3)"; fi; }
q() { QDIR="$D/$1"; mkdir -p "$QDIR"; }
q none;        excl_clear 2>/dev/null; chk no_claim_file_at_all $? 0
q shared;      echo "2026-11-29 07:00:00 ops 30 shared: something" > "$QDIR/QUIET-REQUIRED"; excl_clear 2>/dev/null; chk shared_claim_only $? 0
q excl1;       echo "2026-11-29 07:00:00 ops 30 EXCLUSIVE timing" > "$QDIR/QUIET-REQUIRED"; excl_clear 2>/dev/null; chk exclusive_in_slot_1 $? 1
q excl2;       echo "2026-11-29 07:00:00 ops 30 shared: x" > "$QDIR/QUIET-REQUIRED"; echo "2026-11-29 07:00:00 rootsim 30 EXCLUSIVE gpu" > "$QDIR/QUIET-REQUIRED-2"; excl_clear 2>/dev/null; chk exclusive_in_slot_2_only $? 1
q expired;     echo "2026-10-22 20:40:00 ops 30 EXCLUSIVE old" > "$QDIR/QUIET-REQUIRED-3.expired"; excl_clear 2>/dev/null; chk expired_suffix_is_not_a_slot $? 0
q folder;      mkdir "$QDIR/QUIET-REQUIRED"; excl_clear 2>/dev/null; chk slot_1_is_a_folder $? 2
q unreadable;  echo "2026-11-29 07:00:00 ops 30 EXCLUSIVE x" > "$QDIR/QUIET-REQUIRED"; chmod 000 "$QDIR/QUIET-REQUIRED"; excl_clear 2>/dev/null; chk slot_1_unreadable $? 2; chmod 644 "$QDIR/QUIET-REQUIRED"
q unreadable2; echo "2026-11-29 07:00:00 ops 30 shared: x" > "$QDIR/QUIET-REQUIRED"; echo x > "$QDIR/QUIET-REQUIRED-2"; chmod 000 "$QDIR/QUIET-REQUIRED-2"; excl_clear 2>/dev/null; chk slot_2_unreadable $? 2; chmod 644 "$QDIR/QUIET-REQUIRED-2"
q dangling;    ln -s "$D/no_such_target" "$QDIR/QUIET-REQUIRED"; excl_clear 2>/dev/null; chk slot_1_dangling_link $? 2
for r in 0 1 2 124; do mkdir -p "$D/bin/c$r"; printf '#!/bin/sh\nexit %s\n' $r > "$D/bin/c$r/protected-title-check.sh"; chmod +x "$D/bin/c$r/protected-title-check.sh"; done
T="$D/bin/c1";  title_clear 2>/dev/null; chk title_checker_says_none $? 0
T="$D/bin/c0";  title_clear 2>/dev/null; chk title_checker_says_playing $? 1
T="$D/bin/c2";  title_clear 2>/dev/null; chk title_checker_fails $? 2
T="$D/bin/c124"; title_clear 2>/dev/null; chk title_checker_times_out $? 2
T="$D/bin/nope"; title_clear 2>/dev/null; chk title_checker_missing $? 2
echo "GATE SELFTEST: $ok of $n $([ $ok = $n ] && echo PASS || echo FAIL)   (fixtures: $D)"; [ $ok = $n ]
