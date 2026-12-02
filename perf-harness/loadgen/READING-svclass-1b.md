# Reading: loadgen step 1b, the scheduler split by class (cl1, cl2), 2026-12-02

Registration: `PREREG-svclass-1b.md` (c74fd30e, pin appended at 3d6463570). Read once with the registered command
(`svclass_read.py` c494b113, rc 0). Output beside this file: `reading_svclass_1b_stdout.txt`.

## 0. Limits, first
- **n = 2 boots.** Each slope is a line from n0 to n8 over 6 windows per boot. No spread is computed. The two boots
  agree on the group and the class, but their slopes differ by about 30 % (npc 10.5 against 7.5).
- One save; clients join where the save puts them. Players spread over a level were not tested.
- **The scheduler ran on its budget.** Every n8 line in both boots had budget breaks (17 to 22 per 448 frames), at a
  mean budget of 4.0 ms (floor 3). Where it breaks, it defers the remaining updates. So the measured n8 time
  understates what the NPCs would ask for, and the true slope is somewhat higher.
- SUM held in all 12 windows, but with little margin at n0: the lowest ratio is 0.954 against the 0.95 floor (n0a and
  n0b, both boots). The ratio is 0.97 to 0.98 from n1 on.
- Both boots ran under one claim, 03:47 to 04:22. Load at the start: 2.35 / 2.89 / 3.86 and 1.86 / 1.79 / 2.22.

## 1. Checks
- COMPLETE: 24 slot lines and 24 class lines in every window. Held.
- SUM: class total / scheduler slot 0.954 to 0.983 in all 12 windows; 0 off-thread calls. Held: TRUSTED.
- Probe cost (information): scheduler slot at n8 109.1 / 85.0, against step 1's 96.5 / 109.2. No sign of a cost
  above the spread between boots.

## 2. The split (slope per player, ms/s; boot 1 / boot 2)
| Group | Slope | Share of the scheduler slope | ms/s n0 -> n8 |
|---|---|---|---|
| npc | 10.46 / 7.55 | **96.0 % / 94.9 %** | 14.8 -> 98.5, 14.9 -> 75.2 |
| actor | 0.12 / 0.12 | 1.1 / 1.5 % | 0.8 -> 1.7 |
| world | 0.12 / 0.05 | 1.1 / 0.6 % | 3.2 -> 4.2, 3.0 -> 3.4 |
| item | 0.09 / 0.08 | 0.8 / 1.0 % | 1.0 -> 1.7 |
| other, scheduler_internal | 0.05 or less | 0.6 % or less | |

Inside npc, almost all of it is **CAI_Stalker** (human NPCs): slope 9.39 / 7.23. Monsters (tushkano, flesh, dog,
boar, cat, zombie) add up to well under 1 ms/s per player and rise and fall between windows.

**Why it grows: both more stalkers and costlier stalkers.**
- Distinct CAI_Stalker objects updated per window: 12 at n0, 47.1 / 45.5 at n8, about 4.4 more per player. Players
  bring stalkers online, even with clients joining where the save puts them.
- Cost per stalker: about 0.93 ms/s each at n0 (11.2 / 12). At n8 it is 1.83 (86.3 / 47.1) and 1.52 (69.3 / 45.5).
  That is 1.6 to 2.0 times as much per stalker, and that is under the budget cap. My reading, not measured here: a
  stalker's per-update work grows with the number of actors it has to see and remember. The cost is then roughly
  stalkers x players.
- CActor: 9 objects at n8 (the host plus 8), 4020 calls per 5 s (it runs every frame), and only 0.2 ms/s each.
  The player actors on the host are cheap.

## 3. What it decides (rule fixed in section 2 of the registration)
**LEADING GROUP: npc**, more than 50 % of the scheduler slope in both boots (96.0 / 94.9 %). So: **candidate 4
(parallel NPC thinking) first, then 3.** With step 1's 55 %, stalker updates carry about half of the whole
per-player rise of main-thread CPU.

Two things for the Overseer to weigh. The rule does not decide either:
- Part of the per-stalker growth may have a cheaper fix than threading. If a stalker's vision and memory walk
  every actor, then culling or batching that walk is a non-threading step. It must keep Rule One (a life is the same
  for everything), so it needs a det-equal gate like candidate 4's.
- Candidate 4 has to be det-equal. Running stalker updates in parallel changes order unless each update reads only
  frozen state. That is the Rule One question, and it is the first design question for candidate 4.

## 4. Predictions, scored once
| Item | Prediction | Result |
|---|---|---|
| Both boots complete, 20+ lines of each kind | 80 % | held |
| SUM holds in all 12 windows | 70 % | held (lowest 0.954) |
| Leading group | actor 45 %, npc 25 %, item 15 %, none 10 %, other 5 % | **npc**. My top pick, actor, was wrong |
| actor slope per player | 5.5, 80 % interval 2 to 9 | **0.12: outside, wrong** |
| npc slope per player | 2.0, 80 % interval 0 to 5 | **9.0 (mean): outside, wrong** |
| item slope per player | 1.5, 80 % interval 0 to 4 | 0.085: inside the interval, point far off |
| CActor objects at n8 = 9 | 85 % | held |
| npc objects grow under 20 % from n0 to n8 | 65 % | **wrong**: CAI_Stalker 12 -> 46 |
| Budget breaks in more than half of the n8 lines | 35 % | held: 24 of 24 in both boots |
| Scheduler slot at n8 within +15 % of step 1 | 70 % | held (109.1 and 85.0 against 96.5 to 109.2) |

My model was wrong in both places I was most sure of: I took the host's player actors to be heavy, and I expected
clients joining at the host to bring few NPCs online. Both were the reverse.
