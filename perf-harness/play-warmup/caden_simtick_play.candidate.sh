#!/usr/bin/env bash
# CANDIDATE 2026-12-01 (not live until Caden's OK): SimTick20.exe = perf/tick-4d 9ade54dfd = Warm18 + stage 4d-1/4d-2 +
# the leg-IK fix e569e6379 (stalkers' bodies or guns no longer vanish with the tick on) + test-only witnesses (inert
# without -det_mode, which this launcher never passes). New and on by default: the player body, shadow, tracers and
# crosshair move smoothly between game ticks (sim_4d_mask 7). To turn that off: SIMTICK_4D_MASK=0 below, or in game
# the console `sim_4d_mask 0` (saved in the play settings). SIMTICK_PACK=cand = EnginePerf's boot test on its own data
# folder and prefix (appdata_cand, prefix_cand, fsgame_cand.ltx), so a test never touches Caden's play data or prefix.
# Caden's test launcher for the fixed-tick build (S2 stage 4) with the A-Life warm-up (wu3 PASS, 2026-11-27). Runs ONLY from EnginePerf's own run tree
# (~/Projects/StalkerGameEngine/run): no game install, save folder or Wine prefix of Caden's is touched.
#   - its own Wine prefix (run/prefix_play, a copy of the bench prefix, made on first start)
#   - its own writable data folder (run/appdata_play: settings user_play.ltx, saves, logs, shader cache), made on first
#     start from the bench folder run/appdata, which is only READ then and never written by this launcher (2026-11-28:
#     the benchmarks and this pack used to share run/appdata). The engine is pointed at it by run/fsgame_play.ltx
#     (run/fsgame.ltx with the one $app_data_root$ line changed; rebuilt and checked on every start).
#   - still shared with the benchmarks: run/gamedata/configs/axr_options.ltx (MCM); swapped in at start, put back on exit.
#   - the bench save "bench1" (GAMMA, Army Warehouses, a Duty squad walks past)
# Start (on the desktop):  DISPLAY=:0 setsid ~/.claude/overseer/tools/display-launch.sh "engineperf: Caden fixed-tick test" \
#                            ~/Projects/StalkerGameEngine/play/caden_simtick_play.sh </dev/null >/tmp/simtick-play.log 2>&1 &
# In game: Numpad 9 = tick 30, Numpad 6 = tick 60, Numpad 0 = off (stock). Console (~): sim_tick <hz>.
# A-Life warm-up is ON by default (smoother first 20 s after a load). Turn it OFF for one start:
#   ALIFE_WARMUP=0 ~/Projects/StalkerGameEngine/play/caden_simtick_play.sh   (or in game: console `alife_warmup 0`, then load)
# SimTick20.exe: CI run 46248074213 (perf/tick-4d 9ade54dfd). The previous pack ran Warm18.exe (15828a7a...).
set -u
ROOT="$HOME/Projects/StalkerGameEngine"; RUN="$ROOT/run"; EXE="${SIMTICK_EXE:-SimTick20.exe}"; SHA="80e95d749bfd73f12542fe4257013032e93457647ffa326e2b817c025e2b4745"
WARMUP="${ALIFE_WARMUP:-1}"; case "$WARMUP" in 0) WARMARG=();; 1) WARMARG=(-alife_warmup);; *) echo "NOT STARTED: ALIFE_WARMUP must be 0 or 1"; exit 2;; esac
PACK="${SIMTICK_PACK:-play}"; case "$PACK" in play|cand) ;; *) echo "NOT STARTED: SIMTICK_PACK must be play or cand"; exit 2;; esac
M4D="${SIMTICK_4D_MASK:-}"; case "$M4D" in '') MASKARG=();; [0-9]|[12][0-9]|3[01]) MASKARG=(-sim_4d_mask "$M4D");; *) echo "NOT STARTED: SIMTICK_4D_MASK must be 0 to 31"; exit 2;; esac
RES="${SIMTICK_RES:-1920x1080}"; HZ="${SIMTICK_HZ:-30}"; T="$HOME/.claude/overseer/tools"; LOCK="$RUN/.caden-play.lock"; APP="$RUN/appdata_$PACK"; FSP="$RUN/fsgame_$PACK.ltx"; PFX="$RUN/prefix_$PACK"
TEST="${SIMTICK_SELFTEST:-0}"   # 1 = EnginePerf's own headless boot test: no pop-up, and its own machine claim does not block the start
die() { echo "NOT STARTED: $*"; [ "$TEST" = 1 ] || { command -v notify-send >/dev/null && notify-send "Fixed-tick test not started" "$*"; }; exit 2; }
[ "$(sha256sum "$RUN/bin/$EXE" 2>/dev/null | cut -d' ' -f1)" = "$SHA" ] || die "$EXE is not the tested build"
[ "$TEST" != 1 ] && "$T/quiet-required.sh" check 2>/dev/null | grep -Eq '^(HELD|SLOT[0-9]+):.* engineperf ' && die "an EnginePerf benchmark holds the machine; try again in a few minutes"   # 2026-11-27: any slot, not only the main claim (a shared test claim sits in a SLOTn line)
# 2026-11-28 (third box review, S3-6): the lock is written HERE, before the engine test and the slow write guards, so a
# benchmark that reads "no lock" cannot start its engine while this start is still checking. A stale lock (its pid is
# gone, or it is empty and older than 10 s) is replaced by a rename and read back. The trap is set first and removes
# only a lock that holds this start's pid (fourth review S4-1, S4-2).
trap '[ "$(cat "$LOCK" 2>/dev/null)" = "$$" ] && rm -f "$LOCK"' EXIT
if ! ( set -C; echo $$ > "$LOCK" ) 2>/dev/null; then
  OLD=$(cat "$LOCK" 2>/dev/null)
  case "$OLD" in
    '') [ -e "$LOCK" ] && [ $(( $(date +%s) - $(stat -c %Y "$LOCK" 2>/dev/null || date +%s) )) -lt 10 ] && die "another start of the test is under way" ;;
    *[!0-9]*) die "the lock file $LOCK is not readable as a process number" ;;
    *) kill -0 "$OLD" 2>/dev/null && die "the test is already running" ;;
  esac
  echo $$ > "$LOCK.$$" && mv -f "$LOCK.$$" "$LOCK" || { rm -f "$LOCK.$$"; die "could not write the lock"; }
  sleep 0.2; [ "$(cat "$LOCK" 2>/dev/null)" = "$$" ] || die "another start of the test is under way"
