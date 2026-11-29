# Registration: a stock baseline that repeats, round 1 (three stock boots, no lever)

Written 2026-11-29 before any boot of it. Ordered by the Overseer (rulings on the stock-repeat report).

## 1. Limits, first

- This run has NO lever boot and says nothing about the fixed tick or Rule One. It asks one thing: do three runs of
  the same exe, save and switches give the same online NPC state at every update?
- The exe carries **det seed pins**. A pass is worded "stock repeats under det seed pins", never "stock repeats".
  Any later lever result on this baseline is worded "equal to stock under det seed pins", never "equal to stock".
- Round 1 pins SEEDS only. The clock-driven sources are a named class and are NOT pinned (Overseer): the lever
  changes frame timing, so real-clock coupling is where it could have a real gameplay effect.
  - Not pinned: `Level().timeServer()` on the real clock feeding NPC vision (`CustomMonster.cpp:696`); vision rays
    on a worker task (`:701`); the spawn prefetch thread; anything else I have not found.
- 1 save (`bench1`), the probe's stimulus, about 180 s, serial test mode, wine, headless.
- "Repeats" = these three runs agree. Three runs cannot show a rare difference.

## 2. What is known (from `r2_reread.txt` and the exploration; the exploration decides nothing)

Two stock runs of `SimTickNanWit3.exe` differ in 38.3 % of entity-updates in outputs and 75.2 % in start state,
from the first update that lists entities (t 99). Offline A-Life (counters C) repeats. Candidate causes from code
reading are in `~/.claude/overseer/inbox/note-engineperf-stock-repeat.txt`; none is proven.

## 3. The pins of round 1 (wt-simtick `perf/tick-4d-nanwit` 335671321; DIAGNOSTIC exe, no play or series build)

Each sits behind `-det_mode` and has its own off switch. Without `-det_mode` the code path is the stock one.

| Pin | Stock | With `-det_mode` | Off switch |
|---|---|---|---|
| ODE constraint shuffle (`quickstep.cpp`) | generator seeded from `std::random_device`, per thread | generator seeded from the size of the problem and the iteration | `-det_nopin_ode` |
| NPC sound player (`sound_player.cpp`, 2 places) | seed from the CPU clock | fixed seed, salted with the object id / the sound prefix | `-det_nopin_snd` |
| Avoidance priority tie (`moving_objects_dynamic.cpp`) | lower object ADDRESS wins | lower object id wins | `-det_nopin_avoid` |

**Correction before any boot (found from the built exe): the avoidance pin does nothing.** The string
`-det_nopin_avoid` is not in the binary. `moving_objects::query_action_dynamic` has its whole body inside
`#ifndef MASTER_GOLD`, and release builds define it, so NPC-to-NPC dynamic avoidance is not compiled in at all. My
report listed the address tie-break as a candidate "checked at the line": the line exists, the code is dead. That
candidate is ruled out, and the mechanic's 0.1 m has no candidate among the pins. Round 1 has TWO live pins: the
ODE shuffle and the sound player seed (both switch strings are in the binary). The exe is not rebuilt for this.
The script random stream's reseed point is left alone.
CodeRabbit on the diff: one minor finding (switch matched as a substring of the whole command line, so an exe path
containing `-det_mode` would turn the ODE pin on); skipped: the engine's own `xr_det_mode()` matches the same way
and this exe is diagnostic only.

## 4. What is run

- Exe `SimTickBase1.exe` (CI run 46265695928 of 335671321), sha256 4375266c5498ff9da0ac6585d336e07db291679c35c2981c04c26ecc49b19c67 (`EXE6_SHA` of the driver).
- `s4d2_run.sh base`: three boots `s4b1_a`, `s4b1_b`, `s4b1_c`, identical switches: the r2 stock switches
  (`-sim_4d_mask 23 -det_synth_tw -det_synth_walk -det_synth_tracer -det_synth_pose -det_synth_pose_npc
  sim_default_duty_428175 -det_nan_wit -det_r1`), no `-det_synth_k`. The driver refuses if the three differ or if
  one carries the lever. No off switch is used.
