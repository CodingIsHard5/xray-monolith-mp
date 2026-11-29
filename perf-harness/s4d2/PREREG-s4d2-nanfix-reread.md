# Registration: re-read of the three nanfix boots (existing logs, no boot)

Written 2026-11-29 after the first reading and before any entity line of the logs was opened.
Allowed by the Overseer: the first reading failed before its data (no entity was compared), so this is not re-scoring.

## 1. What stands

- `nanfix_reading.txt` (sha256 715582bf...), read once with `nanfix_read.py`: **FAIL R1KEYS**. It stays on the record.
- Accepted from it as results: NaN 0 in all three arms; fallback 42 of 18291 = 0.23 % (bound 0.5 %); ARMS pass.
- R1OUT, R1EDGE and R1AFTER have no result yet. That is what this re-read is for.

## 2. Why R1KEYS failed

`s4f_on` logged 5447 updates, `s4f_off` 5441, `s4f_bw` 5435. The reading says no update time exists only in
`s4f_off`. Looked at after the reading (first and last R1 time per arm only): first 66 ms in all arms; last 179784
(`s4f_on`), 179586 (`s4f_off`), 179388 (`s4f_bw`). The boots end on a frame count, not on a tick number, so the arms
end a few updates apart. My rule demanded identical time sets. That was a fault in my check.

## 3. What is read

The three logs as they are: `out/det_s4f_on`, `out/det_s4f_bw`, `out/det_s4f_off` (`xray.log`).
`python3 -I s4d2/nanfix_read2.py root=out out=s4d2/nanfix_reread.txt`, once. Self-test 45 of 45.

`nanfix_read2.py` is `nanfix_read.py` with one rule changed (its `read_arm` is identical, checked with diff):

- **Exact prefix.** The shorter arm's update times must equal the first N of the longer arm's, exactly. The surplus
  must lie only after the shorter arm's last time and be at most 10 updates. Otherwise FAIL R1KEYS.
- Only the common range is compared. Entity ids must be the same at every common update, as before.
- Unchanged: NAN, FALLBACK, ARMS; EDGE (≤ 2 %), AFTER (same entity, EDGE at most 2 s earlier, own bound ≤ 1 %, time to
  converge printed), OUT (any other difference: fails Rule One). `s4f_bw` against `s4f_off` is reported, not scored.

This reader, with the prefix rule, is the reader for future runs of this check.

## 4. Decision map

| Verdict | Meaning | Next |
|---|---|---|
| PASS | NPC bones, held items and IK shift equal stock at every common update outside the bounded view classes | fix accepted for a build, subject to Caden's look at the legs; the R1 check joins the gate set as it is |
| FAIL R1OUT | a difference outside the view classes | Rule One finding about gated mode: first OUT line (time, entity, part) and per-part counts to the Overseer; no build |
| FAIL R1EDGE / R1AFTER | the view-dependent class or its after-effect is not small | numbers to the Overseer; no build |
| FAIL R1KEYS | a time missing inside the common range, a surplus over 10, or entity ids differ | the lever changes when or which entities exist: Rule One finding |
| NO VERDICT | named reason | reported |

NAN, FALLBACK and ARMS are computed again from the same counters and must come out as in the first reading
(0 NaN, 42 of 18291, pass). If they do not, the reader is at fault: reported, no verdict claimed.

## 5. Observation row (not pass/fail)

| Item | Value | Note |
|---|---|---|
| Offsets in `s4f_on` | 4070 of 18291 render-only IK calls (22.3 %), all on one skeleton (`skel_offset 1`, `max_offset 4070`) | The witness does not print which skeleton. Candidate, NOT verified: the probe's walker `sim_default_duty_428175`, the one NPC the stimulus keeps in view and animating. To name it for certain the next build's witness prints the entity id at a skeleton's first offset. On the list for a look: whether its legs look right with the offset is Caden's call on a screen. |

## 6. Predictions (before the re-read)

| Item | Prediction |
|---|---|
| R1KEYS passes | 80 % (surplus 6 measured against the bound 10: margin 1.7x, **flagged**; a missing time inside the range or differing entity ids would fail it) |
| R1OUT passes | 45 %, unchanged from the first registration: my weakest prediction |
| R1EDGE passes | 65 % |
| R1AFTER passes | 60 % |
| Verdict | PASS 28 %, FAIL 67 %, NO VERDICT 5 % |

## 7. Limits

- Same as the first registration: one save, one stimulus, about 180 s, K = 3, state read at the start of an update.
- The last 6 updates of `s4f_on` are not compared.
- The surplus bound of 10 has a margin of 1.7x on these logs.
