# Erratum: what "off = stock", "is stock" and "equals stock" were shown for (2026-11-29)

Ordered by the Overseer after the r2 re-read (`s4d2/r2_reread.txt`). No record is edited; this file stands beside
them and narrows their short summaries.

## The narrowing

Every "off = stock", "sim_tick 0 is the stock engine", "switch off equals stock" and "fixed tick equals stock in
A-Life" result in this folder was read with `tools/counters_diff.py`. Its exact count C covers:

- every line of the A-Life random stream, and
- the update counts of objects and squads that are OFFLINE in both runs,

at three checkpoints, in the serial test mode (`-det_mode`). Objects online in either run and the shared (online)
script random stream are printed as "informational" and never counted.

So each of those summaries reads, in full: **"equal to stock in OFFLINE A-Life, in the serial test mode, at the
checkpoints read"**. None of them shows that online NPC state (positions, bones, held items, enemies, inventory)
equals stock. That has not been shown for any build.

## Why this is known now

`s4d2/r2_reread.txt`: two stock runs of the same exe, save and switches differ from each other in 38.3 % of
entity-updates in online outputs and 75.2 % in start state, from the first update that lists entities. The same four
runs give C = 0 on every pair (exploratory read). Online state does not repeat in this harness even stock against
stock, so no exact online comparison with stock was ever possible. The limit was already written down in
`s4d2/PREREG-s4d2-npc-pose-DRAFT.md` section 0; the short summaries did not carry it.

## Records whose summaries are narrowed

| Record | Summary as written | Reads now |
|---|---|---|
| `PREREG-S2-simtick-2026-11-25.md` sections 2, 9, 10, summary line 439 | "off = stock", "switch off = stock is proven in the serial test mode" | offline A-Life only; had a stock-vs-stock control (A1) |
| `PREREG-S2-4a-view-every-frame-2026-11-26.md` section 2 | "off = stock" | offline A-Life only |
| `PREREG-S2-4b-objects-between-ticks-2026-11-26.md` section 2 | "off = stock" | offline A-Life only |
| `PREREG-S2-4c-hands-animation-and-input-2026-11-26.md` section 2 | "off = stock" | offline A-Life only |
| `s4d1/PREREG-s4d1-leftovers-build1-2026-11-28.md` section 3 and its result | "off = stock"; three stock runs equal | offline A-Life only |
| `s4b/S2-sim-tick-plan-copy-2026-11-26.md` lines 40, 95, 97 | "off = stock PASS 4/4" | offline A-Life only |
| `s4d1/reread-k23/k23_reading.txt` (ALL_ZERO) | K 2/3 lever runs equal stock | offline A-Life only (its registration says so) |
| `s4d2/RULE-ONE-SWEEP-2026-11-29.txt` lines 23, 37, 41 | "every switch off equals stock result: unaffected", "sim_tick 0 is the stock engine: stands", "fixed tick equals stock in A-Life" | stand for offline A-Life only; online: not shown |

The call-pattern checks of 4a (V2: camera calls = actor updates = updates = frames) are counts inside one run and
are not affected.

## What is not weakened

The offline results themselves, with their controls. The code-reading arguments that the off path is the stock
call. Timing results (they do not rest on equality).
