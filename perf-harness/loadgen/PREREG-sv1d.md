# Registration: loadgen step 1d, the Rule-One-safe levers measured (one boot pair)

Written 2026-12-02 before any 1d boot. Ordered by the Overseer after `LEVERS-coop-per-player-cost.md` (3c53aaecf): one
measurement build and one boot pair for binder Lua, Think caching potential, memory sub-laps plus the squad index,
allocations, and the unsplit objects and net slots. Values are pre-registered per item. Sums reconcile within 0.95 to
1.05, under one set claim, after Security SAFE. The added rule: an item becomes a build candidate only if its measured
slope implies a gain of at least 0.5 ms/s per player; items under that are closed. Report and park after the reading.
No lever is built before the Overseer rules.

## 0. Limits, first
- **n = 2 boots**, one save, clients joining where the save puts them. Slopes from n0 (mean of n0a, n0b) to n8, 6
  windows per boot; no spread. In 1c the memory step differed 3x between boots, so any one item can disagree.
- **The probes cost time inside what they measure.** Most of it is the allocator probe, two clock reads on every
  xrMemory call inside a stalker update. st_total and its laps are inflated by it. The reading prints st_total
  against 1c's (information, not gated).
- The implied-gain formulas below are fixed judgements, not measurements, except "all repeats removed", which is an
  upper bound. An item past 0.5 is a candidate to look at, not a promise of that gain.
- The Lua split comes from a test overlay (`zz_eperf_luaprof.script`) that wraps 11 functions and one callback name,
  only inside the stalker binder update. A function called through a local alias is not seen. Its calibration
  (us per wrapped call) is printed, not subtracted.
- The scheduler ran on its budget at n8 in 1b and 1c, so the n8 times understate demand.

## 1. What is run
- Exe: CI build of perf/loadgen-1d e2fe18644 (43c23c0f8 plus the CodeRabbit fix: an atomic context flag), pinned below before
  the boots. `coopload/bin_sv1d/`: DLLs and ini copied from `coopload/bin_svstalker` (byte-equal), plus the new exe.
- `COOP_BIN=bin_sv1d tools/coop_set.sh d1:-coop_svprof,-coop_svclass,-coop_luaprof d2:-coop_svprof,-coop_svclass,-coop_luaprof`:
  one EXCLUSIVE claim for both boots, the 1b/1c series (n0a n0b n1 n2 n4 n8).
- `coop_load.sh` (changed): whitelists `bin_sv1d`, and copies `harness/zz_eperf_luaprof.script` into the scratch
  server's scripts on every server start. That script is inert without `-coop_luaprof`.
- Gates as in 1c. One retry, only for a death before data. A GPU or NVML death is held and reported, and does not use
  the retry.

## 2. Reading
`python3 -I tools/sv1d_read.py out/coop_d1 out/coop_d2`, once, after both boots.
- **COMPLETE (global):** at least 20 COOP_SVPROF, COOP_SVPROF2 and COOP_SVPROF_OCLASS lines in every window of both
  boots. Otherwise exit 3; nothing reads. The Lua split alone needs 15 COOP_SVPROF_LUA lines per window.
- **Per-item trust, every window of both boots.** A failing item is NOT TRUSTED and decides nothing; the others read.

| Item | Check |
|---|---|
| memory | the 10 memory laps sum to st_memory within 0.95-1.05 |
| think | t_brain + t_move sum to st_think within 0.95-1.05 |
| objects | the OCLASS total reconciles to the objects slot within 0.95-1.05 |
| binder | b_lua at most st_base x 1.02 |
| evaluators | t_eval + t_lua_act at most st_think x 1.02; t_eval_rep at most t_eval x 1.02 |
| allocations | a_alloc at most st_total x 1.02 |
| find | m_find at most m_visual x 1.02, and memory trusted |
| net | n_clsend + n_report + sv_update at most net_update x 1.02 |
| Lua split | parts at most binder_total x 1.02 |

  Every stalker-only slot must have 0 time on other threads.
- **Implied gain per item** (mean of the two boots, ms/s per player; fixed now):

