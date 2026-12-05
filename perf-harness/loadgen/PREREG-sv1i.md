# PREREG sv1i: the player-body test in the export loop, measured first, then fixed (registered 2026-12-05 03:11:12)

Overseer ruling 2026-12-05 (sv1h): step 1i for `xrServer.cpp:665` "under the same six conditions (registration first,
check arm branching from the old predicate, read once)", plus (a) measure before fixing, with a threshold below which
the fix is dropped, and (b) use the check build to thin sv1h limit 2 by spawning the unseen classes.
Nothing here has been booted. No threading change, no reordering, no change in what is written.

## 1. What is measured and what would be fixed

`xrServer::MakeUpdatePackets` (`src/xrGame/xrServer.cpp`) walks every server entity about 30 times a second. For
each entity that passes the owner / net_Ready / phantom tests it runs, on base 1g (line numbers of 1g):

    665   if (xr_enet::enabled() && smart_cast<CSE_ALifeCreatureActor*>(&Test)) continue;
    680   if (!Test.Net_Relevant() && !(xr_enet::enabled() && Test.cast_creature_abstract())) continue;

This is the same pair sv1h removed from the import loop: a `strstr` over the command line, and a `smart_cast` that
fails for everything except a player body.

- **Build 1i-m** (measure only), `perf/loadgen-1i-m` 96bd9bcd5, one commit on 1g (1c35d08b3), +80 -4 in
  `coop_svprof.h`, `coop_svprof.cpp`, `xrServer.cpp`. Laps on 1 entity in 61: `x_cal` (empty lap), `x_gate` (the three
  early tests), `x_en` (line 665's `enabled()`), `x_cast` (line 665's cast), `x_rel` (line 680). Counts for every
  entity: `mk_ents`, `mk_samp`, `mk_reach`, `mk_samp_reach`, `mk_actor`, `mk_notrel`, `mk_calls`. The two tests are the
  same expressions in the same order, their results held in a local so a lap can sit between.
- **Build 1i-check**, `perf/loadgen-1i-check` 426d9a821, one commit on 1h-check (217746148), +105 -0 in
  `xrServer.cpp` only. The export loop is the unchanged expression; beside it `coop_exp_chk_note` evaluates the old and
  the new form for every entity that reaches line 665 and counts `dis_en`, `dis_cast`, `dis_skip`, `skip_yes` and a
  per-class table. It prints cumulative `COOP_EXPCHK` blocks every 2048 calls. The sv1h import check
  (`COOP_IMPCHK`) is still in this build, unchanged. The check takes no branch at all: the loop's own `if` is the old
  predicate.
- **Build 1i-fix**, `perf/loadgen-1i-fix` de443d989, one commit on 1i-m. It is booted ONLY if the measure reading
  says so (section 4).
  - A1: `const bool coop_mk_udp = xr_enet::enabled();` once per call, used at 665 and at 680.
  - A2: `Test.cast_creature_abstract()` before the `smart_cast` at 665.
  The untouched `enabled()` calls at 1g lines 645 (diagnostic, off by default) and 753 (only under throttle flags)
  stay as they are.

### 1a. Every line the fix build changes against 1i-m (condition 2; Security is asked to confirm this list)

`git diff 96bd9bcd5 de443d989`: 2 files, +12 -6.

- `src/xrGame/xrServer.cpp` (line numbers of the fix build):
  - 656-658 new: two comment lines and `const bool coop_mk_udp = xr_enet::enabled();`
  - 716 changed: `const bool coop_mk_en = coop_mk_udp;` (was `= xr_enet::enabled();`)
  - 718-721 changed: two comment lines and
    `const bool coop_mk_actor = coop_mk_en && Test.cast_creature_abstract() && smart_cast<CSE_ALifeCreatureActor*>(&Test);`
    over two lines (was `coop_mk_en && smart_cast<...>(&Test);`)
  - 741 changed: `... && !(coop_mk_udp && Test.cast_creature_abstract());` (was `!(xr_enet::enabled() && ...)`)
- `src/xrCore/coop_svprof.h` lines 90-92: the comments of `csp_x_en`, `csp_x_cast`, `csp_x_rel`.

Nothing else. The import loop in this build is the unfixed 1g one, so the comparison is the export loop alone.

