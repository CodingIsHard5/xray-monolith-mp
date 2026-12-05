# Registration: loadgen step 1g, the loopback import split, with a zero-client arm

Written 2026-12-05, before the build is downloaded or run. Ordered by the Overseer (rulings on the 1f reading): "Step
1g: GO under the usual flow ... Register an expected value for each of lookup / check / read before the run. Add a
zero-client arm, so the fixed cost is measured directly and not inferred."

## 0. Limits, first
- n = 2 boots, one save, clients joining where the save puts them. In 1f the first client's join moved the export set by
  120 objects per frame in one boot and 1460 in the other (NOTE-sv1f-network-gap.md). So per-player slopes on the
  network side are not trusted here, and the decision uses the zero-client windows only.
- The split is timed on 1 object in 61 and scaled up. A timed object pays for clock reads, which may also cool the
  cache for the next lap. The empty lap (i_cal) is subtracted, but the estimate is still an estimate.
- An implied gain is the whole cost of the check. The two result-identical fixes can remove at most that.
- This build has probe counters in the import loop, so its n_import is not comparable to 1f's to better than a few
  percent. Any later gain is measured against this build's own baseline, as the Overseer ruled.

## 1. Question
Of the server's loopback import (38.6 ms/s with zero clients in 1f), how much is: the entity lookup; the co-op body
check (`xr_enet::enabled()`, a strstr on the command line, then `smart_cast` to the actor class); and the read itself?

## 2. Build and probes (engine perf/loadgen-1g, 1c35d08b3, on top of 1f's 5663bfc03; measure only)
`xrServer::Process_update`, game thread, only under `-coop_svprof`:
- counts for every object: `imp_objs`, `imp_sz1` (chunk of 0 or 1 byte), `imp_body` (refused by the check),
  `imp_noent`, `imp_calls`;
- 1 object in 61 is timed with consecutive laps: `i_cal` (an empty lap), `i_lookup` (`ID_to_entity`), `i_en`
  (`E && xr_enet::enabled()`), `i_cast` (the rest of the check), `i_read` / `i_read1` (net_Ready + UPDATE_Read + the
  size check, by chunk size). `imp_samp` and `imp_samp_sz1` count the timed objects;
- the body check is the same expression, split at its first `&&`. No other statement moved;
- a bench of `strstr(Core.Params, "-xrnet_udp")`, 3 x 20000 calls, printed as `udp_ps_a/b/c`.
CodeRabbit on 1c35d08b3: no findings.

## 3. Run
`COOP_BIN=bin_sv1g tools/coop_set.sh g1:-coop_svprof g2:-coop_svprof` (two boots, one EXCLUSIVE claim, headless, wine,
server on cores 2,3). No class split and no Lua overlay, so the baseline is clean. **Zero-client arm:** the n0a and n0b
windows of each boot (about 2 minutes each with nobody connected), read on their own.
Read ONCE: `python3 -I tools/sv1g_read.py out/coop_g1 out/coop_g2`, stdout to `out/sv1g_reading_stdout.txt`.
At most one retry of a failed boot; a GPU or NVML death is held and reported, not retried.

## 4. Gates (in order; the first failure stops the reading)
| Gate | Test | On failure |
|---|---|---|
| COMPLETE | per window of both boots, at least 20 `COOP_SVPROF2` lines with every 1g slot and count | rc 3 |
| CALIBRATION, known counts, every line | calls(i_cal) = calls(i_lookup) = calls(i_en) = calls(i_cast) = imp_samp; imp_samp - imp_body - imp_noent <= calls(i_read) + calls(i_read1) <= imp_samp; calls(i_read1) <= imp_samp_sz1 | rc 4 |
| CALIBRATION, per window | imp_objs / exp_objs in 0.98-1.02 (the export is sent and imported in the same frame); 61 x imp_samp / imp_objs in 0.99-1.01 | rc 4 |
| CALIBRATION, per boot | the three bench batches nonzero, max/min <= 1.5 | rc 4 |
| TRUST, per window | i_cal per timed object between 5 and 500 ns; sum of the five estimates / n_import in 0.60-1.20; n_import <= n_send x 1.02 | rc 4 |

