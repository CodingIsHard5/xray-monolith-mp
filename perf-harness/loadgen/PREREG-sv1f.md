# Registration: loadgen step 1f: weapon bone recompute, ClientSend's split, the planners' re-check loop, the squad update (one build, one boot pair)

Written 2026-12-02 before the build and any 1f boot. Ordered by the Overseer after the design reads (88c8745c7). The
order was one measurement build after the 1e reading, with an UpdateXForm sub-timer and ClientSend sub-laps. The build
carries no candidate code: L1 does not ride along. W1 stays held until the sub-timer shows how much of UpdateXForm is
the redundant recompute; under 0.5 ms/s per player it closes without code. W2 goes on the Caden list.

**Extended 2026-12-02, before any build**, by the Overseer's order after the state_mgr and squad paper read
(776e17f4f) and the 1d erratum. Added, all measure-only:
- a probe on the planners' `actual()` loop;
- planner-update and `best_weapon` counts;
- the squad update split in the overlay;
- a direct witness for `db.actor.afterFirstUpdate`, with a count of lockless-squad full scans.

Each new probe is calibrated against a known count before the reading counts. Think evaluator caching is reopened as
NOT MEASURED. If the flag is never set on the dedicated server, that is a co-op bug, reported separately.

## 0. Limits, first
- **n = 2 boots**, one save, clients joining where the save puts them. Slopes run from n0 (mean of n0a and n0b) to
  n8, over 6 windows per boot. No spread.
- **w_fresh is an upper bound for W1.** It times the forced recomputes of a skeleton already computed at the same
  `dwTimeGlobal`. It does not check that the bone inputs were unchanged, which W1 would need. W1 also keeps the RNG
  draw and the cache writes, so it can save at most this time, and likely less.
- **The strstr cost comes from a bench, not from the real calls.** Timing each call would cost more than the call
  itself. The bench runs 3 x 20000 calls on the game thread at the first report, with cache-warm and identical
  arguments. The real calls may be colder. The reading multiplies the bench's median by the counted calls.
- The probes cost time inside what they measure: two clock reads per bone compute, per UpdateXForm, per export batch
  and per send. Nothing is subtracted.
- The scheduler ran on its budget at n8 in 1b-1d, so the n8 times understate demand.
- **The overlay runs in the same boots** (`-coop_luaprof`), so b_lua and everything inside the binder carry its timer
  cost. In 1e that was about 2 % of the binder.
- P1 (evaluator caching) is an estimate, not a bound: it assumes a re-check that fails costs as much as one that
  passes. A failing loop stops early, so the estimate is likely high.
- The planner probes cover planners run inside a stalker update only. "_b" is everything in the base chain, which is
  the Lua binder; `state_mgr` is the planner there, as far as I know. If another planner runs in the binder, it is
  counted with it.
- **Commit 5663bfc03 (the planner probes) had no CodeRabbit review.** Since the reboot the CLI cannot reach its
  saved sign-in. I reviewed it by hand. Security reviews the whole diff either way.

## 1. What is built
- Engine branch `perf/loadgen-1f` from 1d's e2fe18644:
  - 7b8882148: the probes;
  - 6951226cd: the CodeRabbit follow-up, where the `-1` slot sentinel skips the clock.
  - 5663bfc03: the planner and `best_weapon` probes.
- Everything is gated by `-coop_svprof`. With it off, each probe is one load and one branch.
- Slots, all on the `COOP_SVPROF2:` line after the 1d ones:

| Slot | What it times |
|---|---|
| w_xform | `CWeapon::UpdateXForm` past its per-frame guard |
| w_calc | inside w_xform: the forced `CalculateBones_Invalidate` + `CalculateBones(TRUE)` pair |
| w_fresh | inside w_calc: the forced compute when the skeleton had already been computed at this `dwTimeGlobal` |
| k_calc | every `CKinematics::CalculateBones` past its same-time early out, from any caller |
| n_export | inside n_clsend: `Objects.net_Export` |
| n_send | inside n_clsend: `Send()` of each M_UPDATE packet (the loopback to `OnMessageSync`) |
| n_lockwait | inside n_send: `OnMessageSync` waiting for `csMessage` |
| n_import | inside n_send: `Process_update` |

