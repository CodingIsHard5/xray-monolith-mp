# Reading: loadgen step 1c, the stalker update split into its steps (one boot pair)

Read once, 2026-12-02 05:33 EST, with `python3 -I tools/svstalker_read.py out/coop_st1 out/coop_st2` (rc 0), as
registered in `PREREG-svstalker-1c.md` (pin 4616f9ffa). Full stdout: `out/svstalker_1c_reading_stdout.txt`
(sha256 d45ceffa...).

## 0. Limits, first
- **n = 2 boots.** No spread. Slopes go from n0 (mean of n0a, n0b) to n8, 6 windows per boot.
- **base and think are an upper bound on Lua, not a measure of it.** Both laps also hold C++ work.
- The scheduler ran on its budget at n8 (as in 1b), so the n8 times understate demand.
- One save, port 5461, the scratch copy; clients join where the save puts them. Measure only.
- The memory lap disagrees between the boots (slope 1.47 against 0.44 ms/s per player); its share is not firm.

## 1. Run
- Set under one EXCLUSIVE claim: st1 04:57:33 to 05:15:16 rc 0, st2 05:15:16 to 05:32:55 rc 0. No GPU or NVML death;
  retry unused. Exe sha256 5a5fe699... as pinned.
- COMPLETE: every window has 23 or 24 COOP_SVPROF lines (need 20).
- **SUM held:** laps / st_total is 0.999 to 1.000 in all 12 windows; no st_ time on other threads. The CAI_Stalker
  class time (for information) matches st_total to within 0.02 ms/s.

## 2. Result (slope share of the stalker update; boot1 / boot2)
| Lap | Slope ms/s per player | Share of slope | Share at n8 |
|---|---|---|---|
| st_total | 9.28 / 7.62 | 100 | 100 |
| **vision** (`Exec_Visibility`) | 3.36 / 3.20 | **36.2 / 42.1 %** | 35.7 / 40.3 % |
| think (GOAP, Lua inside) | 2.52 / 2.26 | 27.1 / 29.6 % | 27.3 / 29.6 % |
| base (binder Lua inside) | 1.72 / 1.67 | 18.5 / 21.9 % | 19.8 / 22.9 % |
| memory | 1.47 / 0.44 | 15.8 / 5.7 % | 14.9 / 6.3 % |
| squad, pre, touch, inventory, phys | 0.21 / 0.05 | 2.2 / 0.6 % | 2.3 / 0.8 % |
| base + think | | 45.7 / 51.6 % | |

Stalker updates per second: 19.3 at n0, 110.5 / 112.6 at n8.
Information: vision slope x 0.75 = 2.52 / 2.40 ms/s per player, the upper bound of a 4-worker vision phase. Against
step 1's main-thread slope of about 19 ms/s per player, that is about 13 %.

## 3. Decision (rule as registered)
- V (vision under 15 % in both): **no**, 36 and 42 %.
- L (base + think over 60 % in both): **no**, 46 and 52 %.
- **NEITHER: the candidate-4 vision design goes ahead to the Overseer with the measured share.** No candidate-4 code
  until the Overseer rules on it.

## 4. Predictions scored
| Item | Predicted (80 % interval) | Measured (mean of boots) | Score |
|---|---|---|---|
| vision share | 20 % (8 to 40) | 39.2 % (boot2 42.1 is outside) | inside, at the edge; point too low by about 2x |
| memory share | 15 % (5 to 30) | 10.8 % | inside |
| base share | 25 % (10 to 45) | 20.2 % | inside |
| think share | 25 % (10 to 45) | 28.4 % | inside |
| base + think | 50 % (30 to 70) | 48.7 % | inside |
| squad, pre, touch, inventory, phys | 15 % (5 to 25) | 1.4 % | **wrong**, below the interval |
| st_total slope | 8.3 ms/s (5 to 12) | 8.45 | inside |
| Both complete and SUM holds | 85 % | yes | |
| Outcome | V 30, L 30, SPLIT 20, Neither 35 % | Neither | |

Wrong, said plainly: I put 15 % on the small steps; they are about 1 %. The weight I gave them belonged to vision,
which I underestimated by about half.
