# ERRATUM sv1j-2: one sanctioned read with a borrowed lap clock in three columns

Written 2026-12-05, after erratum 1 and before the second read. `PREREG-sv1j.md` and erratum 1 are not edited.

## Ruling

Overseer, 2026-12-05: option A of erratum 1, "one sanctioned read after a reader change, for this stage only; 'no
re-score after a reader fix' stands everywhere else", with conditions that make the borrowed clock unable to decide
the outcome. This stage only decides whether candidate C1 goes to a purity desk read. It ships nothing.

## What changes in the reader (v2, `sv1j_read.py` 89e4bdba…; v1 was 03df5c28…)

1. Where a window's printed lap clock is 0 (the mean of `v_cal` over the window's lines is exactly 0.00 with a
   non-zero lap count), the clock is borrowed. Everything is computed three times, with the clock at **40, 58 and
   80 ns**. 58 is the clock of the 1g to 1i builds (measured 56 to 61 ns); 40 and 80 are a band wider than that.
   Where a window's printed clock is not 0, the measured clock is used in all three columns, as in v1.
2. The clock gate becomes "printed 0, or 5 to 500 ns". **Nothing else changes**: COMPLETE, CALIBRATION and the other
   three TRUST tests are as registered, and they must pass in every column (the stages / `st_vision` test depends
   slightly on the clock).
3. The registered rule (0.5 or more: FOR A PURITY DESK READ; under 0.25: CLOSED; between: the Overseer's call) is
   applied to C1 in each column. The verdict stands only if all three columns give the same verdict. If they differ
   the result is **CLOCK-DEPENDENT** (rc 5): no verdict from these boots, j1 and j2 are spent, and C1 goes to option B
   (a build that prints more decimals, and a new pair).
4. All three columns are printed for every piece. The timed lap counts per second of every slot are printed, so the
   size of the correction (laps x clock) can be seen; it matters most for the per-ray laps.
5. The lap-clock prediction (58 ns, 50 to 70) is recorded as **unscored**.

## Self-test

The old self-test could not catch the fault: its made-up lines printed slots with four decimals, the real engine
prints two. That is the same kind of mistake as "test on real engine bytes", made again. v2 adds five cases whose
clock prints 0 the way the engine prints it: verdict high, verdict high with every slot at two decimals, verdict low,
columns that disagree (rc 5), and a failed trust gate under a zero clock (rc 4). 14 of 14 pass. The self-test runs on
made-up data only.

## The read

Once, after Security's word on the reader:
`python3 -I tools/sv1j_read.py measure out/coop_j1 out/coop_j2 > out/sv1j_stdout2.txt`
rc 0 verdict; rc 3 or rc 4 no number and no further read of j1 j2 (then option B); rc 5 CLOCK-DEPENDENT.

## Limits added by this erratum (they go into the reading)

- The clock is borrowed from the 1g to 1i builds; this build's own clock was not measured.
- A read after a reader change. What I had seen before it: the four gate ratios per window of the first read, and
  the `v_cal` field of the raw lines. No slope, share or C1 number.
- With a borrowed clock, the correction's size is an assumption inside a band, not a measurement. The three columns
  show how much the answer leans on it.

My guess, written before the read: all three columns give the same C1 verdict 93 %; gates pass in every column 88 %
(the stages / `st_vision` ratio was 0.98 to 1.10 with no clock subtracted; a clock only lowers it, and 1.15 is the
upper gate, so I expect it to pass).

Future measure builds print the lap slots with enough decimals; that goes into the next build made anyway.
