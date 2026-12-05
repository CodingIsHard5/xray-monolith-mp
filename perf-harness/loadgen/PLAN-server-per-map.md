# PLAN: one server program per busy map (plan only)

Written 2026-12-05 08:08 on the Overseer's order, after Caden answered the decision sheet with "G", read by the
Overseer as yes to entry 2, plan only. No code, no build and no box time went into this. Engine references are to my
clone `~/Projects/StalkerMPMod/engine-perf-loadgen/src` (branch `perf/loadgen-1j-m`, 807b3f9ac). The mod's files
were read, not edited.

How to read the sources: **READ** means I or a sub-agent saw the line. **INFERRED** means I am reasoning from other
lines. The mod's documents and scripts were surveyed by a Fable sub-agent; I re-checked five of its claims on disk
(marked ✓). The rest of its claims are marked "survey".

## 1. What is unknown, and what could make this not worth doing

1. **It speeds up nothing that exists today.** Co-op players cannot be on different maps now. A player who walks into
   a map exit sends a level-change request, the server refuses it, and the player stays (READ ✓
   `INFORMATION.md:11672`, `xrServer.cpp:2016`). So this is first a travel feature, and a speed-up only for a way of
   playing that is not possible yet.
2. **My estimate on the sheet was too generous, and the data to see that was already in hand.** "6 to 12 of 19 ms/s
   per player" assumed the cost rises in a straight line with players. It does not. Step 1 (2026-12-02), main thread
   in ms/s at 0 / 1 / 2 / 4 / 8 players standing in one spot: 98 / 131 / 165 / 206 to 223 / 248 to 254. The first two
   players cost about 33 each, the last four about 6 to 12 each, because players standing together share the NPCs
   they wake. Splitting those 8 into 4 + 4 on two programs would take each program from about 250 to about 215:
   **25 to 48 ms/s less per program (10 to 19 %), while the total over both programs rises from about 250 to about
   430.** For players who are apart the saving is larger, and that case was never measured.
3. **There is no shortage to fix at today's size.** At 8 players one program uses about a quarter of one core on the
   bench box (250 of 1000 ms/s). The co-op build feeds at most 8 player positions into A-Life (READ
   `mp_anchors.h:35`, `game_sv_single.cpp:4809`), so 8 is the design size. How much of the 1000 ms/s is usable before
   play feels slow is not measured. A slow host PC is not measured either.
4. **Zero gain when everyone is on one map.** Then it only adds cost: each extra program carries its own base of
   about 97 ms/s with nobody connected (about 40 to 55 after the two fixes in sheet entry 1) and about 1.6 GiB of
   memory, growing 0.6 to 1.0 GB a day.
5. **A-Life across maps is the hard part, and the mod's own design already rejected this idea once** (READ ✓
   `STALKER_MP_Mod_Overview.docx` section 2.1 and Appendix A): one full game per map was dropped because each copy
   holds the whole Zone's A-Life and the copies drift apart. Any design here has to answer that. Section 3 does, in
   part.
6. **Rule One cannot be shown for a split.** Two programs have two sets of dice. A life in a split Zone cannot be
   compared step for step with the same life in one program. Only statistics could be compared. That is a rule
   question for Caden, not an engineering detail.
7. **Unknown and not looked up or measured:** how long a server takes to save and reload (the stock map change does
   both); the base cost and the per-player cost on any map other than the test save's; whether two server programs
   disturb each other on one PC; how full the object-number space is (one log shows numbers up to about 35,000 of
   65,534, survey); how GAMMA's faction-war scripts behave if they only see part of the Zone.
8. **No whole-game old-against-new test exists for co-op.** That limit already stands on the two fixes of sheet
   entry 1 and would stand on everything here.

## 2. What exists today

### One program, one map, one A-Life

- The server loads the map its save's player character stands on. One registry of "objects on the current map" is
  built from that character's position, and the map's AI data is loaded there (READ
  `alife_graph_registry.cpp:68-95`). There is one such registry and one loaded map per program.
