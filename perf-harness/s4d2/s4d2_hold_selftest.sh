#!/usr/bin/env bash
# s4d2_hold_selftest.sh: fixture test of the hold-between-boots mode of s4d2_run.sh (DRAFT; ported 2026-11-28 from
# s4d1/s4d1_hold_selftest.sh, which tests s4d1_run_hold.sh revision 4). STUBS ONLY: no engine, no Wine, no Xvfb, no GPU,
# no display. Every driver run happens inside its own fake tree
#   selftest-runs/hold-<stamp>/<case>/home/Projects/StalkerGameEngine
# with HOME=<case>/home and `env -i`, so the driver's own root check (`cd "$(dirname "$0")/../../.."`, then
# `[ "$(pwd -P)" = "$HOME/Projects/StalkerGameEngine" ] || exit 2`) pins every relative write (out/, run/) to the fake
# root, and T=$HOME/.claude/overseer/tools (claim tool, notify) and every box_preflight.sh default path resolve to fakes.
# The real ~/.claude/overseer/tools is never on PATH, never named in a fake, and pgrep / flatpak / systemctl /
# notify-send / wine / wineserver / Xvfb are PATH stubs (the last four record a call, and any call fails the test).
# The driver copies in a fake tree differ from their source ONLY in the 14 pin lines (13 *_SHA= incl. BOXLIB_SHA), the
# 4 registration values of series mode (NPC, TIMEOUT 2000, SCORER_SHA, SELFTEST_SHA: fixture values) and DISP (:14141,
# never :141); the lib copy ONLY in its two Roblox /proc scans (pointed at an empty fake folder); both checked by count.
# The pre-port driver (sha256 fd07a9c4..., read with `git show 5629ef4c:...`, read-only) is the noflag reference.
# Fixture-only inputs: S4D2_HOLD_POLL_S / S4D2_RECLAIM_POLL_S / S4D2_HOLD_UNTIL_HHMM (honoured by the driver only in a
# tree holding the marker file and not at the account's own project root). Every case has its own folder.
# Cleanup (CodeRabbit 2026-11-28): every process a case started (the driver, its descendants as listed from
# /proc/<pid>/task/*/children with their start times, a stub engine) is ended by that pid and start time after the
# case, never by a name pattern; one still alive after that fails the case (fixture_leftover). Every case that does not
# test the 21:00 cap gets S4D2_HOLD_UNTIL_HHMM = the minute two minutes before its start (HOLD_UNTIL ~24 h away), so a
# run near 21:00 cannot stop it early. The flag's removal time is the rename's own ctime (no fixture delay after it).
# Ends with "S4D2 HOLD SELFTEST: PASS (n/n)" exit 0, else FAIL exit 1 (also on a crash or a setup error).
# Usage: nice -n 19 bash s4d2_hold_selftest.sh ['<glob> <glob> ...']   (no argument = every case; globs = a debug subset)
set -u
set -m   # job control: background drivers then get INT at its default (a non-interactive shell would start them with
         # SIGINT ignored, and a script cannot trap a signal ignored on entry), so the INT case is real
ONLY=${1:-}
HERE=$(cd "$(dirname "$0")" && pwd -P)
HOLDSRC=$HERE/s4d2_run.sh; LIB=$HERE/../common/box_preflight.sh
ORIGCOMMIT=5629ef4cbb8ff5731a5457b2bbf85c10877d858d; ORIGSHA=fd07a9c4a6cb3eeab34de532370e348855a3d29f06265679d92bfda2c28cdada
FXDISP=14141   # the fixture copies boot on :14141, never :141 (a real series may hold :141) and never :0
REALHOME=$(getent passwd "$(id -u)" | cut -d: -f6); REALROOT=$REALHOME/Projects/StalkerGameEngine
RUN=$HERE/selftest-runs/hold-$(date +%Y%m%d-%H%M%S)-$$
NPASS=0; NALL=0; DONE=0; DPID=""; FAILWHY=""; RESULTS=""; DESC=""; FXPIDS=""; LEFT=""; FXDL=1
on_exit() {
  [ -n "$DPID" ] && { DESC="$DESC"$'\n'"$(desc_of "$DPID")"; kill -KILL "$DPID" 2>/dev/null; }
  kill_list "$DESC"$'\n'"$FXPIDS"
  [ "$DONE" = 1 ] && return
  echo "S4D2 HOLD SELFTEST: FAIL (crashed or aborted; $NPASS/$NALL passed before that)"; exit 1; }
trap on_exit EXIT
die() { echo "SETUP ERROR: $*"; exit 1; }   # -> on_exit: FAIL, exit 1
case "$RUN" in "$REALROOT"/out|"$REALROOT"/out/*|"$REALROOT"/run|"$REALROOT"/run/*) die "run folder $RUN is inside the real out/ or run/" ;; esac
mkdir -p "$RUN" || die "cannot create $RUN"
ORIGSRC=$RUN/s4d2_run.pre-hold.sh   # the driver before the hold port: read from git (read-only) by the noflag case only
load_orig() {   # 0 = ORIGSRC is the pre-hold driver, exactly ORIGSHA (a full run without it fails that case, so the suite)
  [ -f "$ORIGSRC" ] || git -C "$HERE" show "$ORIGCOMMIT:./s4d2_run.sh" > "$ORIGSRC" 2>/dev/null || { fail "orig_unavailable: cannot read the pre-hold driver from git $ORIGCOMMIT"; return 1; }
  [ "$(sha256sum < "$ORIGSRC" | cut -d' ' -f1)" = "$ORIGSHA" ] || { fail "orig_unavailable: the pre-hold driver from git is not $ORIGSHA"; return 1; }
  echo "   s4d2_run.sh (pre-hold, git) $(sha256sum < "$ORIGSRC" | cut -c1-16)"; }
for f in "$HOLDSRC" "$LIB"; do [ -f "$f" ] || die "missing $f"; done
bash -n "$HOLDSRC" || die "bash -n $HOLDSRC"
echo "run folder: $RUN"
echo "s4d2_run.sh                 $(sha256sum < "$HOLDSRC" | cut -c1-16)"
# processes: "<pid> <start time>" lines; a pid is signalled only while its start time is still the recorded one
st_of() { local s; s=$(cat "/proc/$1/stat" 2>/dev/null) || return 1; s=${s##*) }; set -- $s; [ "$1" != Z ] && echo "${20}"; }
desc_of() { local c; for c in $(cat /proc/"$1"/task/*/children 2>/dev/null); do echo "$c $(st_of "$c")"; desc_of "$c"; done; }
kill_list() { local p st; while read -r p st; do [ -n "$p" ] && [ -n "$st" ] && [ "$(st_of "$p")" = "$st" ] && kill -KILL "$p" 2>/dev/null; done <<< "$1"; return 0; }
left_of() { local p st; while read -r p st; do [ -n "$p" ] && [ -n "$st" ] && [ "$(st_of "$p")" = "$st" ] && echo -n "$p "; done <<< "$1"; return 0; }

# ---------------------------------------------------------------- fixture tree ----
# make_tree <case dir> <probe|series> <driver source> <driver name in the tree>; sets H P S4 ST DRV CD
make_tree() {
  CD=$1; local mode=$2 src=$3 name=$4 v f h n
  [ -e "$CD" ] && die "case folder $CD exists (every case needs its own folder)"
  H=$CD/home; P=$H/Projects/StalkerGameEngine; S4=$P/wt-render-split/perf-harness/s4d2; ST=$P/out/s4d2_state
  [ "$P" != "$REALROOT" ] || die "fixture root is the real root"
  mkdir -p "$H/.claude/overseer/tools" "$H/bin" "$S4" "$P/wt-render-split/perf-harness/common" "$P/tools" "$P/run/bin" \
    "$P/run/gamedata/scripts" "$P/run/gamedata/configs" "$P/run/appdata/logs" "$P/run/appdata/savedgames" "$P/run/prefix" "$ST" || die "mkdir $CD"
  : > "$P/.s4d2-hold-fixture-root"
  # the lib copy: ONLY its two Roblox scans of every /proc/<pid> are pointed at an empty fake folder (a real Sober on
  # the box would otherwise refuse every fixture boot); its BOXLIB_SHA pin in the driver copy follows below
  mkdir -p "$CD/fakeproc"
  sed -e "s#\"\$BOX_PROC\"/\[0-9\]\*/cgroup#\"$CD/fakeproc\"/[0-9]*/cgroup#" -e "s#\"\$BOX_PROC\"/\[0-9\]\*/root/.flatpak-info#\"$CD/fakeproc\"/[0-9]*/root/.flatpak-info#" \
    "$LIB" > "$P/wt-render-split/perf-harness/common/box_preflight.sh"
  [ "$(diff "$LIB" "$P/wt-render-split/perf-harness/common/box_preflight.sh" | command grep -c '^>')" = 2 ] || die "lib copy: not exactly the two Roblox scan lines changed"
  echo "fixture SimTick19" > "$P/run/bin/SimTick19.exe"; echo "fixture SimTick18" > "$P/run/bin/SimTick18.exe"; echo "fixture Stance14" > "$P/run/bin/Stance14.exe"
  echo "-- fixture stimulus" > "$P/run/gamedata/scripts/zz_eperf_synth.script"
  echo "fixture save p" > "$P/run/appdata/savedgames/bench1.scop"; echo "fixture save c" > "$P/run/appdata/savedgames/bench1.scoc"
  echo "fixture axr options" > "$P/run/appdata/axr_options_play.ltx"; cp "$P/run/appdata/axr_options_play.ltx" "$P/run/gamedata/configs/axr_options.ltx"
  printf 'g_legs 1\nr__actor_shadow on\nr__framelimit 0\n' > "$P/out/user_det.ltx.orig"
  printf 'g_legs 1\nr__actor_shadow on\nr__framelimit 60\n' > "$P/out/user.ltx.orig"
  cp "$P/out/user.ltx.orig" "$P/run/appdata/user.ltx"
  echo "# fixture lib_engine_pids" > "$P/tools/lib_engine_pids.sh"; echo "# fixture run_noguard" > "$P/tools/run_noguard.sh"
  echo "# fixture scorer" > "$S4/s4d2_score.py"; echo "# fixture selftest" > "$S4/s4d2_selftest.sh"
  [ "$mode" = series ] && printf 'fixture reading\nS4D2 PROBE: GO\n' > "$S4/probe_readings.txt"
  # the stub det_run.sh: ~1 s, writes what after() / inrun_check need; records start / end with date +%s.%N
  cat > "$P/tools/det_run.sh" <<EOF
#!/bin/bash
CD='$CD'
case "\$(pwd -P)/" in "\$CD"/*) ;; *) echo "STUB REFUSED: cwd \$(pwd -P) is outside the fixture"; exit 2 ;; esac
e=\$1; t=\$2; x=" \$DET_EXTRA "
QD='$H/.claude/overseer'
cl=NONE; [ -s "\$QD/QUIET-REQUIRED" ] && command grep -q ' s4d2-' "\$QD/QUIET-REQUIRED" && cl=\$(cat "\$CD/claim_live_id" 2>/dev/null)
echo "\$(date +%s.%N) start \$t claim=\${cl:-NONE}" >> "\$CD/stub_boots.log"
if [ -e "\$CD/flag_during_\$t" ]; then
  sleep 0.5; mv "\$CD/flag_during_\$t" "\$CD/flag_during_\$t.used"
  echo "set during \$t by the stub" > out/s4d2_state/HOLD; echo "\$(date +%s.%N) flag_set \$t" >> "\$CD/stub_boots.log"
fi
sleep 1
rc=0; [ -f "\$CD/rc_\$t" ] && rc=\$(cat "\$CD/rc_\$t")
d=out/det_\$t; mkdir -p "\$d"
k=\$(echo "\$DET_EXTRA" | sed -n 's/.*-det_synth_k \([0-9]*\).*/\1/p'); m=\$(echo "\$DET_EXTRA" | sed -n 's/.*-sim_4d_mask \([0-9]*\).*/\1/p')
b=\$(echo "\$DET_EXTRA" | sed -n 's/.*-sim_4d_break \([0-9]*\).*/\1/p'); npc=\$(echo "\$DET_EXTRA" | sed -n 's/.*-det_synth_pose_npc \([A-Za-z0-9_]*\).*/\1/p')
wc=0; case "\$x" in *" -det_synth_wallclock "*) wc=1 ;; esac
{ echo "fixture xray.log"; echo "! command line: \$e -det_tag \$t \$DET_EXTRA"; echo "* det_synth stimulus: item slot 3 section fixture_item"
  [ -n "\$k" ] && echo "* det_synth: k \$k wallclock \$wc tw 1 break \${b:-0} mask \$m"
  [ -n "\$npc" ] && echo "* det_synth: pose witness on, npc \$npc"; } > "\$d/xray.log"
for i in 1 2 3; do echo x > "\$d/det_alife_counts_\${t}_\$i.txt"; echo x > "\$d/det_counters_\${t}_\$i.txt"; done
if [ -n "\$k" ]; then n=138; [ "\$e" = SimTick18.exe ] && n=58; seq -s ' ' 1 \$n > "run/appdata/logs/synth_\$t.txt"; fi
echo "rc=\$rc elapsed=1s fixture stub"
echo "\$(date +%s.%N) end \$t rc=\$rc" >> "\$CD/stub_boots.log"
exit \$rc
EOF
  # the fake claim tool: claim (new id fx-<n>; refusals on demand), renew by id, release by id (a second release of an
  # id is recorded as RELEASE-NOOP, as the real tool answers "nothing to release", exit 0), want / withdraw (QUIET-QUEUE);
  # triggers in the case folder: refusals, a foreign id on refusal, the flag set from inside a claim / renew, hangs
  cat > "$H/.claude/overseer/tools/quiet-required.sh" <<EOF
