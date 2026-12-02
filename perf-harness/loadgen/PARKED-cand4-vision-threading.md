# Parked: candidate 4 (vision on worker threads), dropped before the build, 2026-12-02

The Overseer's ruling: the drop line stays at 1.0 ms/s per player. My pre-build prediction for the only det-equal design
was 0.9 (0.3 to 1.6), so candidate 4 drops. No engine code was written; nothing to park on the engine side. This note
keeps what the code read found (perf/loadgen f28b66e56, `~/Projects/StalkerMPMod/engine-perf-loadgen/src`).

## Code-read findings (each checked in the source)
1. **Vision draws random numbers.** `CEntityAlive::get_new_local_point_on_mesh` (`xrGame/entity_alive.cpp:888`) uses
   the global `::Random` (`randI`, `randF`, `random_dir`) and the target's own `m_hit_bones_random`. It runs from
   `Feel::Vision::o_new` and from `o_trace` after every blocked ray (`xrEngine/Feel_Vision.cpp`). Any design that
   runs one stalker's vision out of its serial turn reorders `::Random` draws for everything else. That is a Rule
   One change. The cross-stalker "vision phase on a snapshot" of the design read is therefore out.
2. **The ray work sits behind two global locks.** `CObjectSpace::RayQuery` takes `ObjectSpace.Lock`
   (`xrCDB/xr_area_raypick.cpp:213`). `ISpatial_DB::q_ray` and `q_frustum` take the spatial DB's `cs`
   (`ISpatial_q_ray.cpp:336`, `ISpatial_q_frustum.cpp:59`). Their scratch is one shared copy: `xrc`, `r_temp`,
   `r_spatial` (`xr_area.h:30-32`, marked "MT: dangerous") and `ISpatial_DB::q_result`, which the ray walker writes
   through `space->q_result`. Workers would queue on these locks unless the queries got lock-free variants with
   per-thread scratch.
3. **Collision forms build lazily, once per frame.** `CCF_Skeleton::_RayQuery` calls `BuildTopLevel` / `BuildState`
   when the frame changes (`xrEngine/xr_collide_form.cpp:228-253`). `BuildState` sets `dwFrame` *before* it rebuilds
   `elements` and calls `CalculateBones`. Two threads that hit the same target would race, so the check and the build
   need one lock.
4. `Bone_GetAnimPos` works on copies of the bone instances but runs the bone callbacks (stalker head, spine and
   shoulder; the actor's spine callbacks; the physics bone callbacks). Calling it an extra time, or early, is not
   clearly free of side effects.
5. The vision `Cache` per visible item and the `feel_vision_callback` writes are per item, so they are safe across
   items. `RQR` and `r_spatial` are per `Vision` and shared across its items.
6. The scheduler step is the natural fan-out point, but the due set depends on the wall-clock budget.

## The only det-equal shape found
Fan out the ray tests of one stalker's visible items, inside its own `o_trace`, at the moment serial code runs them:
- A, serial: the inputs.
- B, workers: the rays, while the main thread holds both locks and waits.
- C, serial: the fuzzy updates and every random draw, in item order.

This parallelises only the rays, so the gain is about 0.9 ms/s per player on 4 server cores and about 0.6 on the
harness's 2. It needs lock-free variants in xrCDB and a lock around the lazy CFORM build: the riskiest kind of change
in this engine, for about 5 % of the 19 ms/s per-player slope.

## Measured basis
`READING-svstalker-1c.md`: vision 36 / 42 % of the stalker slope, 3.3 ms/s per player.