Estimate of a part X, ms/s: (X - i_cal x calls(X) / calls(i_cal)) x imp_objs / imp_samp.

## 5. Decision rule
On absolute ms/s with zero clients (mean of n0a and n0b, then the mean of the two boots), as the Overseer ruled
("Judge it on absolute ms/s"):
- check = est(i_en) + est(i_cast). **5.0 or more: BUILD CANDIDATE, for the Overseer's ruling.** 1.0 to 5.0: OPEN for the
  Overseer. Under 1.0: CLOSED.
- The thresholds are mine: 5.0 ms/s is ten player-lines; 1.0 is two.
- No lever code until the Overseer rules on the numbers. Only the two result-identical fixes are in scope (hoist
  `enabled()`, cheap virtual test before the cast), proved by an empty diff.
The lookup and the read are reported without a line.

## 6. Predictions (zero clients, ms/s, mean of the boots)
| Item | Point | 80 % interval |
|---|---|---|
| n_import | 37 | 33 to 43 |
| Objects imported per second | 246 thousand | 235 to 260 |
| Share of 0-or-1-byte chunks | 0.62 | 0.45 to 0.72 |
| est lookup | 10 | 3 to 18 |
| est enabled() (i_en) | 2 | 0.7 to 5 |
| est cast (i_cast) | 14 | 4 to 25 |
| est read (chunks over 1 byte) | 7 | 2 to 15 |
| est read1 | 1.5 | 0.4 to 5 |
| Sum of estimates / n_import | 0.90 | 0.70 to 1.10 |
| Lap clock per timed object | 40 ns | 15 to 150 ns |
| udp strstr bench | 6 ns | 2 to 15 ns |
| Bench x objects per second | 1.5 | 0.5 to 3.7 |
| imp_body at zero clients | 0 | 0 to 200 per window |

| Outcome | Probability |
|---|---|
| COMPLETE, CALIBRATION and TRUST all pass | 55 % (risks: the sum-of-estimates band; imp_objs not equal to exp_objs for a reason I have not seen) |
| check >= 5.0 (BUILD CANDIDATE) | 70 % |
| check 1.0 to 5.0 | 25 % |
| check < 1.0 | 5 % |

## 7. Reader
`sv1g_read.py`, selftest `python3 -I sv1g_read.py selftest`: 14 of 14 (each verdict branch, CRLF and LF, each
calibration and trust failure). Realcheck on 1f's real bytes: rc 3, because those lines have no 1g slots.
The pin (exe, reader, coop_load.sh hashes; Security's review) is appended as section 8 before the run.

## 8. Pin (appended 2026-12-05 00:29:01, from `date`; before any boot)
- CI run 47482032049 (R0-DedicatedRecon on perf/loadgen-1g, head 1c35d08b3f5fa477af0992841d2dc1602fa9d9e0): success.
- `coopload/bin_sv1g/OurDedicatedDX8.exe` sha256 18da3eba200ecd0bf265198b0fb6b74d28ad709417c7a01756d1435901cb77ee
  (byte-equal to the artifact's `r0_DX8_dedicated_bin/_build/_game/bin_dbg/AnomalyDX8.exe`); pdb 2f72b653. Seven
  support files copied from bin_sv1f. Folder list: `coopload/bin_sv1g.sha256`.
- `strings` finds i_lookup, i_cast, i_read1, imp_samp_sz1 and udp_ps_a in the exe.
- Reader `sv1g_read.py` a2342792bedfd4efa9ba29803ded72861c8a89ae44deeaf2272596c8f2cc14ac.
- `coop_load.sh` 24790e47fd0c37caa59be8b8036b4cde96a625b4d9f36b8d72cfd07aa99ef32e (whitelist gains bin_sv1g; nothing else).
- `coop_set.sh` 19f53bea and `coop_series.sh` 5a233b0b: unchanged.
- Sections 0 to 7 are unchanged from commit ccc0db91c.