#!/bin/bash
CD='$CD'; QD='$H/.claude/overseer'; QQ="\$QD/QUIET-QUEUE"
echo "\$(date +%s.%N) \$* QR_CLAIM_ID=\${QR_CLAIM_ID:-}" >> "\$CD/qr_calls.log"
qdrop() { [ -f "\$QQ" ] || return 0; awk -v w="\$1" '\$1 != w' "\$QQ" > "\$QQ.tmp"; mv "\$QQ.tmp" "\$QQ"; }
case "\${1:-}" in
  claim) [ -e "\$CD/refuse_prints_id" ] && fid="claim-id: fx-99" || fid=""   # a refusal that prints a foreign id
         [ -e "\$CD/claim_refuse_always" ] && { [ -n "\$fid" ] && echo "\$fid"; echo "REFUSED: fixture refuses every claim" >&2; exit 2; }
         if [ -s "\$CD/claim_refuse_n" ]; then n=\$(cat "\$CD/claim_refuse_n")
           [ "\$n" -gt 0 ] && { echo \$((n - 1)) > "\$CD/claim_refuse_n"; [ -n "\$fid" ] && echo "\$fid"; echo "REFUSED: fixture (\$n more)" >&2; exit 2; }; fi
         [ -s "\$QD/QUIET-REQUIRED" ] && echo "\$(date +%s.%N) claim while a claim is live" >> "\$CD/anomaly.log"
         k=\$(( \$(cat "\$CD/claim_n" 2>/dev/null || echo 0) + 1 )); echo \$k > "\$CD/claim_n"
         echo "\$(date '+%F %T') \$2 \$3 \$4" > "\$QD/QUIET-REQUIRED"; echo "fx-\$k" > "\$CD/claim_live_id"; qdrop "\$2"
         echo "\$(date +%s.%N) CLAIM fx-\$k" >> "\$CD/claims.log"; echo "claimed: fixture"
         if [ -e "\$CD/claim_no_id" ]; then mv "\$CD/claim_no_id" "\$CD/claim_no_id.used"; else echo "claim-id: fx-\$k"; fi
         [ -e "\$CD/claim_foreign" ] && { mv "\$CD/claim_foreign" "\$CD/claim_foreign.used"; echo "\$(date '+%F %T') engineperf 60 another engineperf job (fixture)" > "\$QD/QUIET-REQUIRED-2"; }
         [ -s "\$CD/claim_slow" ] && { u=\$(cat "\$CD/claim_slow"); mv "\$CD/claim_slow" "\$CD/claim_slow.used"; echo "\$(date +%s.%N) slow claim fx-\$k until \$u" >> "\$CD/tool_flags.log"
           while [ "\$(/usr/bin/date +%s)" -lt "\$u" ]; do sleep 0.2; done; echo "\$(date +%s.%N) slow claim fx-\$k returns" >> "\$CD/tool_flags.log"; }
         [ -e "\$CD/flag_on_claim" ] && { mv "\$CD/flag_on_claim" "\$CD/flag_on_claim.used"; echo "set during the re-claim by the tool" > '$ST/HOLD'; echo "\$(date +%s.%N) flag_set claim fx-\$k" >> "\$CD/tool_flags.log"; }
         [ -e "\$CD/claim_hang" ] && { mv "\$CD/claim_hang" "\$CD/claim_hang.used"; echo "\$(date +%s.%N) hang claim fx-\$k" >> "\$CD/tool_flags.log"; exec sleep 300; } ;;
  renew) [ -s "\$QD/QUIET-REQUIRED" ] || { echo "no claim to renew" >&2; exit 2; }
         read -r d1 d2 w mm what < "\$QD/QUIET-REQUIRED"; echo "\$(date '+%F %T') \$w \$3 \$what" > "\$QD/QUIET-REQUIRED"
         echo "renewed"; echo "claim-id: \$(cat "\$CD/claim_live_id")"
         [ -e "\$CD/flag_on_renew" ] && { mv "\$CD/flag_on_renew" "\$CD/flag_on_renew.used"; echo "set during the gates by the tool" > '$ST/HOLD'; echo "\$(date +%s.%N) flag_set renew" >> "\$CD/tool_flags.log"; } ;;
  release) id=\${3:-}
         [ -e "\$CD/release_hang" ] && { mv "\$CD/release_hang" "\$CD/release_hang.used"; echo "\$(date +%s.%N) hang release \$id" >> "\$CD/tool_flags.log"; exec sleep 300; }
         [ -e "\$CD/release_hang_always" ] && { echo "\$(date +%s.%N) hang release \$id (always)" >> "\$CD/tool_flags.log"; exec sleep 300; }
         if [ -z "\$id" ]; then echo "\$(date +%s.%N) RELEASE-NAME" >> "\$CD/releases.log"; : > "\$QD/QUIET-REQUIRED"
         elif [ -s "\$QD/QUIET-REQUIRED" ] && [ "\$id" = "\$(cat "\$CD/claim_live_id")" ]; then
           : > "\$QD/QUIET-REQUIRED"; echo "\$(date +%s.%N) RELEASE \$id" >> "\$CD/releases.log"; echo "released"
         else echo "\$(date +%s.%N) RELEASE-NOOP \$id" >> "\$CD/releases.log"; echo "nothing to release" >&2; fi ;;
  want) echo "\$2 \$(date +%s)" >> "\$QQ" ;;
  withdraw) [ -e "\$CD/withdraw_hang" ] && { mv "\$CD/withdraw_hang" "\$CD/withdraw_hang.used"; echo "\$(date +%s.%N) hang withdraw" >> "\$CD/tool_flags.log"; exec sleep 300; }
         if [ -e "\$CD/withdraw_hang_replace" ]; then mv "\$CD/withdraw_hang_replace" "\$CD/withdraw_hang_replace.used"   # our entry gone, another job's want in its place
           qdrop "\$2"; echo "\$2 1000000000 " >> "\$QQ"; echo "\$(date +%s.%N) hang withdraw (entry replaced)" >> "\$CD/tool_flags.log"; exec sleep 300; fi
         qdrop "\$2" ;;
  *) exit 2 ;;
esac
exit 0
EOF
  printf '#!/bin/bash\n{ echo "$(date +%%s.%%N) notify $*"; cat; } >> %q/notify.log\nexit 0\n' "$CD" > "$H/.claude/overseer/tools/notify-overseer.sh"
  printf '#!/bin/bash\n[ -e %q/title_on ] && { date +%%s >> %q/title_yes.log; exit 0; }\nexit 1\n' "$CD" "$CD" > "$H/.claude/overseer/tools/protected-title-check.sh"
  # pgrep: no process, except a stub engine of another job (its pid in fake_engine_pid) for the run tree's engine scan
  # (flag_on_pgrep_f: the flag is set from inside the next engine scan, i.e. during box_preflight_all; one-shot)
  printf '#!/bin/bash\necho "$(date +%%s.%%N) pgrep $*" >> %q/pgrep.log\nif [ "$1" = -f ] && [ -e %q/flag_on_pgrep_f ]; then mv %q/flag_on_pgrep_f %q/flag_on_pgrep_f.used; echo "set during the box checks by pgrep" > %q/HOLD; echo "$(date +%%s.%%N) flag_set pgrep" >> %q/tool_flags.log; fi\n[ "$1" = -f ] && [ -s %q/fake_engine_pid ] && { cat %q/fake_engine_pid; exit 0; }\nexit 1\n' \
    "$CD" "$CD" "$CD" "$CD" "$ST" "$CD" "$CD" "$CD" > "$H/bin/pgrep"
  printf '#!/bin/bash\nexit 0\n' > "$H/bin/flatpak"; printf '#!/bin/bash\nexit 0\n' > "$H/bin/systemctl"
  # date: the real one, except `date +%%s` minus the seconds in $CD/date_back when that file exists (a clock stepped back)
  printf '#!/bin/bash\nif [ "$#" = 1 ] && [ "$1" = +%%s ] && [ -s %q/date_back ]; then echo $(( $(/usr/bin/date +%%s) - $(cat %q/date_back) )); exit 0; fi\nexec /usr/bin/date "$@"\n' "$CD" "$CD" > "$H/bin/date"
  for n in notify-send wine wineserver Xvfb; do
    printf '#!/bin/bash\necho "$(date +%%s.%%N) %s $*" >> %q/forbidden.log\nexit 1\n' "$n" "$CD" > "$H/bin/$n"
  done
  chmod +x "$P/tools/det_run.sh" "$H/.claude/overseer/tools/"*.sh "$H/bin/"*
  # the driver copy: pins re-pointed at the fixture files, the 4 registration values, DISP; nothing else
  DRV=$S4/$name
  sed -e "s/^\(EXE2_SHA=\)[0-9a-f]\{64\}/\1$(sha256sum < "$P/run/bin/SimTick19.exe" | cut -d' ' -f1)/" \
      -e "s/^\(EXE1_SHA=\)[0-9a-f]\{64\}/\1$(sha256sum < "$P/run/bin/SimTick18.exe" | cut -d' ' -f1)/" \
      -e "s/\(STOCK_SHA=\)[0-9a-f]\{64\}/\1$(sha256sum < "$P/run/bin/Stance14.exe" | cut -d' ' -f1)/" \
      -e "s/^\(STIM_SHA=\)[0-9a-f]\{64\}/\1$(sha256sum < "$P/run/gamedata/scripts/zz_eperf_synth.script" | cut -d' ' -f1)/" \
      -e "s/\(USERDET_SHA=\)[0-9a-f]\{64\}/\1$(sha256sum < "$P/out/user_det.ltx.orig" | cut -d' ' -f1)/" \
      -e "s/\(DETRUN_SHA=\)[0-9a-f]\{64\}/\1$(sha256sum < "$P/tools/det_run.sh" | cut -d' ' -f1)/" \
      -e "s/\(PIDLIB_SHA=\)[0-9a-f]\{64\}/\1$(sha256sum < "$P/tools/lib_engine_pids.sh" | cut -d' ' -f1)/" \
      -e "s/\(NOGUARD_SHA=\)[0-9a-f]\{64\}/\1$(sha256sum < "$P/tools/run_noguard.sh" | cut -d' ' -f1)/" \
      -e "s/\(SAVE_P_SHA=\)[0-9a-f]\{64\}/\1$(sha256sum < "$P/run/appdata/savedgames/bench1.scop" | cut -d' ' -f1)/" \
      -e "s/\(SAVE_C_SHA=\)[0-9a-f]\{64\}/\1$(sha256sum < "$P/run/appdata/savedgames/bench1.scoc" | cut -d' ' -f1)/" \
      -e "s/^\(AXR_SHA=\)[0-9a-f]\{64\}/\1$(sha256sum < "$P/run/appdata/axr_options_play.ltx" | cut -d' ' -f1)/" \
      -e "s/^\(BOXLIB_SHA=\)[0-9a-f]\{64\}/\1$(sha256sum < "$P/wt-render-split/perf-harness/common/box_preflight.sh" | cut -d' ' -f1)/" \
      -e "s/^NPC=REG_ME_PROBE_NPC /NPC=sim_default_duty_428175 /" -e "s/^TIMEOUT=REG_ME_BENCH_TIMEOUT /TIMEOUT=2000 /" \
      -e "s/^SCORER_SHA=REG_ME_SCORER_SHA /SCORER_SHA=$(sha256sum < "$S4/s4d2_score.py" | cut -d' ' -f1) /" \
      -e "s/^SELFTEST_SHA=REG_ME_SELFTEST_SHA /SELFTEST_SHA=$(sha256sum < "$S4/s4d2_selftest.sh" | cut -d' ' -f1) /" \
      -e "s/^DISP=:141\$/DISP=:$FXDISP/" \
      "$src" > "$DRV" || die "sed $DRV"
  n=$(diff "$src" "$DRV" | command grep -c '^>'); h=$(diff "$src" "$DRV" | command grep '^>' | command grep -v '_SHA=[0-9a-f]\{64\}' | sed 's/ .*//' | tr '\n' '|')
  [ "$n" = 17 ] && [ "$h" = ">|>|>|" ] && [ "$(diff "$src" "$DRV" | command grep '^>' | command grep -cE '^> (NPC=sim_default_duty_428175 |TIMEOUT=2000 |DISP=:'"$FXDISP"'$)')" = 3 ] \
    || die "$DRV differs from $src in $n lines (non-pin: '$h'): expected 14 pin lines, NPC, TIMEOUT and DISP"
  command grep -q "$REALHOME/.claude" "$DRV" "$P/tools/det_run.sh" "$H/.claude/overseer/tools/"* "$H/bin/"* && die "a fixture file names the real $REALHOME/.claude"
  return 0
}
# start_drv <mode> [VAR=value ...]: the driver in the background, clean environment, HOME = the fake home, nice 19
start_drv() {
  local mode=$1; shift
  case ":$H/bin:/usr/bin:/bin:" in *"$REALHOME/.claude"*) die "PATH names the real .claude" ;; esac
  local dl=(); [ "$FXDL" = 1 ] && dl=(S4D2_HOLD_UNTIL_HHMM="$(date -d '-2 min' +%H%M)")   # not a cap case: ~24 h (a later VAR= wins)
  env -i HOME="$H" PATH="$H/bin:/usr/bin:/bin" LC_ALL=C "${dl[@]}" "$@" nice -n 19 bash "$DRV" "$mode" </dev/null > "$CD/driver.out" 2>&1 &
  DPID=$!; DSTART=$(date +%s.%N)
}
SL() { echo "$ST/$1/series.log"; }   # <mode>
# wait_line <file> <ERE> <seconds>
wait_line() { local i; for ((i = 0; i < $3 * 5; i++)); do command grep -Eq -- "$2" "$1" 2>/dev/null && return 0; sleep 0.2; done; return 1; }
# wait_exit <seconds>: 0 when the driver ended (its rc in DRC)
wait_exit() { local i; DRC=""
  for ((i = 0; i < $1 * 5; i++)); do kill -0 "$DPID" 2>/dev/null || { wait "$DPID"; DRC=$?; DPID=""; return 0; }; sleep 0.2; done; return 1; }
