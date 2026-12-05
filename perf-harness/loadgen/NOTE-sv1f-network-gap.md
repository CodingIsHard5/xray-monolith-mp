# Note beside READING-sv1f.md: the f1 / f2 network gap, and the cost with nobody connected

Written 2026-12-04 23:53 from the same f1 / f2 files, after the reading. The reading is unchanged. This is a look
outside the registration, so it is a description, not a scored result.

Per window, from the `COOP_SVPROF2` lines (objects in thousands per second; times in ms/s; server at ~90 frames/s):

| Boot, window | Objects exported | Of them parented | Frames/s | n_import | n_export | Import ns per object | Objects per frame |
|---|---|---|---|---|---|---|---|
| f1 n0a | 246 | 163 | 89.9 | 38.6 | 3.69 | 157 | 2740 |
| f1 n0b | 246 | 163 | 89.9 | 38.8 | 3.67 | 158 | 2741 |
| f1 n1 | 256 | 171 | 89.6 | 41.8 | 4.52 | 163 | 2859 |
| f1 n2 | 261 | 174 | 89.6 | 43.5 | 4.94 | 167 | 2911 |
| f1 n4 | 264 | 177 | 89.6 | 46.2 | 5.29 | 175 | 2948 |
| f1 n8 | 269 | 181 | 89.4 | 49.9 | 6.31 | 185 | 3012 |
| f2 n0a | 246 | 163 | 89.9 | 38.9 | 4.19 | 158 | 2739 |
| f2 n0b | 246 | 163 | 89.9 | 37.8 | 3.88 | 153 | 2738 |
| f2 n1 | 377 | 280 | 89.7 | 59.5 | 6.50 | 158 | 4204 |
| f2 n2 | 379 | 282 | 89.4 | 60.1 | 6.80 | 158 | 4244 |
| f2 n4 | 383 | 284 | 89.4 | 64.2 | 7.25 | 168 | 4281 |
| f2 n8 | 387 | 288 | 89.1 | 69.0 | 8.82 | 178 | 4343 |

What it shows:
1. **The gap is one step, not a slope.** In f2 the first client's join added about 1460 objects per frame (almost all
   parented); in f1 it added about 120. After the first client both boots grow alike, 20 to 60 objects per frame per
   player. Where the first client lands decides it. The reader's slope, (n8 - n0) / 8, spreads that step over 8 players,
   so f2's 3.84 for n_import and the L3 figure of 1.57 are mostly the step.
2. **The big cost is there with nobody connected.** At zero clients the server exports 2740 objects every frame at 90
   frames a second and spends 38.6 ms/s reading its own export back. That is about ten times the export itself.
3. Import cost per object rises with players (157 to 185 ns) while the object count barely moves. Cause not known.

Consequences for L3:
- The per-player figure in the reading (1.09) is not a fair size for this lever in either direction. From n1 to n8 the
  slope is about 1.2 to 1.4 ms/s per player; the fixed base is 38 to 60 ms/s.
- The design read has to answer why the loop runs at full frame rate with no clients, and whether running it less, or
  not at all for unchanged objects, can be proven to leave the sim identical.

Limit: n = 2 boots, one save.