## 2. Desk proofs

The proofs of PREREG-sv1h sections 2a to 2e hold here word for word for the functions involved (`enabled()` is a
pure `strstr`; `cast_creature_abstract()` has exactly two definitions, neither writes; `smart_cast` writes its
one-entry cache only on success; the five writers of `Core.Params` all run with no level alive). What is new here:

- **Purity and call counts.** Under the fix `enabled()` is called once per call of `MakeUpdatePackets` and not once or
  twice per entity. Nothing counts its calls. The casts no longer made are those on non-creatures; each of those
  fails, and a failed cast writes nothing, so the cast cache holds the same entry at every later cast.
- **A1, no writer inside the loop.** The loop body calls `Net_Relevant()` (virtual, C++ only, reads the entity),
  `coop_is_decision_driven`, the cull-anchor test, and `UPDATE_Write` through the packet writer. A Lua override
  reached from there can read the command line and has no way to write it. So `enabled()` gives the same answer for
  every entity of a call.
- **A2.** `creature && actor` equals `actor` because the actor class derives from the creature class
  (`xrServer_Objects_ALife_Monsters.h:325`); not exported to Lua.
- **Line 680.** Old and new differ only in which bool stands for `enabled()`. The check arm's `dis_en` compares those
  two bools for every entity. The check does NOT call `Net_Relevant()` an extra time: its item overrides read
  physics state and I did not prove them free of side effects, so I kept the check away from them.
- **Null or half-built.** `Test` is a reference to a map value; an entity enters the map only after the factory
  returned it and leaves before it is destroyed (sv1h 2d). The old cast and the new virtual call read the same
  vtable pointer first.
- **Single player.** Without `-xrnet_udp`: old 665 stops at `enabled()`; new 665 stops at the bool. Line 680 becomes
  `!Net_Relevant()` in both. Desk only.
- **Order, timing, thread.** Same loop, same thread, same order of entities, same packets. Nothing written changes.

## 3. The spawner (ruling point 2b)

`zz_eperf_spawn1i.script` (test-only, scratch server gamedata, active only with `-eperf_spawn1i`). About 10 s after
load it creates, one per 30 host updates, one object for each of 29 class ids the sv1h check never saw: monsters
80 to 110 m from the host on a real level vertex, items 3 m away. A section is used only if it exists and its `class`
line is exactly the wanted id. For items with no listed fit it takes the first section of that class in `system.ltx`
that has `visual`, `inv_name`, `cost`, `inv_weight`. Monsters are never looked up, only listed. One log line per class.
Stub test: `loadgen/spawn1i_stub_test.lua` (flag off does nothing; listed, found, wrong class, missing visual).

- Tried (29): SM_BLOOD SM_BURER SM_CHIMS SM_CONTR SM_IZLOM SM_POLTR SM_GIANT SM_SNORK SM_DOG_P SM_RAT S_M209 DET_SCIE
  DET_ELIT DET_ADVA S_FOOD G_F1_S E_HLMET E_STLK S_PDA WP_HPSA WP_RPG7 WP_SVU WP_USP45 WP_VAL WP_VINT WP_WALTH WP_GROZA
  WP_RG6 WP_SHOTG.
- Not tried, stay on the desk read whatever happens: SM_DOG_F (a psy-dog phantom needs its parent dog), C_HLCP_S
  (helicopter), O_PHYS_S and O_DSTR_S (level physics objects), ZS_NGRAV ZS_TORRD ZS_AMEBA (zones need a shape packet),
  ON_OFF_S (a squad is never an online object).
- **Classes I expect to see covered** (both check boots, import table): the nine monsters SM_BLOOD SM_BURER SM_CHIMS
  SM_CONTR SM_IZLOM SM_POLTR SM_GIANT SM_SNORK SM_DOG_P (their sections are in the loose configs with the right
  class), and the items DET_SCIE DET_ELIT S_M209 G_F1_S (same). **Expected not covered:** SM_RAT (no section found).
  **Unknown:** the other 15 items. This pack maps most guns onto a few classes (the sv1h tables show eleven weapon
  ids for the whole world), so several of the old weapon class ids may have no section at all.