stop_drv() {   # cleanup after a case (or a mutant that did not stop): TERM, 15 s, KILL; then every process it started
  if [ -n "$DPID" ]; then
    DESC="$DESC"$'\n'"$(desc_of "$DPID")"   # listed while the driver lives (an orphan has no parent link any more)
    kill -TERM "$DPID" 2>/dev/null; wait_exit 15 || { DESC="$DESC"$'\n'"$(desc_of "$DPID")"; kill -KILL "$DPID" 2>/dev/null; wait "$DPID" 2>/dev/null; DPID=""; }
  fi
  kill_list "$DESC"$'\n'"$FXPIDS"; sleep 0.3
  LEFT=$(left_of "$DESC"$'\n'"$FXPIDS"); DESC=""; FXPIDS=""; return 0; }
fail() { FAILWHY=$1; return 1; }
lines() { command grep -c . "$1" 2>/dev/null || true; }
starts_of() { awk -v t="$1" '$2 == "start" && $3 == t {print $1}' "$CD/stub_boots.log" 2>/dev/null; }   # <tag>
later() { awk -v a="$1" -v b="$2" 'BEGIN {exit !(a + 0 > b + 0)}'; }   # a > b
no_forbidden() { [ ! -e "$CD/forbidden.log" ] || fail "forbidden_tool: $(head -2 "$CD/forbidden.log" | tr '\n' ' ')"; }
unflag() {   # the person's "clear the flag" (no rm); TRM = the rename's own ctime (CodeRabbit 2026-11-28: a time taken
             # after the mv could be later than a boot that legally followed it; the kernel's coarse clock is <= the mv)
  local d; d=$CD/HOLD.removed.$(date +%s%N); mv "$ST/HOLD" "$d" && TRM=$(stat -c %.9Z -- "$d"); }

queue_clean() { ! command grep -q '^engineperf ' "$H/.claude/overseer/QUIET-QUEUE" 2>/dev/null || fail "queue_left: $(cat "$H/.claude/overseer/QUIET-QUEUE")"; }
claim_story() {   # <claims expected>: each claim released once by its id; no second release, no name release, no claim
                  # over a live one, every stub boot started under a live claim with our token, no queue entry left
  local nc nr
  nc=$(lines "$CD/claims.log"); [ "$nc" = "$1" ] || { fail "claims: $nc granted (want $1)"; return 1; }
  ! command grep -q 'RELEASE-NOOP\|RELEASE-NAME' "$CD/releases.log" 2>/dev/null || { fail "double_release: $(command grep -m1 'NOOP\|NAME' "$CD/releases.log")"; return 1; }
  nr=$(command grep -c ' RELEASE fx-' "$CD/releases.log" 2>/dev/null); [ "$nr" = "$nc" ] || { fail "releases: $nr (want $nc, one per claim)"; return 1; }
  [ -z "$(awk '{print $3}' "$CD/releases.log" | sort | uniq -d)" ] || { fail "double_release: an id released twice"; return 1; }
  [ ! -e "$CD/anomaly.log" ] || { fail "claim_while_live: $(head -1 "$CD/anomaly.log")"; return 1; }
  ! command grep -q 'claim=NONE' "$CD/stub_boots.log" 2>/dev/null || { fail "boot_unclaimed: $(command grep -m1 'claim=NONE' "$CD/stub_boots.log")"; return 1; }
  queue_clean
}
ts_claim() { sed -n "${1}p" "$CD/claims.log" | cut -d' ' -f1; }   # <n>: time of the n-th granted claim
ts_rel() { command grep " RELEASE $1\$" "$CD/releases.log" | head -1 | cut -d' ' -f1; }   # <id>

