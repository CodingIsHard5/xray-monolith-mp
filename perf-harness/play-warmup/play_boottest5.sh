#!/usr/bin/env bash
# play_boottest5: one headless (Xvfb :141) boot of the CANDIDATE play launcher play/caden_simtick_play.candidate.sh
# (SimTick20.exe = perf/tick-4d 9ade54dfd: Warm18 + stage 4d-1/4d-2 + the leg-IK fix e569e6379 + inert test witnesses),
# Overseer GO 2026-12-01. Wine, warm-up on, tick 30. Correctness only, no timing verdict: SHARED claim.
# Copy of play_boottest4.sh (PASS 2026-11-28) with these changes only:
#   - the launcher runs as SIMTICK_PACK=cand: its own data folder run/appdata_cand, prefix run/prefix_cand (copied from
#     run/prefix by the launcher) and path file run/fsgame_cand.ltx. Caden's play data (run/appdata_play), his play
#     prefix (run/prefix_play) and run/fsgame_play.ltx are never used, and this test stops engines only in prefix_cand;
#   - B5 also checks the exe name and that no det witness line was printed; B6 also covers Caden's pack; B7 is about
#     the candidate folders. Free disk must be at least 48 G (the prefix copy is 1.3 G; the floor is 45 G).
# Usage: tools/play_boottest5.sh [--preflight-only]   (no queueing, no retry inside this script)
# PASS, stated before the run, when all hold:
#  B1 the launcher starts and the engine log IN run/appdata_cand/logs shows a [SIMTICK] line with ticks >= 100 within 300 s
#  B2 no "FATAL ERROR" in that log
#  B3 after the stop: the play lock is gone; run/gamedata/configs/axr_options.ltx and run/fsgame.ltx are byte-identical
#  B4 nothing under ~/Games changed (as play_boottest4)
#  B5 the warm-up ran with the 30 Hz tick on (exactly one '[alife_warmup] full pass: N of M' with N = M, no 'hold cap
#     hit'); the launcher output names SimTick20.exe; the log has no 'det_synth:', 'NANWIT on' or 'R1 on' line
#  B6 not written: run/appdata and Caden's run/appdata_play (every file, sha256 + mtime, none newer than the start),
#     nothing under run/prefix_play newer than the start, run/fsgame_play.ltx byte-identical
#  B7 run/appdata_cand exists with savedgames/bench1.scop, logs/xray_<user>.log and user_play.ltx; run/fsgame_cand.ltx
#     differs from run/fsgame.ltx in exactly the $app_data_root$ line
# Not covered: the vanishing-body fix itself (its witness is det-only; the evidence is Route T and NaN 0 in every lever
# boot since the fix); how the between-tick drawing looks (Caden's eyes); Proton (this pack runs on wine, as the live one).
# Prediction (before the run, 2026-12-01): PASS 85 %. Most likely failure: B1 or B5 on the first start of a fresh prefix copy.
set -u
P="$(cd "$(dirname "$0")/.." && pwd)" || exit 2
RUN="$P/run"; T="$HOME/.claude/overseer/tools"; W=engineperf; G="$HOME/Games/STALKER"; D=:141
O="$P/out/play_boottest5.txt"; S="$P/out/play_boottest5_state"; LA="$P/play/caden_simtick_play.candidate.sh"
APP="$RUN/appdata_cand"; LOCK="$RUN/.caden-play.lock"; PFP="$RUN/prefix_cand"; ME=$(id -un)
CAPP="$RUN/appdata_play"; CPFX="$RUN/prefix_play"
BOXLIB="$P/wt-render-split/perf-harness/common/box_preflight.sh"
BOXLIB_SHA=f8026040f2f9b3f6cd5c7c33b11062f7efc1ed726af03651ce16bbb0fccd53ef
LA_SHA=c552c632dadb7df2a787eae152aa367e221e79fa6531f0a7260515c541965ea9
PRE=0; [ "${1:-}" = --preflight-only ] && PRE=1
no() { echo "REFUSED: $*"; exit 2; }
case "$ME" in ''|*[!A-Za-z0-9_.-]*) no "user name '$ME'" ;; esac
[ "$(sha256sum < "$BOXLIB" 2>/dev/null | cut -d' ' -f1)" = "$BOXLIB_SHA" ] || no "$BOXLIB is not the pinned file"
[ "$(sha256sum < "$LA" 2>/dev/null | cut -d' ' -f1)" = "$LA_SHA" ] || no "$LA is not the pinned launcher"
unset BOX_PREFLIGHT_MARKER BOX_PREFLIGHT_VERSION
. "$BOXLIB" || no "sourcing $BOXLIB failed"
[ "${BOX_PREFLIGHT_MARKER:-}" = engineperf-box-preflight-v2 ] || no "the shared file did not set its v2 marker"
for _f in box_preflight_all box_fresh box_ok_title box_ok_roblox box_ok_display_free box_kill_own box_is_own box_ok_claims box_engines_in_prefix; do declare -F "$_f" >/dev/null || no "the shared file lacks $_f"; done
declare -p BOX_QR_UNSET >/dev/null 2>&1 || no "the shared file lacks BOX_QR_UNSET"
[ -n "$BOX_OVERRIDES" ] && no "box_preflight inputs overridden ($BOX_OVERRIDES)"
box_preflight_all shared "$D" "$W" "" >/dev/null; _r=$?   # in this shell, so a title sighting is kept
[ $_r = 0 ] || { printf '%s\n' "$BOX_OUT" | sed 's/^/REFUSED: /'; exit 3; }
box_ok_display_free "$D" || { echo "REFUSED: $BOX_WHY"; exit 3; }
for f in "$RUN/private_copies_manifest.tsv" "$RUN/fsgame.ltx" "$RUN/gamedata/configs/axr_options.ltx" "$RUN/appdata/savedgames/bench1.scop" "$RUN/appdata/user.ltx" "$RUN/bin/SimTick20.exe" "$RUN/fsgame_play.ltx"; do
  [ -s "$f" ] || no "missing $f"; done
