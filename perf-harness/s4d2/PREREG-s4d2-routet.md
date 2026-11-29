# Registration: Route T, the lever against the stock spread (three lever boots, three fresh stock boots)

Written 2026-11-29 before any lever boot on this exe. Ordered by the Overseer (ruling on the spread reading).
Cites `PREREG-s4d2-base3.md` section 8, `PREREG-s4d2-spread.md` and `spread_reading.txt` (a6657f2e, fd24f5441).

## 1. Limits, first

- **Stock parts from stock completely by t 3333 ms in every one of the 36 pairs**, and then differs on 22.5 to
  26.5 % of entity-updates. So over the long run Route T can only show a GROSS lever effect: one that pushes a lever
  boot outside what nine stock boots do among themselves. A lever effect smaller than the stock spread is not
  excluded by a pass, and a pass is never worded "the same".
- The only exact part is rule P (section 4): **exact for the first 2871 ms, branch-consistent to 3135 ms**. It covers
  the time before any NPC in this save does anything but stand or start one move.
- Stock is a mixture of branches (section 2). A stock branch that none of the nine reference boots took would look
  like a lever effect. Nine boots cannot rule that out; the three fresh stock boots are the guard.
- Every statement carries **"under det seed, clock and serial-vision pins; does not cover real-clock effects or
  worker-task timing"**. The lever changes frame timing; those pins hide exactly the paths where that could matter.
  The coupling test (`PREREG-s4d2-base3.md` section 9) is the cover and comes after this.
- 1 save (`bench1`), the probe's stimulus, about 180 s, wine, headless, K 3 only. Three lever boots.
- The margin (section 4) is measured on stock alone (section 2): the rule fires on 2 of 84 choices of three stock
  boots, 2.4 %. That rate comes from nine boots, with six as the reference; the real run has nine.
- This is a DIAGNOSTIC exe. No fix design, no "fixed" build and no play-pack change follows from this without the
  Overseer's ruling.

## 2. What the stock spread showed, and what I measured from it (exploratory, decides nothing)

From the nine logs on disk, no boot (`out/spread_exploratory_stdout.txt`, `_margin_stdout.txt`, `_loo_stdout.txt`):

- Up to t 2871 all nine boots are bitwise equal on every output. At t 2904 they fall into two sets (5 and 4) on one
  NPC's position; inside each set every boot is equal to its set mates up to t 3135.
- Per field, share of entity-updates differing, over 36 pairs (min / median / max): position 19.4 / 21.0 / 22.2 %,
  level vertex 10.4 / 14.0 / 16.7, game vertex 1.0 / 3.4 / 5.8, enemy 0.002 / 2.0 / 4.0, item count 1.0 / 2.2 / 3.3,
  item hash 1.9 / 3.4 / 4.2, health 0 in every pair, slot and ammo 0 except one boot (0.095 %).
- Position distance: zero for half of all entity-updates in every pair (most entities stand still); 90th percentile
  0.26 to 1.58 m; 1 to 8 entities more than 1 m apart from 60 s on.
- A rule "every pair inside the stock range" does not hold for stock itself: with three boots held out, some held-out
  pair leaves the range of the rest in 35 of 84 splits even with the range doubled on each side.
- My first draft gated each boot's MEDIAN over its pairs, range widened by its own width, all three lever boots
  outside on one measure and side. The Overseer asked for its null rate: every 3 of the 9 boots as fake lever boots
  against the other 6. It fired in **23 of 84 (27.4 %)**. My "about 2 %" was wrong: I had treated boots as
  independent. The cause is visible in the pair tables (`out/spread_exploratory_null_stdout.txt`): the nine boots
  form branches. Boots a, c, h differ from the other six on enemy (3.3 to 4.0 % of entity-updates against 0.0 to
  0.4 % inside a branch), game vertex and distance. A median against the reference depends on which branch has
  the majority.