# ---------------------------------------------------------------- cases ----
# each: <driver source> <name>; 0 pass | 1 fail with FAILWHY = "<check name>: <detail>"
case_noflag() {   # series straight through, the driver vs the pre-hold driver (git) on the same fixture
  local A B PIDA PIDB RA RB STA
  load_orig || return 1
  make_tree "$RUN/noflag_orig" series "$ORIGSRC" s4d2_run_prehold.sh; A=$CD; STA=$ST; start_drv series; PIDA=$DPID
  make_tree "$RUN/noflag_hold" series "$1" s4d2_run.sh; B=$CD; start_drv series; PIDB=$DPID
  DPID=$PIDA; CD=$A; wait_exit 400 || { stop_drv; DPID=$PIDB; fail "orig_no_end"; return 1; }; RA=$DRC
  DPID=$PIDB; CD=$B; wait_exit 400 || { fail "hold_no_end"; return 1; }; RB=$DRC
  [ "$RA" = 0 ] || { fail "orig_rc: $RA ($(tail -3 "$A/driver.out" | tr '\n' ' '))"; return 1; }
  [ "$RB" = 0 ] || { fail "hold_rc: $RB ($(tail -3 "$B/driver.out" | tr '\n' ' '))"; return 1; }
  [ "$(lines "$ST/series/done.txt")" = 16 ] || { fail "hold_done: $(lines "$ST/series/done.txt") of 16"; return 1; }
  [ "$(lines "$STA/series/done.txt")" = 16 ] || { fail "orig_done: $(lines "$STA/series/done.txt") of 16"; return 1; }
  ! command grep -Eq "parked before|unparked|seen while parked|re-claimed|re-claim not|flag cleared" "$ST/series/series.log" || { fail "parked_without_flag"; return 1; }
  mask() { sed -n 's/^[0-9-]* [0-9:]* \(boot [^ ]* \(exe=[^ ]* extra=\[[^]]*\] display=[^ ]* timeout=[^ ]*\|rc=[0-9]*\)\).*/\1/p' "$1"; }
  mask "$STA/series/series.log" > "$RUN/noflag_orig.bootlines"; mask "$ST/series/series.log" > "$RUN/noflag_hold.bootlines"
  [ "$(lines "$RUN/noflag_hold.bootlines")" = 32 ] || { fail "bootlines_count: $(lines "$RUN/noflag_hold.bootlines") (want 32)"; return 1; }
  diff -q "$RUN/noflag_orig.bootlines" "$RUN/noflag_hold.bootlines" >/dev/null || { fail "boot_lines_differ: $(diff "$RUN/noflag_orig.bootlines" "$RUN/noflag_hold.bootlines" | head -4 | tr '\n' ' ')"; return 1; }
  for f in plan.txt boots.txt done.txt; do cmp -s "$STA/series/$f" "$ST/series/$f" || { fail "differ_$f"; return 1; }; done
  cmp -s <(awk '{print $2, $3, $4}' "$A/stub_boots.log") <(awk '{print $2, $3, $4}' "$B/stub_boots.log") || { fail "stub_order_differs"; return 1; }
  command grep -q "end (series): 16 boot(s) done, retries 0 of 1, holds 0 (parked 0s, re-claims refused 0)\. class=done" "$ST/series/series.log" || { fail "end_line: $(command grep 'end (series)' "$ST/series/series.log")"; return 1; }
  [ "$(command grep -c ' renew engineperf ' "$B/qr_calls.log")" = 16 ] || { fail "renew_count"; return 1; }
  claim_story 1 || return 1; CD=$A; claim_story 1 || { FAILWHY="orig: $FAILWHY"; return 1; }
  no_forbidden || return 1; CD=$B; no_forbidden
}
case_before_start() {   # flag present before the start: parked before boot 1; cleared: all boots run (claims fx-1, fx-2)
  make_tree "$RUN/before_start_$2" probe "$1" s4d2_run.sh
  echo "VR session, back in 15 min" > "$ST/HOLD"
  start_drv probe S4D2_HOLD_POLL_S=1
  local i; for ((i = 0; i < 150; i++)); do
    command grep -q "parked before" "$(SL probe)" 2>/dev/null && break; [ -s "$CD/stub_boots.log" ] && break; sleep 0.2; done
  sleep 3
  [ ! -s "$CD/stub_boots.log" ] || { fail "boot_started_while_flag: $(head -1 "$CD/stub_boots.log")"; return 1; }
  command grep -q "parked before s4p_probe: VR session, back in 15 min (hold 1;" "$(SL probe)" || { fail "no_park_line"; return 1; }
  unflag || { fail "unflag"; return 1; }
  wait_exit 90 || { fail "no_end_after_unflag"; return 1; }
  [ "$DRC" = 0 ] || { fail "rc: $DRC ($(cat "$ST/probe/stop.txt"))"; return 1; }
  [ "$(lines "$ST/probe/done.txt")" = 1 ] || { fail "done: $(lines "$ST/probe/done.txt") of 1"; return 1; }
  later "$(starts_of s4p_probe | head -1)" "$TRM" || { fail "boot_before_unflag"; return 1; }
  command grep -Eq "unparked before s4p_probe \(flag gone, re-claimed fx-2\) after [0-9]+s \(hold 1; parked [0-9]+s in all\)" "$(SL probe)" || { fail "no_unpark_line: $(command grep unparked "$(SL probe)")"; return 1; }
  command grep -Eq "end \(probe\): 1 boot\(s\) done, retries 0 of 1, holds 1 \(parked [0-9]+s, re-claims refused 0\)\. class=done" "$(SL probe)" || { fail "end_line: $(command grep 'end (probe)' "$(SL probe)")"; return 1; }
  claim_story 2 && no_forbidden
}
case_during_boot() {   # flag set by the stub during s4p_off2a (a lever boot): it completes and is recorded (witness moved,
                       # in-run preflight), parked before s4p_on2a
  make_tree "$RUN/during_boot_$2" series "$1" s4d2_run.sh
  : > "$CD/flag_during_s4p_off2a"
  start_drv series S4D2_HOLD_POLL_S=1
  local i P1 F1; for ((i = 0; i < 600; i++)); do
    command grep -q "parked before" "$(SL series)" 2>/dev/null && break; [ -n "$(starts_of s4p_on2a)" ] && break; sleep 0.2; done
  sleep 4
  [ -e "$ST/HOLD" ] || { fail "setup: the stub did not set the flag"; return 1; }
  [ -z "$(starts_of s4p_on2a)" ] || { fail "boot_started_while_flag: s4p_on2a started at $(starts_of s4p_on2a)"; return 1; }
  command grep -q "parked before s4p_on2a: set during s4p_off2a by the stub" "$(SL series)" || { fail "park_place: $(command grep 'parked before' "$(SL series)" | head -1)"; return 1; }
  [ "$(tail -1 "$ST/series/done.txt")" = s4p_off2a ] && [ "$(lines "$ST/series/done.txt")" = 7 ] || { fail "not_recorded_at_park: done.txt ends '$(tail -1 "$ST/series/done.txt")' ($(lines "$ST/series/done.txt") lines)"; return 1; }
  [ -s "$P/out/det_s4p_off2a/synth_s4p_off2a.txt" ] || { fail "not_recorded_at_park: witness not moved"; return 1; }
  command grep -q "in-run preflight on s4p_off2a ok" "$(SL series)" || { fail "not_recorded_at_park: no in-run preflight line"; return 1; }
  P1=$(command grep -n "parked before s4p_on2a" "$(SL series)" | cut -d: -f1); F1=$(command grep -n "in-run preflight on s4p_off2a ok" "$(SL series)" | cut -d: -f1)
  [ -n "$P1" ] && [ -n "$F1" ] && [ "$F1" -lt "$P1" ] || { fail "order: in-run line $F1, park line $P1"; return 1; }
  unflag || { fail "unflag"; return 1; }
  wait_exit 200 || { fail "no_end_after_unflag"; return 1; }
  [ "$DRC" = 0 ] || { fail "rc: $DRC ($(cat "$ST/series/stop.txt"))"; return 1; }
  later "$(starts_of s4p_on2a)" "$TRM" || { fail "boot_started_while_flag: s4p_on2a before removal"; return 1; }
  [ "$(lines "$ST/series/done.txt")" = 16 ] || { fail "done"; return 1; }
  claim_story 2 && no_forbidden
}
case_park_releases() {   # the claim story of a mid-series park: release at park, none while parked, new id at resume
  make_tree "$RUN/park_releases_$2" series "$1" s4d2_run.sh
  : > "$CD/flag_during_s4p_off2a"
  start_drv series S4D2_HOLD_POLL_S=1
  wait_line "$(SL series)" "parked before s4p_on2a" 120 || { fail "never_parked"; return 1; }
  sleep 1
  command grep -q " RELEASE fx-1$" "$CD/releases.log" 2>/dev/null || { fail "no_park_release: fx-1 not released at the park"; return 1; }
  local i nrw; nrw=$(command grep -c ' renew ' "$CD/qr_calls.log")
  for i in 1 2 3 4; do   # while parked: no claim record, no renew, no claim call
    [ ! -s "$H/.claude/overseer/QUIET-REQUIRED" ] || { fail "claim_while_parked: $(cat "$H/.claude/overseer/QUIET-REQUIRED")"; return 1; }
    sleep 1; done
  [ "$(command grep -c ' renew ' "$CD/qr_calls.log")" = "$nrw" ] || { fail "renew_while_parked"; return 1; }
  [ "$(lines "$CD/claims.log")" = 1 ] || { fail "claim_while_parked: $(lines "$CD/claims.log") claims"; return 1; }
  unflag || { fail "unflag"; return 1; }
  wait_exit 200 || { fail "no_end"; return 1; }
  [ "$(lines "$CD/claims.log")" = 2 ] || { fail "no_new_claim: $(lines "$CD/claims.log") claim(s); $(cat "$ST/series/stop.txt")"; return 1; }
  [ "$DRC" = 0 ] || { fail "rc: $DRC ($(cat "$ST/series/stop.txt"))"; return 1; }
  later "$(ts_claim 2)" "$(ts_rel fx-1)" || { fail "order: new claim before the park release"; return 1; }
  later "$(starts_of s4p_on2a)" "$(ts_claim 2)" || { fail "order: boot s4p_on2a before the new claim"; return 1; }
  command grep -q "start s4p_on2a claim=fx-2" "$CD/stub_boots.log" || { fail "boot_claim: $(command grep s4p_on2a "$CD/stub_boots.log")"; return 1; }
  command grep -q "re-claimed before s4p_on2a: claim fx-2" "$(SL series)" || { fail "no_reclaim_line"; return 1; }
  [ "$(command grep ' release ' "$CD/qr_calls.log" | awk '{print $4}' | tr '\n' ' ')" = "fx-1 fx-2 " ] || { fail "release_calls: $(command grep ' release ' "$CD/qr_calls.log" | awk '{print $4}' | tr '\n' ' ')"; return 1; }
  [ -z "$(command grep ' renew ' "$CD/qr_calls.log" | awk -v t="$(ts_claim 2)" '$1 > t && $0 !~ /QR_CLAIM_ID=fx-2/')" ] || { fail "renew_after_resume_not_fx-2"; return 1; }
  claim_story 2 && no_forbidden
}
park_then() {   # <source> <case dir name> [env]: tree, flag before start, driver parked before s4p_probe (claim released)
  make_tree "$RUN/$2" probe "$1" s4d2_run.sh; shift 2
  echo "quiet please" > "$ST/HOLD"
  start_drv probe S4D2_HOLD_POLL_S=1 "$@"
  wait_line "$(SL probe)" "parked before s4p_probe:" 30 || fail "never_parked: $(tail -2 "$CD/driver.out" | tr '\n' ' ')"
}
case_reclaim_refused() {   # re-claim refused 3 times: stays parked (one log line), no boot unclaimed, then resumes
  park_then "$1" "reclaim_refused_$2" S4D2_RECLAIM_POLL_S=3 || return 1
  echo 3 > "$CD/claim_refuse_n"; sleep 1
  unflag || { fail "unflag"; return 1; }
  wait_exit 90 || { fail "no_end"; return 1; }
  [ "$DRC" = 0 ] || { fail "rc: $DRC ($(cat "$ST/probe/stop.txt"))"; return 1; }
  [ "$(command grep -c ' claim engineperf ' "$CD/qr_calls.log")" = 5 ] || { fail "claim_calls: $(command grep -c ' claim engineperf ' "$CD/qr_calls.log") (want 1 + 3 refused + 1)"; return 1; }
  [ "$(command grep -c 're-claim not granted, still parked' "$(SL probe)")" = 1 ] || { fail "reclaim_log_once: $(command grep -c 're-claim not granted' "$(SL probe)")"; return 1; }
  command grep -q ' want engineperf ' "$CD/qr_calls.log" || { fail "no_want_while_refused"; return 1; }
  local g; g=$(command grep ' claim engineperf ' "$CD/qr_calls.log" | tail -n +2 | awk 'NR > 1 {d = $1 - p; if (d < 1.5 || d > 5.5) print d} {p = $1}')   # RECLAIM_POLL_S 3 in whole seconds of date +%s: > 2 s real, plus box-check jitter
  [ -z "$g" ] || { fail "reclaim_interval: gaps between re-claim attempts $(echo $g) s (want RECLAIM_POLL_S 3 s, HOLD_POLL_S steps of 1 s)"; return 1; }
  command grep -q "re-claim not granted, still parked (no claim; next attempt in 3s)" "$(SL probe)" || { fail "reclaim_line_text"; return 1; }
  later "$(starts_of s4p_probe | head -1)" "$(ts_claim 2)" || { fail "boot_before_reclaim"; return 1; }
  command grep -Eq "holds 1 \(parked [0-9]+s, re-claims refused 3\)\. class=done" "$(SL probe)" || { fail "end_line: $(command grep 'end (probe)' "$(SL probe)")"; return 1; }
  claim_story 2 && no_forbidden
}
case_memory() {   # flag cleared 8 s after the last title sighting: no claim, no boot until its memory ran out; then resumes
  park_then "$1" "memory_$2" || return 1
  : > "$CD/title_on"
  wait_line "$(SL probe)" "seen while parked before s4p_probe .*: title: a protected title is playing" 15 || { fail "title_not_logged"; return 1; }
  sleep 2; mv "$CD/title_on" "$CD/title_off"; sleep 8
  unflag || { fail "unflag"; return 1; }
  echo "   (title memory: the library's BOX_LINGER_S, 180 s, fixed in box_preflight.sh: waiting it out)"
  wait_exit 260 || { fail "no_end"; return 1; }
  local ly; ly=$(tail -1 "$CD/title_yes.log")
  [ "$(lines "$CD/claims.log")" -ge 2 ] || { fail "no_new_claim: $(cat "$ST/probe/stop.txt")"; return 1; }
  later "$(ts_claim 2)" "$(( ly + 180 - 1 ))" || { fail "claim_before_memory_end: claim at $(ts_claim 2), last sighting $ly"; return 1; }
  [ "$DRC" = 0 ] || { fail "rc: $DRC ($(cat "$ST/probe/stop.txt"))"; return 1; }
  later "$(starts_of s4p_probe | head -1)" "$(( ly + 180 - 1 ))" || { fail "boot_before_memory_end"; return 1; }
  [ "$(command grep -c 'flag cleared; waiting out the title memory (1[5-7][0-9] s left)' "$(SL probe)")" = 1 ] || { fail "memory_log: $(command grep 'flag cleared' "$(SL probe)")"; return 1; }
  [ "$(lines "$ST/probe/done.txt")" = 1 ] || { fail "done"; return 1; }
  claim_story 2 && no_forbidden
}
case_title_still() {   # title still playing when the flag goes: parked (not stopped), resumes after it ends + memory
  park_then "$1" "title_still_$2" || return 1
  : > "$CD/title_on"
  wait_line "$(SL probe)" "seen while parked before s4p_probe .*: title:" 15 || { fail "title_not_logged"; return 1; }
  unflag || { fail "unflag"; return 1; }
  wait_line "$(SL probe)" "flag cleared; a protected title is still playing: still parked" 10 || { fail "no_still_playing_line: $(tail -2 "$(SL probe)" | tr '\n' ' ')"; return 1; }
  sleep 6
  kill -0 "$DPID" 2>/dev/null || { fail "stopped_on_title: $(cat "$ST/probe/stop.txt")"; return 1; }
  [ "$(lines "$CD/claims.log")" = 1 ] && [ ! -s "$CD/stub_boots.log" ] || { fail "claim_or_boot_while_playing"; return 1; }
  [ "$(command grep -c 'a protected title is still playing' "$(SL probe)")" = 1 ] || { fail "logged_more_than_once"; return 1; }
  mv "$CD/title_on" "$CD/title_off"
  wait_exit 260 || { fail "no_end"; return 1; }
  local ly; ly=$(tail -1 "$CD/title_yes.log")
  later "$(ts_claim 2)" "$(( ly + 180 - 1 ))" || { fail "claim_before_memory_end"; return 1; }
  [ "$DRC" = 0 ] || { fail "rc: $DRC ($(cat "$ST/probe/stop.txt"))"; return 1; }
  [ "$(lines "$ST/probe/done.txt")" = 1 ] || { fail "done"; return 1; }
  claim_story 2 && no_forbidden
}
case_signal() {   # <src> <SIG>: a signal while parked with no claim: finish(), nothing released after the park's release
  local sig=$2
  park_then "$1" "signal_${3:-$sig}" || return 1
  sleep 2; kill -"$sig" "$DPID"
  wait_exit 20 || { fail "no_exit_on_$sig: driver alive 20 s after $sig while parked"; return 1; }
  ! command grep -q 'RELEASE-NOOP\|RELEASE-NAME' "$CD/releases.log" || { fail "double_release: $(command grep -m1 'NOOP\|NAME' "$CD/releases.log")"; return 1; }
  [ "$(command grep -c ' release ' "$CD/qr_calls.log")" = 1 ] || { fail "double_release: $(command grep -c ' release ' "$CD/qr_calls.log") release calls"; return 1; }
  [ "$DRC" = 143 ] || { fail "rc: $DRC (want 143)"; return 1; }
  command grep -q "^class=box reason=cancelled by a signal ($sig) while parked before s4p_probe (no claim held)$" "$ST/probe/stop.txt" || { fail "stop: $(cat "$ST/probe/stop.txt")"; return 1; }
  command grep -q "no claim id held now (released at a park: fx-1; no re-claim granted since)" "$(SL probe)" || { fail "finish_does_not_say_so"; return 1; }
  command grep -Eq "end \(probe\): 0 boot\(s\) done, retries 0 of 1, holds 1 \(parked [0-9]+s, re-claims refused 0\)\. class=box" "$(SL probe)" || { fail "end_line"; return 1; }
  [ ! -s "$CD/stub_boots.log" ] || { fail "boot_started"; return 1; }
  claim_story 1 && no_forbidden
}
case_term() { case_signal "$1" TERM "$2"; }
case_int()  { case_signal "$1" INT "$2"; }
case_hup()  { case_signal "$1" HUP "$2"; }
case_retry() {   # s4p_o1 ends rc 4 and sets the flag: parked between it and s4p_o1_r1; s4p_s2 rc 7 ends the run (fault)
  make_tree "$RUN/retry" series "$1" s4d2_run.sh
  echo 4 > "$CD/rc_s4p_o1"; : > "$CD/flag_during_s4p_o1"; echo 7 > "$CD/rc_s4p_s2"
  start_drv series S4D2_HOLD_POLL_S=1
  wait_line "$(SL series)" "parked before" 90 || { fail "never_parked"; return 1; }
  sleep 3
  command grep -q "parked before s4p_o1_r1: set during s4p_o1 by the stub" "$(SL series)" || { fail "park_place"; return 1; }
  [ -z "$(starts_of s4p_o1_r1)" ] || { fail "boot_started_while_flag: s4p_o1_r1"; return 1; }
  local R1 P1; R1=$(command grep -n "the one retry of the series, as s4p_o1_r1" "$(SL series)" | cut -d: -f1); P1=$(command grep -n "parked before s4p_o1_r1" "$(SL series)" | cut -d: -f1)
  [ -n "$R1" ] && [ "$R1" -lt "$P1" ] || { fail "order: retry line $R1, park line $P1"; return 1; }
  unflag || { fail "unflag"; return 1; }
  wait_exit 90 || { fail "no_end"; return 1; }
  [ "$DRC" = 1 ] || { fail "rc: $DRC (want 1: the rc-7 terminator)"; return 1; }
  later "$(starts_of s4p_o1_r1)" "$TRM" || { fail "retry_before_unflag"; return 1; }
  [ "$(tr '\n' ' ' < "$ST/series/boots.txt")" = "s4p_s1 rc=0 s4p_o1 rc=4 s4p_o1_r1 rc=0 s4p_s2 rc=7 " ] || { fail "boots: $(tr '\n' ' ' < "$ST/series/boots.txt")"; return 1; }
  command grep -q "class=fault reason=boot s4p_s2 ended rc=7" "$ST/series/stop.txt" || { fail "stop: $(cat "$ST/series/stop.txt")"; return 1; }
  command grep -q "start s4p_o1_r1 claim=fx-2" "$CD/stub_boots.log" || { fail "retry_claim"; return 1; }
  claim_story 2 && no_forbidden
}
case_guard() {   # the fixture inputs are refused outside a marked fixture tree, and bad values are refused
  make_tree "$RUN/guard" probe "$1" s4d2_run.sh
  mv "$P/.s4d2-hold-fixture-root" "$CD/marker.moved"
  local v FXDL=0   # each input alone: no default deadline here
  for v in S4D2_HOLD_POLL_S=1 S4D2_RECLAIM_POLL_S=3 S4D2_HOLD_UNTIL_HHMM=2100; do
    start_drv probe "$v"; wait_exit 30 || { fail "no_end"; return 1; }
    [ "$DRC" = 2 ] && command grep -q "REFUSED: S4D2_HOLD_POLL_S / S4D2_RECLAIM_POLL_S / S4D2_HOLD_UNTIL_HHMM are set: honoured only in a fixture tree" "$CD/driver.out" || { fail "unmarked_not_refused: $v rc $DRC"; return 1; }
    [ ! -e "$ST/probe" ] || { fail "state_made"; return 1; }
  done
  mv "$CD/marker.moved" "$P/.s4d2-hold-fixture-root"
  start_drv probe S4D2_RECLAIM_POLL_S=0; wait_exit 30 || { fail "no_end"; return 1; }
  [ "$DRC" = 2 ] && command grep -q "REFUSED: RECLAIM_POLL_S '0' is not a positive number" "$CD/driver.out" || { fail "zero_not_refused: rc $DRC"; return 1; }
  [ ! -e "$ST/probe" ] && [ ! -e "$H/.claude/overseer/QUIET-REQUIRED" ] || { fail "state_or_claim_made"; return 1; }
}

cap_target() {   # sets TGT: the start of the minute that contains now + 90 s (31-90 s ahead), and TGT_HHMM
  TGT=$(( ($(date +%s) + 90) / 60 * 60 )); TGT_HHMM=$(date -d "@$TGT" +%H%M); }
