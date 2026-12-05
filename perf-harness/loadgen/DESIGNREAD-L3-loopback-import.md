# Design read L3 (paper only), 2026-12-04: the loopback import on the co-op server

Read-only read of `StalkerMPMod/engine-perf-loadgen/src` (branch perf/loadgen-1f). Nothing was built, run or edited.
Paths are relative to that `src`. VERIFIED = I read the line cited. INFERRED = reasoning, not read or not measured.

## 0. Limits, first
- No measurement here. Every statement about *which call is expensive* is INFERRED from code shape. Only the code
  paths are VERIFIED. The probe `n_import` wraps a whole packet, so it cannot split lookup / gate / `UPDATE_Read`.
- The MSVC `dynamic_cast` cost model (section 4) is from memory of the runtime, not read in this tree.
- I did not read Lua scripts. "No script writes field X" is only checked against the C++ luabind exports.
- I did not read how objects come online with zero clients (the A-Life switch anchors). Section 2 says what the loop
  walks, not why 2740 objects are online.
- Not read: `CSE_ALifeObjectPhysic::UPDATE_Read` body beyond the grep, helicopter, car, zone, lamp classes.
- The original L3 idea (a fast path for the bare-0 item chunk) is **not where the time is**. See section 5.

## 1. What runs under n_export, n_send, n_import
Call chain, all VERIFIED:
- `NET_processor::OnFrame` → `CLevel::net_Update` (`xrGame/Level_network.cpp:399-406`), registered on `seqFrame`, the
  game thread, when enet is on (`Level_network_start_client.cpp:211-213`). Once per frame.
- `net_Update` calls `ClientSend()` whenever `game_configured` (`Level_network.cpp:367-376`).
- `ClientSend` (`:182`): the only rate gate is `if (GameID() != eGameIDSingle && OnClient()) if (!net_HasBandwidth())
  return;` (`:184-187`). The server falls through `if (OnClient()) return` (`:255`) into `while (1)` (`:261`).
- **n_export** = `Objects.net_Export(&P, start, max_objects_size)` (`:265-266`) → `CObjectList::net_Export`
  (`xrEngine/xr_object_list.cpp:354-392`). It walks `objects_active` then `objects_sleeping` by index (`:359-363`).
  For each object with `net_Relevant() && !getDestroy()` (`:364`) it writes `u16 ID`, opens a `u8` chunk, calls the
  virtual `P->net_Export(Packet)` (`:372-375`) and closes the chunk. It stops when the packet is nearly full (`:388`).
- **n_send** = `Send(P, net_flags(FALSE))` (`Level_network.cpp:275-276`) → `CLevel::Send` (`:339-354`) →
  `Server->OnMessageSync(P, Game().local_svdpnid)` → `csMessage.Enter()` (n_lockwait) → `xrServer::OnMessage`
  (`xrGame/xrServer.cpp:1143-1152`, `:1572`).
- **n_import** = `Process_update(P, sender)` in `case M_UPDATE` (`xrServer.cpp:1630-1634`, comment "No broadcast").
  Per object (`xrGame/xrServer_process_update.cpp:20-90`): `r_u16(ID)`, `r_u8(size)`, `ID_to_entity(ID)` (`:29`, a
  `stdext::hash_map<u16,...>::find`, `xrServer.cpp:118-124`, `xrServer.h:28`), the fork's body gate (`:51-53`),
  `E->net_Ready = TRUE` (`:70`), virtual `E->UPDATE_Read(P)` (`:71`), a size check (`:75`).
- Per-object functions for items:
  - client side `CInventoryItem::net_Export` (`xrGame/inventory_item.cpp:639-646`): `if (H_Parent() ||
    IsGameTypeSingle()) { P.w_u8(0); return; }`. Co-op runs as single, so **every** inventory item, parented or
    not, exports one 0 byte from this base. Subclasses append: weapon 7 bytes (`Weapon.cpp:1121-1134`), magazined
    +1 (`WeaponMagazined.cpp:1970-1975`), WGL +1 in front (`WeaponMagazinedWGrenade.cpp:1047-1052`), shotgun 1+n
    (`WeaponShotgun.cpp:293-302`), ammo u16 (`WeaponAmmo.cpp:232-237`), torch 1 (`Torch.cpp:505-520`), outfit and
    helmet a q8 condition (`CustomOutfit.cpp:48-52`, `ActorHelmet.cpp:89-93`).
  - server side `CSE_ALifeItem::UPDATE_Read` (`xrServerEntities/xrServer_Objects_ALife_Items.cpp:381-387`) →
    `CSE_ALifeDynamicObjectVisual` → `...DynamicObject` → `CSE_ALifeObject::UPDATE_Read` (all empty,
    `xrServer_Objects_ALife.cpp:513-515, 704-707, 753-756`) and `CSE_ALifeInventoryItem::UPDATE_Read` (`:199-206`).
