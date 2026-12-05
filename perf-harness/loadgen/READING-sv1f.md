# Reading: loadgen step 1f, weapons, the loopback send, both planners and the squad scan

Read once, 2026-12-04 23:47:28, `python3 -I tools/sv1f_read.py out/coop_f1 out/coop_f2`, rc 0, reader b43a8fb2. The
stdout is `out/sv1f_reading_stdout.txt` (87 lines, stderr empty). The registration is `PREREG-sv1f.md` (492abc28, pin in
section 7, time erratum beside it); nothing in it changed. Exe b4890cca (CI run 47475111505), Security SAFE 9bf08f8,
VERIFIED 164d862.

## 0. Limits, first
- **n = 2 boots**, one save, no spread. The boots differ a lot on the network side: net_update's slope is 2.63 in f1
  and 6.39 in f2, and f2 exported 46.5 M objects in the n8 window against 32.3 M in f1. The weapon numbers agree to 1 %.
- Every "implied gain" is an upper bound or an estimate, as the registration says. None is a promised gain.
- W1's number is the time of recomputes done on an already-fresh skeleton. That recompute draws `::Random`, so
  skipping it is not behaviour-preserving as it stands (see DESIGNREAD-weapons-clientsend.md, W1 and W2).
- P3 sits on the line: 0.450 in f1 (under), 0.672 in f2 (over), mean 0.561.
- A Lua change ships in the play pack and needs Caden's OK.

## 1. Completeness, calibration, trust
- Both boots rc 0, 23:11:40 to 23:47:21, one EXCLUSIVE claim, released. No GPU or NVML death; the retry was not used.
  9 RETIRED lines and 18 Lua errors per boot, as in 1d and 1e (light_gem_mcm:22 and ui_hud_dotmarks:5659, both HUD
  scripts with no HUD on a server).
- Overlay loaded in both: "on, 25 keys, calibration 0.133 us per wrapped call, cal_probe 3 per binder update".
- **Calibration: ok.** Engine lines failing k_wx / w_fresh / bw_ubi: 0. Overlay lines failing cal_probe / scan /
  squad counts: 0. (pass + search) / updates = 1.00000 for both planners. Binder call rate Lua / engine 0.990 to 1.007.
  strstr bench 9555 to 9750 ps.
- **Trust: ok** in all 12 windows (clsend parts 0.998 of the whole; calc / xform 0.94 to 0.97).

## 2. Slopes (ms/s per player, f1 / f2, mean)
| Item | f1 | f2 | Mean |
|---|---|---|---|
| objects | 3.739 | 4.465 | 4.102 |
| net_update | 2.633 | 6.389 | 4.511 |
| n_clsend | 1.735 | 4.442 | 3.088 |
| n_export | 0.329 | 0.598 | 0.464 |
| n_send (contains n_import) | 1.402 | 3.840 | 2.621 |
| n_import | 1.398 | 3.836 | 2.617 |
| n_lockwait | 0.000 | 0.000 | 0.000 |
| w_xform | 1.503 | 1.560 | 1.532 |
| w_calc | 1.456 | 1.513 | 1.484 |
| w_fresh | 0.628 | 0.632 | 0.630 |
| t_brain | 2.087 | 2.906 | 2.496 |
| p_act_t (Think re-check loop) | 1.596 | 2.302 | 1.949 |
| p_srch_t | 0.043 | 0.053 | 0.048 |
| b_lua | 1.684 | 2.255 | 1.970 |
| lua state_mgr | 0.698 | 1.022 | 0.860 |
| p_act_b (state_mgr re-check loop) | 0.450 | 0.672 | 0.561 |
| p_srch_b | 0.038 | 0.066 | 0.052 |
| bw_b | 0.184 | 0.328 | 0.256 |
| lua squad | 0.373 | 0.448 | 0.411 |
| lua sq2_get_entity | 0.126 | 0.142 | 0.134 |
| lua sq2_target_scan | 0.000 | 0.000 | 0.000 |

At n8 the Think planner searched in 1.9 % / 1.5 % of updates and re-checked 17.4 / 17.3 evaluators per update. The base
planner searched in 8.6 % / 9.9 % and re-checked 19.4 / 19.1. Parented share of exported objects at n8: 0.708.

## 3. Decisions (registered rules, line 0.5)
| Item | Implied | Verdict |
|---|---|---|
| W1 redundant skeleton recompute | 0.630 | OPEN, for the Overseer |
| L1 cache the facelog strstr | 0.010 | CLOSED |
| L3 parented-item fast path | 1.090 (f1 0.61, f2 1.57) | FOR A DESIGN READ |
| L4 lock batching | 0.000 | CLOSED |
| P1 Think evaluator caching | 0.033 | CLOSED |
| P2 Think re-check loop | 1.949 | FOR A DESIGN READ |
| P3 state_mgr re-check loop | 0.561 | OPEN, for the Overseer |
| P4 best_weapon in the binder | 0.256 | CLOSED |
| S1 squad entity index | 0.134 | CLOSED |
| S2 squad target scan | 0.000 | CLOSED |

What this says in plain words:
- The loopback send is almost all import: the server spends 2.6 ms/s per player re-reading its own export. 71 % of the
  exported objects are parented items. That is the largest single named cost so far.
- The Think planner's cost is the re-check loop (1.95), not the search (0.05). Caching search-time evaluators (P1) is
  dead for good.
- Lock waiting is zero; the facelog strstr costs 9.6 ns a call.

## 4. Witness: afterFirstUpdate (no line)
- `db.actor` exists and `afterFirstUpdate` is set in both boots (first seen at t=18785 and t=18350).
- At n8: 0 locked and 5437 / 7451 unlocked squad updates; 0 scans.
- **No co-op bug here.** The flag is set on the dedicated server, so the squad retry lock works as in single player.
- Outside the registered reading, to check the scan probe was live: over each whole boot the scan ran 5 and 4 times
  (first form only, never nil, about 0.35 ms each), with 30820 and 41443 unlocked squad updates and none locked.

## 5. Predictions scored
15 of 22 point predictions fell inside their 80 % interval, so the intervals were too narrow.

Wrong:
- p_act_t: guessed 0.9 (0.3 to 1.6), got 1.949. Wrong by a factor of two.
- n_send 0.8 and n_import 0.6: got 2.62 and 2.62. I had the split backwards; export is the small part (0.46 against 0.9).
- n_clsend "as 1d" 1.7 (1.4 to 2.0): got 3.09. f1 matched 1d (1.735); f2 did not (4.442).
- strstr 60 ns: got 9.6 ns.
- Think updates that searched 15 %: got 1.7 %. p_srch_t 0.3: got 0.048.
- sq2_target_scan 0.15: got 0.000.

Right: w_fresh 0.6 (0.630), w_xform, w_calc, k_calc, n_export, n_lockwait, facelog rate, parented share, p_act_b 0.45
(0.561), p_srch_b, bw_b (0.256, inside but high), re-check evaluations, sq2_get_entity, scans per squad update.

Outcomes: calibration and trust passed (60 %). P1 CLOSED (OPEN 10 %). P2 design read (75 %). P3 OPEN (40 %). P4 CLOSED
(OPEN 5 %). S1 CLOSED (OPEN 3 %). afterFirstUpdate set (65 %).

## 6. Next, pending the Overseer's ruling
- Design reads, no engine code: L3 (why the server imports its own export, and what a parented item needs from it) and
  P2 (what the Think planner's 17 re-checks per update are, and which can be proven unchanged).
- The f1 / f2 network gap needs an explanation before any L3 number is quoted as a gain.