cap_stop_check() {   # <expected flag part of the reason>: stop at HOLD_UNTIL (not before, within 5 s), reason, nothing double
  local hm="${TGT_HHMM:0:2}:${TGT_HHMM:2:2}" tx
  command grep -q "until $(date -d "@$TGT" '+%F %T'))" "$(SL probe)" || { fail "until_logged: $(command grep 'parked before' "$(SL probe)")"; return 1; }
  wait_exit 130 || { fail "no_stop_at_cap: driver still parked $(( $(date +%s) - TGT ))s after HOLD_UNTIL"; return 1; }
  tx=$(stat -c %Y "$ST/probe/stop.txt")
  [ "$tx" -ge "$TGT" ] || { fail "stopped_before_cap: stop.txt at $tx, HOLD_UNTIL $TGT"; return 1; }
  [ "$tx" -le $(( TGT + 5 )) ] || { fail "stopped_late: stop.txt at $tx, HOLD_UNTIL $TGT"; return 1; }
  [ "$DRC" = 1 ] || { fail "rc: $DRC"; return 1; }
  command grep -Eq "^class=box reason=hold reached $hm \(HOLD_UNTIL\) before s4p_probe \(parked [0-9]+s; $1\)$" "$ST/probe/stop.txt" || { fail "stop: $(cat "$ST/probe/stop.txt")"; return 1; }
  [ "$(command grep -c ' release ' "$CD/qr_calls.log")" = 1 ] || { fail "double_release: $(command grep -c ' release ' "$CD/qr_calls.log") release calls"; return 1; }
  [ ! -s "$CD/stub_boots.log" ] || { fail "boot_started"; return 1; }
  claim_story 1 && no_forbidden; }
case_cap_flagged() {   # HOLD_UNTIL reached while the flag is still there
  cap_target; park_then "$1" "cap_flagged_$2" S4D2_HOLD_UNTIL_HHMM="$TGT_HHMM" || return 1
  cap_stop_check "flag present: quiet please"; }
case_cap_title() {   # HOLD_UNTIL reached during the title wait (flag gone, title still playing)
  cap_target; park_then "$1" "cap_title_$2" S4D2_HOLD_UNTIL_HHMM="$TGT_HHMM" || return 1
  : > "$CD/title_on"; wait_line "$(SL probe)" "seen while parked before s4p_probe .*: title:" 15 || { fail "title_not_logged"; return 1; }
  unflag || { fail "unflag"; return 1; }
  cap_stop_check "flag gone; title-playing"; }
case_cap_reclaim() {   # HOLD_UNTIL reached during the re-claim wait (every claim refused); no queue entry left
  cap_target; park_then "$1" "cap_reclaim_$2" S4D2_HOLD_UNTIL_HHMM="$TGT_HHMM" S4D2_RECLAIM_POLL_S=5 || return 1
  : > "$CD/claim_refuse_always"; unflag || { fail "unflag"; return 1; }
  cap_stop_check "flag gone; reclaim" || return 1
  command grep -q "no claim carrying .* found: nothing released" "$(SL probe)" || fail "finish_says_nothing"; }
case_cap_tomorrow() {   # a park starting at or after HH:MM: HOLD_UNTIL is tomorrow's; it does not stop today
  [ "$(date +%S)" -ge 55 ] && sleep 6   # not across a minute boundary
  local hhmm hm pd want; hhmm=$(date +%H%M); hm="${hhmm:0:2}:${hhmm:2:2}"
  park_then "$1" "cap_tomorrow_$2" S4D2_HOLD_UNTIL_HHMM="$hhmm" || return 1
  sleep 5
  kill -0 "$DPID" 2>/dev/null || { fail "stopped_today: $(cat "$ST/probe/stop.txt")"; return 1; }
  pd=$(command grep 'parked before s4p_probe:' "$(SL probe)" | head -1 | cut -d' ' -f1)
  want="$(date -d "$pd 12:00 + 1 day" +%F) $hm:00"
  command grep -q "until $want)" "$(SL probe)" || { fail "until_not_tomorrow: $(command grep 'parked before' "$(SL probe)") (want until $want)"; return 1; }
  kill -TERM "$DPID"; wait_exit 20 || { fail "no_exit_on_term"; return 1; }
  [ "$DRC" = 143 ] || { fail "rc: $DRC"; return 1; }
  claim_story 1 && no_forbidden; }
case_hhmm_values() {   # 2400 0960 930 abc and empty are refused before anything; 0000 and 0930 pass the start checks
  make_tree "$RUN/hhmm_values" probe "$1" s4d2_run.sh
  local v
  for v in 2400 0960 930 abc ''; do
    env -i HOME="$H" PATH="$H/bin:/usr/bin:/bin" LC_ALL=C S4D2_HOLD_UNTIL_HHMM="$v" nice -n 19 bash "$DRV" probe </dev/null > "$CD/driver_$v.out" 2>&1; DRC=$?
    [ "$DRC" = 2 ] && command grep -q "REFUSED: HOLD_UNTIL_HHMM '$v' is not" "$CD/driver_$v.out" || { fail "hhmm_accepted: '$v' rc $DRC $(head -1 "$CD/driver_$v.out")"; return 1; }
    [ ! -e "$ST/probe" ] && [ ! -e "$H/.claude/overseer/QUIET-REQUIRED" ] || { fail "state_or_claim_made: '$v'"; return 1; }
  done
  for v in 0000 0930; do
    env -i HOME="$H" PATH="$H/bin:/usr/bin:/bin" LC_ALL=C S4D2_HOLD_UNTIL_HHMM="$v" nice -n 19 bash "$DRV" probe --preflight-only </dev/null > "$CD/driver_$v.out" 2>&1; DRC=$?
    [ "$DRC" = 0 ] && command grep -q "^preflight ok (probe)" "$CD/driver_$v.out" || { fail "hhmm_refused: '$v' rc $DRC $(head -2 "$CD/driver_$v.out" | tr '\n' ' ')"; return 1; }
  done
  [ ! -e "$ST/probe" ] || { fail "state_made_by_preflight"; return 1; }
  no_forbidden; }
case_reflag() {   # the flag set again during the re-claim wait: back to the flagged state, no claim attempts; then resumes
  park_then "$1" "reflag_$2" S4D2_RECLAIM_POLL_S=4 || return 1
  : > "$CD/claim_refuse_always"; unflag || { fail "unflag"; return 1; }
  wait_line "$(SL probe)" "re-claim not granted, still parked" 15 || { fail "no_refusal_line"; return 1; }
  WANTSEEN=0; wait_line "$H/.claude/overseer/QUIET-QUEUE" "^engineperf " 5 && WANTSEEN=1
  echo "back in VR" > "$ST/HOLD"; sleep 2   # > one HOLD_POLL_S step: the driver has seen the flag
  local c1; c1=$(command grep -c ' claim engineperf ' "$CD/qr_calls.log")
  sleep 9   # > 2 x RECLAIM_POLL_S
  [ "$(command grep -c ' claim engineperf ' "$CD/qr_calls.log")" = "$c1" ] || { fail "claim_while_reflagged: $(( $(command grep -c ' claim engineperf ' "$CD/qr_calls.log") - c1 )) attempt(s) with the flag set"; return 1; }
  [ "$(command grep -c 'flag set again while waiting for a re-claim: parked as before (no claim attempts)' "$(SL probe)")" = 1 ] || { fail "no_reflag_line"; return 1; }
  [ "$WANTSEEN" = 1 ] || { fail "setup: no queue entry after the refused re-claim"; return 1; }
  ! command grep -q '^engineperf ' "$H/.claude/overseer/QUIET-QUEUE" 2>/dev/null || { fail "want_left_when_flagged: $(cat "$H/.claude/overseer/QUIET-QUEUE")"; return 1; }
  command grep -q "withdrew the queue entry under engineperf" "$(SL probe)" || { fail "no_withdraw_line"; return 1; }
  mv "$CD/claim_refuse_always" "$CD/claim_refuse_always.off"; unflag || { fail "unflag2"; return 1; }
  wait_exit 60 || { fail "no_end"; return 1; }
  [ "$DRC" = 0 ] || { fail "rc: $DRC ($(cat "$ST/probe/stop.txt"))"; return 1; }
  later "$(ts_claim 2)" "$TRM" || { fail "claim_before_second_unflag"; return 1; }
  [ "$(lines "$ST/probe/done.txt")" = 1 ] || { fail "done"; return 1; }
  claim_story 2 && no_forbidden; }
case_term_reclaim_wait() {   # TERM between two re-claim attempts (RECLAIM_POLL_S 60, the default) is answered at once
  park_then "$1" "term_reclaim_$2" || return 1
  : > "$CD/claim_refuse_always"; unflag || { fail "unflag"; return 1; }
  wait_line "$(SL probe)" "re-claim not granted, still parked \(no claim; next attempt in 60s\)" 15 || { fail "no_refusal_line"; return 1; }
  sleep 2; local t0; t0=$(date +%s); kill -TERM "$DPID"
  wait_exit 20 || { fail "slow_signal: alive 20 s after TERM"; return 1; }
  [ $(( $(date +%s) - t0 )) -le 4 ] || { fail "slow_signal: $(( $(date +%s) - t0 )) s after TERM"; return 1; }
  [ "$DRC" = 143 ] || { fail "rc: $DRC"; return 1; }
  [ "$(command grep -c ' claim engineperf ' "$CD/qr_calls.log")" = 2 ] || { fail "claim_calls: $(command grep -c ' claim engineperf ' "$CD/qr_calls.log") (want 2)"; return 1; }
  claim_story 1 && no_forbidden; }

case_grant_reflag() {   # M-1: the flag comes back while the re-claim is granted: that claim released, no boot; then resumes
  park_then "$1" "grant_reflag_$2" S4D2_RECLAIM_POLL_S=3 || return 1
  : > "$CD/flag_on_claim"; unflag || { fail "unflag"; return 1; }
  wait_line "$CD/tool_flags.log" "flag_set claim fx-2" 20 || { fail "setup: the tool did not set the flag"; return 1; }
  sleep 8
  [ ! -s "$CD/stub_boots.log" ] || { fail "boot_started_while_flag: $(head -1 "$CD/stub_boots.log")"; return 1; }
  command grep -q "flag set again during the re-claim before s4p_probe: the new claim fx-2 is released, parked as before" "$(SL probe)" || { fail "grant_check: no release of the new claim at once ($(command grep -E 'flag present after|re-claimed' "$(SL probe)" | head -2 | tr '\n' ' '))"; return 1; }
  command grep -q " RELEASE fx-2$" "$CD/releases.log" || { fail "new_claim_not_released"; return 1; }
  [ ! -s "$H/.claude/overseer/QUIET-REQUIRED" ] || { fail "claim_while_parked"; return 1; }
  unflag || { fail "unflag2"; return 1; }
  wait_exit 60 || { fail "no_end"; return 1; }
  [ "$DRC" = 0 ] || { fail "rc: $DRC ($(cat "$ST/probe/stop.txt"))"; return 1; }
  later "$(starts_of s4p_probe | head -1)" "$TRM" || { fail "boot_started_while_flag: before the second removal"; return 1; }
  command grep -q "start s4p_probe claim=fx-3" "$CD/stub_boots.log" || { fail "boot_claim"; return 1; }
  [ "$(lines "$ST/probe/done.txt")" = 1 ] || { fail "done"; return 1; }
  claim_story 3 && no_forbidden; }
case_gates_flag() {   # M-1: the flag set during the gates (by the renewal): no boot, back to the hold; then resumes
  make_tree "$RUN/gates_flag_$2" probe "$1" s4d2_run.sh
  : > "$CD/flag_on_renew"
  start_drv probe S4D2_HOLD_POLL_S=1
  local i; for ((i = 0; i < 150; i++)); do   # s4d2's probe has ONE boot: a boot instead of the park must be seen as such
    command grep -q "parked before s4p_probe" "$(SL probe)" 2>/dev/null && break; [ -s "$CD/stub_boots.log" ] && break; sleep 0.2; done
  sleep 3
  [ ! -s "$CD/stub_boots.log" ] || { fail "boot_started_while_flag: $(head -1 "$CD/stub_boots.log")"; return 1; }
  command grep -q "parked before s4p_probe" "$(SL probe)" || { fail "never_parked: $(tail -2 "$CD/driver.out" | tr '\n' ' ')"; return 1; }
  local G P1; G=$(command grep -n "flag present after the gates of s4p_probe (claim fx-1 renewed by them): not booted; back to the hold" "$(SL probe)" | cut -d: -f1)
  P1=$(command grep -n "parked before s4p_probe: set during the gates by the tool" "$(SL probe)" | cut -d: -f1)
  [ -n "$G" ] && [ -n "$P1" ] && [ "$G" -lt "$P1" ] || { fail "log_order: gates line $G, park line $P1"; return 1; }
  command grep -q " RELEASE fx-1$" "$CD/releases.log" || { fail "no_park_release"; return 1; }
  unflag || { fail "unflag"; return 1; }
  wait_exit 60 || { fail "no_end"; return 1; }
  [ "$DRC" = 0 ] || { fail "rc: $DRC ($(cat "$ST/probe/stop.txt"))"; return 1; }
  later "$(starts_of s4p_probe | head -1)" "$TRM" || { fail "boot_started_while_flag: before the removal"; return 1; }
  [ "$(lines "$ST/probe/done.txt")" = 1 ] || { fail "done"; return 1; }
  claim_story 2 && no_forbidden; }
