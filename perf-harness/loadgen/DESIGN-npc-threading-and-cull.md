# Design read: parallel stalker thinking (candidate 4) and the non-threading cull, 2026-12-02

Desk read, no engine code. Ordered by the Overseer after `READING-svclass-1b.md` (3b3cd42c9). Code paths are in
`~/Projects/StalkerMPMod/engine-perf-loadgen/src/` (perf/loadgen 08dc09759). Two read-only sub-reads mapped the code;
I checked the load-bearing citations myself (marked **checked**). Everything marked *inferred* is a reading of code
shape, not a trace or a measurement.

## 0. Limits, first
- The numbers come from one save and two boots (n = 2), with clients joining where the save puts them.
- Lua scripts (gamedata) were not read. The binder `update` and the GOAP evaluators run Lua, and their cost is
  unmeasured. That is the largest unknown here, and section 5 is built around it.
- Serial play is not reproducible run to run today: `::Random` is seeded from the CPU clock (**checked**,
  `xrCore/_math.cpp:142`), and the scheduler's wall-clock budget decides which objects update in a frame
  (`xrEngine/xrSheduler.cpp:416-426`). So "bit-equal to serial across two runs" cannot be measured as things stand.
  Section 2.4 gives a gate that does not need it.

## 1. What the 1b numbers become once the update rate is separated (new, from the 1b class lines; no new boot)
The 1b class lines carry calls as well as time. CAI_Stalker per window (boot 1; boot 2 is within 10 %):

| Window | Stalkers updated | Updates/s per stalker | us per update | ms/s |
|---|---|---|---|---|
| n0 | 12 | 1.61 | 580 | 11.2 |
| n1 | 28.7 | 1.59 | 584 | 26.5 |
| n2 | 36.1 | 1.70 | 630 | 38.7 |
| n4 | 40.0 | 2.29 | 545 | 49.8 |
| n8 | 47.1 | 2.46 | 746 | 86.3 |

From n0 to n8 the stalker time grows 7.7x: about **3.9x from how many stalkers are online**, **1.5x from the update
rate**, and **1.2-1.3x from the cost of each update**. 1.61 updates/s is exactly the 625 ms interval of a stalker at
scale 1 or more (**checked**: `dwMax = (1000 + t_max)/2` with `t_max = 250`, `CustomMonster.cpp:1545`;
`xrSheduler.cpp:360-364`).

The server's own NPC-cap line agrees. At n8: "players 8 | within 150 m: 3 non-exempt (full 3) | updates/s per NPC:
full 9.29" (`out/coop_cl1/server.log`). Three stalkers run at the full rate (about 9.2 Hz); the other ~43 run at the
625 ms rate. 3 x 9.2 + 43 x 1.6 = 97 updates/s, against the measured 102 to 116.

## 2. (A) Candidate 4: parallel stalker thinking

### 2.1 What one stalker update does (call order, `ai/stalker/ai_stalker.cpp`)
`CAI_Stalker::shedule_Update` (:1505) skips `CCustomMonster::shedule_Update` and calls
`inherited::inherited::shedule_Update` (**checked**, :1575). In order:
1. Squad brain: `agent_manager().update()` (:1545). It is gated to once per 1000 ms per squad (**checked**,
   `agent_manager.cpp:120-130`), and the cost lands on whichever member passes the gate first.
2. Vision: `Exec_Visibility` (:1557 -> `CustomMonster.cpp:1361`). It alternates between a frustum query of the
   spatial tree and ray tests on the objects in view (`Feel_Vision.cpp:147`, `:209-381`). The rays are the costly
   per-object term.
3. `process_enemies` (`ai_stalker_misc.cpp:184`), then `memory().update` (`memory_manager.cpp:123-149`): visual,
   sound, hit, enemy, item and danger managers, with a Lua `useful` callback per candidate.
4. `CEntityAlive` -> `CEntity` -> `CGameObject` -> `CObject::shedule_Update` (`spatial_update`) and the **Lua binder
   update** (`script_binder.cpp:297`), which is the whole xr_logic layer (*inferred heavy*).
5. `Think()`: the GOAP planner solve, with **Lua evaluators and actions** inside (`stalker_planner.cpp:74`,
   `problem_solver_inline.h:391`), and `movement().update()` (path builds, either inline or on `seqParallel`).
6. `feel_touch_update`, the NET queue push, `UpdateInventoryOwner`, the physics-support tail.