- The spawner runs in the check boots only. It changes the world, so no timed number is taken from a check boot.
- Risk: a spawned section could kill the boot. If a check boot dies after a SPAWN1I line, I stop and report; I do not
  spend the retry on the same script.

## 4. Runs, gates, rules

All headless, never :0, each set under its own EXCLUSIVE claim through the queue, protected-title and Sober checks
first, only while Caden is not on. At most one retry per set, never after a GPU/NVML death, never for the spawner case
above. A claim refusal is not a retry.

    Set M:  COOP_BIN=bin_sv1im tools/coop_set.sh m1:-coop_svprof m2:-coop_svprof
    Set K:  COOP_BIN=bin_sv1ic tools/coop_set.sh k1:-coop_svprof,-eperf_spawn1i k2:-coop_svprof,-eperf_spawn1i
    Read ONCE:  python3 -I tools/sv1i_read.py measure out/coop_m1 out/coop_m2 out/coop_k1 out/coop_k2

The reader's docstring is the fixed text of the gates (COMPLETE rc 3, CHECK ARM rc 5, CALIBRATION and TRUST rc 4).
**Threshold (ruling point 2a):** the pair's cost (`x_en` + `x_cast`, estimated for all entities) in ms/s at zero
clients, mean of the two boots: **>= 5.0 FIX WORTH RUNNING; under 2.0 DROP; between is the Overseer's call.**
Why these lines: 5 ms/s is half a percent of the server's one core and about a third of what `sv_make` costs today;
under 2 ms/s the gain would sit inside boot-to-boot spread. This cost is per server, not per player (one export pass
per update whatever the client count), so the 0.5 ms/s-per-player lever rule does not fit it.

