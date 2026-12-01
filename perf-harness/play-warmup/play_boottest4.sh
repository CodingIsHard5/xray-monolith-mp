#!/usr/bin/env bash
# play_boottest4: one headless (Xvfb) boot of the CANDIDATE play launcher play/caden_simtick_play.candidate.sh with
# SimTick20.exe (perf/tick-4d 9ade54dfd: Warm18 + stage 4d-1/4d-2 + the leg-IK fix e569e6379), Overseer GO 2026-12-01.
# Copy of play_boottest3.sh (PASS 2026-11-27 on Warm18) with: the candidate launcher run as SIMTICK_PACK=cand (its own
# data folder run/appdata_cand, prefix run/prefix_cand, fsgame_cand.ltx), so Caden's play data and prefix are not used;
# a new check B6 that they are untouched; B5 names SimTick20. SHARED claim, :141, output out/play_boottest4.txt.
# PASS, stated before the run, when all hold:
#  B1 the launcher starts and the engine log (written after the start) shows a [SIMTICK] line with ticks >= 100 within 300 s
#  B2 no "FATAL ERROR" in that log
#  B3 after the stop: the lock is gone; the benchmark MCM options, the four kept bench saves and run/appdata/user.ltx are
#     byte-identical to before
#  B4 nothing under ~/Games changed (sha256 + mtime of the watched files; no file under ~/Games/STALKER newer than the start)
#  B5 the warm-up ran with the 30 Hz tick on (exactly one '[alife_warmup] full pass: N of M' with N = M, no 'hold cap
#     hit'), the launcher output names SimTick20.exe, and the log has no det witness line ('det_synth:', 'NANWIT on',
#     'R1 on'): the test-only code stayed inert
#  B6 Caden's own pack is untouched: every file under run/appdata_play has the same sha256 and mtime as before, no file
#     under run/prefix_play is newer than the start, and run/fsgame_play.ltx is byte-identical
# Not covered: the vanishing-body fix itself (its witness is det-only; Route T and the NaN-0 lever runs are the evidence),
# how the between-tick drawing looks (Caden's eyes), Proton (this pack runs on wine, as the live one does).
# Predictions (before the run): PASS 85 %. Most likely failure: B1 or B5 from first-start costs of the new prefix copy
# (shader cache copied from run/appdata as in the first play start).
# Missing inputs fail by name. No retry without the Overseer's word.
set -u
cd "$(dirname "$0")/.."; T="$HOME/.claude/overseer/tools"; W=engineperf; O=out/play_boottest4.txt; RUN="$PWD/run"; G="$HOME/Games/STALKER"
[ -e "$O" ] && { echo "$O exists, not overwriting"; exit 2; }
[ -s run/private_copies_manifest.tsv ] || { echo "missing run/private_copies_manifest.tsv"; exit 2; }
[ -d "$G" ] || { echo "missing $G"; exit 2; }
S=out/play_boottest4_state; mkdir "$S" || exit 2
"$T/quiet-required.sh" check 2>/dev/null | awk -v w=$W '$1=="HELD:" && $4==w{f=1} END{exit !f}' || "$T/quiet-required.sh" want $W >/dev/null 2>&1
# 2026-11-29 (ops sweep quiet-direct-readers-20261129, Overseer order): the gate below was FAIL-OPEN. `! grep -q` read
# rc 2 (unreadable file) as clear, only slot 1 was read, and `! checker` read any checker failure as "no title".
# Now: excl_clear 0 = no EXCLUSIVE in any slot file | 1 = one names EXCLUSIVE | 2 = cannot tell (logged). A missing
# slot file is no claim (the claim tool deletes it on release). title_clear 0 only on the checker's exit 1.
# Anything but 0 keeps waiting. Stub test: tools/play_boottest3_gate_selftest.sh.
: "${QDIR:=$HOME/.claude/overseer}"
excl_clear() {
  local f r e
  for f in "$QDIR/QUIET-REQUIRED" "$QDIR"/QUIET-REQUIRED-[0-9]*; do
    case "${f##*/}" in QUIET-REQUIRED) ;; *) case "${f##*/QUIET-REQUIRED-}" in ''|*[!0-9]*) continue ;; esac ;; esac
    { [ -e "$f" ] || [ -L "$f" ]; } || continue
    { [ -f "$f" ] && [ -r "$f" ]; } || { echo "gate: $f is not a readable file: cannot tell" >&2; return 2; }
    e=$(command grep -q EXCLUSIVE -- "$f" 2>&1); r=$?
    case $r in 0) return 1 ;; 1) ;; *) echo "gate: grep rc $r on $f: $e: cannot tell" >&2; return 2 ;; esac
  done
  return 0
}
title_clear() {
  local r; "$T/protected-title-check.sh" >/dev/null 2>&1; r=$?
  case $r in 1) return 0 ;; 0) return 1 ;; *) echo "gate: title checker exit $r: cannot tell" >&2; return 2 ;; esac
}
until excl_clear && title_clear && ! pgrep -x sober >/dev/null && \
      "$T/quiet-required.sh" claim $W 25 "shared: headless Xvfb boot test of the CANDIDATE play launcher (SimTick20, own data folder)" 2>&1 | grep -q '^claimed'; do sleep 60; done