### 2.2 Shared state, by step
| Step | Shared state it touches | Threadable? |
|---|---|---|
| Vision: frustum query and rays | spatial DB and ObjectSpace behind coarse locks (`ISpatial.h:173`, `xr_area.h:27`; scratch fields flagged "MT: dangerous"), others' positions and CFORM | **yes, against a frozen snapshot**, writing per-stalker staging |
| Visual, sound, hit memory | **one memory vector shared by the whole squad** (**checked**, `group_hierarchy_holder.cpp:97-99`), game time, others' position history | only the scoring; the writes stay serial |
| Enemy and item managers | global scratch `ai().ef_storage()`, Lua `useful` callback, autosave counters | no |
| Squad brain | rewrites other members' selected enemy (`agent_enemy_manager.cpp:193, 291, 435`) | no |
| Binder, GOAP, touch callbacks | **the single Lua VM** (`script_storage.h:79`) | no |
| Path search | the single `graph_engine` and level-graph masks that restrictions set and clear (`space_restriction_inline.h:49-63`) | no, apart from what already goes to `seqParallel` |
| Events | `u_EventSend` -> `Level().Send` -> `Server->OnMessageSync`, **synchronous** (**checked**, `Level_network.cpp:333-347`) | no |
| RNG | global `::Random` and `Random32`, plus per-object QPC-seeded generators | per-stalker generators would be needed |

### 2.3 What can run on workers, and what stays on the main thread
- **Workers:** the geometric part of vision (frustum query, ray tests, bone calculation) for all stalkers due this
  frame. It runs against a snapshot of positions and the spatial tree taken before the phase, with per-thread ray
  scratch, and writes into per-stalker staging. GSC wired exactly this once: `mtAiVision` pushes `Exec_Visibility`
  to `seqParallel`, and it is **hard-disabled with `false &&`** (**checked**, `ai_stalker.cpp:1553`,
  `CustomMonster.cpp:590`). The reason it was disabled is not in the code.
- **Main thread, serial, in today's order:** everything else, because it calls Lua, writes squad memory, searches the
  shared graph engine, or sends events synchronously.
- So candidate 4 can only ever be a **phase split**: a parallel vision phase, then today's serial update consuming
  its results. "Each stalker's whole update on its own thread" is ruled out by the single Lua VM and the synchronous
  events.

### 2.4 Det-equal plan (Rule One)
A cross-run comparison cannot be the gate, because serial play is not reproducible (section 0). The gate is a
**shadow check inside one run**:
1. Mode `-npc_vis_shadow`: workers compute vision into staging. Then the serial path computes vision exactly as
   today, uses the serial result, and compares it bit for bit with the staged one: the visible set, every ray
   result, and the order. Mismatches are counted per stalker and per update, and the first ones are logged in full.
   The game runs on serial results, so the shadow mode changes nothing in play.
2. Gate: 0 mismatches over N updates on several saves (the co-op save at n0 to n8, a dense base, a fight), with N
   fixed in its own registration before the boots. The 1b rates give about 100 updates/s, so a 20-minute series is
   about 120 000 stalker updates.
3. Only then mode `-npc_vis_mt`: the serial path consumes the staged result. When a shadow run is exact, the inputs
   to everything after vision are bit-equal to serial, so the rest of the update is the unchanged serial code on
   unchanged inputs.
4. Known way to fail the gate (*inferred*): `CObject::shedule_Update` runs `spatial_update` (`xr_object.cpp:394`),
   so serially stalker B's frustum query can see stalker A's tree update from earlier in the same step. A snapshot
   taken before the phase does not. The shadow check measures how often that happens. If it is not 0, the fix is
   ordering, not tolerance: move the spatial updates of the due set before the vision phase, and gate that change
   with its own shadow comparison.

## 3. (B) The cull: my stalkers x players reading is **refuted**
- No loop over players or actors exists in a stalker's update path. Searching the AI and memory code finds per-client
  loops only in server game code, the A-Life switch and level scripts (sub-read 2; I spot-checked the memory and
  vision files and found none). Players cost a stalker only when they are in its view cone, like any other living
  object. The per-actor `Actor()` calls are O(1).
- The actual cost law (*the loops are confirmed by code; the constants are not measured*):
  - per update: u ≈ a + ½·N_f·c_ray + b·V_g + d·V_seen·V_g + e·E + Lua(binder, GOAP, useful). N_f is the objects in
    the view cone, with rays on every second update (`CustomMonster.cpp:1361-1376`, **checked**). V_g is the squad's
    shared memory list, up to 128. V_seen·V_g comes from `std::find` over the squad list (`visual_memory_manager.cpp:532`).
  - in total: T ≈ Σ rate_i·u_i, with S(P) stalkers online. S(P) is the population inside the union of one online disc
    per player (`game_sv_single.cpp:4795-4818`, `mp_anchors.h:93-105`).
