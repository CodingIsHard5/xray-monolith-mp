# PREREG sv1h: fixes A1 and A2 in the loopback import, and their proof (registered 2026-12-05 01:21:40)

Registered before any 1h exe has run. Overseer GO 2026-12-05 (after READING-sv1g, b8502d184), and its second
ruling the same night accepting a substitute for tier (a) for this change only (recorded in INFORMATION.md,
RULE ONE, item 3d).

## 0. A mistake of mine, first

I proposed "tier (a), empty diff" as the proof without checking that it can run. It cannot: det_mode exists
only on the single-player perf line; the co-op loadgen line has none of it (0 files), and the two lines are
645 and 2811 commits apart. I told the Overseer before anything booted. The proof below is the accepted
substitute. Its limit, in my own words: **nobody has compared the whole game state of an old server against
a new one for co-op. What is shown is that the one yes/no the fixes compute is the same for every object
the test boots see, plus a desk read of the code.**

## 1. The two fixes

In `xrServer::Process_update` (`src/xrGame/xrServer_process_update.cpp`), the co-op body check decides
whether the server refuses its own update for a player's body.

- **A1**: `xr_enet::enabled()` is read once per packet (`coop_udp`), not once per object.
- **A2**: `E->cast_creature_abstract()` (one virtual call) is asked before
  `smart_cast<CSE_ALifeCreatureActor*>(E)`.

Two builds, both one commit on the 1g measurement build (1c35d08b3):

| build | branch | commit | what it is |
|---|---|---|---|
| fix | `perf/loadgen-1h-fix` | 6c134ea2a | A1 + A2, nothing else. This is the form that could ship. |
| check | `perf/loadgen-1h-check` | 217746148 | the 1g loop unchanged, plus a counter of old against new. Never ships. |

`perf/loadgen-1h` (2f64ce224) was my first attempt with both in one exe behind a flag. It is superseded,
its CI run was cancelled, and it is not used.

### 1a. Every line the fix build changes against 1g (Overseer condition 2)

`git diff perf/loadgen-1g perf/loadgen-1h-fix`: 2 files, 11 insertions, 4 deletions.

- `src/xrGame/xrServer_process_update.cpp`
  - new lines 26-28: two comment lines and `const bool coop_udp = xr_enet::enabled();` (the hoist)
  - line 82: `const bool coop_en = E && xr_enet::enabled();` becomes `const bool coop_en = E && coop_udp;`
  - new lines 84-86: three comment lines
  - lines 89-90: `|| (smart_cast<CSE_ALifeCreatureActor*>(E) && E->owner && E->owner != GetServerClient()));`
    becomes `|| (E->cast_creature_abstract() && smart_cast<CSE_ALifeCreatureActor*>(E) && E->owner`
    `&& E->owner != GetServerClient()));`
- `src/xrCore/coop_svprof.h` lines 83-84: the comments on `csp_i_en` and `csp_i_cast` only.

No timer moved. Security is asked to confirm this list against the pinned source.

The check build's diff against 1g removes no line (132 insertions, 0 deletions): a counter namespace, one
read of `enabled()` per packet for the comparison, one call per object after the unchanged decision, and a
print every 2048 packets.

## 2. Desk proofs

### 2a. Purity: neither form writes state (Overseer condition 1)

- `xr_enet::enabled()`, `src/xrNetServer/xr_enet_transport.cpp:19-22`: the whole body is
  `return !!strstr(Core.Params, "-xrnet_udp");`. It reads a string. No counter, no cache, no lazy init.
  Called fewer times: nothing counts its calls and it changes nothing, so nothing can notice.
- `cast_creature_abstract()`: `xrServer_Object_Base.h:182` returns 0; `xrServer_Objects_ALife_Monsters.h:227`
  returns `this`. No writes.
- `smart_cast` is `fast_dynamic_cast` (`smart_cast.h:5`), `3rd party/fast_dynamic_cast/fast_dynamic_cast.hpp:84-112`.
  **It does keep state**: a thread-local one-entry cache of the last vtable that cast successfully
  (lines 92-93, written at 108-109). A failed cast returns at 105-106 without writing. A cache hit returns
  the same pointer a full cast would (same dynamic type, same offset), so the cache changes speed only.
  Called fewer times under A2: the casts no longer made are exactly those on objects that are not
  creatures. Every one of those fails (2c), and a failed cast writes nothing. So the cache holds the same
  entry at every later cast as it did before.
- The hoisted `coop_udp` is a local `const bool`.
- The 1g timers (`coop_lap.mark`) sit at the same points in both builds.

The check build calls `smart_cast` more often than 1g does (also for unclaimed bodies, where the old code
stops before the cast). A successful one of those can write the cache with a valid entry. That changes
speed only, in the check build only.

