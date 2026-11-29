# Rule One, step 1: what render-only frames write, and whether a tick reads it before rewriting it

2026-11-29. Desk read of wt-simtick `perf/tick-4d` 9ade54dfd by an Opus sub-worker; the lines marked (*) re-read by
EnginePerf. Paths under `src/`. Ordered by the Overseer after `nanfix_reread.txt` (FAIL R1OUT R1AFTER).

## Answer in one line
Yes: a tick reads bones that the last render-only frame wrote, before it recalculates them. Nothing restores them.
Separately, the camera the simulation sees on a tick lags stock, and simulation code depends on the camera.

## Table

| Field | Written between ticks by | Restored | Read inside a tick before rewrite |
|---|---|---|---|
| Bones (`mTransform`) | `CHudItem::renderable_Render` -> `CWeapon::UpdateXForm` (*`xrGame/HudItem.cpp:126`, `Weapon.cpp:185-188` guard on `Device.dwFrame`, which advances on render-only frames) -> `CalculateBones_Invalidate` on the holder (*`Weapon.cpp:225`) -> whole skeleton recalculated by `CalculateBonesThread`, with its callbacks: the IK guard (restore / offset / skip), the IK's view gate before it, `CAI_Stalker::LookAtActor` on the head (reads the presented camera), spine and shoulder callbacks | never | `CCustomMonster::eye_pp_s0` (*`CustomMonster.cpp:597-604`, `CalculateBones` commented out) -> `eye_matrix` -> shot origin of standing and crouching stalkers (*`ai/stalker/ai_stalker_fire.cpp:204-207`) and vision; `CWeapon::UpdateXForm` hand bones -> fire point and direction (`Weapon.cpp:228-261`); `CCF_Skeleton::BuildState` hit shapes (*`xrEngine/xr_collide_form.cpp:144-148`, `CalculateBones` commented out); script `bone_position` (`script_game_object.cpp:583-623`). All run in the update phase, before the tick's own bone calculation |
| Held item `XFORM` | `CWeapon::UpdateXForm` on every rendered frame; `AttachmentCallback` on every bone calculation (`attachment_owner.cpp:61-77`); the actor's shadow nudge (`Actor.cpp:2352`) | never; overwritten by the next `UpdateXForm` | the fire path rebuilds it first, but from the stale bones above. Other readers (scripts, sounds, spatial database) not traced |
| IK shift | nobody: the guard returns before any IK state is written (`IKLimbsController.cpp:426-481`) | n/a | only the IK itself. It differs because the tick-time IK runs differ: the IK's view gate (*`IKLimbsController.cpp:409-411`: inside `Render->ViewBase` and within about 55 m of `Device.vCameraPosition`) sees a lagged, interpolated camera; its inputs include other skeletons' hit shapes and head callbacks that read the camera |

## Things in the code that contradict "render-only frames do not change what the simulation sees"
1. Every armed NPC that is drawn has its simulation skeleton recalculated on render-only frames (row 1).
2. `LookAtActor` runs inside those recalculations, writes stalker fields (`ai_stalker.cpp:1680-1690`) and reads the
   presented camera.
3. `Device.dwFrame` advances on render-only frames; simulation logic keyed on it changes: the `UpdateXForm` guard, the
   hit-shape cache, the crow rule (`xrEngine/xr_object.cpp:411`), `map_manager.cpp:314` (`dwFrame % 3`: with K = 3
   the same remainder on every tick).
4. The camera (`Device.vCameraPosition`, `Render->ViewBase`) is written between ticks by design and lags stock on a
   tick frame. Camera-dependent simulation code then differs even with no bone write: the IK gate, crow selection,
   `CharacterPhysicsSupport.cpp:655-668`, which skeletons get calculated, `LookAtActor`.
5. Extra bone calculations move when bounding boxes are recalculated (`SkeletonRigid.cpp:101-114`), which hit-shape
   code reads; outside the test harness each also draws from the gameplay random generator.

## About the witness
- Nothing is restored at tick start, so the witness reads exactly what the last render-only frame left. Stock at the
  same point reads what the previous tick left. That is the same window the update-phase readers see.
- The witness is not the very first thing in an update: `CGamePersistent::OnFrame` runs the real-time scheduler
  first (`GamePersistent.cpp:801-808`).

## Not settled by reading
- How large the effect on outputs is: whether shots, hits, AI decisions and positions actually differ. Step 2.
- The 78 % cannot be read as direct overwrites: one change to persistent state spreads.
- `mtBullets` value in the det runs; whether the shadow nudge accumulates; why the first 5 updates match.