fi
pgrep -f "$RUN/bin/|${RUN//\//\\\\}\\\\bin" >/dev/null && die "an engine from this run tree is already running"
# Everything the game can WRITE must be a private copy (Overseer 2026-11-26). The engine writes only below run/:
# appdata/ (settings, saves, logs, shader cache, screenshots) and gamedata/configs/axr_options.ltx (MCM).
#  1. the no-link guard of the benchmarks: no link under run/ may lead to a writable file in ~/Games, no hard links;
#  2. the written places themselves must be real folders/files inside run/, not links;
#  3. the play prefix has no link into the home folder (Wine's Documents, Desktop, ... become empty private folders).
"$ROOT/tools/run_noguard.sh" "$RUN" >/dev/null || die "the write guard refused: a path in the run folder leads into ~/Games"
for w in appdata appdata_$PACK appdata_$PACK/savedgames appdata_$PACK/logs appdata_$PACK/shaders_cache gamedata gamedata/configs gamedata/configs/axr_options.ltx appdata_$PACK/user_play.ltx fsgame.ltx fsgame_$PACK.ltx; do
  [ -e "$RUN/$w" ] || continue
  [ "$(realpath "$RUN/$w")" = "$RUN/$w" ] || die "write guard: $w is not a private copy"
done
[ -d "$RUN/appdata" ] || die "the bench data folder run/appdata is missing"
[ -e "$APP" ] && [ -n "$(find "$APP" -type l -print -quit)" ] && die "write guard: a link inside appdata_play"
# The benchmarks use the same gamedata folder: their MCM options file is put back when the game closes; Caden's
# own MCM options are kept in appdata_play/axr_options_play.ltx and used again on the next start.
KEEP="$RUN/.play_keep"; OPT="$RUN/gamedata/configs/axr_options.ltx"; MYOPT="$APP/axr_options_play.ltx"
SWAPPED=0; STARTED=0; TMPA=""
restore() {   # fourth review B4-2, B4-3, S4-5: each step only undoes what this start really did
  [ "$STARTED" = 1 ] && { WINEPREFIX="$PFX" wineserver -k >/dev/null 2>&1; sleep 1; }
  if [ "$SWAPPED" = 1 ]; then
    [ -e "$OPT" ] && cp -f "$OPT" "$MYOPT"                                  # Caden's options as the game left them
    [ -e "$KEEP/axr_options.start" ] && cp -f "$KEEP/axr_options.start" "$OPT"   # the benchmarks' file as it was at this start
  fi
  [ -n "$TMPA" ] && [ "$TMPA" = "$RUN/appdata_$PACK.new.$$" ] && [ -d "$TMPA" ] && rm -rf "$TMPA"
  [ "$(cat "$LOCK" 2>/dev/null)" = "$$" ] && rm -f "$LOCK"
}
trap restore EXIT
mkdir -p "$KEEP" || die "could not make the keep folder"
if [ ! -e "$KEEP/axr_options.ltx" ] && [ -e "$OPT" ]; then cp -p "$OPT" "$KEEP/axr_options.ltx"; fi   # first-ever snapshot, kept as a record only
# First start: the play data folder, built from the bench folder (read only). Built under a temporary name and renamed,
# so a half-made folder is never used. Later starts never read run/appdata again.
if [ ! -d "$APP" ]; then
  TMPA="$RUN/appdata_$PACK.new.$$"
  mkdir "$TMPA" "$TMPA/logs" "$TMPA/savedgames" || die "could not make the play data folder"
  cp -p "$RUN"/appdata/savedgames/*.sco[pc] "$TMPA/savedgames/" || die "could not copy the saves"
  for f in "$RUN"/appdata/savedgames/*.dds; do [ -e "$f" ] && cp -p "$f" "$TMPA/savedgames/"; done
  [ -d "$RUN/appdata/shaders_cache" ] && { cp -a "$RUN/appdata/shaders_cache" "$TMPA/shaders_cache" || die "could not copy the shader cache"; }
  for f in user_play.ltx axr_options_play.ltx imgui.ini; do [ -e "$RUN/appdata/$f" ] && { cp -p "$RUN/appdata/$f" "$TMPA/$f" || die "could not copy $f"; }; done
  [ -n "$(find "$TMPA" -type l -print -quit)" ] && die "write guard: a link was copied into the play data folder"
  mv -T "$TMPA" "$APP" || die "could not put the play data folder in place"
  TMPA=""
fi
[ -s "$APP/savedgames/bench1.scop" ] || die "the save bench1 is missing from appdata_$PACK"
# The engine's path file for this pack: fsgame.ltx with exactly the $app_data_root$ line changed.
sed 's#^\(\$app_data_root\$[^|]*|[^|]*|[^|]*|[[:space:]]*\)appdata\\#\1appdata_'"$PACK"'\\#' "$RUN/fsgame.ltx" > "$FSP.tmp" || die "could not build fsgame_$PACK.ltx"
[ "$(diff "$RUN/fsgame.ltx" "$FSP.tmp" | grep -c '^[<>]')" = 2 ] && grep -q '^\$app_data_root\$.*|[[:space:]]*appdata_'"$PACK"'\\' "$FSP.tmp" || { rm -f "$FSP.tmp"; die "fsgame_$PACK.ltx: the data-folder line was not changed as expected"; }
cmp -s "$FSP.tmp" "$FSP" 2>/dev/null && rm -f "$FSP.tmp" || mv -f "$FSP.tmp" "$FSP" || die "could not write fsgame_$PACK.ltx"
if [ -e "$MYOPT" ] && [ -e "$OPT" ]; then
  cp -f "$OPT" "$KEEP/axr_options.start" || die "could not keep the benchmarks' MCM options"
  if cp -f "$MYOPT" "$OPT"; then SWAPPED=1   # only after the copy: restore must never copy the benchmarks' file over Caden's
  else cp -f "$KEEP/axr_options.start" "$OPT"; die "could not put the play MCM options in place"; fi
fi
if [ ! -d "$PFX" ]; then
  cp -a "$RUN/prefix" "$PFX" || die "could not make the play prefix"
  find "$PFX/drive_c/users" -type l | while IFS= read -r l; do rm -f "$l" && mkdir -p "$l"; done
  for d in "$PFX/dosdevices"/*; do case "${d##*/}" in c:|z:) ;; *) [ -L "$d" ] && rm -f "$d";; esac; done