Only on FIX WORTH RUNNING (or the Overseer's yes on a middle result):

    Set F:  COOP_BIN=bin_sv1if tools/coop_set.sh f1:-coop_svprof f2:-coop_svprof
    Read ONCE:  python3 -I tools/sv1i_read.py fix out/coop_m1 out/coop_m2 out/coop_f1 out/coop_f2

Rule on GAIN total (`sv_make` in ns per entity that reaches the test, 1i-m minus fix, zero clients): >= 80 GAIN
CONFIRMED; 20 to 80 PARTIAL; under 20 NO GAIN. For the Overseer. On DROP the fix boots never run and the fix branch is
left unbuilt-on.

The check arm passes only with `dis_en`, `dis_cast` and the whole-decision count all exactly 0 in both loops and both
boots, non-empty counts (import >= 50M objects, export >= 20M), a per-class table that sums to the total, and the
three kinds of class present. Coverage of the spawned classes is reported and scored against section 3, not gated.

## 5. Predictions

Zero clients unless said. Each names what it rests on.

| quantity | guess (interval) | rests on |
|---|---|---|
| `x_en` lap, ns per reaching entity | 11.7 (9-15) | sv1g/sv1h `i_en` 11.7 |
| `x_cast` lap | 135 (110-150) | sv1h `i_cast` 138, here without the orphan and owner tests |
| pair, ns | 147 (120-165) | sum |
| `x_rel` lap | 22 (12-45) | one virtual call plus the second `enabled()`; item overrides may cost more |
| `x_gate` lap | 3 (0-10) | three field tests |
| share of walked entities that reach the test | 0.85 (0.65-1.00) | sv1g: `sv_make` 12.3 ms/s over 30 x 2734 walks = 150 ns per walk, against a guessed 170-180 per reaching entity. I have no direct count; wide on purpose |
| lap clock, ns | 58 (50-70) | sv1h 57-60 |
| pair cost, ms/s, mean of two boots | 12 (7-17) | 147 ns x 30/s x about 2,300 to 3,500 reaching entities; each earlier pair had one small and one large world |
| `sv_make`, ms/s, mean | 15 (10-21) | sv1g 12.3 at the small world |
| pair / `sv_make` | 0.80 (0.60-1.05) | laps over-count by about 1.1 (sv1h 1.097) |
| check: export entities compared per boot | 85M (45M-140M) | 30 calls/s x about 2,700 x 1,050 s |
| check: export old-decision-yes per boot | 100k (40k-200k) | derived from known rates, as ordered: 30 calls/s x 1,050 s = 31k for the host body, plus client windows (about 600 s x 30 x a mean of 3.75 client bodies = 67k) |
| check: import old-decision-yes per boot | 240k (150k-350k) | sv1h measured 241k and 240k |
| check: import objects per boot | 264M (220M-330M) | sv1h 264M |
| check: classes in an import table | 70 (60-86) | 57 seen plus the covered ones; the table holds 96 |
| covered monsters (of 10 tried) | 8 (5-9) | section 3 |
| covered items (of 19 tried) | 8 (3-15) | section 3; my weakest guess |
| fix stage: `x_en` lap after | 2 (0-6) | sv1h fix 3.65, here a plain copy |
| fix stage: `x_cast` lap after | 9 (4-20) | sv1h fix 9.33 |
| fix stage: GAIN A1 / A2 / rel, ns | 9.7 (6-13) / 126 (100-142) / 10 (4-14) | differences of the above |
| fix stage: GAIN total, ns per reaching entity | 133 (100-155) | lap sum 146 over 1.1 |
| fix stage: `sv_make` ns per reaching entity before / after | 176 (150-230) / 43 (25-80) | |
| fix stage: gain in ms/s | 11.6 (7-17) | 133 ns x 30/s x about 2,900 |

Outcomes: check arm passes both boots 92 %; all measure gates pass 80 %; then FIX WORTH RUNNING 88 %, BETWEEN 9 %,
DROP 3 %. Fix stage, if run: all gates pass 85 %; then CONFIRMED 85 %, PARTIAL 12 %, NO GAIN 3 %.
The sv1h miss (I guessed 5M yes-decisions, there were 240k) is why both yes-count guesses above are built from the
per-window rates and not from a feeling for size.

## 6. Limits known before the run

1. As in sv1h: no end-to-end state comparison of old against new exists for co-op. The proof is decision-equality per
   entity plus the desk read.
2. The check arm does not re-run `Net_Relevant()`; for line 680 it shows only that the two bools are equal.
3. Classes not covered after this run stay on the desk read and are listed by name in the reading.
4. A spawned object is a stand-in: one object of a class, placed by a test script, not that class in every state the
   game can put it in.
5. Before and after come from different boots with different worlds; gains are per entity, ms/s beside.
6. Zero clients decides. With per-client packets (`per_client`, off in these boots) the loop would run once per
   client and the cost would scale with players; that mode is not measured here.
7. This is a per-server cost, about 1 % of one core. It is a smaller lever than the import fix (38 ms/s).

## 7. Pin (appended 2026-12-05 03:28:07, before any 1i boot)

CI, R0-DedicatedRecon, all success. Each exe is byte-equal to its artifact's `AnomalyDX8.exe`; the seven support
files in each folder are copies of the sv1h pin's.

| build | branch, commit | CI run | folder | exe sha256 |
|---|---|---|---|---|
| 1i-m | perf/loadgen-1i-m 96bd9bcd5 | 47497180695 | coopload/bin_sv1im | cd8a97c8f2e25cdf1e2dbbe8c4db6dd6dc0529ea9a429ae0be2bc8727fd97120 |
| 1i-check | perf/loadgen-1i-check 426d9a821 | 47497182562 | coopload/bin_sv1ic | 4c22b49917584180c1ca7c40d98c56f2f663b98d7f483134b62c29b24ed75b70 |
| 1i-fix | perf/loadgen-1i-fix de443d989 | 47497420412 | coopload/bin_sv1if | a8177850f351aedbdd67d1166af2c08cf1ae73610c52bccb2257caf26acb665f |

Harness at commit 58d78dc82: `sv1i_read.py` 66693106d2c2440d9aa67e3e399a7c6b29b559379ca40837efe79c2e89a7e10e
(selftest 26/26), `zz_eperf_spawn1i.script` 68742ad6c9c612ee9d934d7bdb766ad5586484f47551e9a8f5231ca38e8e0e4e,
`coop_load.sh` 1437856b6fed72f9da5938394f64eaf509fd611d2b7d2fd2b732c926655092a9.

CodeRabbit:
- 1i-m: one minor finding. The 1-in-61 sampler keeps its count across calls, so if the entity count sat at an exact
  multiple of 61 it would time the same entities on every pass. Not changed (the count moves all the time; sv1g saw
  2,734 and 4,068). **Added limit 8:** the laps are a systematic 1-in-61 sample, not a random one; the same holds for
  the sv1g and sv1h import laps.
- 1i-fix: one question (can an actor fail the creature test); answered in section 2 and counted by the check arm.
- 1i-check: the review limit was reached at 03:13; it is retried at about 04:03 and the result is appended here as
  section 8 before the check boots. If it finds a real defect the check build is rebuilt and re-pinned first.

One wording fix to section 4: "the fix branch is left unbuilt-on" should read "the fix build is never booted".

## 8. CodeRabbit on the check build (added 2026-12-05 04:05, before any check boot)

`perf/loadgen-1i-check` 426d9a821 against `perf/loadgen-1h-check`: review ran 04:03, rc 0, **no findings**, one file
reviewed (`src/xrGame/xrServer.cpp`). Output `out/cr_1i_check.txt`, sha256
286fafb9806c231cc771aeecc358ee1f0565f49506835f76f3664fe6dee055fe. The check build is not rebuilt; the pinned exe
4c22b499 stands. Nothing from any 1i boot had been read when this was written (the measure pair was still running).

## 9. Erratum: the spawner never ran; second check pair (written 2026-12-05 04:45, before any 1i number was seen)

What happened. The measure pair (m1, m2) and the check pair (k1, k2) all ended rc 0. The single registered read ran at
04:43:41 and gave **INCOMPLETE, rc 3, no reading**: both check boots had whole import and export blocks but no
SPAWN1I_DONE line. The reader stops at that gate, so no time, count or table from any of the four boots was printed or
seen. Output: out/sv1i_measure_stdout.txt, sha256 e4422e636bed473d7bc6a48dc560c46733c1d3b99d0e7ddca9fb264fa8cba914.

Cause, and it is my fault. The spawner hooked the host actor's script update. On the co-op server that update is
retired after its first tick (a HUD script raises with no HUD; server.log line "COOP(binder): shedule_Update raised for
[actor] id=0 - binder RETIRED"). I had recorded that fact on 2026-11-20 and did not apply it. Each check boot shows
exactly one spawner line ("installed, 29 classes wanted"). So k1 and k2 are sv1h check boots over again: valid as far
as they go, but they do not thin limit 2, which was the reason for the spawner.

Fix. Spawner v2 runs from a level-wide call (AddUniqueCall, which the binder trace already uses on this server: 212
RADIUS lines in k1). It waits for the object with id 0, then 10 s of game clock, then does one class per 500 ms, and
removes itself after the DONE line. The class list, the section tests, the placement and the three log line formats
are unchanged. sha256 63a8205decb6325b460145fcf70d3228dba406db83a8a1ccf5e463ef7b483637; stub test
(loadgen/spawn1i_stub_test.lua, 2c9369a4be07249fd0eedfd4f90b846e39cb66c0fa814d4d23f34c14cba9e7be) passes under lua5.1.
Nothing else changes: same reader, same coop_load.sh, same three exes, same thresholds, same predictions.

Second check pair. This is the one retry of set K. New tags so nothing is overwritten:

    Set K': COOP_BIN=bin_sv1ic tools/coop_set.sh k3:-coop_svprof,-eperf_spawn1i k4:-coop_svprof,-eperf_spawn1i
    Read:   python3 -I tools/sv1i_read.py measure out/coop_m1 out/coop_m2 out/coop_k3 out/coop_k4

That read is the reading. k1 and k2 are kept on disk and are not read for numbers. If k3 or k4 again has no DONE line,
or a boot dies after a SPAWN1I line, there is no further retry: I report it, and the Overseer decides whether the
measure question (addition a) is read without the coverage addition (b).

Extra guess for the wrong-guess list: that the v1 spawner would run at all (I gave the check 92 %): wrong.
New guess: v2 prints its DONE line in both boots, 80 %. Most likely failure: object id 0 is not reachable through
level.object_by_id on the server, in which case there is again only the "installed v2" line.

### 9a. Overseer condition: smoke first, and a spawner-fired gate (written 2026-12-05 04:48, before the smoke)

The Overseer approved the plan in 9 on one condition: v1 failed on a fact I already had, so the order is fix, show the
fix works, then rerun. Before k3/k4 there is one short smoke boot of the check exe, alone, no clients, and only the
spawner's own log lines are looked at (did it fire, which classes spawned, which refused). No timer line and no
check-arm counter is opened. If the spawner fires (a DONE line with made >= 1), k3/k4 run. If it does not, I stop and
tell the Overseer; k3/k4 are not spent.

What I did out of order, plainly: Security's VERIFIED arrived before the Overseer's condition and I started k3/k4 at
04:47:25. The condition arrived seconds later; I stopped the task at about 04:47:35, some 10 s into the k3 boot. The
harness stopped the server and released the claim; out/coop_k3 holds only claim.txt and conditions.txt, nothing was
read. That aborted start is not a boot of the set and not a retry; the registered pair k3/k4 is still to run, and
coop_series.sh recreates out/coop_k3 at its start.

Smoke: `COOP_BIN=bin_sv1ic tools/coop_smoke1i.sh` (new script, own shared claim of 12 min, stops at the DONE line or
after 300 s, then waits 20 s and notes whether the server is still alive). Output out/smoke1i_spawn.txt holds the
SPAWN1I lines and their counts only. The smoke is not a boot of set K and is not read by the reader. Guess: DONE line
seen 80 %; made 12 to 22 of 29; the server alive 20 s later 90 %.

Reader gate added (COMPLETE, rc 3): each check boot needs one DONE line whose made count is at least 1 and equals the
number of SPAWN1I class lines. A silent no-op, or a DONE with made 0, reads INCOMPLETE and never as coverage. No other
reader line changes; thresholds, check arm and rules are as registered. The selftest (27/27) now removes its temp
folder (Security's LOW). This reader change is made after an INCOMPLETE that showed no numbers, so it is not a re-score.

### 9b. Smoke result (written 2026-12-05 04:51, before k3/k4)

Smoke 04:49:56 to 04:50:58, rc 0, out/smoke1i_spawn.txt sha256 ed16b6575b2d339cf4c9b813d2d2020c9f35b12ff435c003a1c4a8eddf74c772.
The spawner fired: DONE line after 42 s, **made 25, missed 4**, server alive 20 s later. All ten monsters were made
(listed sections). Items made 15 of 19; refused with no_section: S_PDA, WP_VINT, WP_WALTH, WP_SHOTG. Five items came
from the system.ltx lookup, not my list (S_FOOD booster_script, E_STLK army_nosorog_outfit, WP_HPSA wpn_fn57,
WP_USP45 wpn_fnp45, WP_GROZA wpn_fn2000). No timer or check-arm line was opened.
Guesses: DONE seen, right; alive, right; made 12 to 22, **wrong** (25: I under-guessed).
Condition met, so k3/k4 run. "Made" is not yet "covered": covered means the class shows in both check tables.

### 9c. k3 died after spawner lines: stopped, no retry (written 2026-12-05 04:52)

k3 started 04:51:16 and the server died at 04:52:09 in the first zero-client window (set rc 1; k4 not started; claim
released). The spawner had printed 11 class lines (ten monsters and S_M209). The monsters fought each other; the
second death (bloodsucker killed by psy dog) ended in a fatal Lua error on the server ("error in error handling",
unprotected luabind call, script_engine.cpp:331). Log kept as out/coop_k3/server_died.log, sha256
4e85b2f4132c0a23943a78158f4b879f6867c4ef0922f0caf57ef02afb1c7762. Entered in BUGFIXES.md.

By the rule in section 4 (a check boot dies after a SPAWN1I line) I stop here and report; no retry is spent and none
is left for set K in any case. No timer, count or check table from any 1i boot has been read. The smoke did not show
this because it stopped 20 s after the DONE line, before any monster had died. My guess that monsters 80 to 110 m
from the host would "leave the host alone at first" missed that they are within reach of each other: wrong.

Open for the Overseer: (1) read the measure question on m1 m2 with k1 k2 as the check boots (whole blocks, sv1h-level
coverage, no spawned classes); that needs the new spawner-fired gate not to apply to k1/k2, so it is a reader change
and the Overseer's call. (2) a further check pair with items only (15 item classes were made in the smoke, none of
them fights), which thins the item part of limit 2 and leaves all 11 monster classes on the desk read.

### 9d. Overseer ruling: read the measure question on m1 m2 with k1 k2 (written 2026-12-05 04:54, before the read)

Ruling: option 1, once. The read is

    python3 -I tools/sv1i_read.py measure-nospawn out/coop_m1 out/coop_m2 out/coop_k1 out/coop_k2 > out/sv1i_measure_k12_stdout.txt

The spawner-fired gate (9a) does not apply to k1 and k2. Why: in those two boots the spawner never ran (9), so there
is no DONE line and nothing was spawned; they are whole check boots of the kind sv1h read. The new mode
`measure-nospawn` differs from `measure` in that gate's scope and nothing else: in place of "the spawner fired" it
requires that the boot holds NO spawner class, miss or DONE line at all, so it cannot be pointed at a boot where the
spawner did run. Every other gate, the check arm, the thresholds and the rule are the same code. Selftest 30/30.

Coverage for this read is sv1h level: no spawned classes. **Limit 2 stands unchanged** in the reading: the 11 monster
classes and the 26 item and other classes the check has never seen stay on the desk read, named. The coverage
predictions of section 3 (covered monsters 8 of 10, covered items 8 of 19, the named list) are scored as not tested,
and I count the coverage addition as failed on my side, twice.

k3's timers, counts and check tables stay unread for good. Its log is kept only as the crash record
(out/coop_k3/server_died.log); the reader is never run on it.

Plainly: while testing the new mode I ran it once on m1 m2 with two check folders that do not exist, with all output
thrown away, to see the exit code (3). Nothing was printed to me; it was still a run on real data that I should have
done on fixtures only.

After the read: FIX WORTH RUNNING leads to one items-only check pair (a new spawner version through Security) and
set F; DROP ends 1i, the 665/680 fix is dropped and the fix build is never booted; BETWEEN goes to the Overseer.

### 9e. Measure read done; items-only check pair registered (written 2026-12-05 04:55, before any k5/k6 or f boot is read)

Measure read, once, 04:55:03, rc 0: out/sv1i_measure_k12_stdout.txt, sha256
e86327b8ad9e8fd0fa8869bd982011685d689ebda4dfe0de0e89b3a6d5a2be55. Check arm PASS in both boots, import and export;
calibration and trust ok; pair cost 11.596 ms/s at zero clients: **FIX WORTH RUNNING**. Set F (f1, f2 on bin_sv1if)
started 04:55:14 as registered in section 4; its read is the registered `fix` read, unchanged.

Items-only check pair (the Overseer's option 2: one pair, items only, no monster rig).
Spawner v3: the ten monster rows are removed from the list and nothing else changes (sha256
25c3b4dfa9467ba4347c2560094dd16ea847e5d004058c0b5911f21196ad38c7; stub test
bd906ffae233180aff28ce3a8a7f2da0537f2042382ed3b2770af8afe35514d1 passes and asserts no monster is tried). It is
installed only after set F has ended, because coop_load.sh copies the spawner at every server start.

    Set K'': COOP_BIN=bin_sv1ic tools/coop_set.sh k5:-coop_svprof,-eperf_spawn1i k6:-coop_svprof,-eperf_spawn1i
    Read:    python3 -I tools/sv1i_read.py measure out/coop_m1 out/coop_m2 out/coop_k5 out/coop_k6 > out/sv1i_items_stdout.txt

Read once. What it is read for: the check arm on k5 and k6 (all difference counts 0 with the item classes present) and
the coverage lines. The timing part of that output is the same m1 m2 data as the measure read and is not a second
score. No retry: if a boot dies or the spawner does not fire, the item classes stay on the desk read and I say so.
All 11 monster classes stay on the desk read whatever happens (10 no longer tried, SM_DOG_F never tried).
Guesses: both boots end rc 0, 85 %; spawner makes 15 of 19 in each (as the smoke), 80 %; items covered in both
tables 12 (8 to 15): a spawned item lying on the ground is exported, but it shows in the IMPORT table only if a
client sends an update for it, so some may show in export only and count as not covered; check arm PASS 95 % given
complete boots.
