# Erratum, 2026-11-29: the render-only-frame IK NaN

The recorded result in this folder is not edited. This file says what is weakened and why.

**What is weakened:** S2-C E1: simulation cost per tick of the gated arms (g30x31, g30x60, g30x120, g30u) against stock capped at 30.

**Why:** On a render-only frame the fixed tick sets `Device.fTimeDelta = 0`. The stock leg IK divides by it and
keeps NaN in an NPC's IK state: the root bone's height, every bone and the weapon the NPC holds become NaN, on that
frame and on later ticks. Present in every fixed-tick exe since the first prototype (commit 81e0b8fd2). Measured
2026-11-29: `s4d2/nanwit_reading.txt` (TICK_ONLY). The gated arms had render-only frames, so the bug was live in them. A NaN-driven change in NPC work could be part of the measured rise. Against that: the x60 arm was also live and showed +0.1 %. Not measured either way.

**What stands:** every "switch off equals stock" result (no render-only frames there), and every comparison of one
fixed-tick build against another (the bug was equally live in both arms).

**Source:** `s4d2/RULE-ONE-SWEEP-2026-11-29.txt`; Overseer ruling of 2026-11-29 (errata beside each weakened
record, no recorded result edited).
