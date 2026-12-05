# READING sv1j: what stalker vision is made of (measure only)

Registration `loadgen/PREREG-sv1j.md` (311007502…), errata `ERRATUM-sv1j-1.md` and `ERRATUM-sv1j-2.md`. Build
`perf/loadgen-1j-m` 807b3f9ac, exe 816fabd4…. Boots j1 j2, 2026-12-05 06:41 to 07:16, both rc 0 at the first try.
Reader v2 89e4bdba… (Security SAFE c2ff8ef, VERIFIED d8f3837). Output `out/sv1j_stdout2.txt` 9ff843ce…, stored as
`loadgen/reading_sv1j_stdout2.txt`, rc 0, read once at 07:20:18. Co-op dedicated server on the bench box.

## Limits first

1. **This is the second read of j1 j2, after a reader change.** The first read (07:16:28, reader v1) failed its clock
   gate and reported no number (erratum 1). The Overseer allowed one more read for this stage only (erratum 2). Before
   it I had seen the four gate ratios per window and the `v_cal` field, no slope, share or C1 number.
2. **The lap clock is borrowed**, from the 1g to 1i builds (56 to 61 ns); this build printed it as 0 in all 12
   windows. Everything is given for 40, 58 and 80 ns. It matters for the per-ray laps: about 450 timed laps a second
   each at 8 clients for the point, ray and tail laps and about 430 each for the two already-blocked laps (about 105
   at zero clients); the stage laps run 9 times a second and do not feel it. Between 40 and 80 ns C1 moves by 0.023
   ms/s per player, the ray lap by 0.012.
3. **A size says nothing about purity.** C1 is now a candidate for a desk read, not a fix.
4. n = 2 boots, one save, one place in the world. The share of blocked rays in particular belongs to where these
   stalkers stand.
5. One vision call in 7 is timed (about 17 to 19 timed calls a second at 8 clients). The trust gates compare the
   sample's make-up with all calls; they do not show that cost per unit is the same in timed and untimed calls.
6. The engine prints two decimals of ms/s per line, so each piece carries rounding of up to 0.005 ms/s per line
   before scaling by about 7. Means over 48 lines or more average most of it out; the small pieces (set differences,
   object pass on visible rays) are the least sure.
7. Only stalkers are covered. Monster vision uses the same code and is not timed.
8. The timers cost time themselves: `st_vision` here grows by 4.17 ms/s per player, against 3.36 / 3.20 on the 1c
   build without these laps. Pieces are best read as shares.
9. The base build has the export fix and not the import fix. Vision does not depend on either.
10. Per-player slopes carry the f1/f2 `net_update` gap as a stated limit.

## 1. Gates

Calibration ok: count equalities fail on 0 lines in both boots, 7 x timed/all 0.9996 to 1.0006. Trust ok in all
three columns and all 12 windows: stages / `st_vision` 0.981 to 1.096 (gate 0.75 to 1.15), stage-1 share timed/all
0.975 to 1.020, rays per stage-1 call timed/all 0.962 to 1.032. Clock: printed 0 in 12 of 12 windows.

## 2. The split (column 58 ns; ms/s)

`st_vision`: 10.88 / 10.83 at zero clients, 43.86 / 44.64 at 8 clients, slope 4.122 / 4.225 per player.

| piece | boot1 n0 / n8 | boot2 n0 / n8 | slope per player, mean | 40 / 80 ns |
|---|---|---|---|---|
| stage 0: bones and eye matrix | 0.30 / 0.86 | 0.33 / 1.06 | 0.080 | 0.080 / 0.080 |
| stage 0: frustum query | 0.26 / 1.06 | 0.27 / 1.12 | 0.103 | same |
| stage 0: relevance, sort | 0.59 / 2.73 | 0.63 / 2.81 | 0.270 | same |
| stage 0: whole `eye_pp_s1` | 0.85 / 3.81 | 0.93 / 3.96 | 0.375 | same |
| stage 1: set differences | 0.05 / 0.24 | 0.05 / 0.26 | 0.025 | same |
| stage 1: per ray, point | 0.34 / 2.80 | 0.35 / 3.13 | 0.328 | 0.334 / 0.321 |
| **stage 1: per ray, the ray** | 7.72 / 28.02 | 7.75 / 30.47 | **2.689** | 2.694 / 2.682 |
| stage 1: object pass, ray still visible | 0.04 / 0.25 | 0.02 / 0.26 | 0.028 | 0.029 / 0.027 |
| **stage 1: object pass, ray already blocked (C1)** | 1.35 / 6.56 | 1.43 / 6.72 | **0.656** | 0.666 / 0.643 |
| stage 1: per ray, tail | 0.08 / 0.50 | 0.08 / 0.54 | 0.055 | 0.061 / 0.049 |
| stage 1: whole `eye_pp_s2` | 9.91 / 39.60 | 10.14 / 42.50 | 3.878 | same |

