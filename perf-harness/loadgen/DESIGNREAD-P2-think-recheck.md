# Design read (paper only), 2026-12-04: P2, the Think planner's re-check loop (`p_act_t`, 1.95 ms/s per player)

Read-only. Nothing was built, run or edited. Every claim is tagged **V** (VERIFIED: I read the line cited) or
**I** (INFERRED). Paths: `E/` = `StalkerMPMod/engine-perf-loadgen/src/`, `P/` = `coopload/sv/gamedata/scripts/`
(the loose pack, symlinks into gamma_flat), `S/` = `plan-facts/stock_scripts/_unpacked/scripts/`.

## 0. Limits, first
- **The pack does not hold the core AI scripts.** `P/` has no `xr_motivator`, `modules`, `xr_logic`, `state_mgr`,
  `xr_walker`, `xr_gather_items`, `xr_corpse_detection`, `post_combat_idle` ... For those I read `S/`, the unpacked
  stock copy, on the assumption that the server loads them from `db/`. I did not prove `S/` is byte-equal to the
  archive. (The state_mgr read said the live `xr_motivator` is GAMMA's; there is none in `P/` today.)
- **Load-time monkeypatching exists.** `P/perk_based_artefacts.script:4414` wraps `xr_meet.evaluator_contact.evaluate`.
  I searched `P/` for `.evaluate =` only; other patch styles (replacing a helper such as `IsWounded`, `find_valid_*`)
  were not swept. Any evaluator body quoted here may be wrapped by a mod I did not find.
- **Which evaluators are hot is derived from code, not counted.** There is no per-evaluator counter. Section 2 is the
  set the code must produce for an idle NPC; the per-NPC mix (combat, danger, dead) is not measured.
- The cost split in section 3 is an estimate. No probe separates dispatch from Lua body.
- Per-call numbers in 1.2 come from six single 5 s lines of boot f1 (`out/coop_f1/svprof_n{0a,2,4}.txt`), no spread.
- I did not read the graph engine (`ai().graph_engine().search`), luabind's class `__index`, or the scheduler's
  budget code beyond the lines cited.

## 1. What runs under `p_act_t` (Q1)
Call chain, all **V**:
- `CAI_Stalker::shedule_Update` -> `Think()` (`E/xrGame/ai/stalker/ai_stalker.cpp:1604-1610`) -> `brain().update`
  (`:1705`) -> `CStalkerPlanner::update` -> `inherited::update()` (`E/xrGame/stalker_planner.cpp:81`).
- `CPlanner::update` calls `solve()` then `current_action().execute()` (`E/xrGame/action_planner_inline.h:78,145`).
- `solve()` returns at once if `actual()` holds, else clears the cache and searches
  (`E/xrGame/problem_solver_inline.h:414-440`).
- `actual()` (`problem_solver_inline.h:76-111`): if `m_actuality` is false it returns false with no evaluation
  (`:78`). Otherwise it walks **`current_state().conditions()`** in ascending condition id and calls
  `evaluate()` on each (`:94-101`), stopping at the first value that differs from the cached one (`:101-105`).
  The probe wraps exactly this loop (`:93`); `p_aev_t` counts its `evaluate()` calls (`:100,109`).

**The set iterated is the cache left by the last search**, not the plan's preconditions and not all evaluators:
- The cache is filled lazily by `evaluate_condition` (`problem_solver_inline.h:224-243`), called from
  `CAbstractOperator::applicable` / `apply` (`E/xrGame/operator_abstract_inline.h:255,281,323,352`) and
  `is_goal_reached_impl` (`problem_solver_inline.h:322,348`).
- The Think planner is a forward search (`_reverse_search = false`, `E/xrGame/ai/stalker/ai_stalker.h:34-41`). **V**
- At each vertex the search offers **every** operator (`begin()`, `problem_solver_inline.h:289-293`). `applicable`
  walks one operator's preconditions in ascending id, evaluating any not yet cached, and returns at the first
  mismatch (`operator_abstract_inline.h:278-293`). **V**
- So after a search the cache is the union, over all operators, of each operator's precondition prefix up to and
  including its first failing one. With roughly 35 operators on the root planner this is nearly every evaluator
  that appears in any precondition. **I** (follows from the lines above; start vertex being empty not read).

### 1.1 The "17.4 per update" figure is an average over root and nested planners
- `CStalkerPlanner`'s C++ operators are themselves planners (`stalker_planner.cpp:142-178`). Their `execute()` calls
  their own `update()` (`E/xrGame/action_planner_action_inline.h:62-66`). **V**
- The depth guard in `actual()` is scoped to the loop only (`problem_solver_inline.h:91-107`), so a nested planner
  updated from `execute()` runs at depth 0 and is counted in `p_upd_t` / `p_aev_t` / `p_act_t` too
  (`action_planner_inline.h:73-75`). **V**
- Raw lines, boot f1 (**V**, numbers read from the log; one 5 s line each):

| Window | thinks | p_upd_t | upd per Think | p_aev_t | **evals per Think** | p_act_t ms | **us per eval** | p_act_t / t_brain |
|---|---|---|---|---|---|---|---|---|
| n0a | 98 | 148 | 1.51 | 2600 | 26.5 | 1.76 | 0.68 | 0.83 |
| n2 | 413 | 678 | 1.64 | 14649 | 35.5 | 18.39 | 1.26 | 0.87 |
| n4 | 547 | 977 | 1.79 | 16961 | 31.0 | 18.26 | 1.08 | 0.81 |

- **Per stalker Think the loop makes about 26 to 36 evaluator calls, not 17.** If a nested ALife planner re-checks
  its 3 evaluators (`E/xrGame/stalker_alife_planner.cpp:40-43`), the root planner re-checks about 25 to 34. **I**
- The re-check loop is 81 to 87 % of `t_brain`. About 45 us per Think at n2.

## 2. Which evaluators (Q2)
For an NPC idling in a job scheme, the active action's preconditions all pass, so all of them are cached. They are:
its own `need_*`, plus `alive/enemy/danger/anomaly`, plus the common set added by
`modules.add_common_precondition` (`S/modules.script:276-291`: meet, wounded, abuse, wounded_exist, corpse_exist,
then every scheme's `npc_add_precondition`). Other operators add their prefixes. Order is ascending id
(`E/xrGame/stalker_decision_space.h:15-67`, `S/xr_evaluators_id.script`, the `evaid` constants). **V** for each
registration line below; membership in the cache is **I**.

| # | id (order) | Evaluator | Where | Pure? |
|---|---|---|---|---|
| 1 | alive (0) | C++ `g_Alive()` | `E/xrGame/stalker_property_evaluators.cpp:71-74` | pure |
| 2 | puzzle_solved | C++ const | `stalker_planner.cpp:128` | pure |
| 3 | items | Lua `evaluator_gather_items`: `if true then return false end` | `S/xr_gather_items.script:546-549`, registered `:580-581` | pure; a Lua call for a constant |
| 4 | enemy | Lua `evaluator_combat_enemy` (replaces the C++ one, root **and** combat planner, one shared storage) | `S/post_combat_idle.script:11-75`, `:218-222` | **side effects**: writes `st.timer`, **draws `math.random`** (`:35`), `animation:set_state(nil)` (`:72`) |
| 5 | danger | Lua `evaluator_danger` (root and danger planner) | `P/xr_danger.script:403-408`, `eval_danger :332-`, `:947-955` | **side effects**: sends `npc_on_eval_danger` with a new table (`:337-338`), runs a condlist pick (`:367`), writes `a.danger_time/inertion/type`, **writes `danger_flag` (`:406`), which at least nine other evaluators read** (`has_danger :57-61`, or the field directly); #4 sorts before it and so reads the previous tick's value |
| 6 | anomaly | C++ | `stalker_property_evaluators.cpp:296-312` | reads; `dwfChooseAction` not read |
| 7 | script+50 corpse_exist | `evaluator_corpse` | `S/xr_corpse_detection.script:401-441`, `find_valid_target :294-` | **side effects**: two condlist picks stored (`:430-431`), 250 ms timer, scan index, `corpse_already_selected` on other NPCs |
| 8 | script+55 wounded_exist | `evaluator_wounded_exist` | `S/xr_help_wounded.script:208-239`, `:98-` | **side effects**: scan index, `selected_id`, flags on other NPCs |
| 9 | script+101/102/104 state_mgr idle, idle_alife, logic_active | `S/state_mgr.script:83-112,119-153,185-187`, registered `:547-550` | +101, +102 **write `st.combat` / `st.alife`**; +104 pure |
| 10 | need_* of every scheme the NPC has used (walker, animpoint, beh, patrol, sleeper, remark, cover, smartcover, companion, campfire_point, camper) | e.g. `S/xr_walker.script:8-10`; body `xr_logic.is_active`, `S/xr_logic.script:618-626` | pure (two table reads), except an error branch that prints |
| 11 | script+1031 meet | `evaluator_contact`, **wrapped** by `P/perk_based_artefacts.script:4414` | `P/xr_meet.script:38-102`, `Cmeet_manager:update :283-` | **side effects**: 500 ms timer, plays sounds, `dtimer`, `gtfo`, `commander_threat`; reads the single `db.actor` |
| 12 | script+1110 script_combat | `evaluator_check_combat` or const | `S/xr_combat.script:34-47,93,102` | pure |
| 13 | script+1120 abuse | `evaluator_abuse` -> `CAbuseManager:update` | `S/xr_abuse.script:16-21,66-91` | **side effects**: time-integrated decay, `last_update` |
| 14 | script+2010 / +2011 wounded, can_fight | `evaluator_wound` -> `Cwound_manager:update` | `P/xr_wounded.script:17-42,49-55,234-267` | +2010 **side effects**: four `save_var` writes and two global writes (`:240-241`); these change what `IsWounded` returns for evaluators later in the same loop. +2011 pure |
| 15 | 18803 rx_ff | `evaluator_dont_shoot` | `S/rx_ff.script:113-145` | **side effects**: `set_flag`, `__hold_until`, frees a vertex |
| 16 | 18815 / 18816 facer, steal_up | `P/xrs_facer.script:82-139,327-381` | **side effects**: `save_var`, `check_time` |
| 17 | 90005 gather | `eva_gather_itm` | `S/xr_gather_items.script:382-415`, `find_valid_item :216-` | **side effects**: condlist, 250 ms timer, `Items[...]`, `selected_id` |
| 18 | 188112 kill_wounded | `S/xrs_kill_wounded.script:169-195` | `find_target` not read; assume side effects |
| 19 | 188113 script_danger | `evaluator_check_danger` | `P/xr_danger.script:843-894` | clears `script_danger[id]` on expiry (`:303-311`) |
| 20 | 188114 turn_on_campfire | `S/axr_turn_on_campfire.script:145-182,80-` | **side effects**: 5 s timer, `selected_id` |
| 21 | 188116 radio_in_heli, 188117 npc_vs_heli, 188118 fight_from_cover, 188120 npc_vs_box, 188200 idiots_surge | `S/axr_radio_in_heli.script:75-134`, `S/axr_npc_vs_heli.script:98-154`, `S/axr_fight_from_cover.script:85-117`, `P/axr_npc_vs_box.script:26-54`, `P/idiots_surge.script:24-48` | reads only in the bodies I read (`best_heli` not read); npc_vs_box allocates a closure per call |

Likely hottest by body weight (**I**, unmeasured): danger (5), corpse (7), gather (17), enemy (4), meet (11),
wounded (14), wounded_exist (8), npc_vs_heli, facer, turn_on_campfire. Cheapest: 1, 2, 3, 10, 12.

Shared work repeated across bodies in one loop (**V** from the bodies): `npc:alive()` about 20 times, `IsWounded(npc)`
(`S/_g.script:2954-`, itself 4 to 5 engine calls) about 10, `xr_danger.has_danger` 9, `surge_started()` 6,
`npc:best_enemy()` about 10, `db.storage[npc:id()]` about 10.

## 3. Dispatch against Lua body (Q3) — INFERRED, not measured
- One Lua evaluator call from C++ does (`E/3rd party/luabind/wrapper_base.hpp:64-71`,
  `luabind/src/wrapper_base.cpp:33-47`, `src/pcall.cpp:30-50`, `E/xrGame/script_property_evaluator_wrapper.cpp:26-49`):
  two weak-ref fetches of self, fetch the class table, `lua_pushstring("evaluate")` (hashes the name each call),
  `lua_gettable`, an is-C-function test, push the error handler and `lua_insert`, `lua_pcall`, `lua_remove`, the bool
  conversion, inside a C++ `try`. **V** for the steps.
- Measured mean per call, body included: 0.68 to 1.26 us (table in 1.1). Idle NPCs at n0a sit at the low end.
- My estimate: dispatch is 0.15 to 0.30 us per call, so **roughly 15 to 35 % of `p_act_t` (0.3 to 0.7 ms/s per
  player) is the boundary and the rest is Lua body.** I have no measurement behind that range. A counter pair
  on evaluators 1-3 and 10 (trivial bodies) against the rest would settle it in one boot.

## 4. Update rate (Q4)
- One root planner update per `Think()`, one `Think()` per `shedule_Update` when the NPC is not under script
  control (`ai_stalker.cpp:1604-1610,1705`). Nested planners add 0.5 to 0.8 updates per Think (1.1). **V**
- `brain().update` is not gated on `g_Alive()`; only movement is (`ai_stalker.cpp:1733`). Whether dead stalkers stay
  scheduled I did not establish. **I**: if they do, each corpse pays about 30 dispatches per tick. Worth one counter.
- The interval is set by the scheduler: `dwMin + (dwMax - dwMin) * shedule_Scale()` with `t_min = 100`,
  `t_max = 250`, so 100 ms at scale 0 and 625 ms at scale 1 (`E/xrEngine/xrSheduler.cpp:360-364`,
  `E/xrGame/CustomMonster.cpp:1549-1550`). Not every frame. **V**
- Scale on the co-op server (`CustomMonster.cpp:1581-1597`, `E/xrGame/game_sv_single.cpp:3005-3111`): class 1 (the
  nearest `-coop_npc_cap`, default 24, within 150 m of any player) and story NPCs run at 0, i.e. 10 Hz; the rest
  inside the radius run at 1, i.e. 1.6 Hz; outside the radius the stock camera-distance rule applies
  (`E/xrEngine/xr_object.h:103`). Snipers always 0 (`ai_stalker.cpp:1932-1938`). **V**
- **The cap of 24 is global, not per player** (`game_sv_single.cpp:3104-3111` sorts one list). So the per-NPC rate
  does not rise with player count; beyond 24 near NPCs extra players add NPCs at 1.6 Hz. What scales with players is
  the number of online stalkers. **V** for the code, **I** for the consequence. The scheduler's time budget can also
  defer updates (`xrSheduler.cpp:423-424,456`); not analysed.

## 5. Is anything provably bit-identical? (Q5)
**Plainly: no change here is provably safe by reading alone, and nothing I found that is safe on paper is large.**
The loop is doing what the scripts ask: about 30 evaluators per Think, most with side effects, in an order that other
evaluators depend on (danger writes `danger_flag` for at least nine readers; wound writes state that `IsWounded` reads).

A caveat that applies to every dispatch-level idea: changing how many Lua objects a call allocates (the error-handler
closure, strings) moves garbage-collector steps, and so the time finalizers run. Rule One then needs proof that no
finalizer touches sim state. Only the det harness can show that; it is not readable off the code.

| # | Idea | Skips | Must be proven | Could break | Gain (my estimate) |
|---|---|---|---|---|---|
| T1 | Cache the resolved `evaluate` function per evaluator; call it with self, same order, same short-circuit | the name hash and class-table lookup per call | (a) the function found by name never changes after the first call: compare by reference on every call in a shadow build (4414 shows load-time patching is real); (b) the class-table lookup has no metamethod with effects (luabind `crep` code, not read); (c) identical handling of errors and of non-boolean returns (nil and boolean accepted, `E/3rd party/luabind/detail/policy.hpp:272-282`; anything else logs and yields false, `script_property_evaluator_wrapper.cpp:26-49`); (d) the GC caveat | a mod that reassigns a class method at run time; error text | 0.1 to 0.3; **under the 0.5 line on my own estimate** |
| T2 | Run the whole `actual()` loop as one Lua call (as I7 for state_mgr) | all but one boundary crossing per planner update | identical order and stop point; per-evaluator error isolation (today an error in evaluator k is caught, logged and read as false, and the loop goes on; a batched loop needs a `pcall` per evaluator to match, which costs most of the gain); C++ evaluators called through the binding give the same value; GC caveat | error semantics; re-entrancy if an evaluator edits the planner mid-loop (`m_actuality`) | 0.2 to 0.5, wide; unmeasured |
| T3 | Make `property_items` a const-false evaluator (the alternative is already there, commented out, `S/xr_gather_items.script:582`) | one dispatch per root update | the body is `return false` with no reads or writes (**V**, `:546-549`); no mod wraps `evaluator_gather_items.evaluate`; GC caveat | nothing found | about 1 / 30 of the cheap calls: 0.01 to 0.03. Ships in the play pack |
| T4 | Skip the duplicate when the root and a nested planner hold evaluators for the same property (enemy `post_combat_idle:219,222`; danger `xr_danger:948,955`) | one heavy call per Think, only for NPCs in combat or danger | that the second call in the same tick is a no-op on every path. It is not obviously so: `:72` calls `set_state(nil)` each time, danger sends a callback each time | callback counts, RNG if the first call did not set the timer | small (few NPCs are in combat); **not recommended** |
| T5 | Do not re-evaluate, in the search after a failed re-check, what the loop just evaluated | repeats in 1.7 % of updates | nothing: it skips side-effecting calls, so it is **not allowed** | — | at most 0.033 (P1, already CLOSED) |
| T6 | C++ fast path for "plain stored flag" evaluators | — | — | — | **none qualify.** The only pure cheap ones are 1, 2 (already C++), 3 (T3) and the `need_*` family, which read Lua tables (`active_section`); mirroring that into C++ needs every writer covered (`S/xr_logic.script:101,194,209,252,525,1310,1318`, by a text search only), as I5 |
| T7 | Per-loop memo of `alive`, `IsWounded`, `has_danger`, `surge_started`, `best_enemy` | repeated engine calls inside bodies | that no evaluator between two reads changes the answer. **False as stated** for `has_danger` (written by #5) and `IsWounded` (inputs written by #14): a memo is only valid per segment of the id order | subtle order bugs | unknown; play pack; high proof cost |
| T8 | Tighten bodies without changing calls or order (locals, no closure in npc_vs_box, no table per `eval_danger`) | Lua overhead only | same engine calls, same order, same callback arguments; the `flags` table is passed to subscribers, so it cannot be shared if any subscriber keeps it | GC caveat | unknown, likely 0.05 to 0.2; play pack |
| T9 | Read `-dbgact` once (I1 of the state_mgr read; `action_planner_inline.h:94`) | one `strstr` per planner update | the command line never changes | nothing | about 0.002; outside `p_act_t` |

**Rejected outright (Rule One):** skipping the loop when "nothing changed"; evaluating only the current action's
preconditions; any throttle of the re-check; reordering; stopping a dead NPC's planner without Caden's say.

**If one thing is done first, it should be a measurement, not a lever:** a per-evaluator time and count in the
re-check loop (keyed by condition id, root and nested apart), plus a count of Thinks by dead stalkers. That turns
section 2's ranking and section 3's split from inference into numbers, and says whether T1/T2 can reach 0.5 at all.

**Det gate for any of T1-T3, T8:** as in the state_mgr read: `-det_counters -det_passes` checkpoint hashes equal, plus
a per-NPC per-update trace of (condition id, value) in order, `math.random` call count, callbacks fired, and for T1
the by-reference compare of the cached function on every call.

## 6. Things that look like bugs, not speedups (Q6)
1. **The reading's "17.4 re-checks per update" is per planner update, nested planners included, not per stalker.**
   Per Think it is 26 to 36 (1.1). Not a code bug; the READING-sv1f wording and this task's premise should be
   corrected. **V** (probe scope) / **V** (log counts).
2. `S/state_mgr.script:165`: `evaluator_state_mgr_idle_items` reads `cid`, which is not defined in that function, so
   the test is always false. The evaluator is registered (`:551`) but its only action is commented out (`:563-572`),
   so it is dead code today. **V**; harmless unless another scheme adds a precondition on `state_mgr + 5`.
3. `P/xr_wounded.script:240-241`: `hp = ...` and `psy = ...` assign **globals** on every `evaluator_wound` call, for
   every NPC. Harmless to behaviour as far as I read (they are used on the next lines), but any other script reading
   a global `hp` or `psy` sees the last NPC's values. **V**
4. `P/xr_danger.script:337-338`: each danger evaluation builds a table and sends `npc_on_eval_danger`. I found no
   subscriber in `S/` or `P/` (only the declaration, `S/axr_main.script:125`). Waste, not a bug. **V** for the search.
5. Co-op semantics, off the perf path: the meet evaluator and `Cmeet_manager` measure against the single `db.actor`
   (`P/xr_meet.script:50-99,285-293`), so on a dedicated server NPC greeting and the "gtfo" logic follow one actor
   object, not each player. **I**; Caden's call whether that matters.
6. A Lua error inside an evaluator is swallowed and read as `false` (`script_property_evaluator_wrapper.cpp:44-49`).
   If the cached value was `true`, the re-check then fails on every update and the NPC searches every tick. The 18
   Lua errors per boot in the 1f reading are HUD scripts, so this is not shown to happen. **I**
