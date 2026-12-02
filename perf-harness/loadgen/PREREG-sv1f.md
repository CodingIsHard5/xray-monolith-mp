# Registration: loadgen step 1f, the weapon bone recompute and ClientSend's split (one build, one boot pair)

Written 2026-12-02 before the build and any 1f boot. Ordered by the Overseer after the design reads (88c8745c7). The
order was one measurement build after the 1e reading, with an UpdateXForm sub-timer and ClientSend sub-laps. The build
carries no candidate code: L1 does not ride along. W1 stays held until the sub-timer shows how much of UpdateXForm is
the redundant recompute; under 0.5 ms/s per player it closes without code. W2 goes on the Caden list.

## 0. Limits, first
- **n = 2 boots**, one save, clients joining where the save puts them. Slopes run from n0 (mean of n0a and n0b) to
  n8, over 6 windows per boot. No spread.
- **w_fresh is an upper bound for W1.** It times the forced recomputes of a skeleton already computed at the same
  `dwTimeGlobal`. It does not check that the bone inputs were unchanged, which W1 would need. W1 also keeps the RNG
  draw and the cache writes, so it can save at most this time, and likely less.
- **The strstr cost comes from a bench, not from the real calls.** Timing each call would cost more than the call
  itself. The bench runs 3 x 20000 calls on the game thread at the first report, with cache-warm and identical
  arguments. The real calls may be colder. The reading multiplies the bench's median by the counted calls.
- The probes cost time inside what they measure: two clock reads per bone compute, per UpdateXForm, per export batch
  and per send. Nothing is subtracted.
- The scheduler ran on its budget at n8 in 1b-1d, so the n8 times understate demand.

## 1. What is built
- Engine branch `perf/loadgen-1f` from 1d's e2fe18644:
  - 7b8882148: the probes;
  - 6951226cd: the CodeRabbit follow-up, where the `-1` slot sentinel skips the clock.
- Everything is gated by `-coop_svprof`. With it off, each probe is one load and one branch.
- Slots, all on the `COOP_SVPROF2:` line after the 1d ones:

| Slot | What it times |
|---|---|
| w_xform | `CWeapon::UpdateXForm` past its per-frame guard |
| w_calc | inside w_xform: the forced `CalculateBones_Invalidate` + `CalculateBones(TRUE)` pair |
| w_fresh | inside w_calc: the forced compute when the skeleton had already been computed at this `dwTimeGlobal` |
| k_calc | every `CKinematics::CalculateBones` past its same-time early out, from any caller |
| n_export | inside n_clsend: `Objects.net_Export` |
| n_send | inside n_clsend: `Send()` of each M_UPDATE packet (the loopback to `OnMessageSync`) |
| n_lockwait | inside n_send: `OnMessageSync` waiting for `csMessage` |
| n_import | inside n_send: `Process_update` |

- Counts: w_calcs, k_wx, w_fresh, exp_objs, exp_parented, exp_bytes, facelog (both strstr sites), plus
  facelog_ps_a/b/c from the bench.
- How the freshness flag works:
  - Under a context bit, which is set only on the game thread with profiling on, `CalculateBones_Invalidate` notes
    whether `UCalc_Time` already equalled the current time.
  - The compute reads that note and clears it. Nothing else reads it.
  - The CustomMonster count line sits above an unbraced `if`, not under it. The repo's pre-commit hook refused my
    first placement.

## 2. What is run
`COOP_BIN=bin_sv1f tools/coop_set.sh f1:-coop_svprof,-coop_svclass f2:-coop_svprof,-coop_svclass`
- One EXCLUSIVE claim, using the 1b-1e series.
- `-coop_svclass` stays on so the weapon classes' UpdateCL prints beside w_xform. That is information only.
- Gates as in 1e. One retry, only for a death before data. A GPU or NVML death is held and reported, and does not use
  the retry.

## 3. Reading
`python3 -I tools/sv1f_read.py out/coop_f1 out/coop_f2`, once, after both boots. Checks run in order, and the first
failure stops the reading:

