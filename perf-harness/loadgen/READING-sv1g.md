# READING sv1g: where the loopback import spends its time (read once)

Registered in `PREREG-sv1g.md` (d6c6dba0). Engine `perf/loadgen-1g` 1c35d08b3, CI run 47482032049,
exe sha256 18da3eba. Security SAFE 491129f, VERIFIED c4c2de1. Boots g1 (2026-12-05 00:33:52 to 00:51:28)
and g2 (00:51:31 to 01:09:10), both rc 0, one EXCLUSIVE claim, headless, no retry used.
Read once at 2026-12-05 01:09:17 with `sv1g_read.py` a2342792, rc 0. Reader output, unedited:
`out/sv1g_reading_stdout.txt`.

## Limits, first

1. The two boots did not hold the same world. With zero clients g1 imported 2735 objects per frame and g2
   4068 (g2 sent them as two packets per frame, 180 calls/s against 90). So the zero-client cost is
   40 ms/s in one boot and 60 ms/s in the other. The cost per object is steady (161 and 164 ns). Any
   absolute ms/s figure here carries that 49 % boot-to-boot spread; the per-object figure does not.
2. The timed parts add up to 1.12 to 1.14 times the untimed total. That is inside the trust gate (0.60 to
   1.20) but above my interval. Read each part as up to about 13 % too high.
3. Only 1 object in 61 is timed. The count checks show the sample is exact (61 x timed / imported = 1.0000
   in all 12 windows).
4. The step limit from 1f still stands: the first client joining can add a one-time block of online
   objects (here g1 went from 2735 to about 3000 per frame by n8; g2 did not move). Per-player network
   slopes from these boots are not to be quoted.
5. This reading sizes the cost. It does not measure any fix. The gain is unknown until a fixed build is
   run against this baseline.

## Gates

Complete: yes. Calibration: ok (0 failing lines in both boots; imported/exported 1.0000 in all windows;
bench batches 6685, 6685, 6825 ps and 6675, 6675, 6770 ps). Trust: ok (lap clock 57 to 59 ns; import/send
0.998 to 0.999).

## Parts at zero clients, ms/s

| part | g1 | g2 | mean | per object (mean) |
|---|---|---|---|---|
| whole import (untimed total) | 39.67 | 59.77 | 49.72 | 163 ns |
| export | 3.56 | 5.68 | 4.62 | |
| entity lookup | 5.69 | 8.91 | 7.30 | 24 ns |
| `xr_enet::enabled()` | 3.00 | 4.11 | 3.55 | 12 ns |
| actor cast (`smart_cast`) | 33.85 | 50.55 | 42.20 | 138 ns |
| read, payload over 1 byte | 1.04 | 1.34 | 1.19 | |
| read, 0 or 1 byte | 1.43 | 2.26 | 1.85 | |

At n8 the same parts are 8.65, 3.98, 52.89, 1.92, 2.21 and the whole import 62.08 (mean).
Refused player-body updates: 0 at zero clients, about 85800 per window at n8. Objects with no entity:
2 to 3 per window at zero clients.

## Decision line

Co-op body check (enabled + cast) at zero clients, mean of the two boots: **45.75 ms/s**. Registered lines
5.0 and 1.0: **BUILD CANDIDATE, for the Overseer.** The cast alone is 92 % of it.

What this means in plain words: about three quarters of the import time goes on one type test that asks
"is this object a player's actor?" for every online object, every frame, and almost every answer is no.

Not measured, my estimate only: fix A2 (ask the cheap virtual `cast_creature_abstract()` first) would skip
the expensive test for every object that is not a creature, and fix A1 would run the `enabled()` string
search once per packet. Taking limit 2 into account, the upper bound of the gain is about 40 ms/s at zero
clients (about 33 in a boot like g1, 49 in one like g2). Creatures still pay the cast, so the real gain is
lower by their share, which this build did not count.

## Predictions scored (zero clients)

Held (7 of 13): lookup 7.3 (3 to 18); enabled 3.55 (0.7 to 5); read1 1.85 (0.4 to 5); lap clock 57 ns
(15 to 150); bench 6.7 ns (2 to 15); bench x objects 2.04 (0.5 to 3.7); refused bodies 0.

Wrong (6 of 13), plainly:
- cast: I said 14 (4 to 25). It is 42.2. Three times my guess.
- read: I said 7 (2 to 15). It is 1.19. The payload read is nearly free.
- n_import: I said 37 (33 to 43). g1 39.7 held, g2 59.8 did not; mean 49.7.
- objects/s: I said 246k (235 to 260k). g1 245.9k held, g2 365.7k did not. I assumed every boot holds
  the same world; it does not.
- 0-or-1-byte share: I said 0.62 (0.45 to 0.72). 0.726 and 0.714; the mean sits on the upper edge and
  g1 is over it.
- sum of parts / n_import: I said 0.90 (0.70 to 1.10). It is 1.12 to 1.14.

Outcomes: "all gates pass" (I gave 55 %) happened. "Check at or above 5.0" (70 %) happened.

## Next

No lever code until the Overseer rules. If it rules GO, the conditions already set apply: only the two
result-identical fixes, proof by tier (a) empty diff, gain measured against this reading. Because of
limit 1 the gain should be judged per object (ns per imported object), with ms/s given beside it.
