# Reading: loadgen step 1d, the Rule-One-safe levers measured

Read once, 2026-12-02 06:52:43, `python3 -I tools/sv1d_read.py out/coop_d1 out/coop_d2`, rc 0. The stdout is
`out/sv1d_reading_stdout.txt`. The registration is `PREREG-sv1d.md` (b2f1bc6b plus its pin); nothing in it changed.

## 0. Limits, first
- **n = 2 boots**, one save, clients joining where the save puts them. No spread. Each verdict below rests on two
  slopes.
- **The Lua split failed: my bug, in the overlay.** In this build, Lua `printf` substitutes `%s` only, by position. It
  does not format `%d` or `%.3f`. Every `COOP_SVPROF_LUA` line came out as `win_ms=%d | 5034 | err=%d cal_us=%.3f`:
  the window length sat where the parts should be, and no per-function times were printed. The startup line was cut
  the same way (`on, %d keys`). The overlay did load and run in both boots. The reader marked the split
  **NOT TRUSTED**, as registered. So **which binder function is hot is still unknown**, and so is the overlay's
  error count. The fix is to call `string.format` before `printf`, and to test the overlay on real engine output
  before a boot. That is the lesson I wrote down for readers (test on real bytes), and I did not apply it here.
- **The binder verdict passes by 0.001.** It rests only on the fixed `0.3 x slope(b_lua)` judgement, because the
  Lua part term is 0.
- The implied-gain formulas are fixed judgements, not measurements. An item past 0.5 is something to look at, not a
  promised gain.
- The probe cost was small. st_total's slope is 8.02 ms/s per player, against 8.45 in 1c.

## 1. Completeness and trust
- COMPLETE: 24 `COOP_SVPROF`, `COOP_SVPROF2` and `OCLASS` lines in every window of both boots. There were 23-24
  `COOP_SVPROF_LUA` lines per window, all carrying no data.
- Both boots ran with rc 0, and there were no GPU or NVML deaths. Each boot printed 9 RETIRED lines and 18 Lua
  errors, all marked "CONTINUING (not fatal)". The retry was not used.
- The sums reconcile in every window of both boots:
  - memory laps / st_memory: 0.980 to 0.997
  - (t_brain + t_move) / st_think: 0.998 to 0.999
  - OCLASS / objects: 0.958 to 0.971
- Stalker-slot time on other threads was 0.00. Every item read as trusted except the Lua split.

## 2. Verdicts (implied gain, mean of the two boots, ms/s per player; line 0.5)
| Item | Measured slope | Implied | Verdict |
|---|---|---|---|
| Binder Lua | b_lua 1.669 (1.646 / 1.691); Lua parts unreadable | 0.501 | **BUILD CANDIDATE**, by 0.001, from 0.3 x b_lua alone |
| Think evaluator caching | t_eval_rep 0.000; t_eval only 0.047 | 0.000 | **CLOSED** |
| *Erratum 2026-12-02 (Overseer ruling): the row above is REOPENED as **NOT MEASURED**. The probe covered evaluator calls inside searches only, not the planner's per-update re-check loop. See `ERRATUM-sv1d-evaluator-probe.md`. The original row is left as written.* | | | |
| Squad-list index | m_find 0.003 | 0.002 | **CLOSED** |
| Allocations | a_alloc 0.051 | 0.026 | **CLOSED** |
| Memory sub-laps | largest is m_visobj, 0.613 (0.409 / 0.816) | 0.306 | **CLOSED** |
| Objects by class | CAI_Stalker 1.533 (1.342 / 1.725) | 0.767 | **FOR A DESIGN READ** |
| Net | n_clsend 1.714 (1.580 / 1.847); residual 0.002 | 0.857 | **FOR A DESIGN READ** |

What the reading shows beyond the verdicts:
- **Base is the Lua binder.** b_lua is 1.669 of st_base's 1.690 (99 %).
- **Think is brain().update, and it is not evaluators.** t_brain is 2.368 of 2.378. Inside it, the evaluators take
  0.047 and the Lua actions 0.312. Repeated evaluations: 0 in both boots, at every window. The remaining roughly 2.0
  ms/s per player is in the planner and the C++ actions, and it is not split.
