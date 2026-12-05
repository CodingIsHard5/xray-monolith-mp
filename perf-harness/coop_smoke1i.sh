#!/usr/bin/env bash
# Smoke boot for the step 1i spawner (Overseer condition, 2026-12-05): start the co-op check server alone, no clients,
# and copy out ONLY the spawner's own log lines. No timer line and no check-arm counter is copied or printed.
# Own shared (not EXCLUSIVE) claim: this is a correctness boot, nothing is timed. Stops at the DONE line or after 300 s.
# usage: COOP_BIN=bin_sv1ic tools/coop_smoke1i.sh        output: out/smoke1i_spawn.txt
set -u
cd "$HOME/Projects/StalkerGameEngine" || exit 2
T="$HOME/.claude/overseer/tools"; QR="$T/quiet-required.sh"; L=tools/coop_load.sh; S=coopload; OUT=out/smoke1i_spawn.txt
[ "${COOP_BIN:-}" = bin_sv1ic ] || { echo "REFUSED: smoke runs the check exe only (COOP_BIN=bin_sv1ic)"; exit 2; }
"$T/protected-title-check.sh" >/dev/null 2>&1 && { echo "REFUSED: protected title"; exit 3; }
pgrep -x sober >/dev/null && { echo "REFUSED: sober"; exit 3; }
"$QR" want engineperf
"$QR" claim engineperf 12 "co-op check server alone, headless, no clients: spawner smoke (scratch copy, port 5461)" || { echo "REFUSED claim"; exit 3; }
trap '$L stop; "$QR" release engineperf >/dev/null 2>&1' EXIT
cp harness/zz_eperf_svbinder.script $S/gamedata_sv/scripts/
rm -f $S/sv/appdata/logs/*.log $S/sv/appdata/logs/sv_binder.csv
echo "smoke start $(date '+%F %T') bin=$COOP_BIN exe_sha256=$(sha256sum "$S/$COOP_BIN/OurDedicatedDX8.exe" | cut -d' ' -f1) spawner_sha256=$(sha256sum harness/zz_eperf_spawn1i.script | cut -d' ' -f1)" | tee "$OUT"
$L server -coop_svprof -eperf_spawn1i
LOG=""; how="timeout 300 s"
for i in $(seq 1 150); do
  sleep 2
  LOG=$(ls $S/sv/appdata/logs/xray_*.log 2>/dev/null | head -1)
  [ -n "$LOG" ] && /usr/bin/grep -aq 'SPAWN1I_DONE' "$LOG" && { how="DONE line after $((i * 2)) s"; break; }
done
sleep 20   # let the new objects come online; a death here must show
alive=no; [ -n "$($L svpid)" ] && alive=yes
{ echo "smoke end $(date '+%F %T') stopped on: $how; server alive 20 s later: $alive"
  [ -n "$LOG" ] && /usr/bin/grep -a 'SPAWN1I' "$LOG" | tr -d '\r'
  [ -n "$LOG" ] && echo "spawner lines: $(/usr/bin/grep -ac 'SPAWN1I' "$LOG")  class lines: $(/usr/bin/grep -ac 'SPAWN1I: class=' "$LOG")  miss lines: $(/usr/bin/grep -ac 'SPAWN1I_MISS' "$LOG")  done lines: $(/usr/bin/grep -ac 'SPAWN1I_DONE' "$LOG")"
} >> "$OUT"
cat "$OUT"