[ -d "$G" ] || no "missing $G"
[ -e "$PFP" ] && no "$PFP already exists: the candidate must start from a fresh copy"
[ -e "$APP" ] && no "$APP already exists: the candidate must start fresh"
[ -e "$RUN/fsgame_cand.ltx" ] && no "run/fsgame_cand.ltx already exists"
[ -d "$CAPP" ] && [ -d "$CPFX" ] || no "Caden's play folders are missing: nothing to compare B6 against"
[ "$(df -BG --output=avail / | tail -1 | tr -dc 0-9)" -ge 48 ] || no "free disk under 48 G"
[ -e "$O" ] && no "$O exists, not overwriting"
[ -e "$S" ] && no "$S exists, not overwriting"
[ "$PRE" = 1 ] && { echo "play_boottest5 preflight ok"; exit 0; }
mkdir "$S" || no "cannot make $S"
TOKEN="pb5-$$-$(date +%s)"; CLAIMED=0; XV=""; LP=""; STOPPED=""; LEFT=0; DONE=0
release_own() {
  local id; [ "$CLAIMED" = 1 ] || return 0
  id=$(sed -n 's/^claim-id: \([A-Za-z0-9._-][A-Za-z0-9._-]*\)$/\1/p' "$S/claim.txt" 2>/dev/null | tail -1)
  if [ -n "$id" ]; then env "${BOX_QR_UNSET[@]}" "$T/quiet-required.sh" release "$W" "$id" >/dev/null 2>&1 </dev/null; echo "released claim $id (rc $?)"
  else echo "claim NOT released (no claim-id read): it expires by itself"; fi; }
