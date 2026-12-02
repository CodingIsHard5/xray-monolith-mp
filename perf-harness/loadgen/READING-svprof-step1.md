# Reading: loadgen step 1, the -coop_svprof split (sp1, off1, sp2), 2026-12-02

Registration: `PREREG-svprof-step1.md` (a80bbac2). It was read once, with the registered command (svprof_read.py 14ceb13e,
rc 0). The output is copied beside this file as `reading_svprof_step1_stdout.txt`.

## 0. Limits, first
- 2 instrumented boots and 1 off boot. One save, the scratch co-op copy, headless clients on wine, 120 s per window.
  The slope is the line from n0 (the mean of n0a and n0b) to n8, read from 6 points per boot. No spread is computed.
- The boots did not run back to back. sp1 ran 01:00-01:18 (load at start 1.30). sp1's claim release let the queue
  head take the box (that was fixed in ef4e5be18). off1 ran 02:41-02:59 (load at start 2.19 / 4.99 / 5.95, left over
  from RootSim) and sp2 ran 02:59-03:16 (load 1.43), under one claim.
- COVER: 11 of 12 windows are at least 90 %. sp2 n0a is at 90.0 %, which the reader prints as BELOW. About 10 % of
  each frame is outside the four top slots in every window.
- Slots are nested: scheduler, objects, net_update, physics and events sit inside framemove. Their slopes add up to
  framemove's within about 0.3 ms/s per player.
- Profiler cost (information only, one off boot): at n8, sp 254 / 248 against off 235 ms/s; at n0, 98-103 against 97.

## 1. Checks
- COMPLETE: every window had 24 lines. Held.
- INERT: off1 wrote 0 COOP_SVPROF lines, and its main-thread CPU lies inside the 11-20 range in all 6 windows
  (96.8 / 97.1 / 135.8 / 165.1 / 215.2 / 235.1 ms/s). Held.
- COVER: held in 11 of 12 windows; sp2 n0a is named above.

## 2. The split of the rise (main-thread CPU, ms/s; slope per player, sp1 / sp2)
Main-thread CPU, n8 minus n0: sp1 +155.6, sp2 +146.0; slope 19.5 / 18.3 per player. off1 shows the same shape as
fc2's 96 -> 222: 97 -> 235.

| Slot (game thread) | Slope per player sp1 / sp2 | Share of the main slope | Candidate it points to |
|---|---|---|---|
| scheduler (Sheduler.Update) | 9.6 / 11.0 | about 55 % | 3 and 4 |
| objects (Objects.Update) | 4.4 / 3.3 | about 20 % | 3 and 4 |
| net_update (_NetworkProcessor, whole) | 2.9 / 2.2 | about 14 % | see below |
|   of which sv_update (server Update) | 1.0 / 0.8 | | |
|   of which the send path (sv_make + sv_sendupd + sv_relevance) | 0.55 / 0.40 | about 2.5 % | 2 |
|   of which cl_receive + game_events | 0.31 / 0.26 | | |
| seqpar_main (seqParallel run on the main thread) | 1.8 / 1.2 | about 8 % | 3 |
| physics (FrameStep) | 0.45 / 0.43 | about 2 % | 3 |
| mt_cycle (secondary thread) | -0.05 / -0.27 | none | 4 (Lua GC) |

About 1.3 to 1.8 ms/s per player inside net_update is in none of its sub-slots. It is unsplit.
World entities grow only from 2740 to 2990 (9 %) from n0 to n8, and update bytes from 2.9 to 6.1 kB. So the scheduler's
growth comes from what each player adds to the frame, not from the size of the server's entity map.

## 3. What it decides (rule fixed in section 2 of the registration)
Above 2 ms/s per player in both sp boots: scheduler, objects and net_update. The send path is 0.40 to 0.55. So:
- **First: candidates 3 and 4**, the scheduler and objects. Together they are about 75 % of the per-player rise.
- **Last: candidate 2** (per-client replication on workers). Its slots carry about 2.5 % of the rise at 8 players. At
  the measured slope, it would not pay before far more players than this test reaches.
- Not decided here: which objects inside the scheduler grow (player actors, their items, or NPCs brought online near
  each player). Candidates 3 and 4 differ on exactly that.

## 4. Predictions, scored once
| Item | Prediction | Result |
|---|---|---|
| All three boots complete, 20+ lines in every window | 80 % | held |
| off1 INERT | 75 % | held |
| COVER at least 90 % | 85 % | 11 of 12; sp2 n0a at 90.0 printed BELOW: **missed as registered** |
| n8 minus n0 at least 60 ms/s, both sp | 75 % | held (156 / 146) |
| Largest slope | objects 35 %, scheduler 25 %, send path 25 %, events 15 % | **scheduler**. My top pick, objects, was wrong |
| Send path under 3 ms/s per player | 70 % | held (0.55 / 0.40) |
