# Registration: loadgen step 1e, the binder's Lua time named by function (one boot pair, same exe as 1d)

Written 2026-12-02 before any 1e boot. Ordered by the Overseer after the 1d reading (36701b2f5). In 1d the binder
came out at 0.501 against the 0.5 line, from the fixed 0.3 x b_lua alone; the Overseer ruled that a tie, not a
candidate. 1d's per-function split printed no numbers: this build's Lua `printf` fills only `%s`.

The orders were:
- fix the overlay's format;
- calibrate the fixed printf first: a known function with a known call count must appear with that count;
- run one boot pair on the same exe;
- **rule: the binder becomes a candidate only if one named function carries at least 0.5 ms/s per player on its
  own.**

## 0. Limits, first
- **n = 2 boots**, one save, clients joining where the save puts them. Slopes run from n0 (the mean of n0a and n0b)
  to n8, over 6 windows per boot. There is no spread.
- The split wraps 11 functions and one callback name, and times them only inside the stalker binder update. A
  function called through a local alias is not seen. Time in unwrapped code is printed as "rest (not wrapped)". The
  rest cannot make the binder a candidate, because it names no function.
- Nested wrapped calls would count twice in the parts. The parts sum must stay at most binder_total x 1.02.
- The probe costs time: two timer calls per wrapped call, about 0.4 us each. The calibration probe adds 3 empty
  wrapped calls per binder update. Neither is subtracted, and both are small next to about 150 us per binder update
  at n8 in 1d.
- The scheduler ran on its budget at n8 in 1b-1d, so the n8 times understate demand.

## 1. What changed, and the desk test
- `zz_eperf_luaprof.script`:
  - Every line is built with `string.format` and printed as `printf("%s", line)`. That is the pattern
    `zz_eperf_svbinder.script` uses, and its lines print correctly in real server logs. The lines contain no `%`.
  - New: `cal_probe`, an empty function local to the overlay, is called exactly 3 times inside every binder update,
    after the binder timer starts. It touches no game state.
  - Nothing else changed: the wraps, the gating and the error repair are the same.
- Desk test: lua5.1 with a stub that copies this build's `printf` (it fills `%s` by position and leaves other
  specifiers as they are).
  - The **old** overlay under the stub prints `win_ms=%d | 5005 | err=%d cal_us=%.3f`. That is the shape of 1d's real
    server log line (`win_ms=%d | 5062 | ...`), so the stub reproduces the real failure.
  - The **fixed** overlay under the stub prints full lines, for example:
    `~ COOP_SVPROF_LUA: win_ms=5005 | binder_total=1.593/385 cal_probe=0.045/1155 sound=0.388/385 ... | err=0 cal_us=0.401`.
    cal_probe calls equal 3 x binder_total calls, and `sv1e_read.read_win` parses the line.
- Same exe: `coopload/bin_sv1d` (738116bf...cf28, CI 46865753457), so no build is needed. `coop_load.sh` is
  unchanged (9808adec) and copies the overlay on every server start.

## 2. What is run
`COOP_BIN=bin_sv1d tools/coop_set.sh e1:-coop_svprof,-coop_luaprof e2:-coop_svprof,-coop_luaprof`
- One EXCLUSIVE claim for both boots, running the 1b-1d series (n0a n0b n1 n2 n4 n8).
- `-coop_svclass` is dropped: the objects split is not read here.
- The gates are as in 1d. One retry, only for a death before data. A GPU or NVML death is held and reported, and
  does not use the retry.

## 3. Reading
`python3 -I tools/sv1e_read.py out/coop_e1 out/coop_e2`, run once, after both boots. The checks apply in order, and
the first one that fails stops the reading:

| Step | Check | On failure |
|---|---|---|
| COMPLETE | at least 20 `COOP_SVPROF2` lines and 15 readable `COOP_SVPROF_LUA` lines (with binder_total) in every window of both boots | rc 3, nothing reads |
| CALIBRATION, known count | in every Lua line, cal_probe calls = 3 x binder_total calls, exactly | rc 4, nothing reads |
| CALIBRATION, known function | per window, the overlay's binder call rate is within 0.95-1.05 of the engine's b_lua call rate (an independent C++ count of the same function), and its binder time is between 0.75 and 1.02 of b_lua | rc 4, nothing reads |
| TRUST | per window, the named parts sum to at most binder_total x 1.02 | rc 4, nothing reads |
| **RULE** | the top named function's slope, as the mean of the two boots, is at least **0.5 ms/s per player** on its own | under 0.5: **binder CLOSED**; at or above: **BUILD CANDIDATE** (that function) |

- `sv1e_read.py selftest`: 13 of 13, covering every branch, including a mean of exactly 0.5.
- Realcheck on 1d's real bytes: rc 3 (no readable Lua lines), as expected.
- A candidate is only something to look at. Any change to binder Lua ships in the play pack, so it needs Caden's OK,
  and a change must be shown result-equal.

## 4. Predictions (slopes in ms/s per player, mean of the boots)
| Item | Point | 80 % interval |
|---|---|---|
| b_lua (engine), as in 1d | 1.67 | 1.4 to 1.9 |
| state_mgr | 0.40 | 0.15 to 0.8 |
| cb_npc_on_update (5 GAMMA subscribers plus stock) | 0.30 | 0.05 to 0.7 |
| squad | 0.12 | 0 to 0.4 |
| sound | 0.15 | 0.03 to 0.4 |
| meet | 0.12 | 0.02 to 0.35 |
| light, invul, logic_switch, combat_type, doors, death_items (each) | under 0.05 | |
| rest (not wrapped) | 0.35 | 0.1 to 0.8 |

| Outcome | Probability |
|---|---|
| CALIBRATION and TRUST pass | 80 % |
| Binder BUILD CANDIDATE (one function at least 0.5) | 25 % |
| The top function is state_mgr | 55 % (cb_npc_on_update 30 %, other 15 %) |

Weakest: the callback and the unwrapped rest. I have no timing of GAMMA's subscribers.

## 5. Margins
| Bound | Value | Expected | Margin |
|---|---|---|---|
| Lua lines per window | at least 15 | 23-24 (1d) | 8 |
| Lua line length | Msg cut at 2048 | about 350 chars (13 keys) | 5x |
| Overlay time vs b_lua | 0.75 to 1.02 | about 0.95 (luabind dispatch outside the Lua wrapper) | 0.2 below, 0.07 above |
| Claim | 30 min per boot plus 10 | 1d boots took about 17.5 min | 1.7x |

## 6. Before the boots
1. Committed. Security SAFE on `zz_eperf_luaprof.script`, `sv1e_read.py` and this file.
2. Install the overlay to `harness/zz_eperf_luaprof.script` and the reader to `tools/sv1e_read.py`. Security verifies
   the install.
3. Then the set, under the gates and the claim.
