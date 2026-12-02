# Registration: step 1 of the measuring stick, the per-phase split of the co-op server (0 to 8 real headless clients)

Written 2026-12-01 before any boot of the new exe. Design: StalkerGameEngine `plan-facts/loadgen-design-2026-12-01.md`.
Overseer GO for the measuring stick and for box runs of the co-op server with clients under the usual gates.

## 0. Limits, first
- MEASURE ONLY, EXPLORATORY. It ranks where the per-player cost goes. It gives no speed-up and no verdict on any
  candidate.
- 0 to 8 real headless clients, all standing in one spot after joining. No combat, no walking, no player scripts
  (this server retires every player's script update after its first call). One save (n1-autosave), wine, this PC.
- Wall time per phase, not CPU time. A slot that waits (the wait for the secondary thread, the limiter sleep) counts
  waiting. Slots nest: each one INCLUDES what it encloses (`sv_update` inside `net_update` inside `framemove`).
- Boot-to-boot spread is large here. On 11-20 the same exe gave n0 of 96 to 166 ms/s of main-thread CPU (fc2 against
  i2). So one boot per arm says little about small differences. Slopes under about 2 ms/s per player are not read.
- The old exe's per-player rise (fc2: 96 -> 222 ms/s) was not linear: most of it came at the first join.

## 1. What is run
- Exe: CI run 46773183260 (R0-DedicatedRecon, DX8 dedicated job), perf/loadgen ee4ca56e6 = renderless-r0 089c3c42
  (the co-op worker's current exe, CI run 44112131745) plus `-coop_svprof` only. sha256 891de65d2787cb5ffe08fb477584f23bf1c7db219756a37c5693c7c09d237207
  (AnomalyDX8.exe from the artifact r0_DX8_dedicated_bin, renamed; DX8 build log: "Build succeeded, 0 Error(s)";
  `strings` finds `-coop_svprof` and the COOP_SVPROF format). Clients run the same exe, without the switch. Copied to `coopload/bin_svprof/`; its DLLs are byte-identical copies of `coopload/bin/`
  (`coopload/bin_svprof.sha256`).
- Driver: `coop_series.sh` unchanged in shape (EXCLUSIVE claim, title and Roblox refusals, trace gate, windows n0a n0b
  n1 n2 n4 n8 of 30 s settle plus 120 s sampled, the N=4 check, ordered stop). New: `COOP_BIN=bin_svprof` (the
  `coop_load.sh` refusals: a known folder name, an exe present, bin a symlink) and the per-window cut of COOP_SVPROF
  lines.
- Three boots, in this order: `sp1` (`-coop_svprof`), `off1` (no extra flag), `sp2` (`-coop_svprof`).
- About 22 min per boot, about 70 min of box time. One retry for the set, only for a death before data.

## 2. Reading
`python3 -I svprof_read.py ../../out/coop_sp1 ../../out/coop_sp2 off=../../out/coop_off1 ref=../../out/coop_fc,../../out/coop_fc2,../../out/coop_i,../../out/coop_i2`
(paths from the StalkerGameEngine root: `out/...`), once, after the three boots.
It prints, per window, the mean ms per second of every slot on the game thread and on other threads, the sampler's
main-thread CPU, and the slope per player from n0 (mean of n0a and n0b) to n8.

Checks, printed, decided before the boots:
- COMPLETE: every window of sp1 and sp2 has at least 20 COOP_SVPROF lines (24 expected). Otherwise exit 3, NO SPLIT.
- INERT (the switch off): off1 has no COOP_SVPROF line; its main-thread CPU per window lies inside the 11-20 range
  of the same windows over fc, fc2, i and i2 (the old exe), widened by 10 % each side. Outside: named, and the split
  is still printed, flagged.
- COVER: on the game thread, `framemove + wait_mt + seqpar_main + ds_sleep` is at least 90 % of `frame`. Otherwise
  the slots miss part of the frame, and that is named.
- The cost of the profiler: sp1 and sp2 main-thread CPU against off1 per window is printed for information. With one
  off boot it is not gated.

What it decides (Overseer's ruling): the slot or slots that carry most of the per-player slope pick the order of
candidates 2 (sv_make, sv_sendupd, sv_relevance), 3 (objects, scheduler, physics, game_events) and 4 (NPC thinking,
which sits in objects and scheduler and in mt_cycle). If no slot carries a slope above 2 ms/s per player in both sp
boots, the answer is "no single phase dominates at 8 players", and step 2 (fake players) is what goes further.

## 3. Predictions
| Item | Prediction |
|---|---|
| Three boots complete, every window with 20 or more lines | 80 % |
| off1 inside the 11-20 range (INERT) | 75 % (the spread across boots is large) |
| COVER at least 90 % | 85 % |
| Main-thread CPU at n8 minus n0, both sp boots, at least 60 ms/s | 75 % (fc2 showed 126) |
| The largest slope among objects / scheduler / sv_make+sv_sendupd+sv_relevance / game_events+cl_receive | objects 35 %, scheduler 25 %, the send path 25 %, events 15 % |
| The send path (sv_make + sv_sendupd + sv_relevance) under 3 ms/s per player at 8 | 70 % (8 clients x one entity walk each is small) |

Weakest: which slot is largest. I have no split at all today.

## 4. Margins
| Bound | Value | Measured | Margin |
|---|---|---|---|
| Server memory cap | 6 GiB | about 1.6 GiB at n0 (11-20) | 3.7x |
| N=4 check | cores 0-1 idle above 70 %, server below 6 GiB, clients below 500 ms/s | passed on 11-20 | as then |
| Lines per window | at least 20 | 24 written by design (120 s / 5 s) | 4 lines |
| Disk | logs a few MB per boot | | large |

## 5. Before the boots
1. CI artifact downloaded into its own folder, sha256 pinned in this file, `strings` finds `-coop_svprof` in it.
2. This file and the driver changes committed. Security SAFE on the engine diff (ee4ca56e6), the exe, `coop_load.sh`,
   `coop_series.sh` and `svprof_read.py`.
3. Then the boots under the gates (EXCLUSIVE claim, title and Roblox yield, quiet queue).