- **The objects slot: weapons.** After CAI_Stalker 1.53, the next classes are CWeaponKnife 0.76 and CWeaponPM 0.69,
  then CActor 0.26. Weapons held by online stalkers cost about as much in UpdateCL as the stalkers themselves.
- **The net gap is ClientSend.** n_clsend 1.714 plus sv_update 0.931 covers net_update's 2.644. The residual is
  0.002.
- Counters (n0a -> n8, per window):
  - find calls 2.6k -> 29.8k, with lists totalling about 718k entries: about 24 per call, cheap
  - evaluations 2.7k -> 12-14k
  - Thinks 2.3k -> 12-13k
  - allocations 88-117k -> about 490k

## 3. Where the memory difference between the boots sits
At n8, the memory laps total 6.12 ms/s in boot 1 and 9.01 in boot 2. The difference is 2.89, and **m_visobj**
accounts for more than all of it (4.20 vs 7.75, +3.55). m_sndhitobj goes the other way (0.88 vs 0.04).

m_visobj is `CMemoryManager::update(visual().objects(), true)` (`memory_manager.cpp:145`): for each object a
stalker sees, it is handed to the enemy, item and danger managers. In 1c the higher boot was boot 1; here it is
boot 2. So it follows what the stalkers happen to see in a given boot, not the exe. The memory slope is 0.795 here,
against 0.95 in 1c (0.44 to 1.47).

## 4. Predictions scored
| Item | Predicted (80 %) | Measured | Scored |
|---|---|---|---|
| b_lua slope | 1.2 (0.6 to 1.6) | 1.669 | **wrong**, just above the interval |
| Largest Lua part | state_mgr 0.45 | unreadable | no score |
| Lua parts cover the binder | 70 % | unreadable | no score |
| t_eval slope | 0.85 (0.3 to 1.4) | 0.047 | **wrong**, 18x too high |
| t_eval_rep slope | 0.08 (0 to 0.3) | 0.000 | inside |
| t_lua_act slope | 0.6 (0.2 to 1.2) | 0.312 | inside |
| t_brain share of st_think | 70 % (50 to 90) | 99.6 % | **wrong**: I placed evaluators and actions outside brain(), but they run inside it |
| m_find slope | 0.05 (0 to 0.2) | 0.003 | inside |
| a_alloc slope | 0.25 (0.05 to 1.0) | 0.051 | inside, at the edge |
| Top objects class | CAI_Stalker 2.7 (1.2 to 3.5) | CAI_Stalker 1.533 | right class, inside |
| ClientSend + report explain the net gap | under 30 % | about 100 % | **wrong** |

| Verdict | Probability given | Outcome |
|---|---|---|
| Binder CLOSED | 60 % | candidate, by 0.001: **wrong** |
| Caching CLOSED | 85 % | right |
| Index CLOSED | 95 % | right |
| Allocations CLOSED | 75 % | right |
| Objects FOR A DESIGN READ | 70 % | right |
| Memory FOR A DESIGN READ | 25 % | closed: right |
| Net FOR A DESIGN READ | 30 % | design read: **wrong** |
| At least one BUILD CANDIDATE | 40 % | yes |
| COMPLETE, every item trusted | 65 % | no: the Lua split failed |
| Memory difference in m_visobj | 35 % (my top pick) | m_visobj |

## 5. What follows (for the Overseer to rule; nothing is built)
- **Binder.** It is a candidate only by the fixed 0.3 judgement, and the function to work on is unknown. Before any
  binder code, the overlay fix and one boot pair would name the hot function (or functions). Only the Lua overlay
  changes, with the same exe.
- **Objects and net.** Both are design reads. Their sizes are measured; no lever was named in advance.
  - Objects: CAI_Stalker UpdateCL, and weapon UpdateCL for weapons held by online NPCs.
  - Net: ClientSend, the per-client send at about 1.7 ms/s per player.
- **Closed:** evaluator caching (no repeats exist), the squad index, allocations, and the memory sub-laps.
