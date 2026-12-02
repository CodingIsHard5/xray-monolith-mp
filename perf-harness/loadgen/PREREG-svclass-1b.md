# Registration: loadgen step 1b, the scheduler split by object class (one boot pair)

Written 2026-12-02 before any 1b boot, after the step 1 reading (`READING-svprof-step1.md`, 6793cd01b): the
scheduler carries about 55 % of the per-player rise of main-thread CPU (slope 9.6 / 11.0 ms/s per player). Ordered by
the Overseer (step 1b approved, with four conditions: values predicted, same save, port and copy under one claim, the
class totals checked against the scheduler slot, the n=1 caveat first).

## 0. Limits, first
- **One boot pair, n = 2.** Each slope is the line from n0 (the mean of n0a and n0b) to n8, from 6 windows per boot.
  No spread is computed. A share between about 40 and 60 % cannot be told from 50 % with two boots.
- One save, the scratch co-op copy, port 5461, headless clients on wine, 120 s windows: the step 1 setup. Clients
  join where the save puts them. Players spread over a level, bringing other NPCs online, are not tested.
- **The scheduler has its own time budget.** `CSheduler::ProcessStep` stops a step when `cycles_limit` is passed
  (budget `psShedulerCurrent`, 3 to 66 ms, adaptive). Where it breaks, the measured time is capped and the slope
  understates demand. Budget breaks and the mean budget are printed per window, and named in the reading.
- Class = the dynamic C++ class (`typeid`) of the scheduled object. Lua run from inside an object's update (a binder)
  counts under that object's class. The time of the heap pushes and pops is in no class. It is the gap that the SUM
  check bounds.
- The class timers cost time inside the slot they split. Their cost is printed (scheduler slot against step 1's
  sp1 and sp2) for information, not gated.
- Measure only. Nothing here changes simulation output; the switch is off by default.