- Only objects on that map can come to life near players. The switch between asleep and awake walks only the
  current map's registry (READ `alife_update_manager.cpp:92-100`), and the code asserts that an object going awake is
  on the loaded map (READ `alife_switch_manager.cpp:171`, `:299`).
- Everything else in the Zone, all other maps included, is simulated asleep by the same program, in a time budget
  per frame (READ `alife_update_manager.cpp:69-71`, `:102-111`). Estimated from single-player measurements: about 0.08 ms
  per frame for the whole Zone. On the co-op server it was not measured apart.
- "Near players" means the smallest distance to any connected player's position. Each player is one anchor; an anchor
  is a position and nothing else, with no map in it (READ `mp_anchors.h:44`, `:93-105`,
  `game_sv_single.cpp:4795-4837`). The mod's actor plan says so itself: multi-map anchors are "out of scope"
  (survey, `dev/ACTOR_REWORK_PLAN.md:79`).
- The server has no player of its own. It keeps the save's character (object 0) as a stand-in (READ
  `game_sv_single.cpp:4807`, `:1331`).

### Map change

- The stock map change is single player's: write an autosave with the player moved to the new map, then reload the
  whole server from it (READ `alife_update_manager.cpp:159-243`). On the co-op server the request is honoured only
  from the server's own console and refused from every remote player (READ `xrServer.cpp:1595-1605`, `:2014-2021`).
  I found no document saying a host-side map change is ever used with players connected (INFERRED: never).
- NPCs do cross maps on their own. An awake NPC whose path leaves the map is teleported and goes asleep (READ ✓
  `movement_manager_game.cpp:121`); the current-map registry drops it (READ
  `alife_level_registry_inline.h:42`). Co-op added a hold so that squads near players do not leave for another map,
  because with players fixed on one map they would never come back (survey,
  `dev/OFFLEVEL_MEMBER_PROPOSAL_2026-09-19.md`, `mp_coop_reach_wait.script`).

### Saves and players

- Only the server saves: one world file on a timer, default every 120 s (READ `game_sv_single.cpp:1310`,
  `:5340-5370`). Each player's character and inventory are objects inside that world file, and a side file ties a
  player name to an object number (survey, `dev/SAVE_LOAD_PLAN.md:76-123`).
- A player's map is not stored. A returning player whose saved character is on another map gets a fresh spawn
  instead (READ ✓ `dev/SAVE_LOAD_PLAN.md:131-134`).
- A client loads the same map as the server and has no A-Life of its own (survey, `dev/CLOCK_NETCODE_PLAN.md:487`,
  `dev/ALIFE_SQUAD_DECISIONS.md:9`). There is no way to send a client on to another server; only rejoining the same
  one by name exists (survey: not found).

### Scripts

- GAMMA's scripts treat the sleeping world and the awake map as one place. In the test game data, 234 of 1,015
  script files call into A-Life (about 1,390 call sites), the squad and base scripts reach into the awake map (44
  and 24 places), and 59 files use the one Zone-wide squad board (my counts by text search; rough).
- Much script state is keyed by object number: quest owners, the money ledger, the player roster, squad sharing,
  per-player story flags (survey, list in the sub-agent's report; examples `dev/RPG_LAYER_PLAN.md:153-158`,
  `:373-378`). Object numbers are 16-bit, shared by server and clients, and scripts loop over all 65,534 of them.

## 3. Designs

### Design 0: the group travels together (no split)

One server, one map, as now. A map exit asks the group; if the group agrees the server does the stock map change and
every player reloads onto the new map.

- **A player would notice:** everyone goes or nobody goes. A loading screen for all, as long as a server reload
  takes (not measured).
- **To build:** a vote or leader rule; the server-side map change with players connected; clients rejoin after the
  reload and are placed at the entry; the player's map stored so a late joiner lands right; the squad hold from the
  off-map work relaxed, since the group now follows.
