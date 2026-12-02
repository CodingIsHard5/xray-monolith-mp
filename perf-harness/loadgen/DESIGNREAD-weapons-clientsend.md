# Design reads (paper only), 2026-12-02: weapon UpdateCL and ClientSend on the co-op server

Ordered by the Overseer after the 1d reading (36701b2f5). Neither read changes engine code, and no engine code is written
until the Overseer rules. Both reads were drafted by an Opus sub-agent. I re-checked the citations each conclusion rests
on (marked "checked"). Paths are relative to `StalkerMPMod/engine-perf-loadgen/src`. Gains are ms/s per player.

## 0. Limits, first
- Paper reads. Each gain below is reasoning, not a measurement, unless it cites 1d.
- One save, n = 2 boots behind every 1d number used here.

## (a) Why do knife and PM run UpdateCL on the dedicated server? (1d: CWeaponKnife 0.76, CWeaponPM 0.69)
**Why they update.** Items in a slot stay "processing" for the NPC's whole life:
- slot raises the counter (`xrGame/Inventory.cpp:473`); the ruck lowers it (`:574`);
- knife and PM sit in slots.

Co-op runs as single, so the update list is the crow list (`xrGame/Level.cpp:1556-1559`). Every scheduler tick re-crows
the weapon (`xrEngine/xr_object.cpp:398`). SingleUpdate updates the parent first (`xr_object_list.cpp:120-121`), so
dropping weapons from the list would change when stalkers update. **That is ruled out.** A lever must work inside the
weapon's UpdateCL.

**What it writes.** Most of the tree is early-outs or pure visuals for a hidden NPC weapon:
- HUD, light, flame, bore, vision, interpolation: class A;
- the HudItem state machine: class B, but cheap when idle.

The cost is one call:
- `get_LastFP()` → `CWeapon::UpdateXForm` forces a full bone recompute of the **owner stalker's** skeleton:
  `CalculateBones_Invalidate(); CalculateBones(TRUE);` (`xrGame/Weapon.cpp:227-228`, checked).
- Invalidate sets `UCalc_Visibox = psSkeletonUpdate` (`Layers/xrRender/SkeletonCustom.cpp:446-450`, checked). So every
  forced compute draws `::Random.randI` (`Layers/xrRender/SkeletonRigid.cpp:101-105`, checked).
- **The global RNG is shared with the simulation.** The recompute also refreshes the bone cache and the vis sphere that
  simulation code reads.
- Knife and PM each pay a separate recompute of the same skeleton. The estimate is 80-95 % of their UpdateCL.

**Verdict: "skip it for weapons not in hand" is NOT Rule-One-safe.** Skipping removes RNG draws, which shifts the
`::Random` stream for every later consumer. It also changes how fresh the bone cache is.

| Lever | Gain | Risk | Rule One | Det-gate |
|---|---|---|---|---|
| W1: replay a redundant forced recompute. Same skeleton, same `dwTimeGlobal`, inputs unchanged: do only the side effects (`UCalc_Time`, the RNG draw, `UCalc_Visibox`) and skip `Bone_Calculate` and the box loop | 0.5-0.7 if only the second weapon per skeleton is deduplicated; 0.9-1.3 if the first also duplicates the stalker's own compute (not verified) | medium-high: proving "inputs unchanged" needs a generation counter over the blends, bone callbacks (head/torso look) and visimask | yes, only if the predicate is sound: RNG draws, matrices and vis box come out bit-identical | (1) shadow arm in an otherwise-baseline build: evaluate the predicate, run the real compute, count "unchanged but bytes differ"; 0 over the series, and the hit rate measures the gain. (2) det counters must carry a `::Random` draw count or state hash and a stalker skeleton-cache hash. (3) on/off equivalence with `-det_counters -det_passes` |
| W2: move the visbox jitter to a private RNG, then skip X for hidden weapons | about 1.2-1.4 | low code risk | **No**: it changes the global RNG stream once (re-baseline). **Caden's call** | n/a, a deliberate simulation change |

