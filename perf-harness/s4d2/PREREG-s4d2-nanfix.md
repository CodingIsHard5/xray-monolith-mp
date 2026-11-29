# Registration: check of the leg-IK fix, and the first standing Rule One check (three boots)

Written 2026-11-29 before any boot of it. Ordered by the Overseer (rulings on the Rule One sweep and on the fix).
Amended 2026-11-29 about 05:05, still before any boot: class AFTER narrowed by the Overseer's ruling (section 4),
its own check R1AFTER added (section 5).

## 1. What is being checked

- The bug: on a render-only frame the fixed tick hands the stock leg IK a time step of 0. The IK divides by it and
  keeps NaN in its state. An NPC's root bone, all its bones and the weapon it holds become NaN
  (`nanwit_reading.txt`, TICK_ONLY; unit test `nanfix/ik_shift_unit.sh`).
- The fix (wt-simtick `perf/tick-4d`, `sim_ik_guard.h`, `IKLimbsController.cpp`): a render-only frame never reaches
  the IK and writes none of its state. The bones get instead:
  - RESTORE: the tick's IK result, bitwise, when the pose handed in is bitwise the pose the tick's IK was handed;
  - OFFSET: when the pose differs, what the tick's IK did to each bone is applied to the pose handed in;
  - SKIP (the fallback): when no IK result of this tick is held for the skeleton, the animation pose stays.