own_play_stop() {   # stop the engine ONLY if the play lock holds our launcher's pid and that launcher is our live child
  local lp
  [ -n "$LP" ] || return 0
  kill -0 "$LP" 2>/dev/null || return 0                      # the launcher ended: its own exit step stopped its engine
  lp=$(cat "$LOCK" 2>/dev/null)
  if [ "$lp" != "$LP" ] || [ "$(ps -o ppid= -p "$LP" 2>/dev/null | tr -d ' ')" != "$$" ]; then
    echo "ENGINE NOT STOPPED: the play lock holds '$lp', not this test's launcher $LP (or it is not our child)"; LEFT=1; return 1; fi
  WINEPREFIX="$PFP" timeout 30 wineserver -k >/dev/null 2>&1 </dev/null
  local t0; t0=$(date +%s)
  while kill -0 "$LP" 2>/dev/null; do [ $(( $(date +%s) - t0 )) -ge 45 ] && { echo "launcher $LP still alive 45 s after the stop"; LEFT=1; return 1; }; sleep 1; done
  return 0; }
cleanup() {
  [ "$DONE" = 1 ] && return 0; DONE=1; trap '' TERM HUP INT
  own_play_stop
  box_kill_own "$XV" Xvfb $$ || [ -z "$XV" ] || echo "Xvfb: $BOX_WHY"
  box_engines_in_prefix "$PFP" || { echo "ENGINE CHECK before the release: $BOX_WHY"; LEFT=1; }   # fourth review S4-4 (reads only)
  if [ "$LEFT" = 1 ]; then echo "claim NOT released: an engine of this test may still run; it expires by itself"; else release_own; fi; }
trap cleanup EXIT; trap 'STOPPED="signal"; exit 143' TERM HUP INT
exec > "$O" 2>&1
CLAIMED=1
env "${BOX_QR_UNSET[@]}" "$T/quiet-required.sh" claim "$W" 25 "shared: headless Xvfb boot test of the CANDIDATE play launcher (SimTick20, own pack folders) $TOKEN" > "$S/claim.txt" 2>&1 </dev/null \
  || { echo "RESULT: NO VERDICT (no slot: $(tail -1 "$S/claim.txt"))"; CLAIMED=0; exit 3; }
echo "$(date '+%F %T') shared claim taken ($TOKEN)"
box_ok_claims "$W" "$TOKEN" || { echo "RESULT: NO VERDICT (another $W claim is live beside ours: $BOX_WHY)"; exit 3; }   # S4-3
snap() { { cut -f2 "$RUN/private_copies_manifest.tsv" | grep '^/'; find "$G" \( -name 'axr_options*.ltx' -o -name 'user.ltx' -o -name '*.scop' -o -name '*.scoc' \) -type f; } | sort -u | while IFS= read -r f; do
           if [ -f "$f" ]; then printf '%s\t%s\t%s\n' "$(sha256sum < "$f" | cut -c1-64)" "$(stat -c %Y "$f")" "$f"; else printf 'ABSENT\t-\t%s\n' "$f"; fi; done > "$1"; }