### 2b. A1: `enabled()` cannot change during the loop (Overseer condition 3)

It depends only on `Core.Params`. Every writer of `Core.Params` in the tree:

1. `xrCore.cpp:142-143`, `xrCore::_initialize`: the first copy of the command line.
2. `xrCore.cpp:327`, same function: the `commandline.txt` merge.
3. `xrCore.cpp:122`, `coop_apply_server_config`: the config-file merge, once at start-up.
4. `x_ray.cpp:1917-1919`, `doBenchmark`: between benchmark runs, before each run's start-up.
5. `xrSASH.cpp:140-142`, `xrSASH::LoopNative`: between benchmark runs, before `RunBenchmark`.

No other site assigns, reallocates or writes through the pointer (searched for assignment, `strtok`,
indexing and write-through-`strstr`). 1-3 run before any level exists. 4 and 5 run on the main thread
between whole engine runs, with no server or level alive. The loop body calls `ID_to_entity`, the check,
and `UPDATE_Read`; a Lua override of `UPDATE_Read` can read the command line (`level_script.cpp:88`) but
has no way to write it. So no writer can run inside the loop, and A1 stays in.

### 2c. A2: same yes/no for every object, including mod classes (Overseer condition 2 of the GO)

- `cast_creature_abstract` has exactly two definitions in the tree: the base (returns 0) and
  `CSE_ALifeCreatureAbstract` (returns `this`).
- `CSE_ALifeCreatureActor` derives from `CSE_ALifeCreatureAbstract`
  (`xrServer_Objects_ALife_Monsters.h:325`). So any object the actor cast accepts returns non-null from
  `cast_creature_abstract`, and `creature && actor` equals `actor`.
- The function is not exported to Lua (it appears nowhere else in `src`). A script or mod class can derive
  from an exported engine class, but cannot override this function without an engine rebuild.
- CodeRabbit's one finding on the fix build asked exactly this question; this is the answer, and the
  check arm counts it.

### 2d. Null or half-built object (Overseer condition 4)

- Null `E`: `coop_en` is false and `&&` stops before either the old cast or the new call. Old and new alike.
- Half-built: an entity enters the server map only after the factory has returned it
  (`xrServer_process_spawn.cpp:82, 90, 100, 114`) and leaves it (`xrServer.cpp:2269`) before it is
  destroyed. `ID_to_entity` (`xrServer.cpp:118-125`) returns only what is in the map. The old cast reads
  the object's vtable pointer (`fast_dynamic_cast.hpp:95`); the new virtual call reads the same pointer
  first. Neither can crash where the other would not.

### 2e. Single player

Without `-xrnet_udp`, `coop_en` is false, and neither the cast nor the creature test is reached, in the old
and the new form. Desk only; no run.

## 3. Runs

All under the usual flow: Security SAFE and VERIFIED on both exes, quiet window, protected-title check,
one EXCLUSIVE set claim per pair, headless, never :0.

- Set C: `COOP_BIN=bin_sv1hc tools/coop_set.sh c1:-coop_svprof c2:-coop_svprof` (check build).
- Set H: `COOP_BIN=bin_sv1hf tools/coop_set.sh h1:-coop_svprof h2:-coop_svprof` (fix build).
- Baseline: the 1g boots `out/coop_g1`, `out/coop_g2`, already read (READING-sv1g). Not re-run.
- A failed boot gets at most one retry per set. A GPU/NVML death is held and reported, not retried.
- Read ONCE: `python3 -I tools/sv1h_read.py out/coop_g1 out/coop_g2 out/coop_h1 out/coop_h2 out/coop_c1 out/coop_c2`.
- Reader `sv1h_read.py` sha256 f101d16049f7bf58 (first 16; full value in the pin), selftest 20 of 20.
  `coop_load.sh` changes by its bin whitelist only (`bin_sv1hc`, `bin_sv1hf` added).

## 4. Gates and rules (the reader's docstring is the fixed text)

1. COMPLETE (rc 3): four timed boots with 20 lines per window; each check boot with one whole block.
2. **CHECK ARM (rc 5), each boot**: differences in enabled, cast and whole decision all exactly 0; table
   overflow 0; at least 50,000,000 objects compared; the class counts sum to the object count; at least
   10 classes; the old decision said yes at least once; at least one actor class, one creature class that
   is not the actor, and one class that is not a creature. If this fails, no gain is reported.
3. CALIBRATION and TRUST of the fix boots (rc 4), as in 1g, with two changes stated in the reader: the
   parts-sum gate is printed, not gated (the decision does not use the laps, and with the big parts gone
   the lap overhead is a larger share of a smaller total); the udp bench is printed, not gated.
4. Numbers, zero clients, **per imported object** (the Overseer accepted this, because the two 1g boots held
   worlds of 2735 and 4068 objects per frame): GAIN total = untimed import ns/object, 1g minus fix.
   GAIN A1 and GAIN A2 from the `i_en` and `i_cast` laps. ms/s is printed beside each.