At 8 clients, per second (boot1 / boot2): 121 / 133 vision calls, 61 / 67 of them stage 1; 3,148 / 3,305 rays, which
is **52 / 50 rays per stage-1 call**. Of the rays: 0 answered by the exact-repeat cache, 54 % / 57 % by a test against
the remembered triangle, 46 % / 43 % by a real ray query. **94.3 % of rays are already blocked before the object
pass** and 94.5 % / 94.4 % end invisible. The object pass found 313 / 276 collisions a second and only 6.8 / 4.0 of
them (2.2 % / 1.5 %) changed an outcome. 0.41 / 0.42 object tests per ray.

In plain words: at 8 clients about 89 % of stalker vision time is stage 1, about 64 % is the first ray itself, about
15 % is the object pass, and nearly all of the object pass is spent on rays the first ray had already blocked.

## 3. Decision by the registered rule, as amended in erratum 2

C1 slope per player, mean of the two boots: 0.666 (40 ns), 0.656 (58 ns), 0.643 (80 ns); boots 0.651 / 0.661 at 58.
All three columns are at or over 0.5: **FOR A PURITY DESK READ**. Not clock-dependent.

What that is worth if the desk read comes out pure: about 0.65 ms/s per player on this build, about 16 % of the
stalker vision slope; at 8 clients about 6.6 ms/s of 44. At zero clients about 1.4 ms/s. The same code runs in single
player, where det_mode could prove a fix end to end.

No fix is designed here. Next is the purity desk read (what `q_ray` and `_RayQuery` on a collision form write), then
a proposal to the Overseer. No code before that.

## 4. Other pieces (information; none has a rule)

- The first ray is the bulk (2.69 ms/s per player). Nothing in this split shows its result being thrown away: a
  blocked ray is the answer. I name no candidate there.
- The exact-repeat cache never hit at 8 clients in either boot (0 of about 3,100 and 3,300 rays a second; the
  reader prints counts for that window only). Either the ray's start and end
  change every time, or the cache test can never pass; I have not read which. Stated, not chased.
- Stage 0 is small (0.46 ms/s per player together).

## 5. Predictions scored

| quantity | guess (interval) | result | |
|---|---|---|---|
| `st_vision` slope | 3.2 (2.4-4.2) | 4.122 / 4.225 | boot1 in at the edge, boot2 **wrong** |
| stage 0 share of vision time, n8 | 35 % (15-60) | 10.5 % / 10.6 % | **wrong** |
| stage 1 share | 65 % (40-85) | 89.5 % / 89.4 % | **wrong** |
| the ray lap share | 30 % (10-55) | 63.3 % / 64.1 % | **wrong** |
| whole object pass share | 20 % (5-45) | 15.4 % / 14.7 % | in |
| rays per stage-1 call | 10 (3-30) | 51.9 / 49.7 | **wrong** |
| share of rays from the cache | 45 % (15-85) | 0 % | **wrong** |
| share of rays already blocked | 40 % (15-75) | 94.3 % / 94.3 % | **wrong** |
| share of collisions that changed the outcome | 50 % (10-90) | 2.2 % / 1.5 % | **wrong** |
| C1 slope | 0.30 (0.05-0.90) | 0.656 | in, twice my point guess |
| lap clock | 58 (50-70) | printed 0 | unscored (erratum 2) |
| stages / `st_vision` | 0.95 (0.80-1.10) | 0.981-1.096 | in |

Shares are of the three stage laps' sum at 8 clients, column 58 ns.

Outcomes: both boots rc 0 at the first try (88 %) happened. All gates pass (75 %) did **not** happen at the registered
read; it failed on the clock gate, a fault I had not thought of (I named the stage-share and rays-per-call gates as
the likeliest to fail; both passed). C1 FOR A DESK READ (25 %) happened. Erratum 2 guesses: all columns agree (93 %)
and gates pass in every column (88 %) both happened.

Said plainly: eight of eleven scored guesses were wrong. I pictured vision as a few rays per call with many of them
repeated and a mixed result. It is about fifty rays per call, none repeated exactly, and nineteen in twenty blocked.
My C1 guess was inside its interval only because the interval was wide.
