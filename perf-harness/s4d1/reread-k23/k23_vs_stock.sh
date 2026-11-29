#!/usr/bin/env bash
# Re-read of EXISTING build 1 run folders (no boot): offline counters of the K 2 / K 3 lever runs against stock.
# Registration: PREREG-s4d1-k23-vs-stock-reread.md (this folder). Read ONCE.
#   bash k23_vs_stock.sh selftest <project root>        fixtures in a new folder under runs/; no engine, no box use
#   bash k23_vs_stock.sh read <project root> <out file> the one reading; an existing out file is refused
# Uses tools/counters_diff.py unchanged (pinned below), the rule build 1's L4 used (C = exact items that differ:
# stream lines, upd and sq ids offline in both runs). Exit: 0 ALL_ZERO, 1 NONZERO, 3 NO VERDICT, 2 refused.
set -u
PIN=5f2cf91df575ecf1e853c9f7b32b8fd18f72262155f2dd9416977d0c7ccbd61f
PAIRS="s4d_l2a s4d_l2b s4d_l3 s4d_l2w"; STOCK=s4d_s1
one() {   # <tool> <dirA> <dirB>: prints "C k1 k2 k3" or returns 3
  local o; o=$(python3 -I "$1" "$2" "$3" --k 1,2,3 2>&1) || { echo "tool failed: $(echo "$o" | tail -1)"; return 3; }
  local c; c=$(echo "$o" | sed -n 's/^COUNTERS k=[123] C=\([0-9][0-9]*\)$/\1/p' | tr '\n' ' ')
  [ "$(echo $c | wc -w)" = 3 ] || { echo "not three COUNTERS lines"; return 3; }
  echo $c
}
reading() {   # <tool> <root holding det_*> -> text on stdout, rc
  local tool=$1 root=$2 rc=0 t c
  [ "$(sha256sum < "$tool" | cut -d' ' -f1)" = "$PIN" ] || { echo "NO VERDICT: $tool is not the pinned counters_diff.py"; return 3; }
  echo "K23 VS STOCK RE-READ (counters_diff.py $PIN)"
  for t in $PAIRS; do
    [ -d "$root/det_$t" ] || { echo "NO VERDICT: missing folder $root/det_$t"; return 3; }
    [ -d "$root/det_$STOCK" ] || { echo "NO VERDICT: missing folder $root/det_$STOCK"; return 3; }
    c=$(one "$tool" "$root/det_$t" "$root/det_$STOCK") || { echo "NO VERDICT: $t vs $STOCK: $c"; return 3; }
    echo "$t vs $STOCK: C at cp1,2,3 [$c]"
    [ "$c" = "0 0 0" ] || rc=1
  done
  [ $rc = 0 ] && echo "VERDICT: ALL_ZERO" || echo "VERDICT: NONZERO"
  return $rc
}
case "${1:-}" in
  read)
    [ $# = 3 ] || { echo "usage: $0 read <project root> <out file>"; exit 2; }
    [ -e "$3" ] && { echo "REFUSED: $3 exists (the reading is taken once)"; exit 2; }
    txt=$(reading "$2/tools/counters_diff.py" "$2/out"); rc=$?
    printf '%s\n' "$txt" > "$3"; printf '%s\n' "$txt"; exit $rc ;;
  selftest)
    [ $# = 2 ] || { echo "usage: $0 selftest <project root>   (reads det_s4d_s1 only to build fixtures)"; exit 2; }
    P=$2; T="$(cd "$(dirname "$0")" && pwd)/runs/$(date +%Y%m%d-%H%M%S)-$$"; mkdir -p "$T" || exit 2; ok=0; n=0   # kept, nothing is deleted
    mk() {   # <fixture root> <mutate tag or ''> [<tag whose folder is left out>] [<tag whose cp3 counters file is left out>]
      local r=$1 mut=$2 nodir=${3:-} nofile=${4:-} t f k; mkdir -p "$r/det_$STOCK"
      for k in 1 2 3; do for f in det_alife_counts det_counters; do cp -- "$P/out/det_$STOCK/${f}_${STOCK}_$k.txt" "$r/det_$STOCK/"; done; done
      for t in $PAIRS; do [ "$t" = "$nodir" ] && continue; mkdir -p "$r/det_$t"
        for k in 1 2 3; do for f in det_alife_counts det_counters; do [ "$t $f $k" = "$nofile det_counters 3" ] && continue; cp -- "$P/out/det_$STOCK/${f}_${STOCK}_$k.txt" "$r/det_$t/${f}_${t}_$k.txt"; done; done
      done
      if [ -n "$mut" ]; then   # change the first stream line's value in one checkpoint of one arm
        f="$r/det_$mut/det_counters_${mut}_2.txt"
        awk 'BEGIN{d=0} /^stream / && !d {$NF=$NF+1; d=1} {print}' "$f" > "$f.new" && mv -- "$f.new" "$f"
      fi; }
    chk() { n=$((n+1)); local got; got=$(reading "$P/tools/counters_diff.py" "$1"); local rc=$?
      if [ $rc = "$2" ] && echo "$got" | grep -q -- "$3"; then ok=$((ok+1)); echo "ok   $4"; else echo "FAIL $4 (rc $rc want $2): $(echo "$got" | tail -1)"; fi; }
    mk "$T/same" "";            chk "$T/same" 0 "VERDICT: ALL_ZERO" all_equal
    mk "$T/mut3" s4d_l3;        chk "$T/mut3" 1 "s4d_l3 vs s4d_s1: C at cp1,2,3 \[0 1 0\]" one_stream_changed
    mk "$T/mutw" s4d_l2w;       chk "$T/mutw" 1 "VERDICT: NONZERO" last_arm_changed
    mk "$T/miss" "" s4d_l2b; chk "$T/miss" 3 "NO VERDICT: missing folder" missing_folder
    mk "$T/nofile" "" "" s4d_l2a; chk "$T/nofile" 3 "NO VERDICT: s4d_l2a vs" missing_file
    echo "K23 SELFTEST: $ok of $n $([ $ok = $n ] && echo PASS || echo FAIL)"; [ $ok = $n ] ;;
  *) echo "usage: $0 selftest <project root> | read <project root> <out file>"; exit 2 ;;
esac