case_release_hang() {   # M-6: the tool hangs on the park's release: the park's stop within the bound (no signal)
  make_tree "$RUN/release_hang_$2" probe "$1" s4d2_run.sh
  : > "$CD/release_hang"; echo "quiet please" > "$ST/HOLD"
  start_drv probe S4D2_HOLD_POLL_S=1
  wait_line "$CD/tool_flags.log" "hang release fx-1" 30 || { fail "setup: no hanging release"; return 1; }
  local t0; t0=$(date +%s)
  wait_exit 80 || { fail "no_stop_within_bound: alive $(( $(date +%s) - t0 ))s after the release call hung"; return 1; }
  [ "$DRC" = 1 ] || { fail "rc: $DRC"; return 1; }
  command grep -q "^class=box reason=parked before s4p_probe: claim fx-1 still live after its release at the park (rc 124)$" "$ST/probe/stop.txt" || { fail "stop: $(cat "$ST/probe/stop.txt")"; return 1; }
  command grep -q " RELEASE fx-1$" "$CD/releases.log" || { fail "not_released_at_finish"; return 1; }
  [ ! -s "$CD/stub_boots.log" ] || { fail "boot_started"; return 1; }
  claim_story 1 && no_forbidden; }
case_release_hang_term() {   # M-6: TERM while the park's release hangs: answered within the bound, the claim released at finish
  make_tree "$RUN/release_hang_term_$2" probe "$1" s4d2_run.sh
  : > "$CD/release_hang"; echo "quiet please" > "$ST/HOLD"
  start_drv probe S4D2_HOLD_POLL_S=1
  wait_line "$CD/tool_flags.log" "hang release fx-1" 30 || { fail "setup: no hanging release"; return 1; }
  sleep 2; local t0; t0=$(date +%s); kill -TERM "$DPID"
  wait_exit 80 || { fail "no_stop_within_bound: alive $(( $(date +%s) - t0 ))s after TERM"; return 1; }
  [ "$DRC" = 143 ] || { fail "rc: $DRC"; return 1; }
  command grep -q "^class=box reason=cancelled by a signal while parked before s4p_probe$" "$ST/probe/stop.txt" || { fail "stop: $(cat "$ST/probe/stop.txt")"; return 1; }
  command grep -q " RELEASE fx-1$" "$CD/releases.log" || { fail "not_released_at_finish"; return 1; }
  claim_story 1 && no_forbidden; }
case_claim_hang() {   # M-6: the tool hangs on the re-claim (after making a claim): refused attempt, that claim released, no orphan
  park_then "$1" "claim_hang_$2" S4D2_RECLAIM_POLL_S=3 || return 1
  : > "$CD/claim_hang"; unflag || { fail "unflag"; return 1; }
  wait_line "$CD/tool_flags.log" "hang claim fx-2" 20 || { fail "setup: no hanging claim"; return 1; }
  local t0; t0=$(date +%s)
  wait_line "$(SL probe)" "claim call gave no answer within 60s \(counted as refused\)" 80 || { fail "claim_not_bounded: no timeout $(( $(date +%s) - t0 ))s after the hang"; return 1; }
  wait_exit 60 || { fail "no_end"; return 1; }
  [ ! -e "$CD/anomaly.log" ] || { fail "orphan_claim: $(head -1 "$CD/anomaly.log") (the timed-out call's claim was still live)"; return 1; }
  [ "$DRC" = 0 ] || { fail "rc: $DRC ($(cat "$ST/probe/stop.txt"))"; return 1; }
  command grep -q "re-claim call timed out but made a claim carrying s4d2-probe-.*: released by name (the only claim under engineperf)" "$(SL probe)" || { fail "orphan_not_released: $(command grep 'timed out' "$(SL probe)")"; return 1; }
  [ "$(command grep -c 'RELEASE-NAME' "$CD/releases.log")" = 1 ] || { fail "name_releases: $(command grep -c 'RELEASE-NAME' "$CD/releases.log")"; return 1; }
  ! command grep -q 'QR_CLAIM_ID=fx-2\| release engineperf fx-2' "$CD/qr_calls.log" || { fail "timed_out_id_adopted: fx-2 renewed or released by id"; return 1; }
  command grep -q "start s4p_probe claim=fx-3" "$CD/stub_boots.log" || { fail "boot_claim: $(head -1 "$CD/stub_boots.log")"; return 1; }
  command grep -Eq "holds 1 \(parked [0-9]+s, re-claims refused 1\)\. class=done" "$(SL probe)" || { fail "end_line: $(command grep 'end (probe)' "$(SL probe)")"; return 1; }
  [ "$(command grep -c ' RELEASE fx-' "$CD/releases.log")" = 2 ] && command grep -q ' RELEASE fx-1$' "$CD/releases.log" && command grep -q ' RELEASE fx-3$' "$CD/releases.log" || { fail "releases: $(tr '\n' ' ' < "$CD/releases.log")"; return 1; }
  queue_clean && no_forbidden; }
case_foreign_id() {   # N-1: a refused re-claim prints a foreign "claim-id: fx-99": never adopted, never released
  park_then "$1" "foreign_id_$2" S4D2_RECLAIM_POLL_S=3 || return 1
  : > "$CD/refuse_prints_id"; : > "$CD/claim_refuse_always"; unflag || { fail "unflag"; return 1; }
  wait_line "$(SL probe)" "re-claim not granted, still parked" 15 || { fail "no_refusal_line"; return 1; }
  sleep 4
  command grep -q '^claim-id: fx-99' "$ST/probe/claim_calls.txt" || { fail "setup: fx-99 not in claim_calls.txt"; return 1; }
  kill -TERM "$DPID"; wait_exit 20 || { fail "no_exit_on_TERM"; return 1; }
  [ "$DRC" = 143 ] || { fail "rc: $DRC"; return 1; }
  ! command grep -q 'fx-99' "$CD/qr_calls.log" || { fail "foreign_id_released: $(command grep -m1 'fx-99' "$CD/qr_calls.log")"; return 1; }
  command grep -q "no claim carrying s4d2-probe-.* found: nothing released" "$(SL probe)" || { fail "finish_line"; return 1; }
  claim_story 1 && no_forbidden; }
case_flag_kind() {   # N-4: a FIFO, a directory, a dangling link as the flag: present, no reason, no hang; resumes
  local kind=${2##*_}
  make_tree "$RUN/flag_kind_${2}" probe "$1" s4d2_run.sh
  case "$kind" in
    fifo) mkfifo "$ST/HOLD" ;; dir) mkdir "$ST/HOLD" ;; link) ln -s "$CD/no-such-file" "$ST/HOLD" ;; *) fail "setup: kind $kind"; return 1 ;;
  esac
  start_drv probe S4D2_HOLD_POLL_S=1
  wait_line "$(SL probe)" "parked before s4p_probe: \(no reason in the flag file\) \(hold 1;" 30 || { fail "not_parked_as_present: $(tail -2 "$CD/driver.out" | tr '\n' ' ')"; return 1; }
  sleep 3
  kill -0 "$DPID" 2>/dev/null || { fail "died: $(cat "$ST/probe/stop.txt")"; return 1; }
  [ ! -s "$CD/stub_boots.log" ] || { fail "boot_started_while_flag"; return 1; }
  unflag || { fail "unflag"; return 1; }
  wait_exit 60 || { fail "no_end"; return 1; }
  [ "$DRC" = 0 ] || { fail "rc: $DRC ($(cat "$ST/probe/stop.txt"))"; return 1; }
  later "$(starts_of s4p_probe | head -1)" "$TRM" || { fail "boot_before_unflag"; return 1; }
  claim_story 2 && no_forbidden; }
case_clock_back() {   # N-5: the clock stepped back 1 h during the re-claim wait: attempts go on; parked seconds never negative
  park_then "$1" "clock_back_$2" S4D2_RECLAIM_POLL_S=3 || return 1
  : > "$CD/claim_refuse_always"; unflag || { fail "unflag"; return 1; }
  wait_line "$(SL probe)" "re-claim not granted, still parked" 15 || { fail "no_refusal_line"; return 1; }
  sleep 1; echo 3600 > "$CD/date_back"
  local c1; c1=$(command grep -c ' claim engineperf ' "$CD/qr_calls.log")
  sleep 8
  [ "$(command grep -c ' claim engineperf ' "$CD/qr_calls.log")" -gt "$c1" ] || { fail "no_reclaim_after_clock_step: no attempt in 8 s after the step (RECLAIM_POLL_S 3)"; return 1; }
  mv "$CD/claim_refuse_always" "$CD/claim_refuse_always.off"
  wait_exit 60 || { fail "no_end"; return 1; }
  [ "$DRC" = 0 ] || { fail "rc: $DRC ($(cat "$ST/probe/stop.txt"))"; return 1; }
  command grep -q "unparked before s4p_probe (flag gone, re-claimed fx-2) after 0s (hold 1; parked 0s in all)" "$(SL probe)" || { fail "negative_parked: $(command grep unparked "$(SL probe)")"; return 1; }
  claim_story 2 && no_forbidden; }
case_lib_var() {   # M-5: a library without BOX_LINGER_S refuses at the start (no state, no claim)
  make_tree "$RUN/lib_var_$2" probe "$1" s4d2_run.sh
  local L=$P/wt-render-split/perf-harness/common/box_preflight.sh
  sed -i '/^BOX_LINGER_S=180 /d' "$L"
  command grep -q '^BOX_LINGER_S=' "$L" && { fail "setup: BOX_LINGER_S still in the lib copy"; return 1; }
  sed -i "s/^\(BOXLIB_SHA=\)[0-9a-f]\{64\}/\1$(sha256sum < "$L" | cut -d' ' -f1)/" "$DRV"
  start_drv probe S4D2_HOLD_POLL_S=1; wait_exit 30 || { fail "no_end"; return 1; }
  command grep -q "does not define BOX_LINGER_S" "$CD/driver.out" || { fail "lib_var_not_refused: rc $DRC $(tail -2 "$CD/driver.out" | tr '\n' ' ')"; return 1; }
  [ "$DRC" = 2 ] || { fail "rc: $DRC"; return 1; }
  [ ! -e "$ST/probe" ] && [ ! -e "$CD/claims.log" ] || { fail "state_or_claim_made"; return 1; }
  no_forbidden; }

case_finish_hang() {   # finish()'s own release, bounded (s4d2 only): the tool hangs for good on every release; no hold
  make_tree "$RUN/finish_hang_$2" probe "$1" s4d2_run.sh
  : > "$CD/release_hang_always"
  start_drv probe
  wait_line "$CD/tool_flags.log" "hang release fx-1" 90 || { fail "setup: no hanging release ($(tail -2 "$CD/driver.out" | tr '\n' ' '))"; return 1; }
  local t0; t0=$(date +%s)
  wait_exit 80 || { fail "finish_not_bounded: alive $(( $(date +%s) - t0 ))s after the release call hung"; return 1; }
  [ "$DRC" = 0 ] || { fail "rc: $DRC ($(cat "$ST/probe/stop.txt"))"; return 1; }
  command grep -q "claim fx-1 NOT released: the claim tool gave no answer within 60s; it expires by itself (<= 60 min)" "$(SL probe)" || { fail "no_named_line: $(command grep -E 'released|NOT' "$(SL probe)" | tail -2 | tr '\n' ' ')"; return 1; }
  command grep -q "end (probe): 1 boot(s) done" "$(SL probe)" || { fail "no_end_line"; return 1; }
  command grep -q "EnginePerf s4d2 probe: ended" "$CD/notify.log" || { fail "no_notify"; return 1; }
  [ "$(lines "$ST/probe/done.txt")" = 1 ] || { fail "done"; return 1; }
  no_forbidden; }

# ---- CodeRabbit 2026-11-28 ----
case_late_grant() {   # a re-claim begun before HOLD_UNTIL and granted after it: box stop, no boot, that claim released by its id
  cap_target; park_then "$1" "late_grant_$2" S4D2_HOLD_UNTIL_HHMM="$TGT_HHMM" || return 1
  local hm="${TGT_HHMM:0:2}:${TGT_HHMM:2:2}" cs
  echo $(( TGT + 3 )) > "$CD/claim_slow"   # the granted claim call returns 3 s after HOLD_UNTIL (well inside its 60-s bound)
  while [ "$(date +%s)" -lt $(( TGT - 20 )) ]; do sleep 0.5; done
  unflag || { fail "unflag"; return 1; }
  wait_line "$CD/tool_flags.log" "slow claim fx-2 until" 20 || { fail "setup: no slow re-claim ($(tail -2 "$(SL probe)" | tr '\n' ' '))"; return 1; }
  cs=$(awk '/slow claim fx-2 until/ {print $1}' "$CD/tool_flags.log")
  later "$TGT" "$cs" || { fail "setup: the re-claim began after HOLD_UNTIL ($cs >= $TGT)"; return 1; }
  wait_exit 90 || { fail "no_stop: alive after the late grant"; return 1; }
  [ ! -s "$CD/stub_boots.log" ] || { fail "late_grant_used: $(head -1 "$CD/stub_boots.log") (HOLD_UNTIL $TGT)"; return 1; }
  [ "$DRC" = 1 ] || { fail "rc: $DRC"; return 1; }
  command grep -q "^class=box reason=hold reached $hm (HOLD_UNTIL) before s4p_probe: the re-claim fx-2 was granted only after it (not used; released by the stop)$" "$ST/probe/stop.txt" || { fail "stop: $(cat "$ST/probe/stop.txt")"; return 1; }
  command grep -q " RELEASE fx-2$" "$CD/releases.log" || { fail "late_grant_not_released"; return 1; }
  claim_story 2 && no_forbidden; }
