# Registration: re-read of the four r2 boots (existing logs, no boot)

Written 2026-11-29 after the first reading, before the two stock runs' outputs were compared by anyone.
Allowed by the Overseer: the first reading's control failed before its data, so this is not re-scoring.

## 1. What stands

- `r2_reading.txt` (sha256 554f9317e958...), read once with `r2_read.py`: **NO VERDICT**. It stays on the record.
- Accepted from it: four complete boots, NaN 0 in all four arms.
- No result yet: whether the stock path repeats its own outputs. That is what this re-read is for.

## 2. Why the control failed, and what was seen before this was written

- The control (`s4r_off_a` vs `s4r_off_b`) stopped at KEYS: 11 updates after the common range, bound 10. The bound
  was set after seeing a surplus of 6 in one earlier pair, with no margin. The arms ended at 5446, 5435, 5444 and
  5442 updates. The boots end on a frame count, so a surplus is run length, not divergence.
- **Seen before this map was written** (printed by the first reading, reported, not scored):
  - lever vs lever (`s4r_on_a` vs `s4r_on_b`): outputs differ in 50.2 % of entity-updates, 31 entities;
  - lever vs stock (`s4r_on_a` vs `s4r_off_a`): 47.4 %, 27 entities; `s4r_on_b` vs `s4r_off_b`: 48.1 %.
  - Not seen: any comparison of the two stock runs' outputs or start states.
- So the map in section 3 was written knowing the lever does not repeat itself. Only the control is unknown.

## 3. What is read, and the decision map

The four logs as they are: `out/det_s4r_off_a`, `off_b`, `on_a`, `on_b` (`xray.log`; hashes in
`out/r2_xraylog_sha256_before_zstd.txt`, taken before the first reading).
`python3 -I s4d2/r2_read2.py root=out out=s4d2/r2_reread.txt`, once. Self-test 36 of 36.

`r2_read2.py` is `r2_read.py` with two changes (`read_arm` and the per-entity comparison are identical):

- **Surplus reported, not gated**, for every pair. The prefix must still be exact: the shorter arm's update times
  equal the first N of the longer arm's, and the entity ids are the same at every common update. Otherwise KEYS.
  Only the common range is compared.
- **The lever-vs-lever pair joins the decision.** "Differs" for a pair = KEYS, or any R2e output field differs in
  any entity-update. In this order:

| Case | Verdict | Meaning / next |
|---|---|---|
| NaN in any arm | NO VERDICT | the IK fix is not holding |
| stock ≠ stock (with lever = or ≠) | NO VERDICT | the stock game does not repeat on this save: the witness or the save needs work, as a plan before any boot |
| stock = stock, lever ≠ lever | RULE_ONE_BROKEN | the lever is not repeatable where stock is; that alone breaks Rule One. Lever vs stock is printed beside it |
| stock = stock, lever = lever | as first registered | lever vs stock differs: RULE_ONE_BROKEN; else NO_OUTPUT_DIFFERENCE_IN_WINDOW (impossible given section 2; listed) |

Start-state differences (R1e) are counted and printed for every pair and decide nothing, as before.
This reader is the reader for future runs of this check.

## 4. Predictions

| Item | Prediction |
|---|---|
| Control prefix exact (no KEYS) | 90 % |
| stock = stock in outputs | 55 %. Weak. For: the determinism series compare stock runs equal at checkpoints. Against: those compare at 3 checkpoints, not bit for bit at every update, and never these fields |
| Verdict | RULE_ONE_BROKEN 52 %, NO VERDICT 48 %, NO_OUTPUT_DIFFERENCE 0 % |

If RULE_ONE_BROKEN: every gated (lever) result is in question and the fix design starts from "why does the lever
not repeat" (first difference t 99, entity 19164, transform and height). If NO VERDICT: nothing about the lever is
shown; the 47 to 50 % figures are then run-to-run noise of this witness until proven otherwise.

## 5. Margins and limits

- No bound in this reading has a margin to flag: the surplus bound is gone; every check is exact equality.
- 1 save, about 180 s, K 3, the R2e fields only. Positions and transforms are compared bit for bit.
- The witness reads at the start of an update. Two runs per arm: "repeats" means these two runs agree, no more.
- A RULE_ONE_BROKEN here does not say the difference is visible in play; it says the lever's outputs are not a
  function of the save and inputs where stock's are.

## 6. Before the read

Self-test 36 of 36 (`out/r2_read2_selftest_stdout.txt`); `r2_read.py` unchanged (0fcc1f8c...); Security SAFE on
`r2_read2.py` and this file. After the read: logs compressed with zstd, hashes kept.
