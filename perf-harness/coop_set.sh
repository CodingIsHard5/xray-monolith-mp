#!/usr/bin/env bash
# A set of co-op series boots under ONE EXCLUSIVE claim: coop_set.sh <tag>[:flag,flag] ...   e.g.  off1  sp2:-coop_svprof
# Claims once, sized for all boots; renews before each boot to cover the boots left; runs coop_series.sh with
# COOP_SET_HELD=1 (it verifies the claim and never releases); releases once at the end. Stops at the first boot
# that fails, or if a protected title or Sober appears between boots. Honours COOP_BIN (passed through).
set -u
cd "$HOME/Projects/StalkerGameEngine" || exit 2
T="$HOME/.claude/overseer/tools"; QR="$T/quiet-required.sh"; PER=${COOP_SET_PER_BOOT_MIN:-30}; GAP=${COOP_SET_GAP_S:-0}
case "$PER$GAP" in *[!0-9]*) echo "REFUSED: COOP_SET_PER_BOOT_MIN and COOP_SET_GAP_S must be whole numbers"; exit 2 ;; esac
[ $# -ge 1 ] || { echo "usage: coop_set.sh <tag>[:flag,flag] ..."; exit 2; }
WHAT="EXCLUSIVE: co-op server + up to 8 headless clients, series set $* (scratch copy, port 5461)"
"$T/protected-title-check.sh" >/dev/null 2>&1 && { echo "REFUSED: protected title"; exit 3; }
pgrep -x sober >/dev/null && { echo "REFUSED: sober"; exit 3; }
"$QR" want engineperf EXCLUSIVE
"$QR" claim engineperf $(( PER * $# + 10 )) "$WHAT" || { echo "REFUSED claim"; exit 3; }
trap '"$QR" release engineperf >/dev/null 2>&1' EXIT
left=$#; rc=0
for spec in "$@"; do
  tag=${spec%%:*}; flags=""; [ "$spec" != "$tag" ] && flags=${spec#*:}
  FL=(); [ -n "$flags" ] && IFS=, read -r -a FL <<< "$flags"   # an array: no word-splitting, no globbing
  "$T/protected-title-check.sh" >/dev/null 2>&1 && { echo "STOP before $tag: protected title"; rc=3; break; }
  pgrep -x sober >/dev/null && { echo "STOP before $tag: sober"; rc=3; break; }
  "$QR" renew engineperf $(( PER * left + 10 )) "$WHAT" || { echo "STOP before $tag: renew refused"; rc=3; break; }
  echo "set: boot $tag flags=[${flags//,/ }] start $(date '+%F %T')"
  COOP_SET_HELD=1 tools/coop_series.sh "$tag" "${FL[@]}"; rc=$?
  echo "set: boot $tag rc=$rc end $(date '+%F %T')"
  [ $rc -eq 0 ] || break
  left=$((left - 1)); [ $left -gt 0 ] && [ "$GAP" -gt 0 ] && sleep "$GAP"
done
exit $rc