- Counts: w_calcs, k_wx, w_fresh, exp_objs, exp_parented, exp_bytes, facelog (both strstr sites), plus
  facelog_ps_a/b/c from the bench.
- Added by 5663bfc03, per planner context inside a stalker update (`_t` = Think, `_b` = the base chain):

| Slot or count | What |
|---|---|
| p_act_t, p_act_b | time of `CProblemSolver::actual()`'s loop over the cached conditions (`problem_solver_inline.h`), outermost planner only |
| p_srch_t, p_srch_b | time of the search in `solve()`, when the re-check failed |
| p_upd, p_pass, p_search (each _t/_b) | planner updates, those that passed the re-check, those that searched; counted at three sites |
| p_aev, p_sev (each _t/_b) | `evaluate()` calls made by the re-check loop and by searches |
| bw_b, bw_o | `CObjectHandler::best_weapon` past its alive check, in the base chain / elsewhere |
| bw_calls, bw_ubi | those calls, and the `update_best_item_info` entries they cause |

- The overlay `zz_eperf_luaprof.script` (test-only, as in 1e) adds:
  - consecutive parts of the squad update: `sq1_refresh`, `sq1_online`, `sq1_invul`, `sq1_script_target`,
    `sq1_specific`, `sq1_generic`, `sq1_cb_squad_on_update`;
  - nested parts: `sq2_get_entity`, `sq2_target_scan`, `sq2_reach`, `sq2_loc_types`;
  - counters and witnesses: `c_actor`, `c_afu` (is `db.actor.afterFirstUpdate` set), `c_sq_locked` /
    `c_sq_unlocked` (squad updates entered with or without `__lock`), `c_scan1` / `c_scan2` (first and second form
    of `get_squad_target`) and their nil results;
  - a log line the first time `afterFirstUpdate` is seen set.
- Desk test: `lua5.1 luaprof_desk_stub.lua zz_eperf_luaprof.script`. The stub copies this build's `printf` and has
  known counts built in. The printed lines show cal_probe = 3 x binder calls, c_scan2 = c_scan1_nil, and scan calls =
  c_scan1 + c_scan2. `sv1f_read.read_win` parses them.
- How the freshness flag works:
  - Under a context bit, which is set only on the game thread with profiling on, `CalculateBones_Invalidate` notes
    whether `UCalc_Time` already equalled the current time.
  - The compute reads that note and clears it. Nothing else reads it.
  - The CustomMonster count line sits above an unbraced `if`, not under it. The repo's pre-commit hook refused my
    first placement.

## 2. What is run
`COOP_BIN=bin_sv1f tools/coop_set.sh f1:-coop_svprof,-coop_svclass,-coop_luaprof f2:-coop_svprof,-coop_svclass,-coop_luaprof`
- One EXCLUSIVE claim, using the 1b-1e series.
- `-coop_svclass` stays on so the weapon classes' UpdateCL prints beside w_xform. That is information only.
- Gates as in 1e. One retry, only for a death before data. A GPU or NVML death is held and reported, and does not use
  the retry.

## 3. Reading
`python3 -I tools/sv1f_read.py out/coop_f1 out/coop_f2`, once, after both boots. Checks run in order, and the first
failure stops the reading:

| Step | Check | Fail |
|---|---|---|
| COMPLETE | per window of both boots: at least 20 `COOP_SVPROF` lines, 20 `COOP_SVPROF2` lines with every 1f slot and count, and 15 `COOP_SVPROF_LUA` lines with binder_total, squad and the `c_*` keys | rc 3 |
| CALIBRATION, engine | every `COOP_SVPROF2` line: k_wx = w_calcs; w_fresh count at most w_calcs; bw_ubi = bw_calls. Per boot and context: sum(p_pass + p_search) / sum(p_upd) in 0.999-1.000. Per boot: the strstr bench nonzero with max/min at most 1.5 | rc 4 |
| CALIBRATION, overlay | every Lua line: cal_probe = 3 x binder calls; c_scan2 = c_scan1_nil; `sq2_target_scan` calls = c_scan1 + c_scan2; squad calls = c_sq_locked + c_sq_unlocked. Per window: binder call rate within 0.95-1.05 of the engine's b_lua call rate | rc 4 |
| SUM / TRUST | per window: (n_export + n_send) / n_clsend in 0.95-1.05; n_lockwait + n_import at most n_send x 1.02; w_fresh at most w_calc x 1.02; w_calc at most w_xform x 1.02; p_act_b + p_srch_b and bw_b each at most b_lua x 1.02; p_act_t + p_srch_t at most t_brain x 1.02; the sq1 parts sum, and each sq2 part, at most squad x 1.02 | rc 4 |