"$T/quiet-required.sh" withdraw $W >/dev/null 2>&1
XV=""; trap '[ -n "$XV" ] && kill "$XV" 2>/dev/null; WINEPREFIX="'"$RUN"'/prefix_cand" wineserver -k >/dev/null 2>&1; "$T/quiet-required.sh" withdraw $W >/dev/null 2>&1; "$T/quiet-required.sh" release $W >/dev/null 2>&1' EXIT
exec > "$O" 2>&1
echo "$(date '+%F %T') slice granted (shared; no EXCLUSIVE in QUIET-REQUIRED at the claim)"
echo "tick setting: the pack default (SIMTICK_HZ unset in this test -> launcher HZ 30)"
snap() { { cut -f2 run/private_copies_manifest.tsv | grep '^/'; find "$G" \( -name 'axr_options*.ltx' -o -name 'user.ltx' -o -name '*.scop' -o -name '*.scoc' \) -type f; } | sort -u | while IFS= read -r f; do
           if [ -f "$f" ]; then printf '%s\t%s\t%s\n' "$(sha256sum < "$f" | cut -c1-64)" "$(stat -c %Y "$f")" "$f"; else printf 'ABSENT\t-\t%s\n' "$f"; fi; done > "$1"; }
snap "$S/games_before.tsv"; echo "watched files under ~/Games: $(wc -l < "$S/games_before.tsv") ($(grep -c '^ABSENT' "$S/games_before.tsv") absent)"
sha256sum run/gamedata/configs/axr_options.ltx run/appdata/savedgames/bench1.scop run/appdata/savedgames/bench1.scoc run/appdata/savedgames/cordon1.scop run/appdata/savedgames/cordon1.scoc run/appdata/user.ltx > "$S/own_before.txt" || { echo "RESULT: NO VERDICT (an own file is missing)"; exit 2; }
[ "$(df -BG --output=avail / | tail -1 | tr -dc 0-9)" -ge 48 ] || { echo "RESULT: NO VERDICT (free disk under 48 G: the prefix copy needs 1.3 G above the 45 G floor)"; exit 2; }
for p in run/appdata_cand run/prefix_cand run/fsgame_cand.ltx; do [ -e "$p" ] && { echo "RESULT: NO VERDICT ($p exists: the candidate must start fresh)"; exit 2; }; done
( cd run/appdata_play && find . -type f -print0 | sort -z | xargs -0 -r stat -c '%Y %n' ) > "$S/play_mtimes_before.txt"
( cd run/appdata_play && find . -type f -print0 | sort -z | xargs -0 -r sha256sum ) > "$S/play_sha_before.txt"
sha256sum run/fsgame_play.ltx > "$S/fsplay_before.txt"
touch "$S/marker"; sleep 1
# its OWN display: a number no other project's tools use, free right now (test 1 took :78, which GammaVR's runs use)
D=""; for n in 141; do [ -e /tmp/.X11-unix/X$n ] || [ -e /tmp/.X$n-lock ] || { D=:$n; break; }; done
[ -n "$D" ] || { echo "RESULT: NO VERDICT (display :141 is already in use: refused)"; exit 2; }
Xvfb $D -screen 0 1280x720x24 -nolisten tcp >/dev/null 2>&1 & XV=$!; sleep 2
kill -0 $XV 2>/dev/null || { echo "RESULT: NO VERDICT (Xvfb did not start on $D)"; exit 2; }; echo "own display $D"
L=run/appdata_cand/logs/xray_$(whoami).log
DISPLAY=$D ALSOFT_DRIVERS=null SDL_AUDIODRIVER=dummy SIMTICK_SELFTEST=1 SIMTICK_PACK=cand SIMTICK_RES=1280x720 setsid play/caden_simtick_play.candidate.sh > "$S/launcher.log" 2>&1 & LP=$!
b1=FAIL; for i in $(seq 100); do sleep 3
  kill -0 $XV 2>/dev/null || { echo "the display server went away: not a launcher result"; b1="NO VERDICT"; break; }
  w=$(DISPLAY=$D xdotool search --name simtickplay 2>/dev/null | head -1); [ -n "$w" ] && DISPLAY=$D xdotool windowactivate --sync "$w" key space 2>/dev/null   # past a "press any key" screen, as the bench does
  kill -0 $LP 2>/dev/null || { echo "launcher ended early: $(tail -2 "$S/launcher.log")"; break; }
  if [ "$L" -nt "$S/marker" ] && grep -a '\[SIMTICK\]' "$L" | tr -d '\r' | awk '{for(i=1;i<NF;i++) if($i=="ticks" && $(i+1)>=100) f=1} END{exit !f}'; then b1=PASS; break; fi; done
