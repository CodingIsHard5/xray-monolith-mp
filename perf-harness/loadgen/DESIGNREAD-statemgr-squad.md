# Design read (paper only), 2026-12-02: `state_mgr:update` and the squad update in the stalker binder

Ordered by the Overseer after the 1e reading (2a7d9704b): for each idea, what it writes, whether it is Rule-One-safe,
the expected gain with an interval, and the det-gate plan. No code. Two Opus sub-agents drafted the reads. I re-checked
the citations each conclusion rests on (marked "checked"). Gains are ms/s per player.

Paths:
- Stock Lua: `plan-facts/stock_scripts/_unpacked/scripts/`.
- Live GAMMA scripts: `/media/caden/games/gamma_flat/gamedata/scripts/`.
- Engine: `StalkerMPMod/engine-perf-loadgen/src/xrGame/`.

## 0. Limits, first
- Paper reads. Every gain is reasoning, not a measurement. The 1e numbers behind them are n = 2 boots, one save.
- The stock scripts are an unpacked copy. I did not prove they are byte-equal to the game's packed archive.
- A Lua change ships in the play pack, so it needs Caden. A C++ change ships in the exe.

## (a) `state_mgr.state_manager:update` (1e: 0.867, about 45 % of the binder)
**Which version runs.** The stock one. gamma_flat has no `state_mgr.script` or `state_mgr_goap.script`. Two GAMMA
patches touch `set_state` and `bind_manager`; neither touches `update`.

**What one update does.** It is a second GOAP planner per stalker, run on every binder update:
- `state_mgr.script:456` calls `planner:update()` once. The loop at `:493` repeats it until the action is `end` or
  `locked`, or stops changing (checked).
  - Sitting on `end`: 1 call.
  - Sitting on a `locked_*` action: 2 calls. `locked_external` is true whenever `st.combat` or `st.alife` is set
    (`:275`, checked), so those NPCs pay double.
- Each C++ `CPlanner::update` calls `solve()`, then `execute()`. `solve()` returns early only if `actual()` holds.
  **`actual()` re-calls `evaluate()` on every cached condition, on every update** (`problem_solver_inline.h:76-95`,
  checked). A search runs only when one of them changed.
- `state_mgr_goap.script` registers 43 evaluators. **All are Lua.** Up to 35 are re-called per update.
- Steady state per update, by the agent's count from the code: about 35 C++→Lua calls and 50-60 Lua→C++ calls.
- The `weapon` evaluator and `end:execute` each call `best_weapon()`. On every call that looks up
  `_g.update_best_weapon` by name (`ai_stalker_fire.cpp:472-476`, checked), sends the `npc_on_choose_weapon` callback
  and scans the inventory.
- `CPlanner::update` also runs `strstr(Core.Params, "-dbgact")` on every call (`action_planner_inline.h:86`, checked).

**What writes.** Skipping calls is not safe, because several evaluators have side effects:
- `end` writes `st.combat` and `st.alife`.
- `direction` renormalises `look_dir` and may fire a callback.
- `weapon` runs the `best_weapon` chain, whose Lua subscriber keeps time-based state.
- Action `initialize()` bodies make the engine calls and draw `math.random`.

**Where the time likely goes** (estimates):

| Part | Share |
|---|---|
| Evaluator dispatch through luabind | 50-65 % |
| The two `best_weapon` chains | 15-30 % |
| Searches during transitions | 5-20 % |
| The rest | 5-10 % |

| # | Idea | Writes | Rule One | Gain | Risk | Ships in |
|---|---|---|---|---|---|---|
| I1 | Read the `-dbgact` flag once, not per planner update | none | yes: the command line never changes | 0.003-0.02 | very low | exe |
| I2 | Cache the `_g.update_best_weapon` functor | none | needs proof the function is never reassigned (a shadow compare of the reference on each call) | 0.01-0.06 | low | exe |
| I3 | Tighten the evaluator bodies: locals for `self.st` and the state row, cached method lookups, same engine calls in the same order | none | yes by construction; assert `state_lib.states` identity | 0.05-0.15 | low | **play pack** |
| I4 | A native `planner:update` binding that skips one Lua round trip | none | yes, if nothing overrides `update` for this planner (assert it) | 0.01-0.04 | low | exe + play pack |
| I5 | Storage-backed evaluators for the 12 that depend on `target_state` only, written in `set_state` | planner storage | needs proof: `set_state` is the only writer of `target_state` (grep plus a `__newindex` trap); dual evaluation with asserts in shadow builds | 0.10-0.25 | medium | exe + play pack |
| I6 | The same for the animation, animstate and look evaluators | planner storage | needs proof; many writers, including engine animation callbacks | +0.08-0.20 | high | exe + play pack |
| I7 | Run `actual()` as one batched Lua call: same order, same stop at the first mismatch | none | needs proof of identical order and short-circuit | 0.10-0.30 | medium | exe + play pack |

**Rejected, all for Rule One:**
- An early-out on `end` or `locked`, or "skip if unchanged": it skips the side effects above.
- Dropping the second loop pass on `locked_external`: same reason.
- Reordering `best_weapon`.
- Swapping evaluators at `set_state`: it forces a re-solve, which changes the order of side effects.