- The standing Rule One check (new, in every future build's gate set): a run with render-only frames against a run
  without, comparing every living entity's bones, the item in its hands and its IK body shift at every simulation
  update. Witness `R1` (`Level.cpp`, `-det_mode -det_r1`), reads only.

## 2. What is run

- Exe: `SimTickNanWit2.exe`, built by CI from `perf/tick-4d-nanwit` (the fix and the R1 witness from `perf/tick-4d`,
  plus the NaN witness and the IK counters). **Diagnostic only**; no play or series build. Its sha256 goes into
  `EXE4_SHA` of the driver before Security sees it.
- Driver: `s4d2_run.sh nanfix`, three boots, save `bench1`, the probe's stimulus and switches:
  - `s4f_on`: 3 frames per tick, mask 23, `-det_nan_wit -det_r1`.
  - `s4f_bw`: the same plus `-det_ik_bitwise` (the first design, kept as a comparison arm: no OFFSET).
  - `s4f_off`: `s4f_on` without `-det_synth_k 3`: every frame a tick, the stock path.
- Box: headless on `:141`, SHARED claim (correctness boots, nothing timed), every gate of the probe. Nothing on `:0`.
- One retry for the set, only if a boot dies before its data (the driver's rule).

## 3. Reading

`python3 -I s4d2/nanfix_read.py root=out out=s4d2/nanfix_reading.txt`, once. No second reading after a reader fix.
Reader self-test: 37 of 37.

## 4. Classes of a difference between `s4f_on` and `s4f_off`

Stock leg IK depends on the view: it runs for a skeleton only when its bones are calculated, which the camera
decides. On a tick frame the lever draws the view one tick behind. So at the edge of view the IK can run in one arm
and not in the other. That is a property of gated mode that existed before this fix. It is counted, not excused:

| Class | Rule | Treatment |
|---|---|---|
| same | hb, hw, hs all equal | |
| EDGE | they differ and the `ik` flag (leg IK ran since the previous update) differs between the arms | counted, bounded |
| AFTER | they differ, the flags agree, and this SAME entity had an EDGE update at most 2 s of simulated time earlier (IK state keeps history) | counted separately, own bound |
| OUT | any other difference | **fails Rule One** |

AFTER was my addition; the Overseer accepted it only in this narrow form, because a wider one can swallow real
divergence. A difference must be gone (exact match) within 2 s of the entity's last EDGE: a difference later than
that is OUT. For every entity with AFTER updates the reader prints its time to converge (from its last EDGE to the
first matching update after a difference; "open" when the run ends first). Only an EDGE update (one that differs)
starts the 2 s; a flag difference with equal values does not. An entity with no leg-IK object (`ik -1`) can never be
EDGE or AFTER.

## 5. Checks and decision map

| Check | Rule | If it fails |
|---|---|---|
| NAN | no NaN event, `bad_tick` = `bad_notick` = `ik_dt0` = 0, `nan` = 0 on every R1 line, in all three arms | the fix does not work or another NaN source exists: report the arm; no build |
| FALLBACK | `s4f_on`: skips / render-only IK calls ≤ 0.5 % | the design fails: legs would alternate IK and no IK; next design before any build |
| ARMS | `s4f_bw` did 0 offsets; `s4f_on` did 0 skips for a different pose | a switch did not take: the run says nothing |
| R1KEYS | `s4f_on` and `s4f_off`: same update times, same entity ids at each | the lever changes when or which entities exist: fails Rule One |
| R1OUT | 0 OUT entity-updates | fails Rule One: report first OUT (time, entity, part) |
| R1EDGE | EDGE ≤ 2 % of entity-updates | the view-dependent class is not small: to the Overseer with numbers; no build |
| R1AFTER | AFTER ≤ 1 % of entity-updates | the after-effect of the view class is not small: to the Overseer with numbers; no build |

PASS = all seven. `s4f_bw` against `s4f_off` is reported, not scored. NO VERDICT (named) when a boot is not complete,
a witness is not on exactly once, a line is malformed, or there is nothing to compare.

A PASS shows: no NaN, the fallback is rare, and NPC state at each update equals stock outside the bounded view class.
It does not show that legs look right on a screen: that is Caden's call (one line on the test sheet).

## 6. Predictions (before the boots)

| Item | Prediction |
|---|---|
| NAN passes | 90 % |
| FALLBACK passes | 75 %. Skips happen when a skeleton is first calculated on a render-only frame (came into view between ticks). I expect 0.05 to 0.3 %. |
| Offset share in `s4f_on` | 3 to 7 % of render-only IK calls (the probe's witness measured 4.9 to 5.3 % of render-only recalculations with a different pose, bug live) |
| `s4f_bw` skips | 3 to 7 % (the first design would have missed the bound) |
| R1KEYS passes | 85 % (the nanwit pair had 16144 frames with the lever and about 5380 without: one tick per three frames) |
| R1OUT passes | **45 %. My weakest prediction.** With the lever, the bones an update starts with were last calculated on a render-only frame; without it, on the previous tick frame. Where that pose differs and the entity is not at the view edge, the difference is OUT. I do not know how often that reaches bone matrices. |
| R1EDGE passes | 65 %; expected EDGE 0.05 to 0.5 % of entity-updates |
| R1AFTER passes | 60 %; expected AFTER 0.05 to 0.5 %. The body shift is smoothed over a fraction of a second, so I expect it to converge inside 2 s; if it does not, those updates count as OUT |
| Verdict | PASS 30 %, FAIL 62 %, NO VERDICT 8 % |

If R1OUT fails, that is a finding about gated mode as a whole (what the simulation reads at the start of an update),
not only about this fix. It goes to the Overseer with the first OUT line and the per-part counts.

## 7. Margins

| Bound | Value | Measured or reasoned | Margin |
|---|---|---|---|
| Boot timeout | 2000 s | probe 321 s; the nanwit boots ran in about 5 min each | about 6x. The R1 lines add log volume: **not measured, flagged.** |
| FALLBACK ≤ 0.5 % | set by the Overseer | expected 0.05 to 0.3 % | 1.7x to 10x on the expected range. **Reasoned, not measured: flagged.** |
| R1EDGE ≤ 2 % | mine | expected 0.05 to 0.5 % | 4x to 40x. **Reasoned, not measured: flagged.** |
| R1AFTER ≤ 1 % | set by the Overseer | expected 0.05 to 0.5 % | 2x to 20x. **Reasoned, not measured: flagged.** |
| AFTER window 2 s | set by the Overseer | body-shift smoothing, a fraction of a second | **not measured, flagged** |
| Witness lines | `NANWIT alive` and `NANWIT ik` every 512 placements | the nanwit boots had at least 147456 placements | 288x |
| Log size | one R1e line per entity per update | about 5380 updates times the living entities online (not measured; tens) | **not measured, flagged**: if the log is cut short the third checkpoint line is missing and the reader says NO VERDICT |

## 8. Known limits

- One save, one stimulus, about 180 s, K = 3 only.
- The R1 witness reads at the start of an update. State changed and changed back within one update is not seen.
- The `ik` flag says the IK ran since the previous update's line; it cannot say why it ran in one arm only.
- A skip that follows a tick on which the stock IK itself gave up (`SkipAnimation`) counts against FALLBACK although
  it matches what the tick did. This can only make FALLBACK fail, not pass, wrongly.
- IK counters are plain counters that worker threads may raise: they can under-count slightly.
- The offset is applied per bone in model space; whether it looks right is not measured here.

## 9. Before the boots

1. CI green on both branches; `SimTick20.exe` (perf/tick-4d) and `SimTickNanWit2.exe` copied to `run/bin`; hashes
   reported; `SimTick19.exe`, `SimTick18.exe`, `SimTickNanWit1.exe` unchanged.
2. `nanfix_read.py selftest`, `ik_shift_unit.sh` (rc 0 on the fix), `s4d2_selftest.sh`, `s4d2_hold_selftest.sh` pass on
   the changed driver.
3. Security SAFE on the changed driver and the reader. Overseer GO.
