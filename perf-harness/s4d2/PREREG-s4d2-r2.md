# Registration: Rule One step 2. Do the simulation's outputs differ in gated mode? (four boots)

Written 2026-11-29 before any boot of it. Ordered by the Overseer after `nanfix_reread.txt` (FAIL R1OUT R1AFTER).

## 1. The question

`nanfix_reread.txt`: with 3 frames per tick, 78 % of entity-updates START with bones, held item or IK shift that
differ from the stock path. `R1-FIELD-TABLE-2026-11-29.md` (code reading): a tick does read those bones before
recalculating them (NPC eye position, fire point, hit shapes), and the simulation sees a lagged camera.

Not known: whether any of that changes what the simulation PRODUCES. This test decides it.

- If the start state differs but the outputs match stock at every update: no output difference in this window
  (1 save, 180 s, K 3, these fields). An observation, not a clearance.
- If the outputs differ: Rule One is broken in gated mode, and every gated result is in question.

## 2. What is measured

New witness line `R2e` (wt-simtick `Level.cpp`, test-only, on with `-det_mode -det_r1`), one per living entity per
simulation update, printed with the `R1e` line of the same update:

| Field | Meaning |
|---|---|
| hx | checksum of the entity's `XFORM()` (position and orientation) |
| px py pz | position, raw float bits |
| hp | health, raw float bits (covers hits taken) |
| lv gv | level vertex and game vertex (where the AI thinks it stands) |
| en | id of the enemy the entity has selected (65535: none) |
| ni hi | number of inventory items and a checksum of their ids |
| sl am | active slot; rounds in the active weapon (covers shots fired; -1: no weapon) |

None of these is written by drawing code (the interpolation does not write `XFORM`; field table, row 2). The set of
living entities per update is an output too: a death or a spawn in one arm only shows as differing entity ids.
Comparison is exact, field by field.

## 3. What is run

- Exe: `SimTickNanWit3.exe` from CI, branch `perf/tick-4d-nanwit` (the nanfix exe's code plus the `R2e` line).
  **Diagnostic only.** sha256 into `EXE5_SHA` of the driver before Security sees it.
- Driver: `s4d2_run.sh r2`, four boots, save `bench1`, the probe's stimulus, all with `-det_nan_wit -det_r1`:
  - `s4r_off_a`, `s4r_off_b`: no `-det_synth_k` (every frame a tick, the stock path), twice. **The control.**
  - `s4r_on_a`, `s4r_on_b`: `-det_synth_k 3` (the IK fix active), twice.
- Box: headless on `:141`, SHARED claim, every gate of the probe. Nothing on `:0`. One retry for the set, only if a
  boot dies before its data.

The control was missing from the nanfix check: I compared lever against stock without first showing that stock
repeats itself at this level of detail. Build 1 showed that only for the offline counters. If stock does not repeat
its own start state, part of the 78 % may be run-to-run noise. This run reports that too.

## 4. Reading and decision map

`python3 -I s4d2/r2_read.py root=out out=s4d2/r2_reading.txt`, once. Self-test 29 of 29.
Two arms are compared over their common range (exact prefix, surplus at most 10 updates, same entity ids at every
common update; otherwise KEYS).

| Result | Rule | Meaning and next |
|---|---|---|
| NO VERDICT (control) | `s4r_off_a` vs `s4r_off_b`: KEYS or any output difference | The stock path does not repeat its own outputs in this harness. Nothing can be said about the lever from this witness. Report with the first difference; find the source of the noise before anything else. |
| NO VERDICT (NaN) | NaN in any arm | The IK fix is not holding. Report. |
| RULE_ONE_BROKEN | control clean; `s4r_on_a` vs `s4r_off_a`: KEYS or at least one output difference | Gated mode changes what the simulation produces. To the Overseer with the first difference (time, entity, fields) and the per-field counts. Every gated result is in question; no build; the fix design starts from restoring tick state at tick start. |
| NO_OUTPUT_DIFFERENCE_IN_WINDOW | control clean; outputs equal at every common update | A null result, so it holds only for this window: 1 save, about 180 s, K 3, the `R2e` fields. It does NOT clear other saves, longer play, combat-heavy scenes, other K, or outputs not listed. The start-state differences are recorded as an observation with their count. |

RULE_ONE_BROKEN needs no such limit: one output difference with a clean control is enough.

Reported, not scored: `s4r_on_a` vs `s4r_on_b` (lever against lever: a lever run that cannot reproduce its own
outputs is made visible, with its first difference), `s4r_on_b` vs `s4r_off_b`, and the
start-state difference count of every pair, the control's included.

## 5. Predictions (before the boots)

| Item | Prediction |
|---|---|
| Control: outputs repeat | 75 %. The harness is deterministic for offline counters; online NPC state at this detail has never been compared between two stock runs. |
| Control: start state (bones) repeats exactly | 60 % |
| Scored pair, given a clean control | RULE_ONE_BROKEN 80 %, NO_OUTPUT_DIFFERENCE_IN_WINDOW 20 %. The code reading found real readers (eye position into shot origin and vision; IK gate on a lagged camera). |
| First output field to differ, if broken | position or orientation (`hx`) of an NPC in or near combat; before t 30 s: 60 % |
| Lever repeats itself (`on_a` vs `on_b` outputs equal) | 70 % |
| Overall | RULE_ONE_BROKEN 58 %, NO_OUTPUT_DIFFERENCE_IN_WINDOW 14 %, NO VERDICT 28 % |

A NO VERDICT from the control is not a predictable design fault here: it is the control doing its job, and it is the
answer to a question nobody has asked yet (does stock repeat itself online). I rate it at 25 %.

## 6. Margins

| Bound | Value | Measured or reasoned | Margin |
|---|---|---|---|
| Boot timeout | 2000 s | nanfix boots: 173 to 342 s wall | 5.8x on the slowest; the R2e lines add about as many log lines again: **not measured, flagged** |
| Surplus tail | 10 updates | 6 measured twice in nanfix | 1.7x, **flagged** |
| Log size | about 2x nanfix (24 MB per log there) | reasoned | far below the Overseer's 5 GB cap; disk 58 G free against the 45 G floor |

## 7. Limits

- One save, one stimulus, about 180 s, K = 3. A clean result here does not clear other saves, longer runs or combat
  the stimulus does not produce.
- The outputs are a chosen set. A difference in something not listed (script state, sounds, particles, relations,
  memory other than the selected enemy) is not seen. Hits are covered through health and ammunition, not as events.
- Read at the start of an update, which for these fields is the state the previous update and the frames after it
  left. A change made and undone within one update is not seen.
- Offline A-Life is not in this witness; it has its own counters (equal to stock at K 2/3 in build 1's re-read).
- If RULE_ONE_BROKEN: the first difference names where it shows first, not its cause.

## 8. Before the boots

1. CI green; exe copied to `run/bin/SimTickNanWit3.exe`; hash in `EXE5_SHA`; older exes' hashes unchanged.
2. `r2_read.py selftest`, `s4d2_hold_selftest.sh` and the box self-test pass on the changed driver;
   `s4d2_run.sh r2 --preflight-only` passes.
3. Security SAFE on the changed driver and the reader. Overseer GO.