asnap() { find "$RUN/appdata" "$CAPP" -type f -print0 | sort -z | while IFS= read -r -d '' f; do printf '%s\t%s\t%s\n' "$(sha256sum < "$f" | cut -c1-64)" "$(stat -c %Y "$f")" "$f"; done > "$1"; }
snap "$S/games_before.tsv"; asnap "$S/appdata_before.tsv"
echo "watched: $(wc -l < "$S/games_before.tsv") files under ~/Games, $(wc -l < "$S/appdata_before.tsv") files under run/appdata and run/appdata_play"
[ -s "$S/appdata_before.tsv" ] || { echo "RESULT: NO VERDICT (the run/appdata list is empty)"; exit 2; }
sha256sum "$RUN/gamedata/configs/axr_options.ltx" "$RUN/fsgame.ltx" > "$S/own_before.txt"; sha256sum "$RUN/fsgame_play.ltx" > "$S/fsplay_before.txt"
touch "$S/marker"; sleep 1
box_ok_display_free "$D" || { echo "RESULT: NO VERDICT (refused: $BOX_WHY)"; exit 3; }   # S4-3: again, right before the start
Xvfb $D -screen 0 1280x720x24 -nolisten tcp >/dev/null 2>&1 & XV=$!
_t0=$(date +%s); until [ -e "/tmp/.X11-unix/X${D#:}" ]; do [ $(( $(date +%s) - _t0 )) -ge 10 ] && { echo "RESULT: NO VERDICT (Xvfb did not start on $D)"; exit 2; }; sleep 0.5; done
sleep 1; box_is_own "$XV" Xvfb $$ || { echo "RESULT: NO VERDICT (the server on $D is not this test's Xvfb: $BOX_WHY)"; XV=""; exit 3; }
echo "own display $D"
# the last check before the launcher (which writes under run/): title, Sober, engine of the run tree, play lock last
box_fresh || { echo "RESULT: NO VERDICT (refused just before the start: $BOX_WHY)"; exit 3; }
L="$APP/logs/xray_$ME.log"
DISPLAY=$D ALSOFT_DRIVERS=null SDL_AUDIODRIVER=dummy SIMTICK_SELFTEST=1 SIMTICK_PACK=cand SIMTICK_RES=1280x720 setsid "$LA" > "$S/launcher.log" 2>&1 </dev/null & LP=$!
b1=FAIL; t0=$(date +%s)
while [ $(( $(date +%s) - t0 )) -lt 300 ]; do sleep 3
  box_ok_title  || { STOPPED="protected title: $BOX_WHY"; break; }
  box_ok_roblox || { STOPPED="Roblox: $BOX_WHY"; break; }
  kill -0 "$XV" 2>/dev/null || { echo "the display server went away: not a launcher result"; b1="NO VERDICT"; break; }
  w=$(DISPLAY=$D xdotool search --name simtickplay 2>/dev/null | head -1); [ -n "$w" ] && DISPLAY=$D xdotool windowactivate --sync "$w" key space 2>/dev/null
  kill -0 "$LP" 2>/dev/null || { echo "launcher ended early: $(tail -2 "$S/launcher.log" | tr '\n' '|')"; break; }
  if [ -e "$L" ] && grep -a '\[SIMTICK\]' "$L" | tr -d '\r' | awk '{for(i=1;i<NF;i++) if($i=="ticks" && $(i+1)>=100) f=1} END{exit !f}'; then b1=PASS; break; fi
done
if [ -z "$STOPPED" ] && [ "$b1" = PASS ]; then t0=$(date +%s); while [ $(( $(date +%s) - t0 )) -lt 20 ]; do sleep 2; box_ok_title && box_ok_roblox || { STOPPED="during the play time: $BOX_WHY"; break; }; done; fi
own_play_stop
[ -n "$STOPPED" ] && { echo "RESULT: NO VERDICT (stopped: $STOPPED)"; exit 3; }
[ "$LEFT" = 1 ] && { echo "RESULT: NO VERDICT (the engine could not be stopped safely; see above)"; exit 3; }
echo "B1 engine in game with the tick on, log in appdata_cand: $b1 ($(grep -a '\[SIMTICK\]' "$L" 2>/dev/null | tail -1 | tr -d '\r'))"
cp -- "$L" "$S/xray.log" 2>/dev/null
b2=PASS; grep -a -q 'FATAL ERROR' "$S/xray.log" 2>/dev/null && b2=FAIL; [ -s "$S/xray.log" ] || b2="NO VERDICT (no log)"
echo "B2 no fatal error in the log: $b2"
b3=PASS; [ -e "$LOCK" ] && { b3=FAIL; echo "  lock still there"; }
sha256sum -c "$S/own_before.txt" > "$S/own_after.txt" 2>&1 || { b3=FAIL; grep -v ': OK$' "$S/own_after.txt" | sed 's/^/  /'; }
echo "B3 lock gone, benchmark MCM options and fsgame.ltx unchanged: $b3"
snap "$S/games_after.tsv"; newer=$(find "$G" -newer "$S/marker" 2>/dev/null | head -5)
b4=PASS; cmp -s "$S/games_before.tsv" "$S/games_after.tsv" || { b4=FAIL; diff "$S/games_before.tsv" "$S/games_after.tsv" | head -5 | sed 's/^/  /'; }
[ -n "$newer" ] && { b4=FAIL; echo "  newer than the start: $newer"; }
echo "B4 nothing under ~/Games changed ($(wc -l < "$S/games_after.tsv") files; none newer than the start): $b4"
wl=$(grep -a "\[alife_warmup\] full pass:" "$S/xray.log" 2>/dev/null | tr -d '\r'); nfull=$(printf "%s" "$wl" | grep -c .)
b5=FAIL; if [ "$nfull" = 1 ] && printf "%s" "$wl" | awk '{for(i=1;i<NF;i++) if($i=="of"){n=$(i-1); sub(":","",n); m=$(i+1)}} END{exit !(n!="" && n==m)}' \
   && ! grep -a -q "hold cap hit" "$S/xray.log" && grep -q "Game: SimTick20.exe" "$S/launcher.log" \
   && ! grep -a -q -E 'det_synth:|NANWIT on|R1 on' "$S/xray.log"; then b5=PASS; fi
