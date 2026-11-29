# Registration: a stock baseline that repeats, round 3, the last (three stock boots, no lever, serial vision added)

Written 2026-11-29 before any boot of it. Ordered by the Overseer (ruling on the round 2 reading). Round 3 of 3:
**there is no round 4.** Section 8 is what follows a fail.

## 1. Limits, first

- NO lever boot. This says nothing about the fixed tick or Rule One. One question: do three runs of the same exe,
  save and switches give the same online NPC state at every update?
- The exe carries det seed pins, the det clock pin and now a **det serial pin for NPC vision**. A pass is worded
  "stock repeats under det seed, clock and serial-vision pins". Every lever verdict under these pins carries the
  caveat **"does not cover real-clock effects or worker-task timing"**. In stock play the vision rays of an NPC run on
  a worker task, so their result can land before or after other NPCs' updates; the lever changes frame timing and
  could shift that. The pin hides it. The coupling test (section 9) is the cover, as registered in round 2.
- Worker-task timing was in the class the Overseer said not to pin in round 1 and allowed from round 2 with this
  caveat. The Overseer's 2026-11-19 ruling already made the other per-frame worker tasks serial in det runs; these two
  launch sites were missed by that change.
- Not pinned, known: the spawn prefetch thread, the script random stream's reseed point, crows. Not understood: why
  a held item's transform is refreshed one update earlier in one boot (round 2, t 330); it may or may not follow
  from vision.
- 1 save (`bench1`), the probe's stimulus, about 180 s, wine, headless. Three runs cannot show a rare difference.

## 2. What round 2 showed (`base2_reading.txt`, b62659af)

