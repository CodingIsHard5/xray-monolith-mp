# Erratum beside Route T (PREREG-s4d2-routet.md, routet_reading.txt): the per-boot leave-one-out rate at w 1.0

Written 2026-12-01. Neither closed file is edited.

Route T took its widening (w 1.0) from a null rate over 84 three-boot splits. In those splits three stock boots
were held out against six, and the rule fired when all three were OUTSIDE together: 2 of 84. The Overseer asked
that the coupling test measure the statistic rule T actually applies to a single boot: leave one out, with each
boot scored by its minimum over its pairs with the other eight. Run on the nine pinned Route T stock logs
(`couple_read.py realcheck`, `out/couple_realcheck_stdout.txt`), the result is:
- w 1.0: 1 of 9 held-out boots OUTSIDE on some measure (s4b3_a on share_hi and dist_mean); exact 95 % upper bound 42.9 %.
- w 1.5: 1 of 9. w 2.0: 0 of 9 (upper bound 28.3 %).

The Route T verdict stands, NO GROSS EFFECT SEEN (PREFIX EXACT):
- GROSS needs all three lever boots OUTSIDE on the same measure, and no lever boot was OUTSIDE on any measure.
- None of the three fresh stock controls was OUTSIDE either.

What changes is the description of Route T's margin. At w 1.0 a single stock boot can sit outside the bound
somewhere, so a GROSS call at w 1.0 would have leaned on the requirement that all three agree. Under the coupling
test's rule, w would have been 2.0.
