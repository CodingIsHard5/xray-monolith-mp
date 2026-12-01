# Registration: the real-clock coupling test, stage A (nine real-clock stock boots) and the fixed shape of stage B

Written 2026-12-01, before any boot of this test. It is the corrected form of `PREREG-s4d2-coupling-DRAFT.md`
(1c9b81dce), with the Overseer's two fixes: the leave-one-out statistic, and the resolution stated as k of 9. The
shape comes from `PREREG-s4d2-base2.md` section 8 and `PREREG-s4d2-base3.md` section 9. It follows the Route T
reading (`routet_reading.txt`, 5393e20f, 6f9f169b4: NO GROSS EFFECT SEEN under the pins).

## 0. Limits, first

- **Gross only, in both stages.** Stage A can show only a GROSS null rate: with 9 leave-one-out scores, the best
  possible result, 0 of 9, means the per-boot false-OUTSIDE rate is below 28.3 % (exact one-sided 95 %). Stage B can
  show only a GROSS lever effect: one that pushes all three lever boots past what real-clock stock does among itself.
  A smaller effect is not excluded, and a pass is never worded "the same".
- **Under a real clock, "lever" and "slower frames" are the same thing here** (section 1). An effect would show that
  frames per tick reach NPC outputs through the real clock or worker timing. It would not show which code does it.
- Synthetic, not real: K 3 is an even split of each 33 ms tick into 3 frames, alpha j/3. Uneven frames, multi-tick
  frames and real-time races in render code are not covered (`PREREG-s4d2-npc-pose-DRAFT.md` section 0).
- Seed pins stay on: ODE order and NPC sound seed. Only the clock and vision pins come off. Worker timing outside
  NPC vision stays as det mode has it.
- 1 save (`bench1`), the probe's stimulus, about 180 s of game time, wine, headless, K 3 only, SimTickBase3.exe.
- DIAGNOSTIC exe: no fix design, no play-pack change without the Overseer's ruling.

## 1. Named finding from Route T: the lever's wall time is 1.9x stock (accepted by the Overseer)

Stock boots took 173 / 179 / 184 s wall, lever boots 340 / 340 / 341 s: 1.85 to 1.97x, and 1.65x under the 560 s
limit. **This is expected from what the lever does. It is not a candidate effect on simulation outputs.**
- `-det_synth_k 3` turns each 33 ms det tick into one tick frame plus two render-only frames (dt 11 ms, alpha j/3).
- The witness files show 3.02 frames per tick (`synth_s4t_k_a.txt` F 16258 at T 5384; `_k_c` F 16285 at T 5393).
- Tick counts (5432 to 5450) and the game clock's end (hud 179.6 to 179.9 s) match stock.
- 1.9x wall for 3x frames means a render-only frame costs about 0.45 of a tick frame. That figure is read from two
  totals; it is not a measured per-frame cost.

With the clock pin off, level server time is the real timer. NPC vision timing (`CustomMonster.cpp:696`), game time
(`game_base.cpp:289`) and a stalker's shot seed (`ai_stalker.cpp:186`) read it, so under the lever they see real
gaps per tick about 1.9x larger. That is the coupling under test. Real play has the same shape: a 30 Hz fixed sim
with 2 to 4 frames per tick at high fps. A stock arm slowed to the lever's pace would separate the lever's code from
plain slowness, but it needs a new exe switch, which is outside this registration. I ask for it only if stage B gives
GROSS COUPLING EFFECT.

## 2. Stage A: what is run

- Exe `SimTickBase3.exe`, sha256 2b779119e3ec4415b21fcfef4eb54fa392823ceabe08cb9e4b25ca2fa504c0f3, unchanged. Its source
  at 468486318 reads both off switches (`Level.cpp:245` `-det_nopin_clock`; `CustomMonster.cpp:704` and
  `vision_client.cpp:72` `-det_nopin_vis`), and `strings` finds both in the exe.