- `UPDATE_Read` is not overridable from Lua for these classes: the wrapper macro wraps only `STATE_Read/Write` and
  `init` (`xrServer_script_macroses.h:49-54`). VERIFIED for the macro; INFERRED that no item class adds its own.

## 2. Why the cost scales, and why it runs with zero clients
- VERIFIED: the loop is **not** per client. It runs once per frame over every object in the level's object list. Client
  count appears nowhere in `ClientSend`, `net_Export` or `Process_update`.
- VERIFIED: it runs with zero clients because the dedicated server is its own local client. `ClientSend` has no check
  on `GetClientsCount()`; the sender is `Game().local_svdpnid` and `Process_update` asserts `CL->flags.bLocal` (`:18`).
- VERIFIED: the set walked is `objects_active` + `objects_sleeping`, i.e. every spawned (online) object, filtered by
  `net_Relevant()`. For any `CGameObject` that is `getLocal()` (`xrGame/GameObject.h:122`); only `CActor` and `CCar`
  override it. INFERRED: on the server every object is local, so everything online is exported, including objects
  whose `net_Export` writes nothing. Those still cost a 3-byte header and a full import iteration.
- INFERRED: cost follows the online object count (2740 per frame at 0 clients, 4200 after the first join), times the
  frame rate. A player adds only the objects A-Life brings online near them. The per-player slope is the small part.
- VERIFIED: there is **no rate limit and no dirty check** anywhere on this path. Up to one full pass per frame.

## 3. What the import does for a parented item
For a plain `CSE_ALifeItem` (food, meds, artefact, detector, PDA, grenade, bolt, document, explosive: their
`UPDATE_Read` only chains to the parent, `Items.cpp:931-1240`), the import writes exactly three things. VERIFIED:

| Write | Where | Is it a no-op? |
|---|---|---|
| `E->net_Ready = TRUE` | `xrServer_process_update.cpp:70` | Yes after the first import. Set FALSE only in the constructor (`xrServer_Object_Base.cpp:85`). Read by the outgoing builder (`xrServer.cpp:650`) |
| `m_u8NumItems = 0` | `Items.cpp:201-206` (reads the 0 byte, returns) | Yes. Only the constructor (`:33`) and this function write it; in single mode the byte is always 0. Read by `UPDATE_Write` (`:144`) |
| `m_physics_disabled = false` | `Items.cpp:386` | Yes unless something set it true. Only `CSE_ALifeItem::OnEvent(GE_FREEZE_OBJECT)` does (`:420-427`); the one engine sender is commented out (`PhysicsShellHolder.cpp:511-513`). Read by `Net_Relevant` (`:408`) |

- VERIFIED: no `::Random`, no `Device.dwTimeGlobal`, no script callback on this path for a plain item. The freeze
  branch that stamps `m_freeze_time = Device.dwTimeGlobal` (`Items.cpp:263-279`) is unreachable when the byte is 0.
  The only RNG in the file is the private `m_relevent_random` in `Net_Relevant` (`:136`), not in the import.
- VERIFIED: `State.position` / `o_Position` are **not** written for items in single mode (the early return at `:204`
  precedes `:228-229`). An item's server-entity position is not refreshed by this path at all.
- So for a plain item the import is a **pure no-op on state after its first execution**. INFERRED only in the part
  "nothing else sets `m_physics_disabled`" (scripts not read; `OnEvent` is reachable for any event addressed to the
  entity, `xrServer_process_event.cpp:35-44`).

It is **not** a no-op for the other item classes. VERIFIED writes:
- Weapon (`Items.cpp:535-546`): `m_fCondition` (q8, 1/255 steps), `wpn_flags`, `a_elapsed`, `m_addon_flags`,
  `ammo_type`, `wpn_state`, `m_bZoom`. `wpn_flags` comes from `IsUpdating()` (`Weapon.cpp:1115-1119, 1127-1128`) and
  **decides whether a held weapon is streamed to clients**: `CSE_ALifeItemWeapon::Net_Relevant` returns TRUE when
  `wpn_flags == 1` (`Items.cpp:647-653`). `a_elapsed`, condition and addons reach `STATE_Write` (saves, client spawns).