| Step | Check | Fail |
|---|---|---|
| COMPLETE | at least 20 `COOP_SVPROF` lines and 20 `COOP_SVPROF2` lines with every 1f slot and count, per window of both boots | rc 3 |
| CALIBRATION | in every `COOP_SVPROF2` line, k_wx = w_calcs exactly (each forced pair yields exactly one compute past the early out), and the w_fresh count is at most w_calcs. The strstr bench's three batches are nonzero, with max/min at most 1.5, in each boot | rc 4 |
| SUM / TRUST | per window: (n_export + n_send) / n_clsend in 0.95-1.05; n_lockwait + n_import at most n_send x 1.02; w_fresh at most w_calc x 1.02; w_calc at most w_xform x 1.02 | rc 4 |

**Rules** (mean of the two boots, in ms/s per player; the line is 0.5):

| Item | Implied gain | At or above 0.5 | Under 0.5 |
|---|---|---|---|
| W1 | slope(w_fresh), the upper bound | OPEN, for the Overseer | **CLOSED without code** |
| L1 | slope(facelog calls per s) x the bench's median cost per call | BUILD CANDIDATE | CLOSED |
| L3 | 0.5 x slope(n_export + n_import) x the parented share of exported objects at n8 | FOR A DESIGN READ | CLOSED |
| L4 | slope(n_lockwait), the upper bound | FOR A RULING | CLOSED |

- `sv1f_read.py selftest`: 13 of 13, covering each branch.
- Realcheck on 1d's real bytes: rc 3, because those lines have no 1f slots.

## 4. Predictions (slopes in ms/s per player, mean of the boots)
| Item | Point | 80 % interval |
|---|---|---|
| w_xform | 1.2 | 0.6 to 1.6 |
| w_calc | 1.1 | 0.5 to 1.5 |
| w_fresh (W1) | 0.6 | 0.2 to 1.2 |
| k_calc | 2.0 | 1.0 to 3.5 |
| n_clsend (as 1d) | 1.7 | 1.4 to 2.0 |
| n_export | 0.9 | 0.4 to 1.3 |
| n_send | 0.8 | 0.3 to 1.2 |
| n_import | 0.6 | 0.2 to 1.0 |
| n_lockwait | 0.02 | 0 to 0.1 |
| facelog calls per s per player | 1500 | 500 to 5000 |
| strstr cost per call | 60 ns | 30 to 200 ns |
| Parented share of exported objects at n8 | 0.55 | 0.3 to 0.75 |

| Outcome | Probability |
|---|---|
| CALIBRATION and TRUST pass | 75 % (the risk is the k_wx exactness: a bone callback computing another skeleton under the bit would break it) |
| W1 OPEN (w_fresh at least 0.5) | 55 % |
| L1 BUILD CANDIDATE | 5 % |
| L3 FOR A DESIGN READ | 35 % |
| L4 FOR A RULING | 3 % |

Weakest: w_fresh. I don't know whether the stalker computes its own bones before its weapons in the same tick on the
server.

## 5. Margins
| Bound | Value | Expected | Margin |
|---|---|---|---|
| Lines per window | at least 20 | 24 | 4 |
| `COOP_SVPROF2` line | Log, no cut | about 1.4 kB | |
| strstr bench spread | max/min at most 1.5 | about 1.1 | |
| Claim | 30 min per boot plus 10 | about 17.5 min per boot | 1.7x |

## 6. Before the boots
1. CodeRabbit on the engine diff, with fixes in (done: two questions on the `-1` sentinel, answered by 6951226cd).
2. Tell the Overseer, then CI (R0-DedicatedRecon on `perf/loadgen-1f`). The artifact goes in its own folder,
   `coopload/bin_sv1f/`, with its sha256 appended here. `strings` must find `w_fresh` and `n_lockwait`.
3. `coop_load.sh` whitelists `bin_sv1f`, the one change. At that edit, also take Security's `cp --remove-destination`
   nit.
4. Committed. Security SAFE on:
   - the engine diff (e2fe18644 to the pinned commit);
   - the exe;
   - `coop_load.sh`;
   - `sv1f_read.py`;
   - this file.
5. Then the set, under the gates.
