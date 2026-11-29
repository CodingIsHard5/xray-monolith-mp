# Registration: build 1's K 2 / K 3 lever runs against stock, from existing files

Written 2026-11-29 before the reading. Ordered by the Overseer (ruling 3 on the Rule One sweep).

## Why
The sweep (`s4d2/RULE-ONE-SWEEP-2026-11-29.txt`) found that build 1's series compared a lever run against stock only
at one frame per tick (L4: `s4d_l1` vs `s4d_s1`). The IK NaN bug is live only with render-only frames (K 2 or 3).
No check compared those runs against stock.

## What is read
No boot. The run folders of build 1's series as they are: `out/det_s4d_l2a`, `l2b`, `l3`, `l2w`, each against
`out/det_s4d_s1`, checkpoints 1 to 3, with `tools/counters_diff.py` unchanged (sha256 5f2cf91d...): the rule L4 used.
C counts the exact items that differ: stream lines, and `upd` and `sq` ids that are offline in both runs.

`bash s4d1/reread-k23/k23_vs_stock.sh read <project root> s4d1/reread-k23/k23_reading.txt`, once.

## Limits (known before the reading)
- C covers offline A-Life only. It cannot see NPC bones, held weapons or any online NPC state. A result of zero
  does NOT clear the bug's effect on online NPCs; it only says the offline simulation did not drift in these runs.
- One stock run (`s4d_s1`) is the reference; build 1 showed s1, s2, s3 equal to each other in part A.
- The runs are about 180 s of game time.

## Decision map
| Verdict | Meaning | Next |
|---|---|---|
| ALL_ZERO | Offline A-Life of the K 2/3 runs equals stock at all three checkpoints | "Fixed tick equals stock in offline A-Life" now also holds at K 2/3 for these runs, bug live. The online gap stays open until the standing Rule One check exists. |
| NONZERO | At least one pair differs | Report which pair and checkpoint. The claim is void at K 2/3. Cause is then to be found; the IK NaN is one candidate, not assumed. |
| NO VERDICT | A folder or file is missing, or the tool is not the pinned one | Report the named reason. |

## Prediction
ALL_ZERO 85 %. Reason: L4 (K 1 vs stock), L5 (K 2 vs K 3), L3 (l2a vs l2b) and wallclock vs l2a all read C = 0 in
build 1's result, which makes these pairs equal unless the online/offline id sets differ between pairs.
NONZERO 13 %, NO VERDICT 2 %.

## Margins
Exact comparison, no bound to set. Self-test of the wrapper: 5 of 5 (all equal, one stream line changed gives
`[0 1 0]` for that pair only, a change in the last arm is seen, a missing folder and a missing file give NO VERDICT).