- Magazined `m_u8CurFireMode` (`:773-778`); WGL `m_bGrenadeMode` (`:817-821`); shotgun `m_AmmoIDs` cleared and refilled
  (`:686-696`); ammo `a_elapsed` (`:872-877`); outfit, helmet `m_fCondition` q8 (`:1285-1289, 1330-1334`); torch
  `m_active`, `m_attached`, and `m_nightvision_active` (`:462-470`).
- Other writers of those fields exist, so "same bytes as last frame" does not prove "entity unchanged":
  `set_ammo_elapsed` is exported to Lua (`Items.cpp:633-636`, `Items_script.cpp:81`), `clone_addons` (`:80`),
  `game_sv_single.cpp:4045` writes `m_fCondition`, `alife_simulator_script.cpp:283-297, 480-483`.
- Ordering dependence: each `UPDATE_Read` I read touches only its own entity, so import order between entities does
  not matter (VERIFIED for item and creature classes; INFERRED for the classes not read).

For contrast, creatures are fully load-bearing: `CSE_ALifeCreatureAbstract::UPDATE_Read` writes `fHealth`,
`timestamp`, `o_Position`, angles and team (`xrServer_Objects_ALife_Monsters.cpp:1137-1154`), monsters the graph ids
(`:1375-1383`), and A-Life reads `o_Position` (`alife_switch_manager.cpp:50, 67`). The **export** is not pure for them
either: `coop_refresh_export_sample()` pushes a new sample stamped `Level().timeServer()` into `NET`
(`CustomMonster.cpp:347-357, 430`; stalker `ai_stalker.cpp:969`).

## 4. Why import costs about 10x export per object (157 ns against about 15 ns at 0 clients)
Export per object is a virtual `net_Relevant`, a flag test, 3 header bytes and a virtual `net_Export` that writes one
byte for most items. Import per object adds, for **every** object including empty chunks (code VERIFIED, cost INFERRED):
1. `xr_enet::enabled()` at `xrServer_process_update.cpp:51` is `!!strstr(Core.Params, "-xrnet_udp")`
   (`xrNetServer/xr_enet_transport.cpp:19-22`). A command-line scan per object per frame. 1f measured the facelog
   strstr at about 10 ns; this one depends on where the flag sits in the line.
2. `smart_cast<CSE_ALifeCreatureActor*>(E)` at `:53`, reached for every entity that is not orphaned. `smart_cast` is
   `fast_dynamic_cast` (`xrServerEntities/smart_cast.h`). That helper caches **only a successful cast**, in one
   thread-local slot; on a miss it calls the real `dynamic_cast` and returns without caching
   (`3rd party/fast_dynamic_cast/fast_dynamic_cast.hpp`, the `else` branch: `if (result == nullptr) return nullptr;`).
   Every non-actor entity therefore pays a full failing `dynamic_cast` on a deep multiple-inheritance hierarchy,
   every frame. INFERRED: this is the largest single term (a failing MSVC cast walks the whole base-class list).
3. `entities.find(ID)` on `stdext::hash_map` (`xrServer.cpp:118-124`): one cache miss into the node, a second into
   the entity. Export walks a contiguous vector instead.
4. A virtual `UPDATE_Read` that chains through 4 to 6 base calls across a multiple-inheritance hierarchy.

Why the per-object cost might rise with clients (157 → 185 ns): **not determinable from the code.** Nothing in the
per-object import path reads the client count. INFERRED candidates: colder caches because the outgoing builder and
the pump thread now run between passes; a heavier class mix (stalkers read a string, `Monsters.cpp:2198-2204`);
preemption by the enet thread inside the timed region. A sub-lap split would separate these.