**Measure first (cheap, same tooling as 1d):** a sub-timer around `UpdateXForm` and a count of forced recomputes per
skeleton per frame. That would confirm the 80-95 % estimate and give W1's hit rate before anyone writes the predicate.

## (b) ClientSend 1.71 against step 1's "send path at about 2.5 %": both numbers are right
- **Step 1's "send path"** is outgoing replication: sv_make + sv_sendupd + sv_relevance, inside
  `xrServer::SendUpdatesToAll`. Slope 0.40-0.55, which is 0.55/19.45 = 2.8 % and 0.40/18.26 = 2.2 % of the main-thread
  slope.
- **1d's n_clsend** wraps only `CLevel::ClientSend()` (`xrGame/Level_network.cpp:366-367`, checked). It is a sibling
  of `Server->Update()` inside net_Update; neither nests in the other.
- Step 1 already measured this time: its "1.3-1.8 ms/s per player in no sub-slot" (net_update − sv_update = 1.83 / 1.43).
  1d puts a name to it at 1.58 / 1.85.
- **Erratum to step 1's table.** It listed cl_receive and game_events as parts of net_update. They sit in
  `CLevel::OnFrame` instead. This is why step 1's unexplained remainder looked smaller and 1d's residual is about 0.

**What ClientSend does on the server.** A loopback inside one process, not a network send:
- `Objects.net_Export` walks every object (`xr_object_list.cpp:353-392`). Each local object (all of them, on the
  server) runs `net_Export` into `M_UPDATE` packets of about 2 KB (`Level_network.cpp:261-270`, checked).
- `CLevel::Send` hands each packet straight to `Server->OnMessageSync` → `Process_update` → `CSE::UPDATE_Read` into the
  server entities. A-Life and the outgoing update builder read those entities.
- It runs every server frame, up to 100 Hz. Per player it grows with the NPCs brought online and their slot items.

The socket send is on the `xrnet-enet-sv` thread, so it is outside both numbers.

| Lever | Gain | Risk | Rule One | Det-gate |
|---|---|---|---|---|
| L0: measure first. Sub-laps for export, `OnMessageSync` (with the `csMessage` wait timed apart) and `Process_update`; per-class object and byte counts | 0 | low | n/a | n/a |
| L1: cache `strstr(Core.Params, "-xrnet_facelog")` in a static. Today it runs per creature per frame (`xrGame/CustomMonster.cpp:405`, checked) | 0.05-0.5 (unmeasured) | very low | result-equal | byte-equal loopback `M_UPDATE` hash per frame (shadow compare in one process); outbound client stream hash per pass; `-det_counters -det_passes` |
| L2: compute the stalker game-vertex distance once in `net_Export` (`ai_stalker.cpp:1003-1007`) | under 0.05 | very low | byte-equal | as L1 |
| L3: fast path for parented non-weapon items whose export is the bare 0 byte: set the entity state directly instead of encode, lookup and decode | 0.2-0.8 if L0 shows items dominate | medium (`net_Ready` semantics, subclass overrides) | only if the entity state after `Process_update` is proven equal | per-frame hash of the affected server entities, plus byte-equal outbound streams |
| L4: take `csMessage` once per ClientSend, not once per chunk | 0-0.5, only if L0 shows waits | medium | needs a ruling: it changes how messages from the pump thread interleave | cannot be byte-gated |

**Rejected:** throttling the loopback, or skipping unchanged objects. Server entity positions feed A-Life, and the
sample timestamps reach clients.

## Proposal (for the Overseer)
One measurement build, after the 1e reading: the `UpdateXForm` sub-timer with the recompute count (a), and the
ClientSend sub-laps L0 (b). L1 and L2 could ride along behind a switch, default OFF, with the byte-equal gate. W1, L3 and
L4 wait on those numbers. W2 goes to Caden only if W1's hit rate is low.