**Det gate for any of I1-I7:**
- Old against new on the det harness with `-det_counters -det_passes`: per-pass checkpoint hashes equal.
- Plus a Lua trace, per NPC per update, compared exactly:
  - the planner action id sequence;
  - every evaluator call (id and value, in order);
  - every engine call from `state_mgr*` code, with arguments;
  - the `math.random` call count;
  - callbacks fired;
  - hashes of `st.combat`, `st.alife`, `look_dir` and `callback`.
- I5-I7 also evaluate both ways in-process and assert equality, on pure evaluators only.

## (b) `sim_squad_scripted:update` on the binder path (1e: 0.464, under the line; spiky)
**How it is called.** `xr_motivator.script:476-479` calls `self.squad:update()` on every binder update of the squad's
commander, with no throttle. The live file is GAMMA's (ZCP 1.4).

**Steady cost per call** (about 55 us in the quiet 1e window):
- `generic_update` calls `simulation_objects.get_server_entity(id)`, a linear scan of the whole simulation registry
  with a luabind `.id` read per entry (`simulation_objects.script:158-165`, checked).
- `refresh` → `show()` (the Milspec PDA patch): 7 map-spot calls, 2 new closures and a string concat per call.
- Mod-option reads.
- The `squad_on_update` callback, with 5 subscribers.

**Spikes.** A retarget runs `SIMBOARD:get_squad_target`: a scan of the whole registry with about 10-15 engine calls per
entry (`sim_board.script:396-421`, checked). When it finds nothing, the line runs it **a second time**:
`get_squad_target(self) or get_squad_target(self,false,true)` (`sim_squad_scripted.script:379`, checked). The function
takes one parameter, so the second call is identical.

**A possible co-op bug, not yet shown.** A squad with no target is locked from retrying by
`self.__lock = db.actor and db.actor.afterFirstUpdate` (`:389`, checked). If `afterFirstUpdate` is never set on the
dedicated server, the lock never holds, and every such squad runs two full scans on every commander update. My
2026-11-20 notes say that flag was not set on some harness boots. One count in the next measurement settles it. If it
is real it goes in BUGFIXES.md, and the fix (setting the flag on the server) changes squad behaviour, so it is
Caden's call.

| # | Idea | Writes | Rule One | Gain (of 0.46) | Risk | Ships in |
|---|---|---|---|---|---|---|
| S1 | An id→entity index for `get_server_entity`, kept in register/unregister | index only | needs proof that registry ids are unique (assert at register; shadow-compare scan against index) | 0.03-0.15 | low | play pack |
| S2 | Skip the identical second `get_squad_target` when the first returns nil | none | yes, on paper: nil means no candidates, so no RNG draw and no write; the scan reads only frame-constant state | about 0 if the lock works; up to half the scan cost if it does not | very low | play pack |
| S3 | Hoist per-entry constants in the scan (ids, class ids, level, the per-faction prior sum computed with the identical loop) | caches | needs proof that the props are written only at init | 0.05-0.15, mostly spikes | medium | play pack |
| S4 | Monster squads scan a per-level sub-array kept in registry order | index only | needs proof that the skipped entries all score 0 and the order is kept | 0.02-0.10 | medium | play pack |
| S5 | No closures or string concat per call in the Milspec `show()` | none | yes (pure) | 0.005-0.02 | low; a GAMMA mod file | play pack |
| S6 | Cache the mod-option reads, invalidated on change | cache | needs proof of the invalidation | 0.005-0.02 | low | play pack |

**Rejected:**
- Throttling the binder call, or spreading the scan over frames.
- Caching `get_script_target` or condlists (they can draw RNG).
- Caching map-spot state.
- A spatial index for stalker scans: the top-5 pick depends on order.

**Det gate for S1-S6:** a shadow mode that computes old and new on every call and compares:
- the entity returned;
- each prior with `==`;
- the candidate list and its order;
- the RNG draw count;
- the chosen target;
- every side-effecting call with its arguments.

Plus the det harness checkpoints.

## (c) Found on the way: 1d's evaluator probe missed the re-check loop
See `ERRATUM-sv1d-evaluator-probe.md`. 1d's `t_eval` probe covers evaluator calls inside searches only. The `actual()`
loop at line 91, which runs on every planner update, is unprobed. That holds for the main stalker brain as well as for
`state_mgr`. So 1d's "Think evaluator caching CLOSED: no repeats" rested on an incomplete probe.

## Measure first (proposal; nothing is built)
Both reads end the same way: the split inside each function is estimated, so measure before any lever.

1. **Engine, in the 1f build (not built yet):**
   - a probe on the `actual()` loop (time, evaluator calls, pass or fail);
   - searches run;
   - a count of `planner:update` calls;
   - `best_weapon` calls and time.

   All are measure-only and gated by `-coop_svprof`.
2. **Lua overlay** (same mechanism as 1e, with its calibration):
   - wrap `get_server_entity`, `get_squad_target`, `refresh`, `check_online_status`, `get_help_target_id`,
     `on_reach_target` and `set_location_types`;
   - count nil results of `get_squad_target`;
   - count squads with `__lock` set;
   - read `db.actor.afterFirstUpdate`.
3. Then rank I1-I7 and S1-S6 on numbers, with the same 0.5 line per lever, or per group if the Overseer allows
   grouping. No single idea here is expected to reach 0.5 alone.

**The honest summary:** the ideas that are safe on paper are small (I1-I4, S2, S5: together about 0.1-0.3). The larger
ones (I5, I7, S1, S3) need a proof and a shadow gate each, and most ship in the play pack.