- **Can break:** players in the middle of a trade, a dialog or a fight when the reload starts; a player who is away
  from the keyboard; the rejoin.
- **Gain:** none in speed. It gives travel between maps, which co-op does not have at all today.
- **Proof old against new:** the world's path through the change is the stock one. On the single-player line the
  det harness can compare a save taken through this path with stock, object for object. The parts that are new
  (vote, rejoin, placement) do not touch A-Life.

### Design 1: one A-Life program, one map host per busy map

One "world" program keeps the single A-Life, the squad board, the object numbers and the save. Each busy map gets a
host program that runs only that map's awake objects, the role the server's built-in client plays today.

- **A player would notice:** nothing if it works. Crossing a map exit hands the player to another host, with a normal
  loading screen. One Zone, one faction war.
- **To build:** the world program must keep several maps "current" at once (today: one registry, one loaded map);
  a network link in place of the in-program one between A-Life and the awake objects (that link cost 38 ms/s before
  the import fix, in one program); and, the large part, every script that reads or writes A-Life from an awake
  object, or the other way round, needs a live copy of the other side's data in its own program.
- **Can break:** any of the roughly 1,390 script call sites that assume one program, in GAMMA and in every mod update
  after it. Timing between the programs. The save, if a host is behind the world program.
- **Gain:** the full per-map split, with one brain.
- **Proof:** with a single map host it could be compared against today's one-program server on the same save, but
  co-op has no whole-game comparison, so one would have to be built first.
- **My view:** the right shape on paper and the wrong size. It is a rewrite of the line between A-Life and the game
  for all of GAMMA's scripts. Not recommended.

### Design 2: a full server per busy map, each owning its map, with hand-over

Each program is a whole co-op server as today, tied to one map. It owns every object on its map, awake or asleep. One
more program owns all maps with no players. An object that crosses a map exit is handed to the owner of the next
map. A player who crosses is handed over the same way, character and inventory, and the client connects to the
other program.

- **How it answers the mod's old objection.** The rejected design gave every program the whole Zone, so the copies
  drifted. Here each object has exactly one owner. The second objection was that sleeping NPCs have no real position
  to hand over. They do not need one: a sleeping object crosses at a named graph point, and its save record is what
  the engine already writes for it. What this does **not** answer is the Zone-wide script state below.
- **A player would notice:** a loading screen at map exits, as in single player. Players on other maps no longer cost
  this map anything. The world on other maps is real and shared, but its random events are rolled by another program.
- **To build:**
  1. Ownership by map inside A-Life: simulate only what you own; hold the rest as absent.
  2. Hand-over of an object and of a squad, with nothing lost or doubled if a program dies half-way.
  3. Object numbers that never collide: a range per program or one allocator. Every script table keyed by number
     must survive a player's number changing, or the player keeps the number across programs.
  4. The Zone-wide state: game clock, weather, emissions (one must hit every map at the same moment), the squad
     board, faction-war state, story flags, tasks, the money ledger. One program must own each and the others must
     see it.
  5. Starting a program when a map becomes busy and taking over that map's objects in bulk; giving them back when the
     last player leaves.
  6. Sending a client to another program, and a save made of several files that agree in time.
- **Can break:** every item above. The worst are a squad that exists twice or not at all after a failed hand-over,
  and faction-war scripts that decide on a board they only half see.
- **Gain:** the per-map split. By the numbers in hand: small for players who would have stood together, larger and
  unmeasured for players who are apart.
- **Proof:** no step-for-step proof is possible (section 1, point 6). What can be shown: counts conserved across
  hand-overs (nothing lost, nothing doubled), and a long statistical comparison of the Zone's population against
  one program. That is weaker than anything this line has accepted so far.
- **My view:** buildable in stages, months of work, and it does not keep Rule One as written.

### Not a design: two separate worlds

