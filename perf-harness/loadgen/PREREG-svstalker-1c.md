# Registration: loadgen step 1c, the stalker update split into its steps (one boot pair)

Written 2026-12-02 before any 1c boot. It follows the design read (`DESIGN-npc-threading-and-cull.md`, 87dca59c2),
section 5, and the Overseer's GO with conditions: the decision rule as written, a predicted vision share with values,
the steps reconciled to the stalker total within 0.95 to 1.05, and no candidate-4 code before this reading.

## 0. Limits, first
- **One boot pair, n = 2.** Slopes go from n0 (the mean of n0a and n0b) to n8 over 6 windows per boot. No spread. In
  1b the two boots' stalker slopes differed by about 30 %, so a share near a threshold (15 % or 60 %) can land on
  different sides in the two boots. The rule then says SPLIT and decides nothing.
- **"base" and "think" are an upper bound on Lua, not a measure of it.** base is the CEntityAlive -> CGameObject chain
  with the Lua binder update inside it, and also C++ work (conditions, wounds, spatial update). think is the GOAP solve
  with Lua evaluators and actions, and also C++ (the planner, movement and path building). The reading says "Lua-bound"
  only as the registered upper-bound case.
- The vision lap covers `Exec_Visibility` only. Rays run on every second update, so per-update vision time
  alternates; the means over 5 s windows average that out.
- The scheduler ran on its budget at n8 in 1b (every line had breaks), so the n8 times understate demand.
- One save, port 5461, the scratch copy; clients join where the save puts them. Measure only.

## 1. What is run
- Exe: CI build of perf/loadgen f28b66e56 (1c laps on top of 1b), pinned below before the boots.
- `coopload/bin_svstalker/`: the DLLs and ini copied from `coopload/bin_svclass` (byte-equal), plus the new exe.
- `COOP_BIN=bin_svstalker tools/coop_set.sh st1:-coop_svprof,-coop_svclass st2:-coop_svprof,-coop_svclass`: one
  EXCLUSIVE claim for both boots, the same flags as 1b. This repeats 1b's class split as a second pair, for information.
- Gates as in 1b. One retry for the set, only for a death before data. A GPU or NVML death is held and reported, and
  does not use the retry.

## 2. Reading
`python3 -I tools/svstalker_read.py out/coop_st1 out/coop_st2`, once, after both boots.
- COMPLETE: at least 20 COOP_SVPROF lines with st_total in every window. Otherwise exit 3, NO SPLIT.
- **SUM:** per window, the sum of the nine laps (pre, squad, vision, memory, base, think, touch, inventory, phys)
  divided by st_total lies in 0.95 to 1.05 in all 12 windows, and the st_ slots have no time on other threads.
  Otherwise NOT TRUSTED: printed, decides nothing (exit 4). The laps cover the function from its first line to its
  last, so a gap would show a timer fault.
- Printed: per lap, ms/s per window, slope per player, share of the st_total slope and share of st_total at n8;
  base + think; and vision slope x 0.75 (the upper bound of a 4-worker vision phase), for information.

**Rule (fixed now, as the Overseer wrote it; both boots must agree, otherwise that rule is SPLIT and decides nothing):**

| Result | Meaning |
|---|---|
| V: vision under 15 % of the stalker slope in both boots | candidate 4 drops |
| L: base + think over 60 % of the stalker slope in both boots | the Lua-bound case is stated (an upper bound); A5 goes to Caden |
| Neither | the candidate-4 vision design goes ahead to the Overseer with the measured share |

V and L can both hold, and both are printed. `svstalker_read.py selftest` covers each branch and the SPLIT case
(11 of 11, with its temporary folder removed at the end). A realcheck on 1b's real bytes, which have no st_ slots,
gives NO SPLIT, rc 3.

## 3. Predictions (values; slope shares are of the st_total slope, the mean of the two boots)
| Item | Point | 80 % interval |
|---|---|---|
| vision share (v) | 20 % | 8 to 40 % |
| memory share | 15 % | 5 to 30 % |
| base share (binder inside) | 25 % | 10 to 45 % |
| think share | 25 % | 10 to 45 % |
| base + think | 50 % | 30 to 70 % |
| squad, pre, touch, inventory, phys together | 15 % | 5 to 25 % |
| st_total slope per player | 8.3 ms/s (as 1b's CAI_Stalker) | 5 to 12 |

| Outcome | Probability |
|---|---|
| Both boots complete; SUM holds in all 12 windows | 85 % |
| V (vision under 15 % in both) | 30 % |
| L (base + think over 60 % in both) | 30 % |
| SPLIT on V or on L | 20 % |
| Neither | 35 % |

Weakest: v. The ray count per update depends on how many objects, loose items included, are in each stalker's view
cone. I have not counted that on this save.

## 4. Margins
| Bound | Value | Measured | Margin |
|---|---|---|---|
| Lines per window | at least 20 | 24 by design | 4 |
| COOP_SVPROF line length | Msg cuts at 2048 | 30 slots x about 32 characters, about 1 kB | 2x |
| Claim | 30 min per boot + 10 | 1b boots took about 18 min | 1.7x |

## 5. Before the boots
1. CI green; the artifact in its own folder; sha256 appended here; `strings` finds `st_vision`.
2. Committed. Security SAFE on the engine diff (02604f0b1, f28b66e56), the exe, `coop_load.sh`, `svstalker_read.py`
   and this file.
3. Then the set, under the gates.

## Pin (appended 2026-12-02, before any 1c boot)
- CI run 46852273498 on perf/loadgen f28b66e56: the DX8 dedicated build succeeded with 0 errors.
- `coopload/bin_svstalker/OurDedicatedDX8.exe` sha256 5a5fe69933cc760b7231cf11d3db87fa725926a043161707af6cb09cc14de4f2 (artifact `_build/_game/bin_dbg/AnomalyDX8.exe`).
  `strings` finds `st_vision`. The other files are byte-equal to `coopload/bin_svclass`. Folder hashes:
  `coopload/bin_svstalker.sha256`.
