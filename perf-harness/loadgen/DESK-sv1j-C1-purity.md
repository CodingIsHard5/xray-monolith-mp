# DESK READ sv1j C1: is skipping the object pass on an already-blocked ray pure? NO.

Written 2026-12-05 after `READING-sv1j.md` (C1 = 0.64 to 0.67 ms/s per player, FOR A PURITY DESK READ). Source read at
`perf/loadgen-1j-m` 807b3f9ac. No code was written. Verdict: **NOT PURE. C1 is closed.**

## The idea that was tested

`src/xrEngine/Feel_Vision.cpp`, `o_trace`: after the first ray, the object pass (`:376` to `:423`) asks the spatial
tree for objects on the ray and calls `collidable.model->_RayQuery` on each until one hits. Its only effect on the
vision result is `if (collision_found) feel_params.vis = 0.f;` and the code after it only asks
`feel_params.vis < feel_params.vis_threshold`. For a ray already under the threshold the answer cannot change. So far
the registration's reading of the code holds.

## Why it is not pure

The pass writes state outside vision, on the objects it tests:

1. `CCF_Skeleton::_RayQuery` (`src/xrEngine/xr_collide_form.cpp:228`) calls `BuildTopLevel()` when the frame changed
   (`:230`) and, when the ray meets the object's bounding sphere, `BuildState()` (`:245`).
2. `BuildState()` (`:127`) calls `K->CalculateBones()` (`:132`) on **the tested object's skeleton**, a bystander, not
   the looker and not the target.
3. `CKinematics::CalculateBones` (`src/Layers/xrRender/SkeletonRigid.cpp:24`), when that skeleton was not yet computed
   at this time stamp: runs `OnCalculateBones()`, which for an animated skeleton is `UpdateTracks()`
   (`SkeletonAnimated.cpp:1091`); may run `Visibility_Update()`; sets `UCalc_Time`; recomputes every bone matrix
   (`Bone_Calculate`, with the bone callbacks); and every few calls recomputes the bounding box and **draws
   `::Random.randI`** (`UCalc_Visibox = -(::Random.randI(psSkeletonUpdate - 1))`).

So skipping the pass changes when a bystander's animation tracks and bones are advanced, and it removes draws from the
global random stream. One removed draw shifts every later draw in the game. That is a change in what is written, far
outside what a predicate reorder is; the tier-(a) substitute does not apply and no det-equal shape exists for a plain
skip.

Lesser points, for the record: `r_spatial` and `RQR` are scratch members, cleared before each use (`:149`, `:376`,
`:251`, `:408`), so they alone would not matter. `ISpatial_DB::q_ray` (`src/xrCDB/ISpatial_q_ray.cpp:333`) takes the
tree's lock and writes only its result pointer. The skip would also need `vis_threshold > 0`, which is a config value
(`visual_memory_params.cpp:15`), not checked further because point 3 already decides.

## Is there a pure variant that keeps the gain? No.

To write the same things one must still run `q_ray`, walk the same objects in the same order, do the same
bounding-sphere tests, call the same `BuildTopLevel` and `BuildState`, and stop at the same object, and where the walk
stops depends on the per-bone ray tests. What could be left out is nothing that the measurement timed apart. The
measured 0.65 ms/s per player is mostly this work itself.

## What I got wrong

The registration named the risk ("a `_RayQuery` on a skeleton collision form may update that form's bone state") and
left it open on purpose. It turned out to be true and worse than I wrote: not only the form's cache but the skeleton's
animation tracks and the global random stream. A ten-minute read of `xr_collide_form.cpp` before the build would have
closed C1 without a CI run and 35 minutes of box time. The measurement itself stands as information on what vision
costs.

## Where this leaves the vision target

- C1: closed, not pure.
- The first ray (2.69 ms/s per player, 64 % of vision): no discarded work found; a blocked ray is the answer.
- Stage 0: 0.46 ms/s per player together, under the 0.5 line, no discarded work found.
- The exact-repeat cache never hit at 8 clients. Making it hit would change which rays run, which is a behaviour
  change, not a speed-up under Rule One. Not a candidate.

By the registration: vision is closed on this line, and the co-op per-player cost has nothing left that I can take
short of Caden's decisions (online radius, full-rate cap, A5, W2, the state_mgr candidate).