- So the growth with players comes from **more stalkers online (3.9x)**. That is A-Life doing its job around each
  player, and Rule One keeps it ("a life is the same for everything"). Shrinking the online radius or culling
  distant stalkers would change lives, so **no cull of that kind is offered.**
- What is left to cull:
  - **The per-update rise (1.2-1.3x, about 1 ms/s per player at n8)**: more objects in view and a longer squad
    list as stalkers bunch up. A cheaper `std::find` (an index per squad list) changes no outcome; that is the only
    cull here with no gameplay risk. Expected gain: well under 1 ms/s per player (*inferred*).
  - **The rate rise (1.5x)**: this is the co-op NPC cap working as designed. It runs nearby NPCs at the full rate,
    and lowering it would make nearby NPCs think less: a gameplay change, Caden's call. Not offered.

## 4. The scheduler budget: are NPCs thinking less with more players?
- Measured: the three full-rate NPCs got 9.07 to 9.29 updates/s at n8, against a nominal 10.
- Frame quantisation alone accounts for most of that (*inferred*). An object is due every 100 ms but is checked
  only once per frame (about 11 ms on this server), so it runs on average about half a frame late: about 9.5/s. That
  leaves about 2 to 4 % for the budget.
- On a break, the remaining objects run first on the next frame, and their next update is computed from their own
  run time (`xrSheduler.cpp:318, 370, 392`). A deferral therefore delays one update by one frame (about 11 ms). It
  does not skip the update.
- Visible in play: **not at this load**, by this reading. Nearby NPCs think at about 92 % of the nominal rate, and
  each deferral is one frame on a 100 ms cadence.
- It would become a real bug when the scheduler needs more than its budget can grow to: budget breaks raise it, to a
  ceiling of 66 ms (`xrSheduler.cpp:424, 507-508`). At 24 full-rate NPCs (the cap's maximum) x 10 Hz x about
  0.6 ms = 144 ms/s, plus the rest, it is still far below 66 ms per frame. So I do not expect the budget to starve
  NPCs before frame time itself suffers.
- **A real defect found instead (pre-existing in stock, made sharper by the fork):** on a dedicated server, stock
  `shedule_Scale` is the distance to `Device.vCameraPosition`, which nobody moves from (0,0,0) (**checked**,
  `xr_object.h:103`; the fork says so itself at `game_sv_single.cpp:3014-3015`). Every NPC outside the 150 m cap
  therefore runs at a rate set by its distance to the world origin. Most are past 200 m and run at 625 ms. An NPC
  that happens to stand near the origin of a level runs faster for no reason.
  - The fix: scale by the distance to the nearest player, which is what single player does with its camera.
  - Rule One: the fix changes NPC update rates, so it changes behaviour. It is a bug fix with a behavioural effect,
    so it goes to the BUGFIXES ledger and to Caden. It is not a speed-up.

## 5. Recommendation
**First: candidate 4, scoped to the vision phase, but only after one cheap measurement.**
- Why vision: it is the only large piece of a stalker update that touches no Lua, sends no events, writes no squad
  state, and has an old switch for exactly this purpose.
- Expected gain: the stalker slope is about 8.3 ms/s per player (the mean of 9.4 and 7.2). With a vision share v of
  that time and k = 4 workers, gain ≈ 8.3·v·(1 − 1/k). My prior for v is 0.2 to 0.5 (*not measured*). That gives
  **about 2 ms/s per player, interval 1 to 3** (10 to 15 % of the 19 ms/s main-thread slope). The interval is wide
  because v is not measured.
- **Cheapest measurement that would refute it:** a sub-split of `CAI_Stalker::shedule_Update` into its steps:
  squad brain, vision, memory, base chain with the binder (Lua), Think (GOAP and movement), and inventory. This is
  step 1b's tooling exactly: about eight more `COOP_SVPROF` slots, one CI build, one boot pair. **If vision is under
  15 % of the stalker update, candidate 4 is worth under 1 ms/s per player** and drops. If binder plus Think (Lua)
  is above 60 %, the main thread stays Lua-bound whatever is threaded. Then the real multiplayer lever is A5 (a
  process per busy level, Caden's call), and I would say so.
- **Not first:** the cull. Its only risk-free part is the squad-list index, worth under 1 ms/s per player.
- **To Caden, through the ledger:** the camera-at-origin scheduling bug (section 4). It is not a speed-up.
- **Step 2 (fake players)** stays after this, as ordered. It is not needed to decide the vision question.
