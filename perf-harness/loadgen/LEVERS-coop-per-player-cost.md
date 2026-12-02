# Levers for the co-op server's per-player cost, ranked (doc only, no code), 2026-12-02

Ordered by the Overseer after the candidate-4 drop. For each lever: the expected main-thread saving in ms/s per
player, with an 80 % interval; risk; whether it keeps Rule One ("nothing changes that affects anything; a life is the
same for everything"); whether it is Caden's call; and whether a measurement must come first.

## 0. Limits, first
- Every number rests on one save, clients joining where the save puts them, and n = 2 boots per step. Players spread
  over a level, or over several levels, were never tested. A lever whose value depends on spread (A5, the radius,
  the cap) is estimated, not measured.
- The baseline is the main-thread slope of about **19 ms/s per player** (step 1). Of that:
  - the scheduler is about 55 % (about 10 ms/s per player);
  - stalkers are about 95 % of the scheduler; in 1c, the stalker update is 8.45 ms/s per player;
  - objects (UpdateCL) are about 20 %, net_update about 14 %, seqParallel about 8 %.
- Inside the stalker update (1c, mean of two boots):
  - vision 3.28 ms/s per player (39 %)
  - Think 2.39 (28 %)
  - base with the binder 1.70 (20 %)
  - memory 0.95 (11 %, the boots disagree: 1.47 / 0.44)
  - the rest 0.13
- The intervals below are my judgement where nothing is measured. These are marked *estimate*.
- Checked here and **not** levers: the server build is already optimised (`Optimization Full`, `Common.props:26`)
  and 64-bit (PE32+ x86-64); LuaJIT runs with the JIT on (`script_storage.cpp:747`, off only with `-nojit` or the Lua
  debugger).

## 1. Ranked table
| # | Lever | Saving, ms/s per player (80 %) | Risk | Rule One | Caden's call | Measure first |
|---|---|---|---|---|---|---|
| 1 | **A5: one server process per busy level** | 0 with all players on one level; with players over L levels, each process carries about 1/L of the per-player part. For 8 players over 2-3 levels, about 6-12 of the 19 per process (*estimate*) | **High**: cross-level A-Life, saves, level changes, client hand-off | Keeps it per level only if A-Life on other levels is simulated the same. **Not shown.** | **Yes** | Yes: how players spread in real sessions |
| 2 | **A-Life online radius per player** (smaller disc for each player beyond the first) | 3.4 (1.5 to 5) if the radius drops to about 0.7x: stalkers online carry 3.9x of the 7.7x stalker growth (*estimate*) | Low code risk (one number) | **No**: fewer NPCs live online, so lives change | **Yes** | No for the direction; yes for the size (one boot pair) |
| 3 | **The co-op NPC full-rate cap** (24 NPCs within 150 m at 10 Hz; at n8 on this save only 3 are inside) | 2.1 at this save's n8: 3 NPCs x 9.2 Hz x 0.75 ms against 1.6 Hz. In spread play up to 24 NPCs are inside, so roughly 2 to 8 (*estimate*) | Low code risk | **No**: nearby NPCs react more slowly | **Yes** | Yes: the cap's share in spread play |
| 4 | **Binder Lua, made cheaper without changing results** | 0.5 (0.2 to 1.0) (*estimate*) | Medium: GAMMA scripts, mod updates overwrite them | Yes, if each change is shown result-equal | No, but **any script change ships in the play pack**, so it needs Caden's OK to ship | **Yes**: a per-function Lua timer |
| 5 | **Think / GOAP: cache evaluator values within one update** | 0.6 (0.2 to 1.2) (*estimate*) | Medium-high: safe only for evaluators without side effects | Yes only for pure evaluators. A Lua evaluator with side effects breaks it | No | **Yes**: Lua against C++ time inside Think |
| 6 | **Memory: find why the boots disagree (16 % / 6 %); then a squad-list index for `std::find`** | 0.3 (0.1 to 0.6) for the index | Low | Yes (an index changes no result) | No | **Yes**: memory sub-laps |
| 7 | **Per-update allocations** in think and base | 0.3 (0 to 0.8) (*estimate*) | Low to medium | Yes | No | **Yes**: count allocations per stalker update |
| 8 | **Objects slot (UpdateCL), unsplit, about 20 % of the slope** | unknown, 0 to 2 | unknown | unknown | unknown | **Yes**: a class split like 1b |
| 9 | **net_update: 1.3-1.8 ms/s per player in no sub-slot** | unknown, 0 to 1 | unknown | unknown | unknown | **Yes**: split it |
| — | Camera-at-origin scheduling bug (already with Caden) | sign unknown: it can raise or lower cost | Low | **No** (it changes NPC update rates) | **Yes** | — |
| — | Candidate 4, vision on workers | 0.9 (0.3 to 1.6) | High | Yes by design | No | **Dropped** (under the 1.0 line) |

Ranked by expected saving times the chance it can ship. A5, the radius and the cap carry the largest savings, and
all three are Caden's. Among the Rule-One-safe levers, nothing measured so far is worth more than about 1 ms/s per
player on its own. The two unsplit slots (#8, #9) are the largest unknowns that are not Caden's.

## 2. Notes per lever
**1. A5.** It is not a per-player saving. It is scale-out: on one level, the per-player cost is unchanged. The step-1
numbers say the per-player part is mostly NPCs brought online around each player, which is per level by nature, so
splitting by level moves most of it. Unknowns: cross-level A-Life (offline simulation, squads moving between levels),
the save, the level-change hand-off of a client, and memory per process (1.6 GiB each now).

**2. The online radius.** The 1b and design read show that the growth is mostly stalkers brought online around each
player (12 -> 46 at n8). The radius comes from `switch_distance` through the co-op anchors
(`game_sv_single.cpp:4795`, `mp_anchors::min_distance_to`). The online area scales with the radius squared, so 0.7x
the radius is about half the area. That is behavioural: NPCs farther than the new radius go offline.

**3. The full-rate cap.** At n8, 3 NPCs inside the cap give about 28 of the 110 stalker updates per second. With
players spread, up to 24 can be inside, and each costs about 6x a capped one. A lower rate or a smaller radius
saves time but makes nearby NPCs think less often. The camera-at-origin bug sets the rate of every NPC outside the
cap, so the two should be decided together.

**4. The binder.** On every update, `motivator_binder:update` (stock `xr_motivator.script`, not overridden in
gamma_flat) runs:
- `xr_sound.update`
- `xr_meet.process_npc_usability`
- `sr_light.check_light`
- the squad commander's `squad:update()`
- `state_mgr:update()` (a Lua action planner)
- the `npc_on_update` callback: 5 subscribers in gamma_flat, plus any stock ones
- `stalker_generic.update_invulnerability`

Its logic switching is already held to 500 ms. Lowering how often any of these run would change behaviour. Making a
hot one cheaper with the same result does not. Which one is hot needs the timer first.

**5. Think.** The GOAP solve runs Lua evaluators through luabind. If the planner asks for one evaluator more than once
per solve, caching it within the update saves time without changing the result, but only for pure evaluators. The
first step is the measurement: Lua time inside Think, and evaluator calls per solve.

**6. Memory.** Boot 1 at n8: 12.4 ms/s; boot 2: 4.5. Same exe, same save. My guess, not tested: a fight in boot 1
(hits, dangers, corpses, dropped items). The item manager calls a Lua `useful` callback per item in view. A sub-lap
split of `memory().update` (visual, sound, hit, enemy, item, danger) with counts per window would show it. It is
the 1c tooling again, and cheap. The `std::find` over the squad list (up to 128) per seen object is the only
result-equal cull found.

**7. Allocations.** No data. A counter of xrMemory calls inside the stalker laps would tell whether this is worth
anything.

## 3. Proposed order
1. **To Caden, as one decision (the Overseer takes it):** A5, the online radius, the full-rate cap, and the
   camera-at-origin bug. These are the only levers here worth more than about 1 ms/s per player, and all change
   behaviour or structure.
2. **Rule-One-safe, measurement first, one CI build and one boot pair for all of them:**
   - memory sub-laps (#6)
   - Lua time inside base and Think, with a per-function timer for the binder (#4, #5)
   - an allocation counter (#7)
   - the class split of the objects slot (#8)

   Then rank the safe levers on measured numbers. None gets code before that reading.
3. Step 2 (fake players) and spread-play tests would size #1 to #3. They wait on the Overseer.