5. Rule on GAIN total: at or above 80 ns/object GAIN CONFIRMED; 20 to 80 PARTIAL; under 20 NO GAIN. The
   lines are mine. The word goes to the Overseer, who rules. Shipping is a separate decision, and anything
   for the play pack needs Caden.

## 5. Predictions (zero clients, ns per imported object), and the earlier miss behind each

1g values for reference: total 162.5; laps: lookup 23.9, enabled 11.6, cast 138.0, reads 9.9.

| quantity | guess | interval | which earlier miss shapes it |
|---|---|---|---|
| fix total | 42 | 25 to 70 | 1g: the parts summed to 1.13x the total, so I take the lap gains down by that much |
| GAIN total | 120 | 92 to 138 | same |
| fix `i_en` lap | 2 | 0 to 6 | 1f: I guessed a strstr at 60 ns and it was 9.6; 1g: the lap read 11.6 where the bench said 6.7, so a lap reads about 5 ns high and the residue may not reach 0 |
| GAIN A1 (lap) | 9.6 | 5.5 to 12 | same |
| fix `i_cast` lap | 10 | 4 to 25 | 1g: I guessed the cast at a third of its cost. I now take the measured 138 ns as what a creature still pays, and guess creatures at 5 % of objects (not measured) plus about 3 ns for the virtual call |
| GAIN A2 (lap) | 128 | 113 to 134 | same |
| laps sum / total gain | 1.15 | 1.00 to 1.35 | 1g parts sum |
| fix lookup lap | 24 | 18 to 30 | held in 1g; unchanged code |
| fix reads lap (sum) | 10 | 7 to 13 | 1g: I guessed 7 ms/s and it was 1.2; I now use the measured value |
| fix parts / n_import | 1.4 | 1.0 to 2.2 | 1g parts sum; not gated |
| objects/s, each fix boot | 300k | 235k to 400k | 1g: I assumed every boot holds the same world; it does not, so the interval is the two worlds seen |
| check: objects compared per boot | 300M | 230M to 420M | same |
| check: classes seen | 30 | 15 to 60 | none; a plain guess |
| check: old decision yes, per boot | 5M | 1M to 15M | 1g: about 85,800 refused per 5 s window at 8 clients |

Outcomes: check arm passes in both boots 93 %. All gates pass and a gain is printed 80 %. Given that:
GAIN CONFIRMED 85 %, PARTIAL 13 %, NO GAIN 2 %.

## 6. Limits known before the run

1. The limit in section 0.
2. The check arm sees only the classes that are online in these two boots of one save, with up to 8
   headless clients. Classes it never met are covered by the desk proof alone. The reading will list which.
3. The two builds are compared across boots, not inside one boot. Per-object cost was steady across the
   two 1g worlds (161 and 164 ns), which is why the comparison is per object.
4. The first client's join can add a one-time block of online objects (the 1f step). No per-player
   network slope is to be quoted from these boots.
5. The same `enabled() && smart_cast` pair sits in the outgoing stream at `xrServer.cpp:665`. It is not
   touched here and not covered by this GO.

## 7. Pin (appended 2026-12-05 01:41:16, before any 1h boot)

- CI: fix build run 47488225052 (success, head 6c134ea2af8065cc545fa9155df0380eb27f9889); check build run
  47488226930 (success, head 2177461482b203043f524d50440264381f97c132).
- `coopload/bin_sv1hf/OurDedicatedDX8.exe` sha256 1affc13ea4193e5abe96c4569e724a391f140fe1ef05c634696d2afd009fd696
  (fix; byte-equal to the artifact; the string COOP_IMPCHK is absent from it).
- `coopload/bin_sv1hc/OurDedicatedDX8.exe` sha256 a68d8da69300c0eda0bca82d5f2dd06026b7f1188db5d8bd9143fe2b8059c991
  (check; byte-equal to the artifact).
- Folder lists: `coopload/bin_sv1hf.sha256`, `coopload/bin_sv1hc.sha256`. The seven support files in each are
  the same bytes as in the 1g pin.
- `sv1h_read.py` f101d16049f7bf58a8b0e4cfc7b8c7035ba9eb20f2532c5d08d99f6cacf85735;
  `coop_load.sh` 0bf555d40bff415f5de3a93723e1df48e9b222541498a051ef6c6c7d62ff42e8.
- CORRECTION to section 1a, made before any run: the check build's diff against 1g is 114 insertions and
  0 deletions, not 132 as I wrote. I had not re-counted after splitting the build in two.
- CodeRabbit: check build, no findings. Fix build, one question (can the actor cast accept an object whose
  creature test is null); answered in 2c, and counted by the check arm.
