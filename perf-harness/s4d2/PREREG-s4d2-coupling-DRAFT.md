# DRAFT registration: the real-clock and worker-timing coupling test (s4d2)

Desk draft, 2026-12-01, written after the Route T reading (`routet_reading.txt`, 5393e20f, 6f9f169b4) and before any
boot of this test. Its shape was fixed in `PREREG-s4d2-base2.md` section 8 and `PREREG-s4d2-base3.md` section 9. This
draft fills that shape in; it does not redesign it after seeing lever data. NOT for Security and not for a boot until
the Overseer rules on it.

## 0. Limits, first

- **The test can show only a GROSS effect.** Under the pins, stock already parts from stock by 3.3 s in every pair.
  With the clock and vision pins off, it will part sooner and further: the unpinned exe parted at t 99, and there
  38 % of entity-updates differed stock against stock. A lever effect smaller than the real-clock stock spread
  cannot be seen. A pass is never worded "the same".
- **The lever is slower per tick in wall time, so under a real clock "lever" and "slower frames" are the same
  thing.** This test cannot say whether an effect comes from the lever's code or from any frame that takes 1.9x as
  long. Section 1 explains why that does not matter for play.
- Synthetic, not real: K 3 is an even split of each 33 ms tick into 3 frames, alpha j/3. Uneven frames, multi-tick
  frames and real-time races in render code are not covered (`PREREG-s4d2-npc-pose-DRAFT.md` section 0).
- 1 save (`bench1`), the probe's stimulus, about 180 s of game time, wine, headless, K 3 only, SimTickBase3.exe.
- DIAGNOSTIC exe: no fix design, no play-pack change without the Overseer's ruling.

## 1. Named finding from Route T: the lever's wall time is 1.9x stock (Overseer)

Measured in the Route T run on 2026-12-01: stock boots 173 / 179 / 184 s wall, lever boots 340 / 340 / 341 s. That
is 1.85 to 1.97x, and 1.65x under the 560 s wall limit.

**Expected from what the lever turns on. Not a candidate effect on simulation outputs.**
- `-det_synth_k K` makes each 33 ms det tick into one tick frame plus K-1 render-only frames, with dt 11 ms and
  alpha j/K. Without it every frame is a tick (`PREREG-s4d2-nanwit.md`: "every frame a tick, the stock path").