The planner identity allows 1 in 1000 because an update abandoned by a Lua error counts neither a pass nor a search.
There were 18 Lua errors per boot in 1d and 1e.

**Rules** (mean of the two boots, in ms/s per player; the line is 0.5). All are upper bounds unless said:

| Item | Implied gain | At or above 0.5 | Under 0.5 |
|---|---|---|---|
| W1 | slope(w_fresh) | OPEN, for the Overseer | **CLOSED without code** |
| L1 | slope(facelog calls per s) x the bench's median cost per call (an estimate) | BUILD CANDIDATE | CLOSED |
| L3 | 0.5 x slope(n_export + n_import) x the parented share of exported objects at n8 (an estimate) | FOR A DESIGN READ | CLOSED |
| L4 | slope(n_lockwait) | FOR A RULING | CLOSED |
| P1, Think evaluator caching (reopened) | slope(p_act_t) x the share of Think planner updates that searched at n8 (an estimate) | OPEN, for the Overseer | CLOSED |
| P2, Think re-check loop | slope(p_act_t) | FOR A DESIGN READ | CLOSED |
| P3, state_mgr re-check loop (I5, I7) | slope(p_act_b) | OPEN, for the Overseer | CLOSED |
| P4, best_weapon in the binder (I2) | slope(bw_b) | OPEN, for the Overseer | CLOSED |
| S1, squad entity index | slope(sq2_get_entity) | OPEN, for the Overseer | CLOSED |
| S2, squad target scan (S2-S4) | slope(sq2_target_scan) | OPEN, for the Overseer | CLOSED |

**Witness (no line; reported separately).** Per boot:
- whether `db.actor` exists and whether `afterFirstUpdate` was ever set;
- squad updates locked and unlocked at n8;
- first- and second-form scans and their nil results;
- scans per unlocked squad update.

If the flag is never set, I report it as a co-op bug on its own, with the scan count as its cost.

- `sv1f_read.py selftest`: 29 of 29, covering each verdict branch, each calibration failure and each trust failure.
- Realcheck on 1d's and 1e's real bytes: rc 3, because those lines have no 1f slots.

## 4. Predictions (slopes in ms/s per player, mean of the boots)
| Item | Point | 80 % interval |
|---|---|---|
| w_xform | 1.2 | 0.6 to 1.6 |
| w_calc | 1.1 | 0.5 to 1.5 |
| w_fresh (W1) | 0.6 | 0.2 to 1.2 |
| k_calc | 2.0 | 1.0 to 3.5 |
| n_clsend (as 1d) | 1.7 | 1.4 to 2.0 |
| n_export | 0.9 | 0.4 to 1.3 |
| n_send | 0.8 | 0.3 to 1.2 |
| n_import | 0.6 | 0.2 to 1.0 |
| n_lockwait | 0.02 | 0 to 0.1 |
| facelog calls per s per player | 1500 | 500 to 5000 |
| strstr cost per call | 60 ns | 30 to 200 ns |
| Parented share of exported objects at n8 | 0.55 | 0.3 to 0.75 |
| p_act_t (Think re-check loop) | 0.9 | 0.3 to 1.6 |
| p_srch_t | 0.3 | 0.05 to 0.8 |
| p_act_b (state_mgr re-check loop) | 0.45 | 0.2 to 0.7 |
| p_srch_b | 0.1 | 0.02 to 0.3 |
| bw_b | 0.15 | 0.05 to 0.3 |
| Think planner updates that searched, at n8 | 15 % | 5 to 40 % |
| Re-check evaluations per update, base | 30 | 15 to 35 |
| sq2_get_entity | 0.08 | 0.02 to 0.2 |
| sq2_target_scan | 0.15 | 0.03 to 0.35 |
| Scans per unlocked squad update at n8 | 0.02 | 0 to 0.3 |