- `s4d2_run.sh couplea`: nine boots `s4c_a` ... `s4c_i`. Each gets the Route T stock switches plus
  `COUPLE_OFF="-det_nopin_clock -det_nopin_vis"`, with no `-det_synth_k`. The driver refuses any other order, exe,
  switch set, or a lever.
- Headless `:141`, SHARED, fail-closed gates, ordered stop on a title, Roblox or an EXCLUSIVE claim.
  `routet_launch.sh`-style wrapper with the stop-leftover refusals (`AMEND-routet-stop-leftovers.md`). Per-boot wall
  limit 560 s, no retry on timeout. One retry for the set, only for a death before data that is not a timeout. Logs
  cap 5 GB, free disk floor 45 G.
- About 28 min of box time (9 x about 185 s).

## 3. Stage A: reading

`python3 -I s4d2/couple_read.py root=out out=s4d2/couplea_reading.txt`, once, after a free-memory check.
- It loads `base_read.py` (79d3652e) and `routet_read.py` (74638a96) by sha256, and uses their parsing and their 12
  pair measures unchanged.
- Each log's engine-written `command line` must carry both off switches and no `-det_synth_k`. Otherwise NO VERDICT.
- It prints every pair's measures and first difference, the spread per measure, and the KEYS state.

**KEYS (fixed now).** If update times differ in any pair, the result is UPDATE TIMES DIFFER: rule T cannot be applied
as built, and stage B does not run. If only entity sets differ, every pair is compared over its common
entity-updates, and the share of entity-updates that are not common (`share_noncommon`) becomes a 13th gated measure.

**The statistic is the one rule T applies to a lever boot (leave one out).** Each of the nine boots in turn is held
out, and the other eight are the reference:
- each reference boot's value is its minimum over its pairs with the other seven;
- the range is the min and max of those eight values; bound(w) = max + w x (max - min);
- the held-out boot's score is its minimum over its pairs with the eight, and it is OUTSIDE where the score is above
  the bound.

**The choice (fixed now):**
- w = the smallest of 1.0 / 1.5 / 2.0 with **0 of 9** held-out boots OUTSIDE on any gated measure.
- void threshold = the smallest of 4 / 5 / 6 measures with **0 of 9** held-out boots OUTSIDE on that many measures or
  more, at the chosen w.
- If no w qualifies, or no threshold does: stage B does not run. That is the result, sent to the Overseer.
- Each line prints k of 9 with its exact one-sided 95 % upper bound: 0 = 28.3 %, 1 = 42.9 %, 2 = 55.0 %, 3 = 65.5 %.
  Requiring 0 of 9 is the only way 9 scores can say "5 % or less", and even 0 of 9 shows only a GROSS null rate.

Two limits of this statistic:
- Stage B's reference will be all nine boots, one more than each leave-one-out reference here. The extra boot can
  lower each reference boot's minimum, and so move the range either way. The difference is named here, not bounded.
- The void rule in stage B counts measures across three fresh stock boots together. Here it is measured per single
  boot, as the Overseer ruled, so the rate for three boots together is higher than measured.

Exit codes: 0 = stage B's rule T fixed; 4 = a registered result that stops stage B; 3 = NO VERDICT (missing or
incomplete boot, NaN, hash mismatch, switch not logged); 2 = refused.

**Realcheck on real bytes (information, NOT a reading).** The reader was run on the nine pinned Route T stock logs
(`s4b3_a` ... `_i`), with the switch check skipped (`out/couple_realcheck_stdout.txt`, 51 s, 3.4 GB). Result:
- KEYS clean in all 36 pairs;
- w 1.0: 1 of 9 OUTSIDE (`s4b3_a` on share_hi and dist_mean); w 1.5: 1 of 9; w 2.0: 0 of 9;
- void threshold 4: 0 of 9. On pinned bytes the rule would pick w 2.0.