- The lever's witness files show this. `synth_s4t_k_a.txt` runs to frame F 16258 at tick T 5384, and
  `synth_s4t_k_c.txt` to F 16285 at T 5393. That is 3.02 frames per tick, and the stock boots have about 5440 ticks.
  The game clock ends at the same place in both arms (hud 179.6 to 179.9 s against the stock run's 180 s), and the
  tick counts match stock (updates 5432 to 5450, both arms).
- So the lever draws three times as many frames for the same number of ticks. 1.9x wall for 3x frames means a
  render-only frame costs about 0.45 of a tick frame (1 + 2r = 1.9, r about 0.45). That fits a headless frame with no
  sim work. The 0.45 is my reading of two totals, not a measured per-frame cost.
- Under the pins Route T saw no gross output effect (NO GROSS EFFECT SEEN, PREFIX EXACT), and the tick counts are
  unchanged. So the wall time is a cost of the frames the lever adds, not a change in what the sim does.

**Why it matters here.** With the clock pin off, level server time is the real timer
(`PREREG-s4d2-base2.md` section 3: `timeServer()`). NPC vision timing (`CustomMonster.cpp:696`), game time
(`game_base.cpp:289`) and a stalker's shot seed (`ai_stalker.cpp:186`) read that clock. Under the lever each tick
takes about 1.9x as long in real time, so those readers see larger real gaps per tick. That is exactly the coupling
this test asks about. Real play has the same shape: a 30 Hz fixed sim with 2 to 4 frames per tick at high fps. If the
sim's output depends on frames per tick through the real clock, that is a Rule One finding for play, whichever code
causes it.

Not separable here: the lever's alpha/render-only code against plain wall slowness. A stock arm slowed to the
lever's wall pace would separate them, but it needs a new exe switch (for example a fixed sleep per frame). That is
an exe change, outside this draft. I ask only if section 5 gives GROSS EFFECT.

## 2. Two stages, as with spread then Route T

**Stage A: the real-clock stock spread (this registration, boots after GO).** It decides nothing about the lever.
- Nine stock boots `s4c_a` ... `s4c_i`: the Route T stock switches plus `-det_nopin_clock -det_nopin_vis`. Seed pins
  stay on; ODE order and NPC sound seed stay pinned.
- Measures, from the nine logs and no boot: the 12 Route T measures per pair (36 pairs); the null rate of the
  nearest-boot rule over all 84 three-boot splits at widenings 0 / 0.25 / 0.5 / 1.0 / 2.0; the control's void rate
  at 2 / 3 / 4 measures; and how often pairs differ in update times or entity sets (KEYS).
- First stage-A question, read before anything else: do update times and entity sets still align with the clock
  pin off? Ticks are stepped by `Device.dwTimeGlobal`, so update times should align (my guess: 85 %). Entity sets may
  not: game time now follows the real clock, so a spawn or script tied to the time of day could differ.

**Stage B: the lever (its own short registration after stage A, before any lever boot).**
- Six boots, alternating: `s4c_s_a`, `s4c_k_a`, `s4c_s_b`, `s4c_k_b`, `s4c_s_c`, `s4c_k_c`. `s4c_s_*` = the stage A
  switches; `s4c_k_*` = the same plus `-det_synth_k 3`. The driver refuses anything else.
- Rule T unchanged in form: per measure, each boot's value is the minimum over its pairs with the nine stage-A boots.
  Bound = stock max + w x width. The control and void rule are as in Route T.
- Fixed now, before any data: w is the smallest of 1.0 / 1.5 / 2.0 whose stage-A null rate is at most 5 %. The void
  threshold is the smallest of 4 / 5 / 6 measures whose stage-A void rate is at most 10 %. If no w gives 5 % or less,
  rule T cannot be used under the real clock: stage B does not run, and that is the result, sent to the Overseer.
- Rule P is dropped. With the clock pin off there is no exact prefix to keep (the unpinned exe parted at t 99). The
  first difference per pair is printed for information.
- KEYS: if stage A shows entity sets differ between stock boots, stage B compares over the common entity set. The
  share of entities not common becomes a 13th measure, under the same nearest-boot rule. This is fixed now; only
  whether it applies is read from stage A.

## 3. What is run (stage A)

- Exe `SimTickBase3.exe`, sha256 2b779119e3ec4415b21fcfef4eb54fa392823ceabe08cb9e4b25ca2fa504c0f3, unchanged.
  `-det_nopin_clock` and `-det_nopin_vis` exist in it (base2 section 3, base3 pin table). **To check at the desk
  before Security:** the exe logs both off switches in its `det_` start lines; a stage-A boot that does not is
  refused by the reader.
- `s4d2_run.sh`, new mode `couplea`: the nine tags, `BASE_BOOTS`-style list, the switch-equality refusal, the two
  off switches required on every boot, no `-det_synth_k`.
- Headless `:141`, SHARED, the usual gates, `routet_launch.sh`-style wrapper (with the stop-leftover refusals of
  `AMEND-routet-stop-leftovers.md`). Wall limit 560 s per boot, no retry on timeout. Logs cap 5 GB, disk floor 45 G.
  Ordered stop on a title, Roblox or EXCLUSIVE claim.
- Box time about 28 min (9 x about 185 s). Stage B: about 27 min (3 x 180 + 3 x 340 s).

## 4. Reading (stage A)

New reader `couple_read.py`, built from `routet_read.py` by changing only the reference set, the switches checked and
the KEYS handling. It loads `base_read.py` by sha256 and reads the nine logs with a hash check. Exploratory: it prints
the tables named in section 2 and the w / void-threshold choice by the section 2 rules. It gives no lever verdict.

## 5. Stage B decision map (fixed now)

| Verdict | Rule | Next |
|---|---|---|
| NO VERDICT | a boot missing, NaN, a hash mismatch, an off switch not logged; or rule T void; or all three lever boots OUTSIDE only on voided measures | named reason, to the Overseer |
| GROSS COUPLING EFFECT | rule T not void, and all three lever boots OUTSIDE on at least one measure that is not voided | a Rule One candidate for play: frames per tick reach NPC outputs through the real clock or worker timing. Named measure. To the Overseer; the slowed-stock arm (section 1) is the question then |
| NO GROSS COUPLING EFFECT SEEN | none of the above | worded with section 0's limits. To the Overseer |

## 6. Predictions (stage A; stage B's go into its own registration)

| Item | Prediction |
|---|---|
| 9 boots complete, NaN 0 | 85 % |
| Update times align in all 36 pairs | 85 % |
| Entity sets align in all 36 pairs | 60 % |
| Stock real-clock spread: median share_any over pairs above the pinned 24.85 % | 85 %. The unpinned exe showed 38 % in one pair |
| A w of 2.0 or less gives a null rate of 5 % or less | 65 %. Branching may be stronger without the clock pin |
| Wall time per stock boot inside 173 to 189 s | 75 %. Real-clock reads should cost nothing measurable |

Weakest: the null-rate row. Pinned stock formed branches, and I do not know whether the real clock breaks them up
(better for the rule) or makes more of them.

## 7. Margins (stage A)

| Bound | Value | Measured | Margin |
|---|---|---|---|
| Per-boot wall limit | 560 s | stock 173 to 189 s pinned; real-clock stock **not measured, flagged** | about 3x if like pinned |
| Log cap | 5 GB | 83 MB per stock boot | 6.7x for nine |
| Disk floor | 45 G | 52 G free today | 1.16x, **flagged** (Overseer's floor) |
| Reader memory | 9 logs | 3.4 GB peak (spread exploratory) | free memory checked before |

## 8. Before the boots

1. The Overseer rules on this draft, including the section 1 finding.
2. Then build: driver mode `couplea` and `couple_read.py`; self-tests (driver box and hold self-tests, reader
   self-test, a realcheck on real Route T bytes labelled as such); `--preflight-only` rc 0.
3. Registration commit (DRAFT removed from the name), Security SAFE on driver, reader and registration, Overseer GO.