| Outcome | Probability |
|---|---|
| CALIBRATION and TRUST pass | 60 % (many exact identities now. The risks: a bone callback computing another skeleton under the bit; the planner identity under Lua errors; a second caller of `get_squad_target` inside a squad update) |
| P1 OPEN | 10 % |
| P2 FOR A DESIGN READ | 75 % |
| P3 OPEN | 40 % |
| P4 OPEN | 5 % |
| S1 OPEN | 3 % |
| S2 OPEN | 7 % |
| `afterFirstUpdate` is set on the dedicated server (both boots) | 65 % |
| W1 OPEN (w_fresh at least 0.5) | 55 % |
| L1 BUILD CANDIDATE | 5 % |
| L3 FOR A DESIGN READ | 35 % |
| L4 FOR A RULING | 3 % |

Weakest: w_fresh, and the planner split (1d left 2.0 of t_brain unexplained, and I do not know how it divides between
the re-check loop, searches and the C++ actions). I don't know whether the stalker computes its own bones before its weapons in the same tick on the
server.

## 5. Margins
| Bound | Value | Expected | Margin |
|---|---|---|---|
| Lines per window | at least 20 | 24 | 4 |
| `COOP_SVPROF2` line | Log, no cut | about 2.2 kB | |
| `COOP_SVPROF_LUA` line | Msg cuts at 2048 | about 0.9 kB (34 keys) | 2.2x |
| strstr bench spread | max/min at most 1.5 | about 1.1 | |
| Claim | 30 min per boot plus 10 | about 17.5 min per boot | 1.7x |

## 6. Before the boots
1. CodeRabbit on the engine diff: done for 7b8882148 (two questions on the `-1` sentinel, answered by 6951226cd). Not
   available for 5663bfc03 (sign-in unreachable since the reboot). If it comes back before CI, I run it.
2. Tell the Overseer, then CI (R0-DedicatedRecon on `perf/loadgen-1f`). The artifact goes in its own folder,
   `coopload/bin_sv1f/`, with its sha256 appended here. `strings` must find `w_fresh` and `n_lockwait`.
3. `coop_load.sh` whitelists `bin_sv1f`, the one change. At that edit, also take Security's `cp --remove-destination`
   nit.
4. Committed. Security SAFE on:
   - the engine diff (e2fe18644 to the pinned commit);
   - the exe;
   - `coop_load.sh`;
   - `sv1f_read.py`;
   - `zz_eperf_luaprof.script` and `luaprof_desk_stub.lua`;
   - this file.
5. Then the set, under the gates.

## 7. Pin (appended 2026-12-04 23:10 EST, before any boot; nothing above changed)
- Engine: `perf/loadgen-1f` at 5663bfc03bbd348c3fbf07de7003713250228a69, pushed to `mp`. CodeRabbit on 5663bfc03
  (base 6951226cd) ran 2026-12-04 22:47: no new findings. So item 6.1 is done.
- CI: R0-DedicatedRecon run 47475111505, success. Artifact `r0_DX8_dedicated_bin`, unpacked in
  `coopload/dl_47475111505/`.
- Exe: `coopload/bin_sv1f/OurDedicatedDX8.exe`, sha256
  `b4890ccaf2944d4fde3805e10e4d8809738eeaceeeff0f17a86ad65aa462e826`. `strings` finds `w_fresh`, `n_lockwait`,
  `p_act_b`, `bw_ubi`, `facelog_ps_a` and `k_wx`, once each. The folder list is `coopload/bin_sv1f.sha256`. The seven
  support files are byte-equal to `bin_sv1d`'s.
- Harness files, by sha256:
  - `coop_load.sh` 395ce3a9fc3da81a0718015c96e219267c2e683af1d79252560c004b2f13d7db (950e9efe7: whitelist plus
    `cp --remove-destination`)
  - `zz_eperf_luaprof.script` c06f8d1fd4ea60740ede5d57335b5cb0f7548da7cb5a3457b8502d354e6ce751
  - `luaprof_desk_stub.lua` 544f1637f9aaaa6171ffe9783b7142a8e8ab3447ad8db18791e14a6fb7a778f1
  - `sv1f_read.py` b43a8fb2b769868d93b62a3fec394877864dfbf35f1aa059fede8350a8f2537f (selftest 29 of 29, re-run
    2026-12-04)
  - `coop_set.sh` 19f53bea, `coop_series.sh` 5a233b0b: unchanged since 1e.
- This file's own hash is taken from the commit that adds this section.