- Headless on `:141`, SHARED claim (correctness boots, nothing timed), fail-closed box gates. Nothing on `:0`.
- One retry for the set, only if a boot dies before its data. Cap: stop if the logs pass 5 GB or free disk < 45 G.

## 5. Reading and decision map

`python3 -I s4d2/base_read.py root=out round=1 out=s4d2/base1_reading.txt`, once. Self-test 27 of 27.
`read_arm`, `compare` and `line` are the code of `r2_read2.py` (exact prefix or KEYS; surplus printed, not gated).

| Verdict | Rule | Next |
|---|---|---|
| NO VERDICT | NaN in any run, a boot not complete, a witness not on exactly once, a malformed line | named reason; retry rule as above |
| BASELINE_REPEATS | all 3 pairs: no KEYS, 0 output differences (R2e), 0 start-state differences (R1e) | register the lever comparison on this exe, both arms with identical pins, worded "under det seed pins" |
| BASELINE_DIFFERS | anything else | one EXPLORATORY read of the first divergence (labelled, decides nothing), then round 2 |

### 5b. What a BASELINE_DIFFERS tells (registered so a fail narrows the search; Overseer)

The reader prints, per pair, the share of entity-updates with different outputs, the first divergent time, entity
and fields, and at the first update that lists entities how many entities differ and how many of those in height
only. It then prints one class against r2's unpinned stock pair (38.27 % of entity-updates; at the first update 8 of
45 entities, 7 in height only). The class is informational; the verdict is the table above.

| Class | Rule (outputs, all three pairs) | Reading |
|---|---|---|
| ZERO | 0 % | the PASS |
| REDUCED | every pair below 19.1 % (half of r2's) | the two seed pins are part of the source; something else remains |
| UNCHANGED | every pair at or above 28.7 % (0.75 of r2's) | the two seed pins are not the main source |
| UNCLEAR | anything else, or a pair with KEYS | no statement; pairs in r2 themselves ranged 38 to 50 % |

Separately, for the ODE pin alone: if the height-only entities at the first update drop from 7 to 0 or 1 in every
pair, the solver shuffle was the source of that class; if they stay at 4 or more in any pair, it was not.
The thresholds are mine, set from one unpinned stock pair: **not measured as a spread, flagged.**

Rounds: at most 3. Round 2 may add the remaining seed-class pins, and may pin clock sources; a lever verdict under
clock pins must then say it does not cover real-clock effects, and I propose a separate test for that coupling.
After round 3 without a pass: a tolerance comparison, tolerance per field from the stock spread over at least 3
stock pairs, discrete fields by rate; registered before any lever run.

## 6. Predictions

| Item | Prediction |
|---|---|
| 3 boots complete, NaN 0 | 92 % |
| BASELINE_REPEATS | **12 %** (was 20 % before the correction in section 3: one pin fewer). The clock class is unpinned, and the mechanic's 0.1 m with 4 values in 4 runs looks like more than a seed |
| If it differs: share of entity-updates with different outputs, worst pair | 10 to 45 % (r2: 38 % stock pair, up to 50 % in other pairs); I expect the tiny height class to shrink most |
| If it differs: class | UNCHANGED 45 %, UNCLEAR 30 %, REDUCED 25 % |
| Height-only entities at the first update drop to 0 or 1 in every pair | 60 % |
| If it differs: first difference still at t 99 | 60 % |
| Verdict | REPEATS 12 %, DIFFERS 80 %, NO VERDICT 8 % |

## 7. Margins

| Bound | Value | Measured | Margin |
|---|---|---|---|
| Boot timeout | 2000 s | r2 stock boots 164 to 174 s | 11x |
| Log cap | 5 GB | r2: 61 MB per boot | 27x |
| Disk floor | 45 G | 57 G free | 1.27x, **flagged**: set by the Overseer; three boots write about 0.25 G |
| Equality checks | exact | no bound to flag |

## 8. Before the boots

1. CI green; `SimTickBase1.exe` in `run/bin`, hash reported; older exes unchanged.
2. `base_read.py selftest`, `s4d2_selftest.sh`, `s4d2_hold_selftest.sh` pass on the changed driver.
3. Security SAFE on driver, reader, this file and the exe. Overseer GO.