- The rule now registered judges a boot by its NEAREST reference boot (the minimum over its pairs), upper bound
  only. Null rate on the same 84 splits (`out/spread_exploratory_null2_stdout.txt`):

  | Widening (range widths above the stock maximum) | 0 | 0.25 | 0.5 | 1.0 | 2.0 |
  |---|---|---|---|---|---|
  | GROSS EFFECT fires, of 84 | 11 (13.1 %) | 6 (7.1 %) | 3 (3.6 %) | **2 (2.4 %)** | 1 (1.2 %) |

  At 1.0 the two are {a, c, h}, the whole three-boot branch taken out of the reference (the limit named in
  section 1), and {a, b, g}. A single stock boot is outside on at least one measure in 31 of 252 cases (12 %), on
  four or more in 2 of 252. Three held-out boots together are outside on no measure in 64 of 84 splits, on one or
  two in 19, on four or more in 1 (1.2 %): that is how often the control would void rule T on stock alone.

## 3. What is run

- Exe `SimTickBase3.exe`, sha256 2b779119e3ec4415b21fcfef4eb54fa392823ceabe08cb9e4b25ca2fa504c0f3 (unchanged).
- Six boots, alternating: `s4t_s_a`, `s4t_k_a`, `s4t_s_b`, `s4t_k_b`, `s4t_s_c`, `s4t_k_c`.
  `s4t_s_*` = the stock switches of the spread set, identical. `s4t_k_*` = the same plus `-det_synth_k 3` (the lever),
  nothing else changed; the driver refuses otherwise.
- Reference: the nine stock boots `s4b3_a` ... `s4b3_i`, read from their compressed logs with the hash check.
- Headless on `:141`, SHARED claim, fail-closed box gates, wait out any EXCLUSIVE claim. Nothing on `:0`.
- Per-boot wall limit 560 s by the launch wrapper: a timeout stops the run, NO retry. One retry for the set only for
  a death before data that is not a timeout. Cap: logs 5 GB, free disk 45 G. A title, Roblox or an EXCLUSIVE claim
  appearing stops the run (an ordered stop, not a shot).

## 4. Reading

`python3 -I s4d2/routet_read.py root=out hashes=out/base3_xraylog_sha256_before_zstd.txt,out/spread_xraylog_sha256_before_zstd.txt out=s4d2/routet_reading.txt`, once. It uses `base_read.py`'s parsing
(sha256 checked). All thresholds are computed by the reader from the nine reference logs by the rules below; none
is typed in by hand. A pair is compared over its common updates; a pair whose update times or entity sets differ
inside the common range (KEYS) is named.

Each of the six new boots B is treated the same way: it is paired with each of the nine reference boots.

**Rule P: exact for the first 2871 ms, branch-consistent to 3135 ms.** B passes P when (1) every output of every
entity equals all nine reference boots at every update up to t 2871, and (2) B equals at least one reference boot on
every output up to t 3135. Every reference boot passes P against the other eight (the reader checks and prints it).

**Rule T, the nearest stock boot.** Per pair, twelve measures: share of entity-updates with any output differing;
share differing in position, level vertex, game vertex, enemy, item count, item hash; 90th percentile and mean of
position distance over all entity-updates; number of entities more than 1 m apart at the last update at or before
60, 120 and 175 s. For each measure, B's value is the MINIMUM over its nine pairs (its nearest reference boot). The
stock range is the minimum and maximum, over the nine reference boots, of each one's minimum over the other eight.
The bound is that maximum plus 1.0 x the range's width. B is OUTSIDE on a measure when its value is above the bound.

**Control (Overseer).** A measure on which any fresh stock boot is OUTSIDE gives no verdict in this run. If the
fresh stock boots are OUTSIDE on four or more of the twelve measures together, rule T is void as a whole (the stock
range did not hold on the day). If any fresh stock boot fails P, rule P is void.

Printed for information only: transform hash, health, slot, ammo, 99th-percentile distance, first output difference
per pair, and each single boot's OUTSIDE measures.