## 5. Is there a provably state-identical saving?
| Idea | What must be proven | What could break | Verdict |
|---|---|---|---|
| A1: hoist `xr_enet::enabled()` out of the loop (read once per `Process_update`, or a static) | `Core.Params` does not change after startup. The same file already caches flags in statics (`xrServer.cpp:1167-1169`) | Nothing in the sim; the boolean is identical | **Result-equal.** Gain unmeasured, likely small (about 10 ns of 157) |
| A2: test `E->cast_creature_abstract()` before the `smart_cast` at `:53` | Every `CSE_ALifeCreatureActor` returns non-null from `cast_creature_abstract()`. VERIFIED: it derives from `CSE_ALifeCreatureAbstract` (`Monsters.h:325`), which returns `this` (`:227`); base returns 0 (`xrServer_Object_Base.h:182`) | A class that overrides the virtual to return 0 while being an actor (none found, not exhaustively searched) | **Result-equal**: same boolean, same branch, no state touched. Removes the failing cast for all non-creatures (items, zones, physics). Gain is INFERRED until a sub-lap measures it |
| A3: index entities by id in a flat array for this lookup | The array mirrors `entities` at every insert and erase | A missed erase gives a dangling pointer: a crash, not a silent drift | Result-equal in principle; more code, smaller gain. Not first |
| B (the original L3): skip `UPDATE_Read` for a plain item whose chunk is the single 0 byte | Exact dynamic class is one of the plain-item classes; `net_Ready` already TRUE; `m_u8NumItems == 0`; `m_physics_disabled == false` | Lua or an event setting `m_physics_disabled`; a subclass added later | State-equal if guarded by those three tests, but it **saves almost nothing**: the lookup and the gate remain, and the skipped body is three stores |
| B2: do not export such items at all | As B, plus: no other consumer of the loopback packet (VERIFIED "No broadcast"); the first import still happens; packet boundaries move but imports are order-independent | The class test on the client side must match the server class exactly; `exp_*` counters change meaning | State-equal on paper, and it removes export + import for those objects. **Not proven**: it rests on the unread script side and on the 71 % parented share being plain items, which was never counted per class |
| C: skip weapons, ammo, outfits when the exported bytes equal last frame's | No other writer touched the entity fields in between | VERIFIED other writers exist (section 3) | **Not safe.** A compare against the entity costs what the write costs |
| D: run the loopback less often, or skip unchanged objects, or skip it with zero clients | That nothing reads the entities between passes | A-Life reads `o_Position` every tick; timestamps go to clients; the export itself mutates `NET` | **Not safe. Changes the sim.** Stays rejected |

Plain statement: **A1 and A2 are the only changes I can call state-identical from the code alone**, because they
change how one boolean is computed and nothing else. Their gain is a guess until measured. B2 is plausible but needs a
per-class count and a script audit first. Everything that reduces how often or for which objects the import *runs* is
either worthless (B) or unsafe (C, D).

Measure before code: split `n_import` into lookup / gate / `UPDATE_Read`, and count exported objects by class id and
by chunk size (0, 1, more). That gives A2's real gain and B2's ceiling. A shadow arm can evaluate the A2 predicate
beside the old one and count mismatches; it must be 0.

## 6. Things that look like bugs or waste (not speedups by themselves)
1. **Hot-path gate, fork code** (`xrServer_process_update.cpp:51-53`): a `strstr` and a never-cached failing
   `dynamic_cast` per imported object per frame. VERIFIED code; the same pair sits in the outgoing builder per entity
   (`xrServer.cpp:665`). A performance defect, not a correctness one.
2. **Loose items are "relevant" forever.** In single mode `freezed` is never set, because the import returns at
   `Items.cpp:204` before the freeze logic. `CSE_ALifeInventoryItem::Net_Relevant` then returns TRUE for every
   unparented item (`:117-123`), so each is streamed to clients on every server update as a 1-byte body. VERIFIED by
   reading; the outbound cost was not measured here.
3. **Item server positions are never refreshed** by this path in single mode (section 3). `o_Position` of a dropped or
   carried item stays at whatever spawn or another path set. INFERRED that stock single player behaves the same; worth
   knowing before anyone uses item `o_Position` for co-op relevance.
4. `m_nightvision_active` is forced false on every torch import: the export never sets `eNightVisionActive`
   (`Torch.cpp:505-520` against `Items.cpp:466-468`). Stock behaviour, harmless on a server.
5. Weapon, outfit and helmet `m_fCondition` on the entity is the q8-rounded value every frame (`Items.cpp:539`),
   and that value is what `STATE_Write` hands to saves and client spawns. Stock behaviour; noted, not a fork bug.
6. `tNetPacket.r_eof()` at `Items.cpp:256` tests the end of the **packet**, not of the object's chunk. Unreachable in
   single mode; wrong for any multi-object packet if the non-zero path is ever enabled for co-op.

## 7. Answers to the coordinator's added questions
- (a) It runs with no clients because the server is its own local client and `ClientSend` has no client-count check
  (section 2). It walks every online object in the level object list.
- (b) No rate limit, no dirty check. Running it less often, or not for unchanged objects, changes the sim for
  creatures and weapons (section 3, idea D). For plain items it would not, but there the body is already nearly free.
- (c) Not determinable from the code; nothing per-object depends on client count. Candidates listed in section 4.