## 1. What is run
- Exe: CI build of perf/loadgen 08dc09759 (`-coop_svclass`, on top of step 1's `-coop_svprof`). The sha256 is pinned
  here before the boots, in an appended line, along with the CI run id, once the artifact is downloaded.
- `coopload/bin_svclass/`: the DLLs and ini copied from `coopload/bin_svprof` (byte-equal), plus the new exe.
- `COOP_BIN=bin_svclass tools/coop_set.sh cl1:-coop_svprof,-coop_svclass cl2:-coop_svprof,-coop_svclass`: one EXCLUSIVE
  claim for both boots (`coop_set.sh`, ef4e5be18, with its flags now split into an array). Each boot is the step 1
  series: windows n0a n0b n1 n2 n4 (check) n8. About 36 min.
- Gates: protected title, Sober, quiet queue; the set stops before a boot if a title or Sober appears. One retry for
  the set, only for a death before data. A boot dying on GPU or NVML (the driver mismatch until the next reboot) is
  held and reported, and does not use the retry (Overseer).

## 2. Reading
`python3 -I tools/svclass_read.py out/coop_cl1 out/coop_cl2 step1=out/coop_sp1,out/coop_sp2`, once, after both boots.
- COMPLETE: every window has at least 20 COOP_SVPROF and at least 20 COOP_SVPROF_CLASS lines. Otherwise exit 3, NO
  SPLIT.
- **SUM (Overseer condition 3):** per window, the mean class total divided by the mean scheduler slot (the step 1
  measure, in the same boot) lies in 0.95 to 1.05, in all 12 windows; and off-thread class calls are 0. Otherwise NOT
  TRUSTED: the split is printed and decides nothing (exit 4).
- Printed: per class, ms/s per window, slope per player, distinct objects at n0 and n8, calls; per group (the table in
  `svclass_read.py`, fixed now: scheduler_internal, actor, npc, item, world, other), slope and share of the scheduler
  slot's slope; and the names of every class in "other".

**The rule (fixed now) that turns the split into a candidate order:**

| Result | Order |
|---|---|
| One group above 50 % of the scheduler slope in both boots: **npc** | candidate 4 (parallel NPC thinking) first, then 3 |
| **actor** | per-player actor cost: A3 (thin players) is the matching fix and is Caden's call; candidate 3 next, plus a desk read of `CActor::shedule_Update` on the host |
| **item** | a non-threading fix first (why items are scheduled per player), then 3 |
| **world** | candidate 3 first, then 4 |
| **scheduler_internal** | online/offline churn: a non-threading fix first |
| **other** | named classes, no candidate; to the Overseer |
| No group above 50 %, two or more at 20 % or more in both boots | candidate 3 first (independent groups to overlap), then 4 |
| Neither | no single group dominates; step 2 (fake players) goes further |

The rule is checked by `svclass_read.py selftest` (10 of 10). A first draft used "at least 50 %", and the self-test
caught that two groups at exactly 50 % would both lead. It now reads "more than 50 %".

## 3. Predictions (values)
Base: the step 1 scheduler slot went from about 20 to 96-109 ms/s from n0 to n8 (slope 9.6 / 11.0). World entities
grew only 9 %, so I expect the growth to sit in what each player brings: its actor on the host, and the actor's items.

| Item | Prediction |
|---|---|
| Both boots complete, 20+ lines of each kind in every window | 80 % |
| SUM holds (0.95 to 1.05 in all 12 windows) | 70 %. The heap work outside classes is the risk |
| Leading group | actor 45 %, npc 25 %, item 15 %, no leading group 10 %, world or other 5 % |
| actor group slope per player (mean of boots) | 5.5 ms/s, 80 % interval 2 to 9 |
| npc group slope per player | 2.0 ms/s, 80 % interval 0 to 5 |
| item group slope per player | 1.5 ms/s, 80 % interval 0 to 4 |
| CActor distinct objects at n8 | 9 (the host's own plus 8): 85 % |
| npc distinct objects, n8 against n0 | grows by under 20 %: 65 % (clients spawn where the host is) |
| Budget breaks in more than half of the n8 lines | 35 % |
| Scheduler slot at n8 within +15 % of step 1's (the probe cost) | 70 % |

Weakest: the leading group. The host may run each remote actor's full update, or a thin one. I have not read
`CActor::shedule_Update` for the remote case, and I am registering before reading it.

## 4. Margins
| Bound | Value | Measured | Margin |
|---|---|---|---|
| Lines per window | at least 20 of each kind | 24 by design | 4 |
| Log line length | Log has no cut (Msg cuts at 2048) | 40 classes x about 40 characters, about 1.7 kB | |
| Server memory cap | 6 GiB | 1.6 GiB in step 1; the class sets add a few thousand pointers | 3.7x |
| Claim | 30 min per boot + 10 | step 1 boots took about 18 min | 1.7x |

## 5. Before the boots
1. CI build green. Artifact in its own folder, sha256 appended here, `strings` finds `-coop_svclass`.
2. `svclass_read.py selftest` 10 of 10. A realcheck on step 1's real bytes (CRLF): the slot lines parse, and with no
   class lines the reader exits 3.
3. Committed. Security SAFE on the engine diff (e00258e39, 08dc09759), the exe, `coop_load.sh`, `coop_set.sh`,
   `svclass_read.py` and this file.
4. Then the set, under the gates.

## Pin (appended 2026-12-02, before any 1b boot)
- CI run 46840738033 on perf/loadgen 08dc09759: all four builds succeeded (DX8 dedicated: 0 errors).
- `coopload/bin_svclass/OurDedicatedDX8.exe` sha256 9647323ea4254666762ac96ddce78cf0ad469a8c5a7006c9edd3229b068e6927 (artifact `_build/_game/bin_dbg/AnomalyDX8.exe`).
  `strings` finds `-coop_svclass` and `COOP_SVPROF_CLASS`. The other files are byte-equal to `coopload/bin_svprof`.
  Folder hashes: `coopload/bin_svclass.sha256`.
