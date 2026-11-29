# Registration: a stock baseline that repeats, round 2 (three stock boots, no lever, clock pin added)

Written 2026-11-29 before any boot of it. Ordered by the Overseer (ruling on the round 1 exploration). Round 2 of at
most 3.

## 1. Limits, first

- NO lever boot. This says nothing about the fixed tick or Rule One. One question: do three runs of the same exe,
  save and switches give the same online NPC state at every update?
- The exe carries **det seed pins and a det clock pin**. A pass is worded "stock repeats under det seed and clock
  pins". **Every lever verdict obtained under this pin carries the caveat "does not cover real-clock effects"**
  (Overseer). The lever changes frame timing; code that reads a real clock is where it could change gameplay, and
  this pin hides exactly that. Section 8 is the test that covers it.
- Not pinned, known: vision rays on a worker task (`CustomMonster.cpp:701`), the spawn prefetch thread, the script
  random stream's reseed point, crows. Unknown: why a stalker's level vertex differed at t 4521 in round 1.
- 1 save (`bench1`), the probe's stimulus, about 180 s, serial test mode, wine, headless. Three runs cannot show a
  rare difference.
- The round 1 numbers this round is compared with (rotation-only and beyond-rotation shares) come from my
  exploratory script, not from a registered reader. Flagged.

## 2. What round 1 showed (`base1_reading.txt`, 3d324946; exploration in `out/base1_exploratory_stdout.txt`)

BASELINE_DIFFERS. Outputs differ on 25.05 / 21.34 / 24.92 % of entity-updates (unpinned: 38.27 %). At the first
update (t 99) 0 of 45 entities differ: the ODE order pin removed that source. Exploratory: the first difference is a
dog's rotation at t 165, lasting from t 924; rotation-only differences are 0.96 / 0.97 / 1.08 % of entity-updates
(2343 / 2376 / 2648); beyond rotation 24.09 / 20.36 / 23.84 %; first beyond rotation t 4521 (pairs with boot b) and
t 14256 (a vs c). Mechanism read from code: a monster's yaw and pitch are interpolated every frame with a factor
from `Level().timeServer()`, a real timer plus a ping offset (`CustomMonster.cpp:482`, `NET_Client.h`,
`NET_Shared.h:117`).

## 3. The pin added in round 2 (wt-simtick `perf/tick-4d-nanwit` 57bb78b70; DIAGNOSTIC exe, no play or series build)

| Pin | Stock | With `-det_mode` | Off switch |
|---|---|---|---|
| Level server time (`NET_Client.h` `timeServer()`, `timeServer_Async()`; set in `CLevel::CLevel`) | real timer + ping offset + user offset | the stepped game clock `Device.dwTimeGlobal`, offset 0 | `-det_nopin_clock` |

Round 1's two live pins (ODE order, NPC sound seed) stay. Without `-det_mode` the stock expressions are unchanged.
What else reads this clock, and is therefore pinned too (found by grep, not all read): NPC vision timing
(`CustomMonster.cpp:696`), game time (`game_base.cpp:289`), a stalker's weapon shot seed (`ai_stalker.cpp:186`),
the actor's zoom seed, item and actor network stamps. The server side already ran on the stepped clock in det mode
(`device.h:344`).

## 4. What is run

- Exe `SimTickBase2.exe` (CI of 57bb78b70); its sha256 is `EXE6_SHA` of the driver.
- `s4d2_run.sh base` with `BASE_ROUND=2`: three boots `s4b2_a`, `s4b2_b`, `s4b2_c`, identical switches, the r2 stock
  switches, no `-det_synth_k`, no off switch. The driver refuses if the three differ or one carries the lever.
- Headless on `:141`, SHARED claim, fail-closed box gates. Nothing on `:0`.
- One retry for the set, only if a boot dies before its data. Cap: stop if the logs pass 5 GB or free disk < 45 G.

## 5. Reading and decision map

`python3 -I s4d2/base_read.py root=out round=2 out=s4d2/base2_reading.txt`, once. Self-test 34 of 34.
The verdict rules are round 1's, unchanged:

| Verdict | Rule | Next |
|---|---|---|
| NO VERDICT | NaN in any run, a boot not complete, a witness not on exactly once, a malformed line | named reason; retry rule as above |
| BASELINE_REPEATS | all 3 pairs: no KEYS, 0 output differences, 0 start-state differences | register the lever comparison on this exe, identical pins in both arms, with the caveat of section 1; then section 8 |
| BASELINE_DIFFERS | anything else | one EXPLORATORY read (labelled), then round 3, the last |

