# READING sv1i: the export loop's actor test (xrServer.cpp lines 665 and 680)

Registration: `loadgen/PREREG-sv1i.md` (sections 1 to 9e). Reader: `tools/sv1i_read.py` 304f9358…, Security VERIFIED.
Each read below was run once. All numbers are from a co-op dedicated server on the bench box, zero clients unless said.

## Limits first

1. **No end-to-end comparison.** Nothing here compares the whole game state of old against new for co-op. The proof is
   that the old and the new test gave the same answer for every entity counted, plus the desk read of the code.
2. **Line 680 is shown only as "same bool".** The check arm does not run `Net_Relevant()` a second time. The hoist at
   line 680 was accepted by the Overseer as registered (same bool, same call scope).
3. **Classes the check never saw stay on the desk read.** See section 4 for the list by name. All 11 monster classes
   are among them, and they will stay there: the Overseer ruled out a monster rig after it cost two faults.
4. A spawned item is a stand-in: one object of a class, dropped by a test script, not that class in every state.
5. Before and after come from different boots with different worlds. Gains are per entity, with ms/s beside.
6. Zero clients decides. Per-client packets (`per_client`, off here) would run the loop once per client; not measured.
7. This is a per-server cost of about 1 % of one core. It is a smaller lever than the import fix (38 ms/s).
8. The laps are a 1-in-61 systematic sample, not a random one.
9. Objects made by the spawner do not carry over: each scratch server loads the same save and never loads what it
   writes.
10. The reader's coverage line says "of 29" because its list was written for spawner v1. Spawner v3 tries 19 item
    classes. The ten monster classes in the reader's list were not tried in the last pair.

## 1. Measure stage (m1 m2 on 1i-m, k1 k2 on the check build)

Output `out/sv1i_measure_k12_stdout.txt` e86327b8…, mode `measure-nospawn` (section 9d), rc 0.

| per reaching entity, zero clients | boot mean |
|---|---|
| gate lap | 2.63 ns |
| `enabled()` lap | 8.05 ns (0.661 ms/s) |
| cast lap | 133.20 ns (10.936 ms/s) |
| pair (enabled + cast) | 141.26 ns (**11.596 ms/s**) |
| relevance lap | 15.50 ns (1.273 ms/s) |
| `sv_make` | 160.01 ns (13.137 ms/s) |

About 82,300 and 81,898 entities reach the test per second (every walked entity reaches it). With 8 clients: pair
162.90 ns (14.576 ms/s), `sv_make` 188.45 ns (16.862 ms/s), about 89,450 entities per second.

Check arm, old test against new test, both boots PASS: import 263,443,366 and 260,694,507 objects (old test said yes
240,454 and 234,347 times), export 87,935,713 and 81,842,288 entities (old yes 111,212 and 93,302), 58 classes, every
difference count 0, overflow 0.

Verdict: **FIX WORTH RUNNING** (11.6 ms/s against the 5.0 line).

## 2. Fix stage (f1 f2 on the fix build, against m1 m2)

Output `out/sv1i_fix_stdout.txt` 06706f8b…, mode `fix`, rc 0, read 2026-12-05 05:30:41. Both boots rc 0. Calibration
and trust ok on all four timed boots (timed/walked 1.0000, lap clock 56 to 61 ns).

| ns per reaching entity, zero clients | before (m1 / m2, mean) | after (f1 / f2, mean) | gain |
|---|---|---|---|
| `sv_make` | 158.55 / 161.48, 160.01 | 20.39 / 20.32, 20.36 | **139.66** |
| gate lap | 1.39 / 3.88, 2.63 | 2.63 / 3.10, 2.87 | -0.23 |
| `enabled()` lap | 7.41 / 8.69, 8.05 | 0.77 / 0.78, 0.77 | 7.28 |
| cast lap | 130.79 / 135.62, 133.20 | 7.43 / 7.44, 7.43 | 125.77 |
| relevance lap | 14.84 / 16.16, 15.50 | 7.91 / 8.24, 8.08 | 7.43 |

`sv_make` in ms/s: 13.049 / 13.225 before, 1.675 / 1.666 after. Gain **11.46 ms/s** at the fix boots' own 82,055
entities per second (11.49 and 11.44 at the two 1i-m world sizes). The three lap gains sum to 1.006 of the total.

With 8 clients: `sv_make` 188.45 to 32.71 ns per entity (gain 155.74), 16.564 / 17.161 ms/s before, 2.879 / 2.981 after.

Verdict by the registered rule (80 ns or more): **GAIN CONFIRMED**, for the Overseer.

## 3. What went wrong on the way (errata 9 to 9e, in short)

- Spawner v1 never ran. It hooked the host actor's script update, which the dedicated server retires after one tick. I
  had that fact since 11-20 and did not use it. The first measure read came back INCOMPLETE with no numbers.
- I started the second check pair on Security's VERIFIED before the Overseer's condition arrived, and stopped it about
  10 s in. The condition was: show the fix works in a smoke run first, and add a "spawner fired" gate to the reader.
- The smoke run made 25 classes. Then boot k3 died 53 s in: the spawned monsters fought, and a monster killing a
  monster raised a fatal Lua error in the death callback. Stopped by the registered rule, no retry. The crash is a
  real bug, reachable in normal co-op play, and is in BUGFIXES.md. k3's timers, counts and tables stay unread for good.
- While testing the `measure-nospawn` mode I ran it once on the real m1 m2 with check folders that did not exist. It
  returned rc 3 and the output was thrown away; stated to Security and in 9d.
- The measure question was then read on m1 m2 with k1 k2 as the check boots, by the Overseer's ruling.

## 4. Items-only check pair (k5 k6, spawner v3)