BASELINE_DIFFERS. All outputs of all entities bitwise equal in the three boots up to t 18513; first output
difference t 18546 / 18546 / 22275, the same pseudodog (19320), which starts to move one update earlier in one boot.
Outputs differ on 18.86 / 20.47 / 19.78 % of entity-updates. Start state differs on 59.2 / 59.4 / 59.2 %, first at
t 330 (a stalker's held item transform, one update earlier in boot b) and t 1287.

Desk findings since (code reading, not proven by a run):

- Worker tasks: the CI build defines `XRCORE_PROFILER_AGG` (`.github/workflows/perf-build.yml:48`), so `DET_SERIAL`
  is live in these exes and the per-frame tasks of `device.cpp` run inline. My earlier note that it might be compiled
  out is settled: it is compiled in.
- Missed by it: `CCustomMonster::eye_pp_s2` (`CustomMonster.cpp:701`) and `vision_client::eye_pp_s2`
  (`vision_client.cpp:69`) launch `feel_vision_update` straight on `Device.secondary_tasks`. An NPC's list of what it
  sees is therefore written by a worker thread while the main thread runs AI. An NPC noticing something one update
  earlier in one boot fits the pseudodog.
- The scheduler's real-time budget is already off in det runs (`xrSheduler.cpp:365`).
- A held weapon's transform is refreshed lazily, once per frame, by whichever caller asks first
  (`Weapon.cpp:278`). I did not find which caller differs between boots.

## 3. The pin added in round 3 (wt-simtick `perf/tick-4d-nanwit` 468486318; DIAGNOSTIC exe, no play or series build)

| Pin | Stock | With `-det_mode` | Off switch |
|---|---|---|---|
| NPC vision rays (`CustomMonster.cpp` and `vision_client.cpp`, `eye_pp_s2`) | a worker task | run on the calling thread, in launch order | `-det_nopin_vis` |

Round 1's and round 2's pins stay. Without `-det_mode` the stock path is unchanged.

## 4. What is run

- Exe `SimTickBase3.exe` (CI of 468486318); its sha256 is `EXE6_SHA` of the driver.
- `s4d2_run.sh base` with `BASE_ROUND=3`: three boots `s4b3_a`, `s4b3_b`, `s4b3_c`, identical switches, the r2 stock
  switches, no `-det_synth_k`, no off switch.
- Driver change in this round: base mode keeps one state folder per round (`out/s4d2_state/base_round<n>`); round
  2's first launch was refused on round 1's folder.
- Headless on `:141`, SHARED claim, fail-closed box gates. Nothing on `:0`.
- Per-boot wall limit 560 s, enforced by the launch wrapper (TERM to the driver). A boot over the limit is a finding
  about the pins: the round stops, NO retry. One retry for the set only for a death that is not a timeout and comes
  before the boot's data. Cap: stop if the logs pass 5 GB or free disk < 45 G.

## 5. Reading and decision map

`python3 -I s4d2/base_read.py root=out round=3 out=s4d2/base3_reading.txt`, once. Self-test 36 of 36.
Verdict rules unchanged from rounds 1 and 2:

| Verdict | Rule | Next |
|---|---|---|
| NO VERDICT | NaN in any run, a boot not complete, a witness not on exactly once, a malformed line | named reason; retry rule as above |
| BASELINE_REPEATS | all 3 pairs: no KEYS, 0 output differences, 0 start-state differences | register the lever comparison on this exe, identical pins in both arms, with the caveat of section 1; then section 9 |
| BASELINE_DIFFERS | anything else | section 8. No round 4 |

New informational line: start-state differences by field (bones, held item, body shift), and the fields of the
first start-state difference. It decides nothing.

What a BASELINE_DIFFERS tells, registered now:

| Outcome | Reading |
|---|---|
| Outputs 0 in all pairs, start state differs in the held item only | NPC behaviour repeats; what is left is when a held item's transform is refreshed, which no output field reads. To the Overseer as its own question: is that part of "the same for everything"? |
| First output difference later than round 2's in every pair (after 18546 / 18546 / 22275) | vision timing was a source; another remains; the exact window grows |
| First output difference at or before round 2's times in any pair | vision timing was not the source of the pseudodog's early move; my reading was wrong |

## 6. Predictions

| Item | Prediction |
|---|---|
| 3 boots complete inside the wall limit, NaN 0 | 88 %. Vision rays on the main thread cost frame time, not game time |
| BASELINE_REPEATS | 20 % |
| Outputs 0 in all three pairs | 30 % |
| If outputs differ: first output difference later than round 2's in every pair | 60 % |
| First start-state difference still at or before t 1287 in at least one pair | 65 %: I have no mechanism that ties the held item's refresh to vision |
| Share of entity-updates with different outputs, worst pair, if it differs | 5 to 21 % |
| Verdict | REPEATS 20 %, DIFFERS 68 %, NO VERDICT 12 % |

## 7. Margins

| Bound | Value | Measured | Margin |
|---|---|---|---|
| Per-boot wall limit | 560 s | round 2 boots 178 to 179 s wall | 3.1x. Serial vision adds frame time: **not measured, flagged** |
| Driver boot timeout | 2000 s | same | 11x |
| Log cap | 5 GB | round 2: 83 MB per boot | 20x |
| Disk floor | 45 G | 54 G free | 1.2x, **flagged**: set by the Overseer; three boots write about 0.25 G |
| Equality checks | exact | no bound to flag |

## 8. After a fail: no round 4 (Overseer). Two routes, both registered before any lever run

**Route T, the tolerance comparison (the ruled fallback).** Stock-vs-stock spread from at least 3 stock pairs of the
best exe (the round with the latest first difference). Per field: continuous fields (position) by distance at fixed
times, discrete fields (level vertex, enemy, items) by rate of differing updates. The lever passes a field when its
lever-vs-stock pairs lie inside the stock range widened by a margin fixed from that spread. Known weakness, stated
now: stock runs part completely once they part (about a fifth of entity-updates), so Route T can only show a gross
lever effect.

**Route W, the short exact window (option; Overseer).** With the round 2 pins three stock boots are bitwise equal in
every output up to t 18513. A lever comparison can be exact inside a window that stock itself holds:

- Window: from the first update to W = 0.8 x the earliest first output difference over the three stock pairs of the
  exe used (round 2: 0.8 x 18546 = 14836 ms; round 3's own value if later). The 0.8 is mine: flagged.
- Stock boots: the three of that round, plus any stock boot made alongside the lever boots; every stock pair must be
  exact inside W, else the window is void.
- Rule: lever vs stock, exact prefix, 0 output differences inside W. Start state judged by field, because round 2's
  start state already differs at t 330 in stock: only fields that are exact in all stock pairs inside W are gated.
- What it would cover: about 15 s, 45 entities, before any NPC in this save changes behaviour. It cannot speak for
  combat, long paths or anything after W. A pass is worded "equal to stock for the first W ms under det pins; does
  not cover real-clock effects or worker-task timing".
- The save and stimulus could be changed so that more happens inside the window; that is a new registration.

My recommendation if round 3 fails: Route W first (cheap, exact, a real Rule One check for the early part), Route T
after it for the long run. The Overseer decides.

## 9. Future step: the real-clock and worker-timing coupling test

As registered in `PREREG-s4d2-base2.md` section 8, with one addition: its boots also carry `-det_nopin_vis`, so the
vision task runs on a worker as in stock. It runs only after a pinned baseline or window comparison exists.

## 10. Before the boots

1. CI green; `SimTickBase3.exe` in `run/bin`, hash reported; older exes unchanged. CodeRabbit on the engine diff.
2. `base_read.py selftest`, `s4d2_selftest.sh`, `s4d2_hold_selftest.sh` pass on the changed driver;
   `s4d2_run.sh base --preflight-only` rc 0 (round 2's slip).
3. Security SAFE on driver, reader, this file and the exe. Overseer GO.