New informational lines (they decide nothing):

- per pair: ROTATION-ONLY (entity-updates where the transform hash alone differs), BEYOND ROTATION, and the first
  difference beyond rotation;
- BEYOND ROTATION class against round 1 (lowest pair 20.36 %): ZERO; REDUCED = every pair below 10.18 %;
  UNCHANGED = every pair at or above 15.27 %; UNCLEAR otherwise. Thresholds mine, from three pairs: flagged.

What the two questions tell (Overseer: answer them separately):

| Question | Rule | Reading |
|---|---|---|
| (a) Is the clock the source of the rotation differences? | in every pair the FIRST output difference is not `hx` alone (or there is none) | yes: no rotation-only difference comes first any more. If a pair still starts with `hx` alone, the mechanism I read is wrong or incomplete |
| (b) Does the rest change? | the BEYOND ROTATION class, and the time of the first difference beyond rotation (round 1: 4521, 14256, 4521) | REDUCED or later first times: this clock also fed the rest. UNCHANGED with first times at or before round 1's: the rest has another source |

Rotation-only counts after the first beyond-rotation difference are knock-on effects and are not read as evidence
for or against (a).

## 6. Predictions

| Item | Prediction |
|---|---|
| 3 boots complete, NaN 0 | 85 %. New risk: something that waits for server time to advance now sees the stepped clock |
| (a) no pair starts with `hx` alone | 70 % |
| First output difference later than t 165 in every pair | 75 % |
| BASELINE_REPEATS | 15 % |
| (b) BEYOND ROTATION class | UNCHANGED 35 %, UNCLEAR 25 %, REDUCED 25 %, ZERO 15 % |
| (b) first difference beyond rotation later than 4521 in at least 2 of 3 pairs | 55 % |
| Verdict | REPEATS 15 %, DIFFERS 70 %, NO VERDICT 15 % |

Why I do not assume the rest falls: the rotation differences were 1 % of entity-updates, and the rest is 20 to
24 %. That share measures how EARLY two runs part, not how many causes there are: once two NPCs differ, the runs
stay apart. One remaining cause at 5 s gives the same 20 %. For a fall: this clock also feeds vision timing and
shot seeds, and rotation feeds movement. Against: a stalker's level vertex changed at t 4521 with no rotation
difference on it that I saw, and the worker-task and prefetch sources are untouched.

## 7. Margins

| Bound | Value | Measured | Margin |
|---|---|---|---|
| Boot timeout | 2000 s | round 1 boots 181 s | 11x |
| Log cap | 5 GB | round 1: 83 MB per boot | 20x |
| Disk floor | 45 G | 56 G free | 1.24x, **flagged**: set by the Overseer; three boots write about 0.25 G |
| Equality checks | exact | no bound to flag |

## 8. Future step, registered now as a proposal: the real-clock coupling test (Overseer)

Runs only after a pinned baseline repeats and the pinned lever comparison is read. It gets its own registration with
measured margins; this section fixes its shape so that it is not designed after seeing lever data.

- Question: with server time on the REAL clock, does the lever change NPC behaviour by more than stock changes from
  run to run?
- Exe: the baseline exe, all boots with `-det_nopin_clock` (seed pins stay on in both arms).
- Boots: at least 3 stock and 3 lever (K 3), same save and stimulus.
- Measures per pair of runs: share of entity-updates differing beyond rotation; time of the first difference beyond
  rotation; per field the rate of differing updates; position distance per entity at fixed times (needs the reader
  to decode the logged position bits, which are already in the log).
- Judgement: the lever-vs-stock pairs (9) against the stock-vs-stock pairs (3). The lever passes a measure when its
  pairs lie inside the stock range widened by a margin set from the stock spread; the margin and the handling of 3
  pairs as a small sample are fixed in that registration, before any lever boot of it.
- Known weakness, stated now: stock runs with a real clock part within seconds and differ on about a fifth to a
  third of entity-updates. A lever effect smaller than that spread cannot be seen by this test. It can show a gross
  effect only. A finer test would need a witness of the coupling itself (for example the interpolation factor per
  monster per frame, compared as a distribution).

## 9. Before the boots

1. CI green; `SimTickBase2.exe` in `run/bin`, hash reported; older exes unchanged. CodeRabbit on the engine diff.
2. `base_read.py selftest`, `s4d2_selftest.sh`, `s4d2_hold_selftest.sh` pass on the changed driver.
3. Security SAFE on driver, reader, this file and the exe. Overseer GO.