| Item | Formula | Kind |
|---|---|---|
| Binder Lua | max(0.3 x slope(b_lua), 0.5 x the largest Lua part's slope) | lever |
| Think evaluator caching | slope(t_eval_rep), the upper bound (all repeats removed) | lever |
| Squad-list index | 0.8 x slope(m_find) | lever |
| Allocations | 0.5 x slope(a_alloc) | lever |
| Memory sub-laps | 0.5 x the largest sub-lap's slope | design read only |
| Objects by class | 0.5 x the top class's slope | design read only |
| Net | 0.5 x the larger of slope(n_clsend) and slope(net residual) | design read only |

- **Rule:** implied gain at least 0.5 -> BUILD CANDIDATE (levers) or FOR A DESIGN READ (no lever named in advance).
  Under 0.5 -> CLOSED. `sv1d_read.py selftest` covers each branch, 15 of 15. A realcheck on 1c's real bytes (no
  COOP_SVPROF2 lines) gives COMPLETE failed, rc 3.
- The memory boot difference: the reader prints the 10 memory laps at n8 per boot, and the counters (find calls and
  list length, evaluations, repeats, Thinks, allocations).

## 3. Predictions (values; slopes are ms/s per player, mean of the boots)
| Item | Point | 80 % interval |
|---|---|---|
| b_lua slope (Lua share of base's 1.70) | 1.2 | 0.6 to 1.6 |
| Largest Lua part | state_mgr, 0.45 | 0.15 to 0.9 |
| Lua parts cover binder_total | 70 % | 40 to 90 % |
| t_eval slope | 0.85 | 0.3 to 1.4 |
| t_eval_rep slope | 0.08 | 0 to 0.3 |
| t_lua_act slope | 0.6 | 0.2 to 1.2 |
| t_brain share of st_think | 70 % | 50 to 90 % |
| m_find slope | 0.05 | 0 to 0.2 |
| a_alloc slope | 0.25 | 0.05 to 1.0 |
| Top objects class | CAI_Stalker, slope 2.7 | 1.2 to 3.5 |
| n_clsend + n_report explain the net gap | under 30 % of it | |

| Verdict | Probability |
|---|---|
| Binder Lua CLOSED (implied 0.36) | 60 % |
| Think caching CLOSED | 85 % |
| Squad index CLOSED | 95 % |
| Allocations CLOSED | 75 % |
| Objects: top class FOR A DESIGN READ | 70 % |
| Memory: a sub-lap FOR A DESIGN READ | 25 % |
| Net: FOR A DESIGN READ | 30 % |
| At least one BUILD CANDIDATE among the four levers | 40 % |
| COMPLETE, and every item trusted | 65 % |

| Where the memory difference between the boots sits (more than 60 % of it in one sub-lap) | Probability |
|---|---|
| m_visobj | 35 % |
| m_item | 25 % |
| m_danger | 15 % |
| m_visual | 15 % |
| other | 10 % |

Weakest: the objects slot and the net gap. I have no model of either, so those values are guesses.

## 4. Margins
| Bound | Value | Expected | Margin |
|---|---|---|---|
| Lines per window | at least 20 (Lua 15) | 24 by design | 4 (Lua: 9) |
| COOP_SVPROF line | Msg cuts at 2048 | unchanged from 1c, about 1 kB | 2x |
| COOP_SVPROF2 / OCLASS / LUA lines | Log, no cut | about 1.0 / 1.7 / 0.4 kB | |
| Claim | 30 min per boot + 10 | 1c boots took about 18 min | 1.7x |

## 5. Before the boots
1. CodeRabbit on the engine diff; fixes in.
2. CI green; the artifact in its own folder; its sha256 appended here; `strings` finds `COOP_SVPROF2` and `b_lua`.
3. Committed. Security SAFE on:
   - the engine diff (f28b66e56..the pinned commit)
   - the exe
   - `coop_load.sh`
   - `zz_eperf_luaprof.script`
   - `sv1d_read.py`
   - this file
4. Then the set, under the gates.

## Pin (appended 2026-12-02, before any 1d boot)
- CI run 46865753457 on perf/loadgen-1d e2fe18644: all three builds succeeded; DX8 dedicated 0 errors.
- `coopload/bin_sv1d/OurDedicatedDX8.exe` sha256 738116bf4d96baa5cf5ba0dc8b75b5ec54d1ae5deb490a5c71a275f77ee3cf28 (artifact `_build/_game/bin_dbg/AnomalyDX8.exe`).
  `strings` finds `COOP_SVPROF2`, `b_lua` and `COOP_SVPROF_OCLASS`. The other files are byte-equal to `coopload/bin_svprof`.
  Folder hashes: `coopload/bin_sv1d.sha256`.