This bears on Route T, which used w 1.0: on pinned stock, a single boot is OUTSIDE somewhere at w 1.0 in 1 of 9
leave-one-out cases. Route T's verdict stands. GROSS needs all three lever boots OUTSIDE on the same measure, no
lever boot was OUTSIDE on anything, and no fresh stock control was either. It is recorded here as an erratum beside
Route T, not an edit of it.

## 4. Stage B: the fixed shape (its own short registration after stage A, before any lever boot)

- Six boots, alternating: `s4c_s_a`, `s4c_k_a`, `s4c_s_b`, `s4c_k_b`, `s4c_s_c`, `s4c_k_c`. Stock = the stage A
  switches; lever = the same plus `-det_synth_k 3`.
- Reference: the nine stage-A boots. Rule T as in Route T, with stage A's w, stage A's void threshold, and the 13th
  measure if the KEYS fallback is on.
- Rule P is dropped. With the clock pin off there is no exact prefix to keep: the unpinned exe parted at t 99. The
  first difference per pair is printed for information only.
- Wall limit for lever boots: 560 s gives 1.65x over the lever's pinned 340 s. Stage B's registration restates it
  with stage A's real-clock stock wall time.

| Verdict | Rule | Next |
|---|---|---|
| NO VERDICT | a boot missing or incomplete, NaN, a hash mismatch, an off switch not logged; or rule T void; or all three lever boots OUTSIDE only on voided measures | named reason, to the Overseer |
| GROSS COUPLING EFFECT | rule T not void, and all three lever boots OUTSIDE on at least one measure that is not voided | a Rule One candidate for play, with the named measure. To the Overseer; the slowed-stock arm (section 1) is the question then |
| NO GROSS COUPLING EFFECT SEEN | none of the above | worded with section 0's limits. To the Overseer |

## 5. Predictions (stage A)

| Item | Prediction |
|---|---|
| 9 boots complete inside the wall limit, NaN 0 | 85 % |
| Update times align in all 36 pairs | 85 % (ticks are stepped by `Device.dwTimeGlobal`, not the server clock) |
| Entity sets align in all 36 pairs | 60 % (game time follows the real clock now) |
| Median share_any over the 36 pairs above the pinned 24.9 % | 85 % (the unpinned exe: 38 % in its one pair) |
| A w of 2.0 or less qualifies, with a void threshold | 60 % (on pinned bytes w 2.0 just qualified) |
| The w chosen, given one qualifies | 1.0: 25 %, 1.5: 25 %, 2.0: 50 % |
| Stock wall time per boot within 173 to 189 s | 75 % |

Weakest: whether a w qualifies at all. Pinned stock formed branches, and I do not know whether the real clock
breaks them up or makes more of them.

## 6. Margins (stage A)

| Bound | Value | Measured | Margin |
|---|---|---|---|
| Per-boot wall limit | 560 s | pinned stock 173 to 189 s; real-clock stock **not measured, flagged** | about 3x if like pinned |
| Driver boot timeout | 2000 s | same | about 10x |
| Log cap | 5 GB | 83 MB per stock boot, 0.75 GB for nine | 6.7x |
| Disk floor | 45 G | 52 G free on 2026-12-01 | 1.16x, **flagged** (the Overseer's floor) |
| Reader memory | 9 logs | realcheck 3.4 GB peak, 51 s | free memory checked before the reading (at least 6 G) |
| Choice rule | 0 of 9 | realcheck on pinned bytes: 0 of 9 at w 2.0, 1 of 9 at 1.0 and 1.5 | exact rule; none |

## 7. Before the boots

1. `couple_read.py selftest` passes (18 of 18), and the `realcheck` runs on real bytes (section 3). The driver's new
   mode passes `s4d2_selftest.sh` and `s4d2_hold_selftest.sh`, and `couplea --preflight-only` returns rc 0.
2. This file is committed. Security gives SAFE on the driver, the reader and this file; the exe is unchanged and
   `routet_read.py` and `base_read.py` are already pinned.
3. Overseer GO for stage A: given on 2026-12-01 ("register it, and run stage A when the gates clear"), effective once
   SAFE is on disk and I have verified it.
