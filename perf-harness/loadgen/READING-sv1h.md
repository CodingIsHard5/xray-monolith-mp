# READING sv1h: import-loop fixes A1 (hoist enabled()) and A2 (cheap virtual test before the cast)

Read ONCE, 2026-12-05 02:56:08, `python3 -I tools/sv1h_read.py out/coop_g1 out/coop_g2 out/coop_h1 out/coop_h2 out/coop_c1 out/coop_c2`,
reader rc 0 (reader sha256 f101d160..., as pinned). Registration: `loadgen/PREREG-sv1h.md` (pin 34f7ddcc...).
Full reader output: `out/sv1h_reading_stdout.txt` (190 lines). Nothing was scored before this read and nothing was re-read.

Boots (all rc 0, headless, EXCLUSIVE claim, no retry spent):
- check pair c1/c2, `bin_sv1hc` exe a68d8da6..., 01:43:39-02:19:00
- fix pair h1/h2, `bin_sv1hf` exe 1affc13e..., 02:20:41-02:56:04
- 1g pair g1/g2 (the "before"), exe 18da3eba..., 00:33-01:09, taken from the sv1g reading, not re-run
The fix pair's first claim at 02:19:02 was refused (box reserved for gammavr); it ran 99 s later on the queue handoff.
A refusal is not a retry.

## 1. Limits (read these first)

1. No end-to-end comparison exists. Nobody has run the old server and the new server side by side and compared the
   world state they end up with, because the co-op line has no deterministic-replay mode (det_mode lives only on the
   single-player line). What stands in for it: (a) the check build asked both the old and the new question for every
   object it imported and counted how often the answers differed, and (b) a desk read of the code. So the claim is
   "the same yes/no for every object seen, plus the code says it must be so", not "the same world afterwards".
   This limit goes to Caden in plain words before anything from this line enters his play pack (Overseer ruling
   2026-12-05, INFORMATION.md item 3d).
2. Classes the boots never exercised. 57 class ids were seen in each check boot. The stock
   `class_registrator.script` registers 78 server classes; 41 of them were seen, 37 were not:
   - 11 creature (monster) classes not seen: SM_BLOOD, SM_BURER, SM_CHIMS, SM_CONTR, SM_IZLOM, SM_POLTR, SM_GIANT,
     SM_SNORK, SM_RAT, SM_DOG_P, SM_DOG_F.
   - 26 non-creature classes not seen: C_HLCP_S, S_M209, DET_SCIE, DET_ELIT, DET_ADVA, S_FOOD, G_F1_S, E_HLMET, E_STLK,
     S_PDA, O_PHYS_S, O_DSTR_S, WP_HPSA, WP_RPG7, WP_SVU, WP_USP45, WP_VAL, WP_VINT, WP_WALTH, WP_GROZA, WP_RG6,
     WP_SHOTG, ZS_NGRAV, ZS_TORRD, ZS_AMEBA, ON_OFF_S.
   - The engine's C++ table (`object_factory_register.cpp`, 168 ADD lines) holds more classes; 16 of the seen ids
     come from there, the rest of that table was not seen (multiplayer-only objects, spectator, vehicles and so on).
   - That list was taken from the stock script copy under `plan-facts/`, not from the co-op script set; a mod's own
     class table was not exercised at all.
   For every unseen class the proof is the desk read only: `cast_creature_abstract()` has exactly two definitions
   (base returns 0, CSE_ALifeCreatureAbstract returns this), the actor class derives from the creature class, and the
   function is not exported to Lua, so a script or mod class cannot override it.
3. Before and after come from different boots, and the two boots of each pair held different worlds (about 246k and
   365k imported objects per second). So the gain is judged per imported object, with ms/s beside it (accepted in the
   sv1g ruling). The 1g pair ran about two hours before the fix pair.
4. The numbers are at zero clients. With players the per-player network slope is still not measured (the f1/f2
   net_update gap and the 1f first-join step); no per-player number is claimed here.
5. The same `enabled() && smart_cast` pair at `xrServer.cpp:665` is untouched; it was not in this GO.
6. One player-body "yes" count is low: see section 4, the one wrong guess.

## 2. Check arm (old predicate against new, every object): PASS in both boots

| | boot c1 | boot c2 |
|---|---|---|
| objects compared | 264,462,539 | 263,605,673 |
| packets | 155,648 | 155,648 |
| classes seen | 57 | 57 |
| old decision "yes" | 241,028 | 239,715 |
| no entity | 142 | 173 |
| differences: enabled / cast / whole decision | 0 / 0 / 0 | 0 / 0 / 0 |
| table overflow | 0 | 0 |

