# Erratum, 2026-11-29: the render-only-frame IK NaN

The recorded result in this folder is not edited. This file says what is weakened and why.

**What is weakened:** The claim "the fixed tick equals stock in A-Life" as far as it rests on build 1 (s4d1).

**Why:** On a render-only frame the fixed tick sets `Device.fTimeDelta = 0`. The stock leg IK divides by it and
keeps NaN in an NPC's IK state: the root bone's height, every bone and the weapon the NPC holds become NaN, on that
frame and on later ticks. Present in every fixed-tick exe since the first prototype (commit 81e0b8fd2). Measured
2026-11-29: `s4d2/nanwit_reading.txt` (TICK_ONLY). Build 1 compared a lever run against stock only at one frame per tick (L4, K = 1), where the bug is dormant. Its K 2 and K 3 checks are lever against lever (L3, L5, SC) or read actor-only witness columns. So equality with stock at K 2/3 was not shown, and no check read NPC bones or NPC-held weapons. Build 1's 19 of 19 stands for what it gated. A re-read of the existing K 2/3 folders against stock is registered in s4d1/reread-k23/.

**What stands:** every "switch off equals stock" result (no render-only frames there), and every comparison of one
fixed-tick build against another (the bug was equally live in both arms).

**Source:** `s4d2/RULE-ONE-SWEEP-2026-11-29.txt`; Overseer ruling of 2026-11-29 (errata beside each weakened
record, no recorded result edited).