Two servers from two saves on two ports can run today with no new code. Each is its own Zone; nothing is shared.
Named only because it is the one thing that is free.

### The third shape in the order, "no split but a cheaper sleeping tier"

I could not make this one fit. One program can hold one awake map (one loaded map, one physics world, one AI map),
and a player cannot stand on a map that is not loaded. Design 0 is the no-split option that does exist.

## 4. A first measurement (proposal to the Overseer, not run)

The split's value is the cost of a player who is **apart** from the others, against one who stands with them. Only
the second was ever measured.

- **M0, done at the desk above:** players together, 8 split into 4 + 4: 25 to 48 ms/s less per program, about 180
  more in total. No run needed.
- **M1, the one that would turn the estimate into a number:** one server, the existing profiler build and scratch
  save, the same six windows, but with the test clients placed apart on the map (more than twice the awake distance
  of 450 m where the map allows) instead of at the join spot. It gives the cost of a player with their own area.
  That cost times the players who would be on other maps is the most a split could move off this program.
  - Needs: a way to place a test client. Saved recovery positions exist in the side file (survey); whether the
    harness can set them is not checked. If it needs a script or harness change, that goes through Security.
  - Box time: one EXCLUSIVE claim of about 35 minutes for a pair of boots, registered first.
  - Guess, to be registered properly if ordered: a player apart costs 25 to 40 ms/s (the first-player cost was 33),
    so 8 players apart would be about 300 to 420 ms/s on one program, and a split over 2 to 3 maps would take 100 to
    210 of that off each program.
- **M2, only if M1 says it matters:** the base cost and memory of a second server program on another map, both
  running at once, to see what each extra program costs and whether they disturb each other.

Not-worth-it line, proposed: if 8 players apart stay under 500 ms/s on one program, the split is closed as a
speed-up and remains only a travel question.

## 5. Recommendation

Do not build a split now. It fixes no shortage at 8 players, the best version of it (Design 1) is a rewrite of
GAMMA's script boundary, and the buildable version (Design 2) cannot keep Rule One. If travel between maps is
wanted, Design 0 gives it at the lowest risk and can be proven. If more than 8 players are wanted, the limit to lift
first is the 8 player positions and the per-player cost on one map, not the number of programs. M1 is cheap and
would settle whether the split is ever worth returning to.

---

## For Caden, in plain words

**What I found first:** in co-op today everyone is on one map. A player who walks into a map exit just stays. So
"one server program per map" would not make today's game faster. It would be the way to let players be on different
maps at all. And at 8 players the server uses about a quarter of one processor core, so it is not short of speed.
My earlier estimate of the gain was too high; for players who stand together the gain is small.

**The options:**

| | What you get | What it costs |
|---|---|---|
| A. Group travels together | Map travel in co-op. Everyone goes through the exit together, with a loading screen. | Smallest job. No speed change. Can be tested against the normal game. |
| B. One world, a helper program per map | Players spread over maps, one shared Zone, nothing visibly different. | Very large: most of GAMMA's scripts assume one program. I do not recommend it. |
| C. A full server per map, handing NPCs and players over at exits | Players spread over maps, one shared Zone. | Months. High risk of lost or doubled squads. The Zone on other maps rolls its own dice, so "a life is the same" cannot be proven. |
| D. Nothing | Co-op stays on one map. | Nothing. |

**My recommendation:** A if you want map travel, otherwise D. Not B or C now. One cheap measurement (players spread
out on one map) would tell us whether C could ever pay for itself.

**Questions that are yours:**

1. Should co-op players be able to be on different maps at the same time, or is "the group travels together" enough?
2. How many players do you want on one server? Today's build is made for up to 8.
3. If maps were split between programs, the Zone on the other maps would be the same world but with its own random
   rolls. Is that acceptable, or does your rule "a life is the same for everything" forbid it?
4. For "group travels together": who decides, a vote, the first player at the exit, or a leader?
