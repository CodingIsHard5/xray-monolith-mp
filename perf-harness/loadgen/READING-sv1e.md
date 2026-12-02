# Reading: loadgen step 1e, the binder's Lua time named by function

Read once, 2026-12-02 07:34:20, `python3 -I tools/sv1e_read.py out/coop_e1 out/coop_e2`, rc 0. The stdout is
`out/sv1e_reading_stdout.txt`. The registration is `PREREG-sv1e.md` (362edd7c); nothing in it changed. The box rebooted
at 07:35, after the set had ended and the reading had run. The files are intact.

## 0. Limits, first
- **n = 2 boots**, one save, clients joining where the save puts them. No spread. The boots differ: at n8 the binder
  ran 122.8 times a second in e1 and 96.0 in e2, and b_lua's slope is 2.25 against 1.71.
- A function's time includes everything it calls, C++ included, plus two timer calls per wrapped call (0.13 us
  each).
- A candidate is something to look at, not a promised gain. state_mgr's 0.87 is its whole cost, and a result-equal
  change can only remove part of it.
- Any change to binder Lua ships in the play pack, so it needs Caden's OK.

## 1. Completeness, calibration, trust
- Both boots ran with rc 0, and there were no GPU or NVML deaths. Each boot printed 9 RETIRED lines and 18 Lua
  errors, as in 1d. The retry was not used, and the claim was released.
- The new overlay loaded in both boots: "on, 14 keys, calibration 0.127 us per wrapped call, cal_probe 3 per binder
  update".
- COMPLETE: 23-24 readable Lua lines and 24 `COOP_SVPROF2` lines in every window.
- **Calibration, known count:** cal_probe = 3 x binder calls in every line (0 mismatches of 286).
- **Calibration, known function:** in every window, the overlay's binder call rate is 0.990 to 1.003 of the engine's
  own count, and its binder time is 0.972 to 0.985 of the engine's b_lua.
- Trust: the named parts are 0.939 to 0.949 of binder_total in every window.

## 2. Result (slopes in ms/s per player, boot 1 / boot 2, mean)
| Function | Boot 1 | Boot 2 | Mean |
|---|---|---|---|
| b_lua (engine) | 2.251 | 1.711 | 1.981 |
| binder_total (overlay) | 2.214 | 1.678 | 1.946 |
| **state_mgr** (`state_mgr.state_manager:update`) | 0.953 | 0.781 | **0.867** |
| squad (`sim_squad_scripted:update`, commanders only) | 0.547 | 0.380 | 0.464 |
| cb_npc_on_update (the callback's subscribers) | 0.299 | 0.191 | 0.245 |
| rest (not wrapped) | 0.111 | 0.085 | 0.098 |
| meet | 0.068 | 0.055 | 0.061 |
| light | 0.060 | 0.047 | 0.054 |
| combat_type | 0.055 | 0.047 | 0.051 |
| invul | 0.049 | 0.040 | 0.045 |
| door_open | 0.050 | 0.031 | 0.040 |
| door_close, logic_switch, sound, death_items | | | 0.010 or less each |

**Verdict by the registered rule: binder Lua is a BUILD CANDIDATE, and the named function is state_mgr at 0.867.** It
is above 0.5 in both boots. No other function reaches 0.5 on its own. squad is the next at 0.464, with 0.547 in boot 1.
state_mgr, squad and the callback together are 81 % of the binder.

## 3. Predictions scored
| Item | Predicted (80 %) | Measured | Scored |
|---|---|---|---|
| b_lua | 1.67 (1.4 to 1.9) | 1.981 | **wrong**, above |
| state_mgr | 0.40 (0.15 to 0.8) | 0.867 | **wrong**, above |
| cb_npc_on_update | 0.30 (0.05 to 0.7) | 0.245 | inside |
| squad | 0.12 (0 to 0.4) | 0.464 | **wrong**, 4x too low |
| sound | 0.15 (0.03 to 0.4) | 0.003 | **wrong**, 50x too high |
| meet | 0.12 (0.02 to 0.35) | 0.061 | inside |
| the small ones, each under 0.05 | | light 0.054 and combat_type 0.051 are just over | mostly right |
| rest (not wrapped) | 0.35 (0.1 to 0.8) | 0.098 | **wrong**, just below |

| Outcome | Probability given | Result |
|---|---|---|
| CALIBRATION and TRUST pass | 80 % | passed |
| Binder BUILD CANDIDATE | 25 % | candidate: I leaned the wrong way |
| The top function is state_mgr | 55 % | state_mgr |

Five of the seven values with an interval fell outside it. My model of where the binder's time goes was poor: I
spread it too evenly. It is concentrated in the state manager and the squad update.

## 4. What follows (for the Overseer to rule; nothing is built)
- A paper read of `state_mgr.state_manager:update` (and `sim_squad_scripted:update`, which missed the line by 0.04): what
  it computes on every update, and what could be skipped or cached with the same result. Then a proposal with a gain,
  a risk and a det-gate plan.
- The 1f measurement build is drafted and waiting: engine branch `perf/loadgen-1f` 6951226cd (local), `sv1f_read.py`
  and `PREREG-sv1f.md`. CI has not been started.
