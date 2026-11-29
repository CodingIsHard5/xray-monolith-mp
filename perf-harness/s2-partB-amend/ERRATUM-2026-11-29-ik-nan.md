# Erratum, 2026-11-29: the render-only-frame IK NaN

The recorded result in this folder is not edited. This file says what is weakened and why.

**What is weakened:** S2 part B: the costs of the gated arms (t30, t50, t60) measured against stock.

**Why:** On a render-only frame the fixed tick sets `Device.fTimeDelta = 0`. The stock leg IK divides by it and
keeps NaN in an NPC's IK state: the root bone's height, every bone and the weapon the NPC holds become NaN, on that
frame and on later ticks. Present in every fixed-tick exe since the first prototype (commit 81e0b8fd2). Measured
2026-11-29: `s4d2/nanwit_reading.txt` (TICK_ONLY). Those arms ran on the wall clock with render-only frames, so the bug was live in them and not in the stock arm. NPCs with NaN bones may be drawn, hidden or culled differently and their brains may do different work: an unmeasured confound in every gated-against-stock number (sim_s, p99, delay, script, physics steps). The capped, off and fNN arms had no render-only frames and are not touched.

**What stands:** every "switch off equals stock" result (no render-only frames there), and every comparison of one
fixed-tick build against another (the bug was equally live in both arms).

**Source:** `s4d2/RULE-ONE-SWEEP-2026-11-29.txt`; Overseer ruling of 2026-11-29 (errata beside each weakened
record, no recorded result edited).