echo "B5 warm-up pass ran with the tick on, exe SimTick20, no det witness line: $b5 (lines: $nfull; $wl; cap hit: $(grep -a -c "hold cap hit" "$S/xray.log" 2>/dev/null))"
asnap "$S/appdata_after.tsv"; anewer=$(find "$RUN/appdata" "$CAPP" "$CPFX" -newer "$S/marker" 2>/dev/null | head -5)
b6=PASS; cmp -s "$S/appdata_before.tsv" "$S/appdata_after.tsv" || { b6=FAIL; diff "$S/appdata_before.tsv" "$S/appdata_after.tsv" | head -6 | sed 's/^/  /'; }
[ -n "$anewer" ] && { b6=FAIL; echo "  under run/appdata, appdata_play or prefix_play, newer than the start: $anewer"; }
sha256sum -c "$S/fsplay_before.txt" >/dev/null 2>&1 || { b6=FAIL; echo "  run/fsgame_play.ltx changed"; }
echo "B6 run/appdata and Caden's pack (appdata_play, prefix_play, fsgame_play.ltx) not written ($(wc -l < "$S/appdata_after.tsv") files by sha256 and mtime; none newer): $b6"
b7=PASS
for f in "$APP/savedgames/bench1.scop" "$APP/logs/xray_$ME.log" "$APP/user_play.ltx" "$RUN/fsgame_cand.ltx"; do [ -s "$f" ] || { b7=FAIL; echo "  missing $f"; }; done
[ "$(diff "$RUN/fsgame.ltx" "$RUN/fsgame_cand.ltx" 2>/dev/null | grep -c '^[<>]')" = 2 ] && diff "$RUN/fsgame.ltx" "$RUN/fsgame_cand.ltx" | grep -q '^> \$app_data_root\$.*appdata_cand' || { b7=FAIL; echo "  fsgame_cand.ltx is not fsgame.ltx with the one data-folder line changed"; }
echo "B7 the candidate data folder and its path file are in place: $b7"
echo "launcher output: $(tr '\n' '|' < "$S/launcher.log" | cut -c1-300)"
echo "sim_tick in the candidate settings after the run: $(grep -a "^sim_tick " "$APP/user_play.ltx" 2>/dev/null | tr -d '\r'); sim_4d_mask: $(grep -a "^sim_4d_mask " "$APP/user_play.ltx" 2>/dev/null | tr -d '\r')"
if [ "$b1$b2$b3$b4$b5$b6$b7" = PASSPASSPASSPASSPASSPASSPASS ]; then echo "RESULT: PASS"; else echo "RESULT: FAIL"; fi
echo "$(date '+%F %T') end"
