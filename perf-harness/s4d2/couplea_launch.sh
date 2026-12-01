cd /home/caden/Projects/StalkerGameEngine || exit 4
. wt-render-split/perf-harness/common/box_preflight.sh || { echo "cannot source box library"; exit 4; }
H=wt-render-split/perf-harness/s4d2
PIN=/home/caden/Projects/Security/reviews/engineperf-s4d2-couplea-20261201.sha256
OUT=out/s4d2_couplea_driver_stdout.txt
Q=$HOME/.claude/overseer/QUIET-QUEUE
echo "start $(date)"
[ -e "$OUT" ] && { echo "REFUSED: $OUT exists"; exit 4; }
for d in a b c d e f g h i; do [ -e out/det_s4c_$d ] && { echo "REFUSED: out/det_s4c_$d exists"; exit 4; }; done
# Amendment 2026-12-01 (AMEND-couplea-stop-leftovers.md): refuse at start on what an ordered stop leaves, not 30 min later at preflight.
[ -e out/s4d2_state/couplea ] && { echo "REFUSED: out/s4d2_state/couplea exists (stop leftover, see AMEND-couplea-stop-leftovers.md)"; exit 4; }
for f in run/appdata/logs/*s4c_*; do [ -e "$f" ] && { echo "REFUSED: $f exists (stop leftover)"; exit 4; }; done
cmp -s out/user.ltx.orig run/appdata/user.ltx || { echo "REFUSED: run/appdata/user.ltx differs from out/user.ltx.orig (stop leftover; restore by hand)"; exit 4; }
end=$(( $(date +%s) + 43200 )); ok=0
while :; do
  qok=0; if [ -r "$Q" ]; then h=$(awk 'NF{print;exit}' "$Q"); case "$h" in ""|*engineperf*) qok=1;; esac; fi
  if [ $qok = 1 ] && box_ok_exclusive && box_ok_title && box_ok_roblox; then ok=$((ok+1)); else ok=0; fi
  [ $ok -ge 2 ] && break
  [ "$(date +%s)" -ge "$end" ] && { echo "gave up waiting $(date): $BOX_WHY queue_ok=$qok"; exit 5; }
  sleep 60
done
echo "gates clear $(date)"
want=$(/usr/bin/grep -v '^#' "$PIN" | awk 'NF{print $1}' | sort)
have=$(sha256sum $H/s4d2_run.sh $H/couple_read.py $H/PREREG-s4d2-couplea.md $H/base_read.py $H/routet_read.py run/bin/SimTickBase3.exe | awk '{print $1}' | sort)
[ -n "$want" ] && [ "$want" = "$have" ] || { echo "REFUSED: hashes differ from Security pin"; echo "$have"; exit 4; }
echo "pin hashes match (6 files)"
free=$(df -BG --output=avail / | tail -1 | tr -dc 0-9); [ "$free" -ge 46 ] || { echo "REFUSED: disk $free G"; exit 4; }
BENCH_DISPLAY=:141 bash $H/s4d2_run.sh couplea --preflight-only || { echo "REFUSED: preflight rc=$?"; exit 4; }
# 2026-12-01 (note-engineperf-couplea-selftest.txt): job control on, so the driver does not start with SIGINT ignored.
set -m
intign() { [ $(( 0x$(awk '/^SigIgn:/{print $2}' /proc/$1/status) & 2 )) != 0 ]; }
intign $$ && { echo "REFUSED: SIGINT is ignored in this launcher"; exit 4; }
echo "launch $(date) class=SHARED display=:141"
BENCH_DISPLAY=:141 bash $H/s4d2_run.sh couplea > "$OUT" 2>&1 &
DP=$!
last=""; t0=$(date +%s); why=""
while kill -0 $DP 2>/dev/null; do
  sleep 15
  cur=$(/usr/bin/grep -a -E 'boot s4c_[a-i] exe=' "$OUT" | tail -1)
  [ "$cur" != "$last" ] && { last="$cur"; t0=$(date +%s); echo "$(date +%T) $(echo "$cur" | cut -c1-80)"; }
  now=$(date +%s)
  mb=$(du -smc out/det_s4c_* 2>/dev/null | tail -1 | awk '{print $1}'); free=$(df -BG --output=avail / | tail -1 | tr -dc 0-9)
  if [ -n "$last" ] && [ $((now - t0)) -gt 560 ]; then why="TIMEOUT: boot over 560 s wall ($(echo "$last" | cut -c1-60)). NO retry"; fi
  if [ "${mb:-0}" -gt 5000 ] || [ "$free" -lt 45 ]; then why="CAP: logs ${mb} MB, free ${free} G"; fi
  if ! box_ok_title || ! box_ok_roblox || ! box_ok_exclusive; then why="ORDERED STOP (not a shot): $BOX_WHY"; fi
  if [ -n "$why" ]; then echo "$(date) $why"; kill -TERM $DP 2>/dev/null; break; fi
done
wait $DP; echo "driver rc=$? $(date)"
tail -16 "$OUT" | cut -c1-200
echo "leftover engine processes: $(pgrep -c SimTickBase3)"
du -sm out/det_s4c_* 2>/dev/null; df -BG --output=avail / | tail -1; free -g | sed -n 2p
box_ok_exclusive; echo "claim state: $BOX_WHY"
if [ -n "$why" ]; then
  echo "STOP LEFTOVERS (nothing moved here; move by hand after the Overseer's word, see AMEND-couplea-stop-leftovers.md):"
  ls -d out/det_s4c_* "$OUT" out/s4d2_state/couplea run/appdata/logs/*s4c_* 2>/dev/null
  cmp -s out/user.ltx.orig run/appdata/user.ltx || echo "run/appdata/user.ltx differs from out/user.ltx.orig (restore once Caden is not playing)"
fi
[ -z "$why" ]