Every one of the 57 classes shows 0 differences in both boots. The class counts sum to the object count (reader gate).
Classes by kind, both boots: 1 actor class (S_ACTOR, 333,097 / 331,763 objects), 9 creature classes that are not the
actor (AI_STL_S 2.68M / 2.70M, SM_CAT_S, AI_CROW, SM_ZOMBI, SM_BOARW, SM_DOG_S, SM_TUSHK, SM_FLESH, SM_P_DOG), 47
non-creature classes (largest II_FOOD 56.5M, AMMO_S 56.1M, II_ATTCH 38.0M). The full per-class table is in the reader
output. The check arm took its branch from the OLD predicate.

## 3. Numbers (zero clients, ns per imported object, mean of two boots)

| part | 1g (before) | fix (after) | gain |
|---|---|---|---|
| whole import, n_import | 162.42 (161.38 / 163.46) | 37.78 (38.15 / 37.41) | **124.64** |
| lookup lap | 23.75 | 21.59 | 2.16 |
| enabled lap (A1) | 11.71 | 3.65 | **8.07** |
| cast lap (A2) | 137.98 | 9.33 | **128.65** |
| read lap | 3.93 | 3.99 | -0.05 |
| read1 lap | 6.00 | 6.98 | -0.98 |

Laps sum / total gain = 1.097 (the laps carry their own clock cost, about 58 ns per timed object, 1 object in 61).

In ms per second of server time: import was 39.67 and 59.77 ms/s in the two 1g boots; it is 13.91 and 9.20 ms/s in the
two fix boots (364,690 and 245,877 objects/s). The gain is 30.6 ms/s at the smaller world and 45.6 ms/s at the larger
one (38.05 at the fix boots' own mean rate).

At 8 clients (same builds, for reference, not the decision line): 189.17 -> 48.08 ns/object, gain 141.08;
import 52.2 / 72.0 ms/s -> 18.9 / 12.7 ms/s. Refused player-body updates per window are the same before and after
(3573, 3577 against 3555, 3580), which is what an unchanged decision predicts.

Calibration and trust: ok in all four timed boots (imported/exported 1.0000, 61 x timed/imported 1.0000, 0 failing lines).

**Decision by the registered rule (>= 80 ns/object): GAIN CONFIRMED, for the Overseer.**
A1 alone is 8.07 ns/object (about 2 to 3 ms/s); A2 is 128.65 ns/object and carries almost all of it.

## 4. Predictions scored

| quantity | guess (interval) | result | |
|---|---|---|---|
| fix total | 42 (25-70) | 37.78 | in |
| GAIN total | 120 (92-138) | 124.64 | in |
| fix enabled lap | 2 (0-6) | 3.65 | in |
| GAIN A1 | 9.6 (5.5-12) | 8.07 | in |
| fix cast lap | 10 (4-25) | 9.33 | in |
| GAIN A2 | 128 (113-134) | 128.65 | in |
| laps sum / total gain | 1.15 (1.00-1.35) | 1.097 | in |
| fix lookup lap | 24 (18-30) | 21.59 | in |
| fix reads | 10 (7-13) | 10.97 | in |
| fix parts / n_import | 1.4 (1.0-2.2) | 1.15-1.25 | in (point guess high) |
| objects/s per fix boot | 300k (235k-400k) | 364,690 / 245,877 | in |
| check objects per boot | 300M (230M-420M) | 264.5M / 263.6M | in |
| classes seen | 30 (15-60) | 57 | in (near the top edge) |
| old decision "yes" per boot | 5M (1M-15M) | 241,028 / 239,715 | **WRONG, 20 times too high** |

13 of 14 inside. The wrong one: I guessed millions of player-body "yes" decisions per check boot; there were about
240 thousand. The decision is "yes" only for a body owned by a remote client, and those exist only in the client
windows, a few thousand per window (the timed boots show about 3,570 refused per window at 8 clients). I should have
derived the guess from that known rate. Consequence: the "yes" branch was compared 240k times per boot, not millions.
That is still far from an empty set, and the 333k actor objects all agreed on the cast, but it is thinner than I said.
Outcome guess: check passes both boots 93 %, all gates pass 80 %, then CONFIRMED 85 %. All three happened.

## 5. What this is not

Not shipped. The fix build `perf/loadgen-1h-fix` 6c134ea2 is a measurement build with the timers in it. The Overseer
rules on the numbers; a ship build, and anything entering Caden's play pack, is a separate step that needs his OK and
limit 1 put to him in plain words first.