| Verdict | Rule | Next |
|---|---|---|
| NO VERDICT | a boot missing or not complete, NaN, a hash mismatch, a malformed line, a pair with different update times or entity sets (KEYS); or no verdict below holds and either rule T is void or all three lever boots are OUTSIDE only on voided measures | named reason; retry rule of section 3 for a death before data. A void rule T is a result of the day, not a retry case: to the Overseer |
| LEVER DIFFERS IN THE PREFIX | all three lever boots fail P, all three fresh stock boots and all nine reference boots pass P | a Rule One finding under the pins: the lever changes an NPC output inside 3.1 s. I name the first entity and field (exploratory) and bring it to the Overseer |
| GROSS LEVER EFFECT | rule T not void, and on at least one measure that is not voided all three lever boots are OUTSIDE | a Rule One finding under the pins, named measure. To the Overseer |
| NO GROSS EFFECT SEEN | none of the above | worded as in section 1, with the state of P (exact, mixed or void); then the coupling test gets its registration |

LEVER DIFFERS IN THE PREFIX and GROSS LEVER EFFECT can both hold; both are printed. LEVER DIFFERS IN THE PREFIX
stands even when rule T is void: P has its own control. If one or two lever boots fail P and the stock boots pass:
PREFIX MIXED, no verdict from P, to the Overseer as its own question. The driver, not the reader, refuses boots
whose lever switches are not the stock switches plus `-det_synth_k 3`.

## 5. Predictions

| Item | Prediction |
|---|---|
| 6 boots complete inside the wall limit, NaN 0, keys shared with the reference | 85 % |
| All three fresh stock boots pass P | 85 %. A third branch at t 2904 or earlier is possible; nine boots showed two |
| Fresh stock boots: at least one OUTSIDE on at least one measure (that measure voided) | 22 % (20 of 84 on stock with six reference boots; nine should be kinder) |
| Rule T void as a whole | 2 % |
| All three lever boots fail P | 50 %. On the unpinned exe the lever arm parted from stock at t 99, but so did stock from stock, so that told nothing |
| GROSS LEVER EFFECT | 40 %. Most likely measure: share with any output differing (unpinned exe: 47 to 48 % lever against stock, 38 % stock against stock, one pair each) |
| Verdict | DIFFERS IN THE PREFIX and/or GROSS EFFECT 60 %, NO GROSS EFFECT SEEN 28 %, NO VERDICT 12 % |

Weakest: the lever rows. I have no lever boot on a pinned exe.

## 6. Margins

| Bound | Value | Measured | Margin |
|---|---|---|---|
| Per-boot wall limit | 560 s | spread boots 179 to 189 s wall; the lever's wall time on this exe is **not measured, flagged** | 3.0x for stock |
| Driver boot timeout | 2000 s | same | 11x |
| Log cap | 5 GB | 83 MB per boot | 10x |
| Disk floor | 45 G | 54 G free | 1.2x, **flagged**: set by the Overseer |
| Rule T false GROSS EFFECT on stock | at most 5 % (Overseer) | 2 of 84 = 2.4 % at widening 1.0 | 2.1x. Measured on nine boots with six as reference |
| Rule T void threshold | 4 of 12 measures; void rate on stock at most 10 % (Overseer) | three held-out stock boots together outside on 4 or more: 1 of 84 = 1.2 % (the split {a, c, h}); at 2 or more it would be 6 of 84 = 7.1 % | 8x under the 10 % ceiling. `out/spread_exploratory_null_void_stdout.txt` |
| Rule P times 2871 and 3135 | exact | nine of nine reference boots pass | no margin: exact rule; a fresh stock boot failing it voids P |
| Reader memory | 15 logs in memory | 9 logs: 3.4 GB peak, 30 s | about 5.6 GB expected; checked against free memory before the reading |

## 7. Before the boots

1. `routet_read.py selftest` passes (27 of 27); `routet_read.py realcheck` runs on real reference bytes (boots g, h, i
   standing in as new boots against a to f; labelled, no reading). The driver's new mode passes
   `s4d2_selftest.sh` and `s4d2_hold_selftest.sh`; `--preflight-only` rc 0.
2. This file to the Overseer with the predictions. Security SAFE on driver, reader and this file (exe unchanged).
   Overseer GO.