case_parked_engine() {   # TERM while parked mid-series, another job's engine (a stub) in run/prefix: not checked, not killed
  make_tree "$RUN/parked_engine_$2" series "$1" s4d2_run.sh
  : > "$CD/flag_during_s4p_off2a"
  start_drv series S4D2_HOLD_POLL_S=1
  wait_line "$(SL series)" "parked before s4p_on2a" 120 || { fail "never_parked"; return 1; }
  cp /usr/bin/sleep "$CD/wine-fx-engine" || { fail "setup: cp"; return 1; }   # a binary whose path names wine (the lib's engine test)
  env WINEPREFIX="$P/run/prefix" "$CD/wine-fx-engine" 300 </dev/null >/dev/null 2>&1 &
  local ep=$! est; disown "$ep" 2>/dev/null; est=$(st_of "$ep"); FXPIDS="$FXPIDS"$'\n'"$ep $est"; echo "$ep" > "$CD/fake_engine_pid"
  wait_line "$(SL series)" "seen while parked before s4p_on2a .*: engine: " 15 || { fail "setup: the stub engine was not seen ($(tail -2 "$(SL series)" | tr '\n' ' '))"; return 1; }
  kill -TERM "$DPID"
  wait_exit 90 || { fail "no_exit_on_TERM"; return 1; }
  ! command grep -q 'wineserver' "$CD/forbidden.log" 2>/dev/null || { fail "engine_touched_while_parked: $(command grep -m1 wineserver "$CD/forbidden.log")"; return 1; }
  [ "$(st_of "$ep")" = "$est" ] || { fail "engine_gone: the other job's stub engine $ep ended"; return 1; }
  [ "$DRC" = 143 ] || { fail "rc: $DRC"; return 1; }
  command grep -q "^class=box reason=cancelled by a signal (TERM) while parked before s4p_on2a (no claim held)$" "$ST/series/stop.txt" || { fail "stop: $(cat "$ST/series/stop.txt")"; return 1; }
  command grep -q "stopped while parked before s4p_on2a: run/prefix not checked, no engine touched" "$(SL series)" || { fail "no_parked_line"; return 1; }
  claim_story 1 && no_forbidden; }
case_term_grant() {   # TERM held during a GRANTED re-claim, another engineperf claim live: ours released by its id (not by name)
  park_then "$1" "term_grant_$2" S4D2_RECLAIM_POLL_S=3 || return 1
  echo $(( $(date +%s) + 8 )) > "$CD/claim_slow"; : > "$CD/claim_foreign"
  unflag || { fail "unflag"; return 1; }
  wait_line "$CD/tool_flags.log" "slow claim fx-2 until" 20 || { fail "setup: no slow re-claim"; return 1; }
  [ -s "$H/.claude/overseer/QUIET-REQUIRED-2" ] || { fail "setup: no foreign engineperf claim"; return 1; }
  kill -TERM "$DPID"
  wait_exit 40 || { fail "no_exit_on_TERM"; return 1; }
  command grep -q " RELEASE fx-2$" "$CD/releases.log" || { fail "grant_not_released: $(command grep -E 'NOT released|released' "$(SL probe)" | tail -1)"; return 1; }
  [ "$DRC" = 143 ] || { fail "rc: $DRC"; return 1; }
  command grep -q "^class=box reason=cancelled by a signal while parked before s4p_probe$" "$ST/probe/stop.txt" || { fail "stop: $(cat "$ST/probe/stop.txt")"; return 1; }
  [ ! -s "$CD/stub_boots.log" ] || { fail "boot_started"; return 1; }
  claim_story 2 && no_forbidden; }
case_preflight_flag() {   # the flag back during the re-claim's box checks: no claim call, no want; then resumes
  park_then "$1" "preflight_flag_$2" S4D2_RECLAIM_POLL_S=3 || return 1
  echo 1 > "$CD/claim_refuse_n"; unflag || { fail "unflag"; return 1; }
  wait_line "$(SL probe)" "re-claim not granted, still parked" 15 || { fail "setup: no refusal line"; return 1; }
  local c1 w1; c1=$(command grep -c ' claim engineperf ' "$CD/qr_calls.log"); w1=$(command grep -c ' want engineperf ' "$CD/qr_calls.log")
  : > "$CD/flag_on_pgrep_f"
  wait_line "$CD/tool_flags.log" "flag_set pgrep" 15 || { fail "setup: the flag was not set during the box checks"; return 1; }
  sleep 3
  [ "$(command grep -c ' claim engineperf ' "$CD/qr_calls.log")" = "$c1" ] || { fail "claim_after_box_check_flag: $(( $(command grep -c ' claim engineperf ' "$CD/qr_calls.log") - c1 )) claim call(s) with the flag back"; return 1; }
  [ "$(command grep -c ' want engineperf ' "$CD/qr_calls.log")" = "$w1" ] || { fail "want_after_box_check_flag"; return 1; }
  command grep -q "flag set again during the box checks of the re-claim before s4p_probe: no claim made, parked as before" "$(SL probe)" || { fail "no_line"; return 1; }
  unflag || { fail "unflag2"; return 1; }
  wait_exit 60 || { fail "no_end"; return 1; }
  [ "$DRC" = 0 ] || { fail "rc: $DRC ($(cat "$ST/probe/stop.txt"))"; return 1; }
  later "$(starts_of s4p_probe | head -1)" "$TRM" || { fail "boot_before_unflag"; return 1; }
  claim_story 2 && no_forbidden; }
withdraw_setup() {   # <src> <case dir> <trigger>: parked, a refused re-claim left our want, then the flag again with <trigger> armed
  park_then "$1" "$2" S4D2_RECLAIM_POLL_S=4 || return 1
  : > "$CD/claim_refuse_always"; unflag || { fail "unflag"; return 1; }
  wait_line "$(SL probe)" "re-claim not granted, still parked" 15 || { fail "setup: no refusal line"; return 1; }
  wait_line "$H/.claude/overseer/QUIET-QUEUE" "^engineperf " 5 || { fail "setup: no queue entry"; return 1; }
  : > "$CD/$3"; echo "back in VR" > "$ST/HOLD"
  wait_line "$CD/tool_flags.log" "hang withdraw" 15 || { fail "setup: no hanging withdraw"; return 1; }
  wait_line "$(SL probe)" "queue entry under engineperf NOT withdrawn: the claim tool gave no answer within 60s \(kept pending" 80 || { fail "withdraw_not_bounded"; return 1; }
}
case_withdraw_hang() {   # a withdraw that times out stays pending: retried at the next flagged poll, the entry goes
  withdraw_setup "$1" "withdraw_hang_$2" withdraw_hang || return 1
  wait_line "$(SL probe)" "withdrew the queue entry under engineperf" 10 || { fail "want_left_after_timeout: no retry ($(cat "$H/.claude/overseer/QUIET-QUEUE" 2>/dev/null))"; return 1; }
  ! command grep -q '^engineperf ' "$H/.claude/overseer/QUIET-QUEUE" || { fail "want_left_after_timeout: $(cat "$H/.claude/overseer/QUIET-QUEUE")"; return 1; }
  [ "$(command grep -c ' withdraw engineperf' "$CD/qr_calls.log")" = 2 ] || { fail "withdraw_calls: $(command grep -c ' withdraw engineperf' "$CD/qr_calls.log") (want 2)"; return 1; }
  kill -TERM "$DPID"; wait_exit 20 || { fail "no_exit_on_TERM"; return 1; }
  [ "$DRC" = 143 ] || { fail "rc: $DRC"; return 1; }
  claim_story 1 && no_forbidden; }
case_withdraw_replaced() {   # the timed-out withdraw removed our entry and another job's want took its place: the retry leaves it
  withdraw_setup "$1" "withdraw_replaced_$2" withdraw_hang_replace || return 1
  sleep 3
  command grep -q '^engineperf 1000000000 ' "$H/.claude/overseer/QUIET-QUEUE" && [ "$(command grep -c ' withdraw engineperf' "$CD/qr_calls.log")" = 1 ] \
    || { fail "replacement_withdrawn: queue '$(cat "$H/.claude/overseer/QUIET-QUEUE" 2>/dev/null)', $(command grep -c ' withdraw engineperf' "$CD/qr_calls.log") withdraw call(s)"; return 1; }
  command grep -q "queue entry under engineperf NOT withdrawn on the retry: it is not the line this run's want wrote" "$(SL probe)" || { fail "no_ownership_line"; return 1; }
  kill -TERM "$DPID"; wait_exit 20 || { fail "no_exit_on_TERM"; return 1; }
  [ "$DRC" = 143 ] || { fail "rc: $DRC"; return 1; }
  [ "$(command grep -c ' withdraw engineperf' "$CD/qr_calls.log")" = 1 ] || { fail "replacement_withdrawn_at_finish"; return 1; }
  no_forbidden; }
case_name_unconfirmed() {   # the by-name release (the claim printed no id) times out: never logged as released
  make_tree "$RUN/name_unconfirmed_$2" probe "$1" s4d2_run.sh
  : > "$CD/claim_no_id"; : > "$CD/release_hang_always"
  start_drv probe
  wait_line "$CD/tool_flags.log" "hang release" 60 || { fail "setup: no hanging release ($(tail -2 "$CD/driver.out" | tr '\n' ' '))"; return 1; }
  wait_exit 80 || { fail "no_end"; return 1; }
  ! command grep -q "released the claim carrying .* by name" "$(SL probe)" || { fail "unconfirmed_release_reported: $(command grep -m1 'by name' "$(SL probe)")"; return 1; }
  command grep -q "claim carrying s4d2-probe-.* NOT confirmed released by name (the claim tool gave no answer within 60s): still live; it expires by itself (<= 60 min)" "$(SL probe)" || { fail "no_line: $(command grep 'by name' "$(SL probe)")"; return 1; }
  [ "$DRC" = 1 ] || { fail "rc: $DRC"; return 1; }
  command grep -q "^class=box reason=the claim was granted but printed no claim-id" "$ST/probe/stop.txt" || { fail "stop: $(cat "$ST/probe/stop.txt")"; return 1; }
  no_forbidden; }
case_probe_b_gates() {   # probe_b: flag set during the gates, stop while parked: the first probe's folder is NOT renamed, and
                         # a restart (the stopped attempt's state folder moved aside by hand) passes probe_b's start checks
  make_tree "$RUN/probe_b_gates_$2" probe "$1" s4d2_run.sh
  printf 'fixture reading\nPROBE STOP npc: fixture\nS4D2 PROBE: STOP (1 rules)\n' > "$S4/probe_readings.txt"
  mkdir -p "$P/out/det_s4p_probe" && echo "first probe" > "$P/out/det_s4p_probe/marker.txt" || { fail "setup"; return 1; }
  : > "$CD/flag_on_renew"
  start_drv probe_b S4D2_HOLD_POLL_S=1
  wait_line "$ST/probe_b/series.log" "parked before s4p_probe: set during the gates by the tool" 60 || { fail "never_parked: $(tail -2 "$CD/driver.out" | tr '\n' ' ')"; return 1; }
  sleep 1; kill -TERM "$DPID"; wait_exit 20 || { fail "no_exit_on_TERM"; return 1; }
  [ -s "$P/out/det_s4p_probe/marker.txt" ] && [ ! -e "$P/out/det_s4p_probe_a" ] || { fail "probe_renamed_at_stop: $(ls -d "$P"/out/det_s4p_probe* | tr '\n' ' ')"; return 1; }
  [ "$DRC" = 143 ] || { fail "rc: $DRC"; return 1; }
  [ ! -s "$CD/stub_boots.log" ] || { fail "boot_started"; return 1; }
  mv "$ST/probe_b" "$CD/state_probe_b.stopped" && unflag || { fail "setup: restore"; return 1; }
  env -i HOME="$H" PATH="$H/bin:/usr/bin:/bin" LC_ALL=C nice -n 19 bash "$DRV" probe_b --preflight-only </dev/null > "$CD/driver_restart.out" 2>&1; DRC=$?
  [ "$DRC" = 0 ] && command grep -q "^preflight ok (probe_b)" "$CD/driver_restart.out" || { fail "restart_refused: rc $DRC $(head -2 "$CD/driver_restart.out" | tr '\n' ' ')"; return 1; }
  claim_story 1 && no_forbidden; }

# ---------------------------------------------------------------- mutants ----
MD=$RUN/mutants; mkdir -p "$MD"
mk_mutant() {   # <name> <want diff lines> <sed args...>
  local n=$1 want=$2 got; shift 2
  sed "$@" "$HOLDSRC" > "$MD/$n.sh" || die "mutant $n"
  got=$(diff "$HOLDSRC" "$MD/$n.sh" | command grep -c '^[<>]')
  [ "$got" = "$want" ] || die "mutant $n changed $got diff lines, want $want"
  bash -n "$MD/$n.sh" || die "mutant $n bash -n"; }
mk_mutant no_hold_check 2 -e '/^    hold_wait "\$t" || finish/d' -e '/^    hold_present \&\& { log "flag present after the gates of/d'
mk_mutant check_in_boot 3 -e '/^    hold_present \&\& { log "flag present after the gates of/d' -e '/^    hold_wait "\$t" || finish/d' -e 's/^\(    boot "\$t" "\$exe" "\$lv"; brc=\$?\)$/\1\n    hold_wait "$t" || finish/'
mk_mutant park_ignores_signals 2 -e "s/^park_traps() { trap 'on_sig TERM' TERM; trap 'on_sig INT' INT; trap 'on_sig HUP' HUP; }/park_traps() { trap '' TERM INT HUP; }/"
mk_mutant cap_never 4 -e 's/^    \[ "\$now" -ge "\$HOLD_UNTIL" \] && { held pbound withdraw_mine; park_traps$/    [ "$now" -ge "$((HOLD_UNTIL + 999999))" ] \&\& { held pbound withdraw_mine; park_traps/' \
  -e 's/^    left=\$(( HOLD_UNTIL - \$(date +%s) ))/    left=$(( HOLD_UNTIL + 999999 - $(date +%s) ))/'