fi
[ -n "$(find "$PFX/drive_c" -type l -print -quit)" ] && die "write guard: a link inside the play prefix"
P="$APP/user_play.ltx"
if [ ! -s "$P" ]; then
  grep -v -E '^(vid_mode|sim_tick|r__framelimit|rs_screenmode|bind_console sim_tick) ' "$RUN/appdata/user.ltx" > "$P"
  printf 'vid_mode %s\r\nrs_screenmode borderless\r\nr__framelimit 0\r\nbind_console sim_tick 30 kNUMPAD9\r\nbind_console sim_tick 60 kNUMPAD6\r\nbind_console sim_tick 0 kNUMPAD0\r\n' "$RES" >> "$P"
fi
{ grep -v '^sim_tick ' "$P" || true; } > "$P.tmp" && printf 'sim_tick %s\r\n' "$HZ" >> "$P.tmp" && cat "$P.tmp" > "$P" && rm -f "$P.tmp"
STARTED=1
cd "$RUN" && WINEPREFIX="$PFX" WINEDLLOVERRIDES="d3dcompiler_47=n" WINEDEBUG=-all \
  wine explorer "/desktop=simtickplay,$RES" "Z:${RUN//\//\\}\\bin\\$EXE" -nointro -fsltx "fsgame_$PACK.ltx" -ltx user_play.ltx "${WARMARG[@]}" "${MASKARG[@]}" \
  -start "server(bench1/single/alife/load)" "client(localhost)"
