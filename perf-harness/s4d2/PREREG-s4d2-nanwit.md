# Registration: NaN diagnosis for build 2 (two boots)

Written 2026-11-29 before any boot of it. Ordered by the Overseer after the build 2 probe stopped.

## 1. What happened

- The build 2 probe (`out/det_s4p_probe`, 2026-11-29 02:28-02:34) was read once: `PROBE STOP input`, a NaN in the
  witness file. Reading: `s4d2/probe_readings.txt`, sha256 7f7ed743...
- 1625 of 16144 witness lines carry NaN. The first is line 12566 (frame 12654, tick 4189, an in-between frame).
- The held weapon's own `XFORM()` is all NaN there. The item hash `a91b1003d308f368` is the hash of 12 NaN floats
  plus 0,0,0,1 (computed offline). It is on 1584 of the NaN lines. The other 41 NaN lines carry other item hashes
  (for example `caa0950b8e0058ed`, `5604a3e6508a0a3d`, `fa97d704bac30039`): those are not explained yet.
- The weapon is placed by stock `CWeapon::UpdateXForm` from the NPC's `XFORM()` and two hand bones. So one of those
  inputs was NaN. The log holds no matrices, so it cannot say which.

## 2. The question

1. Does the NaN also appear with the tick off (the stock path)?
2. Which input is NaN first: the NPC's `XFORM()`, the right-hand bone, the left-hand bone?

A leading guess, to be tested and not assumed: on a render-only frame the engine sets `Device.fTimeDelta = 0`
(`device.cpp`, the `n == 0` branch). The stock leg IK divides by `Device.fTimeDelta` (`IKLimb.cpp`, two places) and
only skips that when the game is paused. A bone calculation on such a frame would then produce NaN.

## 3. What is run

- Exe: `SimTickNanWit1.exe`, built by CI from branch `perf/tick-4d-nanwit` (commit 867b9a801 = build 2's commit
  555771502 plus the witness). **Diagnostic only.** It is not on `perf/tick-4d`, and no play or series build has it:
  build 2's exe stays `SimTick19.exe` aa54104a..., build 1's `SimTick18.exe` 40d2d37d... (both hashes are checked
  again before the boots and reported).
- The witness (`src/xrGame/Weapon.cpp`, `sim_nanwit`) reads only. It needs `-det_mode -det_nan_wit`. At every weapon
  placement it tests the NPC `XFORM()`, both hand bones and the result for NaN or infinity, by bits. It logs the first
  8 bad placements and every 256th after, with the matrices, the first bad bone, the blends, the time step and
  whether the frame is a tick or render-only. `IKLimb.cpp` counts IK steps taken with a zero time step.
- Driver: `s4d2_run.sh nanwit`, two boots, same save (`bench1`), same stimulus, same switches:
  - `s4n_on`: the probe's switches plus `-det_nan_wit` (3 frames per tick, mask 23).
  - `s4n_off`: the same without `-det_synth_k 3`. Every frame is then a tick: the stock path.
- Box: headless on `:141`, SHARED claim (a correctness boot, nothing timed), every gate of the probe. Nothing on `:0`.
- One retry for the pair, only if a boot dies before its data (the driver's own rule). Registered here first.

## 4. Reading

`python3 -I s4d2/nanwit_read.py root=out out=s4d2/nanwit_reading.txt`, once. No second reading after a reader fix.

An arm is complete when its log has exactly one `NANWIT on`, at least one `NANWIT alive` line and the third
checkpoint. An arm has NaN when it has at least one `NANWIT event` line. Counts are lower bounds.

## 5. Decision map

| Verdict | Meaning | Next |
|---|---|---|
| BOTH | NaN with the tick on and off | Stock or engine fault, not build 2's. Build 1 is cleared of it too. Report; the series needs a NaN-tolerant rule or a stimulus that avoids it, as a new registration. |
| TICK_ONLY | NaN only with the tick on | Ours. A Rule One question for builds 1 and 2: goes to the Overseer before any fix. The first-input lines say where to fix. |
| NEITHER | No NaN in either arm | The probe's NaN did not reproduce. No fix claim. Report as inconclusive. |
| STOCK_ONLY | NaN only with the tick off | Not expected. Report as found; no claim about build 2. |
| NO VERDICT | An arm is not complete | Report the named reason. No verdict is made by hand. |

The first-input line is reported with every verdict that has one: which of NPC `XFORM()`, right hand, left hand was
bad at the first event, the first bad bone, tick or render-only frame, the time step.

## 6. Predictions (made before the boots)

| Item | Prediction |
|---|---|
| Verdict | TICK_ONLY 65 %, BOTH 20 %, NEITHER 8 %, NO VERDICT 6 %, STOCK_ONLY 1 % |
| `s4n_on` reproduces (has events) | 90 % (the run is deterministic and the switches match the probe's, but the witness adds log lines) |
| First event of `s4n_on` | render-only frame (notick 1) 80 %; time step 0 there 80 % |
| First bad input of `s4n_on` | both hand bones bad, NPC `XFORM()` good: 75 % |
| First bad bone | the root bone, with all bones bad: 55 % |
| `ik_dt0` | above 0 in `s4n_on` 85 %; exactly 0 in `s4n_off` 95 % |
| Frame of the first event in `s4n_on` | 12654 (the probe's) within 3 frames: 60 % |

## 7. Margins

| Bound | Value | Measured or reasoned | Margin |
|---|---|---|---|
| Boot timeout | 2000 s (the probe's) | the probe took 321 s | 6.2x |
| `NANWIT alive` at least once | every 512 placements | `s4n_off` has about 5380 frames, at least one placement per frame while the walker is drawn (the probe logged its placement on 16143 of 16144 frames) | about 10x. **Reasoned, not measured for the off arm: flagged.** |
| Event lines | first 8 always printed | one is enough | exact |

Known limits:
- The witness sees weapon placements only. A NaN that never reaches a held weapon is not seen.
- Its counts after the last printed line are not known.
- The IK counter is a plain counter that worker threads may also raise: it can under-count. Above 0 is what is read.
- A TICK_ONLY verdict shows the tick path makes the NaN. It does not by itself prove the IK guess.

## 8. Before the boots

1. CI build green; exe copied to `run/bin/SimTickNanWit1.exe`; its sha256 in `EXE3_SHA`.
2. `SimTick19.exe` and `SimTick18.exe` hashes unchanged.
3. `s4d2_selftest.sh` and `s4d2_hold_selftest.sh` pass on the changed driver; `nanwit_read.py selftest` passes.
4. `s4d2_run.sh nanwit --preflight-only` passes when the box is clear.
5. Security SAFE on the changed driver and the reader. Overseer GO.