mk_mutant cap_today_if_past 2 -e 's/^    \[ -n "\$e" \] && \[ "\$e" -gt "\$t0" \] && { echo "\$e"; return 0; }/    [ -n "$e" ] \&\& { echo "$e"; return 0; }/'
mk_mutant reclaim_every_poll 2 -e 's/^    elif \[ \$(( now - lastc )) -ge "\$RECLAIM_POLL_S" \]; then /    elif true; then /'
# reflag_ignored also drops the re-check after the re-claim's box checks (CodeRabbit 2026-11-28), a second defence that
# alone masks the first (full run 2026-11-28 20:50: the one-line mutant passed the case)
mk_mutant reflag_ignored 3 -e 's/^    if hold_present; then$/    if hold_present \&\& [ "$lastc" = 0 ]; then/' -e '/^    hold_present \&\& return 3   # CodeRabbit/d'
mk_mutant reclaim_skipped 2 -e 's/^      reclaim_pass; rp=\$?$/      rp=0; CLAIM_ID0=${RELEASED##* }/'
mk_mutant title_wait_removed 2 -e 's/^    elif ! box_ok_title; then /    elif false; then /'
mk_mutant memory_ignored 4 -e 's/^    elif ! box_ok_title; then /    elif false; then /' \
  -e 's/^  box_preflight_all shared "\$DISP" "\$W" "\$TOKEN" >\/dev\/null; r=\$?; RECLAIM_WHY=/  r=0; RECLAIM_WHY=/'
mk_mutant park_without_release 1 -e '/^  held pbound park_release || { park_traps; halt box/d'
mk_mutant double_release 2 -e '/^  \[ -z "\$CLAIM_ID0" \] && \[ -n "\$RELEASED" \] && id=""/d' -e '/^  case " \$RELEASED " in \*" \$id "\*) \[ -n "\$id" \] && { log "claim \$id was released at a park/d'
mk_mutant foreign_id_read 1 -e '/^  \[ -z "\$CLAIM_ID0" \] && \[ -n "\$RELEASED" \] && id=""/d'
mk_mutant grant_check_removed 2 -e 's/^        if hold_present; then   # M-1/        if false; then   # M-1/'
mk_mutant m1_checks_removed 3 -e 's/^        if hold_present; then   # M-1/        if false; then   # M-1/' -e '/^    hold_present && { log "flag present after the gates of/d'
mk_mutant gates_check_removed 1 -e '/^    hold_present && { log "flag present after the gates of/d'
mk_mutant flagged_keeps_want 1 -e '/^      held pbound withdraw_mine; park_traps   # M-2/d'
mk_mutant release_unbounded 2 -e 's/^  held pbound park_release || { park_traps; halt box "parked before \$t: \$PARK_WHY"; return 1; }$/  held park_release || { park_traps; halt box "parked before $t: $PARK_WHY"; return 1; }/'
mk_mutant claim_unbounded 2 -e 's/^  timeout -k 5 "\$PARK_QR_TO_S" env "\${BOX_QR_UNSET\[@\]}" "\$T\/quiet-required.sh" claim/  env "${BOX_QR_UNSET[@]}" "$T\/quiet-required.sh" claim/'
mk_mutant orphan_ignored 2 -e 's/^               held pbound reclaim_orphan || { park_traps; return 2; }; park_traps ;;$/               ;;/'
mk_mutant clock_unclamped 1 -e '/^    \[ "\$now" -lt "\$lastc" \] && lastc=\$now/d'
mk_mutant finish_unbounded 1 -e "/^  QR_TO=\$PARK_QR_TO_S   # hold port: finish()'s own claim-tool calls/d"
mk_mutant late_grant_used 1 -e '/^        \[ "\$(date +%s)" -ge "\$HOLD_UNTIL" \] && { halt box "hold reached \$HOLD_UNTIL_HM (HOLD_UNTIL) before \$t: the re-claim/d'
mk_mutant parked_engines_touched 1 -e '/^    \[ "\$BOOTED" = 1 \] && \[ -n "\$PARKED" \] && { log "stopped while parked before/d'
mk_mutant grant_id_late 1 -e '/^  \[ "\$r" = 0 \] && reclaim_id && CLAIM_ID0=\$RECLAIM_ID/d'
mk_mutant box_check_flag_ignored 1 -e '/^    hold_present && return 3   # CodeRabbit/d'
mk_mutant withdraw_pending_dropped 2 -e 's/^                    WANTED=1; WDPEND=1; return 0 ;;   # CodeRabbit 2026-11-28: OURQ stays 1$/                    ;;/'
mk_mutant withdraw_owner_unchecked 2 -e 's/^    1) if \[ "\$WDPEND" = 1 \] && { \[ -z "\$OURQLINE" \] || \[ "\$(q_line)" != "\$OURQLINE" \]; }; then .*/    1) if false; then/'
mk_mutant name_release_unverified 2 -e 's/^         qr release \$W; r=\$?; box_claim_has_token \$W "\$TOKEN"; case \$? in   # CodeRabbit/         qr release $W; r=$?; case 1 in   # CodeRabbit/'
mk_mutant rename_before_flag_check 2 -e '/^    pre_boot "\$t" || finish/d' -e 's/^\(    hold_present && { log "flag present after the gates of\)/    pre_boot "$t" || finish\n\1/'
mk_mutant lib_var_unchecked 3 -e 's/^  declare -p "\$_v" >\/dev\/null 2>&1 || libfail "\$BOXLIB does not define \$_v"/  :/' -e '/^case "\$BOX_LINGER_S" in/d'


run_case() {   # <name> <function> <source> [<expected failing check> for a mutant]
  local name=$1 fn=$2 src=$3 want=${4:-} r t0 res
  if [ -n "$ONLY" ]; then local g m=0; for g in $ONLY; do case "$name" in $g) m=1 ;; esac; done; [ $m = 1 ] || return 0; fi
  NALL=$((NALL + 1)); FAILWHY=""; t0=$(date +%s)
  "$fn" "$src" "$name"; r=$?
  stop_drv
  [ -n "$LEFT" ] && { r=1; want=""; FAILWHY="fixture_leftover: pid(s) $LEFT still alive after the cleanup"; }
  if [ -z "$want" ]; then
    [ $r = 0 ] && res=PASS || res="FAIL ($FAILWHY)"
  else
    if [ $r = 0 ]; then res="FAIL (mutant passed the case)"
    else case "$FAILWHY" in "$want"*) res="PASS (mutant fails: $FAILWHY)" ;; *) res="FAIL (mutant failed for another reason: $FAILWHY)" ;; esac; fi
  fi
  case "$res" in PASS*) NPASS=$((NPASS + 1)) ;; esac
  echo "$res  $name  ($(( $(date +%s) - t0 ))s)"
  RESULTS="$RESULTS$res  $name"$'\n'
}

T0=$(date +%s)
run_case noflag_vs_registered   case_noflag          "$HOLDSRC"
run_case flag_before_start      case_before_start    "$HOLDSRC"
run_case flag_during_boot       case_during_boot     "$HOLDSRC"
run_case flag_across_retry      case_retry           "$HOLDSRC"
run_case park_releases          case_park_releases   "$HOLDSRC"
run_case reclaim_refused_3      case_reclaim_refused "$HOLDSRC"
run_case cap_while_flagged      case_cap_flagged     "$HOLDSRC"
run_case cap_during_title_wait  case_cap_title       "$HOLDSRC"
run_case cap_during_reclaim     case_cap_reclaim     "$HOLDSRC"
run_case cap_is_tomorrow        case_cap_tomorrow    "$HOLDSRC"
run_case hhmm_values            case_hhmm_values     "$HOLDSRC"
run_case reflag_during_reclaim  case_reflag          "$HOLDSRC"
run_case term_during_reclaim    case_term_reclaim_wait "$HOLDSRC"
run_case resume_inside_memory   case_memory          "$HOLDSRC"
run_case title_still_at_removal case_title_still     "$HOLDSRC"
run_case term_while_parked      case_term            "$HOLDSRC"
run_case int_while_parked       case_int             "$HOLDSRC"
run_case hup_while_parked       case_hup             "$HOLDSRC"
run_case fixture_inputs_guarded case_guard           "$HOLDSRC"
run_case flag_back_at_grant     case_grant_reflag    "$HOLDSRC"
run_case flag_during_gates      case_gates_flag      "$HOLDSRC"
run_case release_hangs          case_release_hang    "$HOLDSRC"
run_case release_hangs_term     case_release_hang_term "$HOLDSRC"
run_case claim_hangs            case_claim_hang      "$HOLDSRC"
run_case foreign_id_refused     case_foreign_id      "$HOLDSRC"
run_case flag_kind_fifo         case_flag_kind       "$HOLDSRC"
run_case flag_kind_dir          case_flag_kind       "$HOLDSRC"
run_case flag_kind_link         case_flag_kind       "$HOLDSRC"
run_case clock_stepped_back     case_clock_back      "$HOLDSRC"
run_case lib_var_missing        case_lib_var         "$HOLDSRC"
run_case finish_release_hangs   case_finish_hang     "$HOLDSRC"
run_case late_grant_after_cap   case_late_grant      "$HOLDSRC"
run_case term_parked_foreign_engine case_parked_engine "$HOLDSRC"
run_case term_during_granted_reclaim case_term_grant  "$HOLDSRC"
run_case flag_back_in_box_checks case_preflight_flag  "$HOLDSRC"
run_case withdraw_hangs_once    case_withdraw_hang   "$HOLDSRC"
run_case withdraw_entry_replaced case_withdraw_replaced "$HOLDSRC"
run_case name_release_unconfirmed case_name_unconfirmed "$HOLDSRC"
run_case probe_b_flag_during_gates case_probe_b_gates "$HOLDSRC"
run_case mutant_no_hold_check        case_during_boot   "$MD/no_hold_check.sh"         boot_started_while_flag
run_case mutant_check_in_boot        case_during_boot   "$MD/check_in_boot.sh"         park_place
run_case mutant_check_in_boot_start  case_before_start  "$MD/check_in_boot.sh"         boot_started_while_flag
run_case mutant_park_ignores_signals case_term          "$MD/park_ignores_signals.sh"  no_exit_on_TERM
run_case mutant_cap_never            case_cap_flagged   "$MD/cap_never.sh"             no_stop_at_cap
run_case mutant_cap_today_if_past    case_cap_tomorrow  "$MD/cap_today_if_past.sh"     stopped_today
run_case mutant_reclaim_every_poll   case_reclaim_refused "$MD/reclaim_every_poll.sh"  reclaim_interval
run_case mutant_reflag_ignored       case_reflag        "$MD/reflag_ignored.sh"        claim_while_reflagged
run_case mutant_reclaim_skipped      case_park_releases "$MD/reclaim_skipped.sh"       no_new_claim
run_case mutant_title_wait_removed   case_memory        "$MD/title_wait_removed.sh"    memory_log
run_case mutant_memory_ignored       case_memory        "$MD/memory_ignored.sh"        claim_before_memory_end
run_case mutant_park_without_release case_park_releases "$MD/park_without_release.sh"  no_park_release
run_case mutant_double_release       case_term          "$MD/double_release.sh"        double_release
run_case mutant_foreign_id_read      case_foreign_id    "$MD/foreign_id_read.sh"       foreign_id_released
run_case mutant_grant_check_removed  case_grant_reflag  "$MD/grant_check_removed.sh"   grant_check
run_case mutant_m1_checks_removed    case_grant_reflag  "$MD/m1_checks_removed.sh"     boot_started_while_flag
run_case mutant_gates_check_removed  case_gates_flag    "$MD/gates_check_removed.sh"   boot_started_while_flag
run_case mutant_flagged_keeps_want   case_reflag        "$MD/flagged_keeps_want.sh"    want_left_when_flagged
run_case mutant_release_unbounded    case_release_hang  "$MD/release_unbounded.sh"     no_stop_within_bound
run_case mutant_claim_unbounded      case_claim_hang    "$MD/claim_unbounded.sh"       claim_not_bounded
run_case mutant_orphan_ignored       case_claim_hang    "$MD/orphan_ignored.sh"        orphan_claim
run_case mutant_clock_unclamped      case_clock_back    "$MD/clock_unclamped.sh"       no_reclaim_after_clock_step
run_case mutant_finish_unbounded     case_finish_hang   "$MD/finish_unbounded.sh"      finish_not_bounded
run_case mutant_lib_var_unchecked    case_lib_var       "$MD/lib_var_unchecked.sh"     lib_var_not_refused
run_case mutant_late_grant_used      case_late_grant    "$MD/late_grant_used.sh"       late_grant_used
run_case mutant_parked_engines_touched case_parked_engine "$MD/parked_engines_touched.sh" engine_touched_while_parked
run_case mutant_grant_id_late        case_term_grant    "$MD/grant_id_late.sh"         grant_not_released
run_case mutant_box_check_flag_ignored case_preflight_flag "$MD/box_check_flag_ignored.sh" claim_after_box_check_flag
run_case mutant_withdraw_pending_dropped case_withdraw_hang "$MD/withdraw_pending_dropped.sh" want_left_after_timeout
run_case mutant_withdraw_owner_unchecked case_withdraw_replaced "$MD/withdraw_owner_unchecked.sh" replacement_withdrawn
run_case mutant_name_release_unverified case_name_unconfirmed "$MD/name_release_unverified.sh" unconfirmed_release_reported
run_case mutant_rename_before_flag_check case_probe_b_gates "$MD/rename_before_flag_check.sh" probe_renamed_at_stop
echo "wall $(( $(date +%s) - T0 ))s; run folder $RUN"
printf '%s' "$RESULTS" > "$RUN/results.txt"
DONE=1
[ -n "$ONLY" ] && { echo "S4D2 HOLD SELFTEST: SUBSET '$ONLY' only ($NPASS/$NALL passed): not a result"; exit 1; }
if [ "$NPASS" = "$NALL" ]; then echo "S4D2 HOLD SELFTEST: PASS ($NPASS/$NALL)"; exit 0; fi
echo "S4D2 HOLD SELFTEST: FAIL ($NPASS/$NALL)"; exit 1
