# Registration: the stock spread set (six more stock boots of the round 3 exe; a measurement, no repeat verdict)

Written 2026-11-29 before any boot of it. Ordered by the Overseer (ruling on the round 3 reading). Cites
`PREREG-s4d2-base3.md` (section 8, Routes W and T). The baseline series is closed; this is not a round 4 and gives
no REPEATS / DIFFERS verdict. It is the shared first step of Routes W and T.

## 1. Limits, first

- NO lever boot. Nothing here speaks about the fixed tick or Rule One.
- **The Route W decision is already fixed by arithmetic, before any boot.** The registered rule is
  W = 0.8 x the earliest first output difference over all 36 pairs, and the three pairs already read
  (`base3_reading.txt`) part at t 2904, 3168 and 2904. So the earliest is at most 2904 and W is at most 2323 ms,
  below the 5 s floor: the decision line will read ROUTE W TOO THIN whatever the six new boots do. I state this now
  so that it is not presented later as a finding. What the six boots can still tell is in section 2.
- 1 save (`bench1`), the probe's stimulus, about 180 s, wine, headless, exe with det seed, clock and serial-vision
  pins. Every later lever statement on this exe carries "does not cover real-clock effects or worker-task timing".
- Pairs share boots: 36 pairs are 9 boots. The per-boot view is the honest sample size.

## 2. What the six boots are for

1. Route T's stock spread: 36 stock pairs in place of 3, for the per-field tolerances.
2. How common an early parting is: per boot, the earliest time it parts from any other, and which boots are still
   equal at 5, 15, 30 and 60 s (groups). In round 3 two of three boots matched a round 2 boot bitwise at t 2904
   and one did not. If most boots stay together and a few leave, that is a repeated branch (the Overseer's
   condition for looking at the barman event again); if every boot leaves at its own time, it is not.
3. The distribution the Overseer asked for: minimum, quartiles, pairs parting under 5 s and under 15 s.

## 3. What is run

- Exe `SimTickBase3.exe`, sha256 2b779119e3ec4415b21fcfef4eb54fa392823ceabe08cb9e4b25ca2fa504c0f3 (unchanged, `EXE6_SHA`).
- `s4d2_run.sh base` with `BASE_ROUND=3`, `BASE_BOOTS="d e f g h i"`: six boots `s4b3_d` ... `s4b3_i`, the round 3
  switches (the r2 stock switches, no `-det_synth_k`, no off switch), identical on all six. Driver change: the boot
  letters are a setting (only "a b c" or "d e f g h i" accepted), the state folder carries them, the end line names
  this reader.
- Headless on `:141`, SHARED claim, fail-closed box gates, wait out any EXCLUSIVE claim. Nothing on `:0`.
- Per-boot wall limit 560 s by the launch wrapper (TERM to the driver): a timeout stops the run, NO retry. One
  retry for the set only for a death before data that is not a timeout. Cap: logs 5 GB, free disk 45 G.

## 4. Reading

`python3 -I s4d2/spread_read.py root=out hashes=out/base3_xraylog_sha256_before_zstd.txt out=s4d2/spread_reading.txt`,
once. Self-test 13 of 13. It uses `base_read.py`'s own parsing and pair comparison (loaded from the file, sha256
checked against the reviewed 79d3652e). Boots a, b, c are read from their compressed logs; the unpacked bytes must
have the sha256 recorded before compression, else NO READING.

Printed: per pair the first output difference and the share differing; the distribution; the per-boot view; the
groups; W by the rule; the decision line.

| Outcome | Rule | Next |
|---|---|---|
| NO READING | a boot missing or not complete, NaN, a hash mismatch, a malformed line | named reason; retry rule of section 3 |
| ROUTE W TOO THIN | W below 5000 ms | skip Route W; register Route T on these 36 pairs |
| ROUTE W OPEN | W at least 5000 ms | register W (with the loose bound: 0 partings inside W in 9 boots bounds the per-boot rate at about 3 in 9), then T |

A pair whose update times or entity sets differ (KEYS) counts as parting at t 0.

## 5. Predictions

| Item | Prediction |
|---|---|
| 6 boots complete inside the wall limit, NaN 0 | 90 % |
| Decision line | ROUTE W TOO THIN: certain, by section 1 (given a reading) |
| Earliest first difference over 36 pairs | 2904 exactly: 55 %; earlier than 2904: 45 % |
| Pairs parting under 5 s | 20 to 36 of 36. I expect most: every pair that holds boot b (parted at 2904) or boot c/a (3168) is already under 5 s unless a new boot follows the same branch |
| Pairs parting under 15 s | 30 to 36 of 36 |
| Pairs never parting in 180 s | 0: 85 % |
| Groups at 5 s | at least one group of 2 or more boots: 60 %. Largest group 2 to 4 |
| Per boot: boots whose earliest parting is under 5 s | 7 to 9 of 9 |
| Share of entity-updates differing per pair, median | 20 to 27 % |

Weakest: the group sizes. Round 3's three boots split 2 + 1 at t 2904 and then 1 + 1 at t 3168, so I have no real
basis for how nine split.

## 6. Margins

| Bound | Value | Measured | Margin |
|---|---|---|---|
| Per-boot wall limit | 560 s | round 3 boots 178 to 184 s wall | 3.0x |
| Driver boot timeout | 2000 s | same | 11x |
| Log cap | 5 GB | 83 MB per boot, six boots 0.5 GB | 10x |
| Disk floor | 45 G | 54 G free | 1.2x, **flagged**: set by the Overseer; six boots write about 0.5 G before compression |
| W floor 5000 ms, factor 0.8 | set by the Overseer | W at most 2323 ms | none: the outcome is known (section 1) |

## 7. What follows

Route T is registered from this reading, before any lever boot: tolerances per field from the 36 stock pairs,
continuous fields by distance at fixed times, discrete fields by rate, the lever judged against the stock range.
Its known weakness stands (`PREREG-s4d2-base3.md` section 8): it can show a gross lever effect only.
If the groups show a repeated early branch, I bring that to the Overseer before spending anything on it.

## 8. Before the boots

1. `spread_read.py selftest`, `s4d2_selftest.sh`, `s4d2_hold_selftest.sh` pass on the changed driver;
   `s4d2_run.sh base --preflight-only` rc 0.
2. This file to the Overseer with the predictions. Security SAFE on driver, reader and this file (exe unchanged).
   Overseer GO.
