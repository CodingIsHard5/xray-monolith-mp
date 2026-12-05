# ERRATUM sv1j-1: the registered read failed its trust gate (lap clock printed as 0)

Written 2026-12-05 07:20, beside `PREREG-sv1j.md` (not edited). No number of the vision split has been read.

## What happened

- Set J ran as registered: claimed 06:41:03, j1 rc 0 (06:41:03 to 06:58:42), j2 rc 0 (06:58:42 to 07:16:19), first try,
  no retry spent. Exe 816fabd4… as pinned.
- The registered read ran once at 07:16:28 with the pinned reader 03df5c28…: **rc 4, "GATE FAILED: no number is
  reported"**. Output `out/sv1j_stdout.txt` 4355959a…, stored here as `loadgen/reading_sv1j_gatefail_stdout.txt`.
- Calibration: ok (count equalities fail on 0 lines in both boots).
- Trust: FAILED in all 12 windows, and on one test only: lap clock 0 ns against the gate's 5 to 500 ns. The other three
  trust tests are inside their gates in every window: stages / `st_vision` 0.981 to 1.096 (gate 0.75 to 1.15), stage-1
  share timed/all 0.975 to 1.020 (gate 0.90 to 1.10), rays per stage-1 call timed/all 0.962 to 1.032 (gate 0.67 to
  1.50), 7 x timed/all 0.9996 to 1.0006.

## Cause (my fault, in the build's design, not in the data)

The profiler prints every slot as ms/s with two decimals (`coop_svprof.cpp:312` and `:328`, `%.2f`). The calibration
lap `v_cal` runs once per timed vision call, about 15 to 20 times a second. At about 58 ns a lap that is about
0.001 ms/s, which prints as `0.00`. The raw lines show `v_cal=0.00/<count>` with the right counts. In 1g and 1i the
calibration lap ran thousands of times a second, so two decimals were enough; I carried the gate over without checking
that. The reader's self-test used made-up data with a visible clock, so it could not catch this.

To find this I looked at the `v_cal` field of the raw lines, the reader's clock lines and the profiler's print
statement. I looked at no other timed value.

Second effect: with a clock of 0 the reader subtracts no clock cost from any lap. At 58 ns a lap that is small against
vision laps of tens of microseconds, but it is not zero for the per-ray laps.

## What I have and have not seen

Seen: the gate line of each window (the four ratios above). They say the 1-in-7 sample looks like all calls and that
the three stage laps add up to `st_vision`. Not seen: any slope, any share, any C1 number, any prediction result.

## Ways on (the Overseer's call; "no re-score after a reader fix" stands until it rules)

- **A. One read with a fixed clock.** Reader change: where the printed clock is 0, use 58 ns (the 1g to 1i clock, 56 to
  61 ns) for the subtraction, and replace the clock gate by "clock printed as 0 or 5 to 500 ns". All other gates and the
  rule unchanged, written down before the read, reader through Security. No box time. Weakness: it is a read after a
  reader change, and the lap-clock prediction gets no score.
- **B. New build and a new pair.** Print the `v_*` slots with more decimals, CI, Security pin, a new Set J (about
  35 min of box, about 1 h in all). Clean under the rule. j1 and j2 then stay unread for good.

I recommend A: the failed test is the instrument's print width, the data-side gates all pass, and no result has been
seen. If the Overseer prefers B, I do B.

Correction, 2026-12-05 07:18: the header says "Written 07:20". The clock said 07:17:20 at the commit; I wrote the
header time from memory.