Set K'' as registered in 9e: k5 and k6 on the check build with `-coop_svprof -eperf_spawn1i`, 2026-12-05 05:32:12 to
06:07:32, both boots rc 0. (The first start at 05:31:48 was refused at the claim; no boot, no retry spent.) Output
`out/sv1i_items_stdout.txt` 76bcd7bc…, mode `measure`, rc 0, read once at 06:07:41. Read for the check arm and coverage
only: its timing part is the same m1 m2 data as section 1, not a second score.

The spawner fired in both boots: made 15, missed 4, the same classes both times.

| check arm | k5 | k6 |
|---|---|---|
| import objects compared | 265,394,530 | 265,225,980 |
| import old-test yes | 240,917 | 240,592 |
| export entities compared | 88,561,389 | 88,499,119 |
| export old-test yes | 111,280 | 111,166 |
| classes in the table | 74 | 74 |
| differences (enabled, cast, whole decision) | 0, 0, 0 | 0, 0, 0 |
| table overflow | 0 | 0 |

**Check arm PASS in both boots, import and export.** Each spawned class was compared about 91,000 times per boot on
the import side.

Covered now (15 item classes, old and new test agree on every one): S_M209, DET_SCIE, DET_ELIT, DET_ADVA, S_FOOD,
G_F1_S, E_HLMET, E_STLK, WP_HPSA, WP_RPG7, WP_SVU, WP_USP45, WP_VAL, WP_GROZA, WP_RG6. Five of them came from a section
the script looked up, not a listed one (S_FOOD, E_STLK, WP_HPSA, WP_USP45, WP_GROZA). G_RPG7 (the rocket inside the
launcher) came along with WP_RPG7 and is in the table too.

Still on the desk read only (limit 3), by name:
- 11 monster classes, never checked and not to be tried again: SM_BLOOD, SM_BURER, SM_CHIMS, SM_CONTR, SM_IZLOM,
  SM_POLTR, SM_GIANT, SM_SNORK, SM_DOG_P, SM_RAT, SM_DOG_F.
- 4 item classes the script found no spawnable section for in this game data: S_PDA, WP_VINT, WP_WALTH, WP_SHOTG.
- 7 never tried by design: C_HLCP_S, O_PHYS_S, O_DSTR_S, ZS_NGRAV, ZS_TORRD, ZS_AMEBA, ON_OFF_S.

The reader prints "covered 15 of 29 tried". The true count for this pair is 15 of 19 tried (limit 10).

Guesses from 9e: both boots rc 0 (85 %) happened; spawner makes 15 of 19 (80 %) happened exactly; items covered 12
(8-15), result 15, in at the top edge; check arm PASS (95 %) happened. The section 5 guess of 8 (3-15) covered items
is also in at the top edge: I was too low both times.

## 5. Predictions scored

| quantity | guess (interval) | result | |
|---|---|---|---|
| `x_en` lap | 11.7 (9-15) | 8.05 | **wrong** |
| `x_cast` lap | 135 (110-150) | 133.20 | in |
| pair | 147 (120-165) | 141.26 | in |
| `x_rel` lap | 22 (12-45) | 15.50 | in |
| `x_gate` lap | 3 (0-10) | 2.63 | in |
| share reaching the test | 0.85 (0.65-1.00) | 1.0000 | in, at the edge |
| lap clock | 58 (50-70) | 56-59 | in |
| pair, ms/s | 12 (7-17) | 11.596 | in |
| `sv_make`, ms/s | 15 (10-21) | 13.137 | in |
| pair / `sv_make` | 0.80 (0.60-1.05) | 0.862-0.931 | in |
| export entities compared | 85M (45M-140M) | 87.9M / 81.8M | in |
| export old-yes | 100k (40k-200k) | 111k / 93k | in |
| import old-yes | 240k (150k-350k) | 240k / 234k | in |
| import objects | 264M (220M-330M) | 263M / 261M | in |
| classes in an import table | 70 (60-86) | 58 | **wrong** (rested on the spawner working) |
| covered monsters (of 10) | 8 (5-9) | never tested | no score |
| covered items (of 19) | 8 (3-15) | 15 | in, at the edge |
| fix: `x_en` after | 2 (0-6) | 0.77 | in |
| fix: `x_cast` after | 9 (4-20) | 7.43 | in |
| fix: GAIN A1 / A2 / rel | 9.7 (6-13) / 126 (100-142) / 10 (4-14) | 7.28 / 125.77 / 7.43 | in |
| fix: GAIN total | 133 (100-155) | 139.66 | in |
| fix: `sv_make` before / after | 176 (150-230) / 43 (25-80) | 160.01 / 20.36 | before in, after **wrong** |
| fix: gain, ms/s | 11.6 (7-17) | 11.46 | in |

Outcome guesses: measure gates pass 80 % (passed on the second reading only, after the spawner fault), FIX WORTH
RUNNING 88 % (happened), fix gates pass 85 % (happened), CONFIRMED 85 % (happened).

Wrong guesses outside the table, said plainly: that spawner v1 would run; that the smoke would make 12 to 22 classes
(it made 25); that spawned monsters would leave each other and the host alone long enough.

The low `sv_make` after the fix (20 ns, I said 43) means the loop outside the timed laps costs less than I assumed;
I had taken the lap sum over 1.1 as the removable part and left too much behind.

## 6. Where this can go

The fix is on `perf/loadgen-1i-fix` (de443d989) as a test build with timers. It is a predicate reorder and a hoist,
nothing written differs, no threading. It can only enter the co-op server build, not the SimTick play-pack line, and
only by the Overseer's and Caden's word, with limit 1 put to Caden in plain words first.