echo "B1 engine in game with the tick on: $b1 ($(grep -a '\[SIMTICK\]' "$L" 2>/dev/null | tail -1 | tr -d '\r'))"
[ $b1 = PASS ] && sleep 20      # a little play time with input on
cp "$L" "$S/xray.log" 2>/dev/null
WINEPREFIX="$RUN/prefix_cand" wineserver -k >/dev/null 2>&1
for i in $(seq 30); do kill -0 $LP 2>/dev/null || break; sleep 1; done; kill -0 $LP 2>/dev/null && { echo "launcher still alive after the stop"; kill -TERM -- -$LP 2>/dev/null; sleep 3; }
b2=PASS; grep -a -q 'FATAL ERROR' "$S/xray.log" 2>/dev/null && b2=FAIL; [ -s "$S/xray.log" ] || b2="NO VERDICT (no log)"
echo "B2 no fatal error in the log: $b2"
b3=PASS; [ -e run/.caden-play.lock ] && { b3=FAIL; echo "  lock still there"; }
sha256sum -c "$S/own_before.txt" > "$S/own_after.txt" 2>&1 || { b3=FAIL; grep -v ': OK$' "$S/own_after.txt" | sed 's/^/  /'; }
echo "B3 lock gone, benchmark options, saves and settings unchanged: $b3"
snap "$S/games_after.tsv"; newer=$(find "$G" -newer "$S/marker" 2>/dev/null | head -5)
b4=PASS; cmp -s "$S/games_before.tsv" "$S/games_after.tsv" || { b4=FAIL; diff "$S/games_before.tsv" "$S/games_after.tsv" | head -5 | sed 's/^/  /'; }
[ -n "$newer" ] && { b4=FAIL; echo "  newer than the start: $newer"; }
echo "B4 nothing under ~/Games changed ($(wc -l < "$S/games_after.tsv") files by sha256 and mtime; none newer than the start): $b4"
wl=$(grep -a "\[alife_warmup\] full pass:" "$S/xray.log" 2>/dev/null | tr -d '\r'); nfull=$(printf "%s" "$wl" | grep -c .)
b5=FAIL; if [ "$nfull" = 1 ] && printf "%s" "$wl" | awk '{for(i=1;i<NF;i++) if($i=="of"){n=$(i-1); sub(":","",n); m=$(i+1)}} END{exit !(n!="" && n==m)}' \
   && ! grep -a -q "hold cap hit" "$S/xray.log" && grep -q "Game: SimTick20.exe" "$S/launcher.log" \
   && ! grep -a -q -E 'det_synth:|NANWIT on|R1 on' "$S/xray.log"; then b5=PASS; fi
echo "B5 warm-up pass ran with the tick on, exe SimTick20, no det witness line: $b5 (lines: $nfull; $wl; cap hit: $(grep -a -c "hold cap hit" "$S/xray.log" 2>/dev/null))"
echo "launcher output: $(tr '\n' '|' < "$S/launcher.log" | cut -c1-300)"
b6=PASS
( cd run/appdata_play && find . -type f -print0 | sort -z | xargs -0 -r stat -c '%Y %n' ) > "$S/play_mtimes_after.txt"
( cd run/appdata_play && find . -type f -print0 | sort -z | xargs -0 -r sha256sum ) > "$S/play_sha_after.txt"
cmp -s "$S/play_mtimes_before.txt" "$S/play_mtimes_after.txt" && cmp -s "$S/play_sha_before.txt" "$S/play_sha_after.txt" || { b6=FAIL; diff "$S/play_sha_before.txt" "$S/play_sha_after.txt" | head -3 | sed 's/^/  /'; }
pn=$(find run/prefix_play -newer "$S/marker" 2>/dev/null | head -3); [ -n "$pn" ] && { b6=FAIL; echo "  prefix_play newer than the start: $pn"; }
sha256sum -c "$S/fsplay_before.txt" >/dev/null 2>&1 || { b6=FAIL; echo "  fsgame_play.ltx changed"; }
echo "B6 Caden's own pack untouched (appdata_play $(wc -l < "$S/play_sha_after.txt") files by sha256 and mtime, prefix_play, fsgame_play.ltx): $b6"
echo "sim_tick in the candidate settings after the run: $(grep -a "^sim_tick " run/appdata_cand/user_play.ltx | tr -d '\r'); sim_4d_mask line: $(grep -a "^sim_4d_mask " run/appdata_cand/user_play.ltx | tr -d '\r')"
echo "candidate prefix links left in drive_c: $(find run/prefix_cand/drive_c -type l 2>/dev/null | wc -l)"
if [ "$b1$b2$b3$b4$b5$b6" = PASSPASSPASSPASSPASSPASS ]; then echo "RESULT: PASS"; else echo "RESULT: FAIL"; fi
echo "$(date '+%F %T') end"
