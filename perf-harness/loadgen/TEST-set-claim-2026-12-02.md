# Set-claim fix: test record, 2026-12-02 (fake claim system, not the live queue)

Cause: on 2026-12-02 at 01:18, sp1 released its claim when it exited. The queue head (RootSim) took the box, and off1 was refused.
Fix: coop_set.sh holds ONE EXCLUSIVE claim for the whole set (claimed for 30 min x boots + 10, renewed before each boot
for the boots left) and releases once, at the end. coop_series.sh has a set mode (COOP_SET_HELD=1): it checks that
engineperf holds slot 1, never claims and never releases. Without the variable, coop_series.sh is unchanged.

Test setup: HOME pointed at a scratch folder holding a copy of the live quiet-required.sh (unchanged), with a stub
protected-title check (clear) and a tmux shim on PATH, so nothing is sent to real sessions. Every path quiet-required.sh
writes is under $HOME. A stub coop_series.sh or coop_load.sh stood in for the boots; nothing was booted.

## Test 1: set of two boots (gap widened to 6 s), competitor claims every 1 s from the set's claim on
```
REFUSED: THE BOX IS FREE — YOU HAVE NOT BEEN QUEUED.
  A pop only ever happens on a RELEASE. Nobody holds the flag, so no release
  is coming and NOTHING WOULD EVER WAKE YOU. Queueing here is the trap.
  Claim it instead:  quiet-required.sh claim engineperf <minutes> <what>
  (If a claim then fails, someone took it in between — want is correct THEN.)
claimed: 2026-12-02 01:20:22 engineperf 70 EXCLUSIVE: co-op server + up to 8 headless clients, series set off1 sp2:-coop_svprof,-x (scratch copy, port 5461)
claim-id: c1796192422.479242.32008
renewed (slot 1): 2026-12-02 01:20:22 engineperf 70 EXCLUSIVE: co-op server + up to 8 headless clients, series set off1 sp2:-coop_svprof,-x (scratch copy, port 5461)
claim-id: c1796192422.479242.32008
set: boot off1 flags=[] start 2026-12-02 01:20:22
stub off1 held=1 start 01:20:22.240 slot1=
stub off1 end 01:20:27.243 slot1=
set: boot off1 rc=0 end 2026-12-02 01:20:27
renewed (slot 1): 2026-12-02 01:20:33 engineperf 40 EXCLUSIVE: co-op server + up to 8 headless clients, series set off1 sp2:-coop_svprof,-x (scratch copy, port 5461)
claim-id: c1796192422.479242.32008
set: boot sp2 flags=[-coop_svprof -x] start 2026-12-02 01:20:33
stub sp2 held=1 start 01:20:33.341 slot1=
stub sp2 end 01:20:38.344 slot1=
set: boot sp2 rc=0 end 2026-12-02 01:20:38
set rc=0 01:20:38
--- competitor
01:20:22 comp rc=2 REFUSED: 'engineperf' already holds it — 2026-12-02 01:20:22 engineperf 70 EXC
01:20:23 comp rc=2 REFUSED: 'engineperf' already holds it — 2026-12-02 01:20:22 engineperf 70 EXC
01:20:24 comp rc=2 REFUSED: 'engineperf' already holds it — 2026-12-02 01:20:22 engineperf 70 EXC
01:20:25 comp rc=2 REFUSED: 'engineperf' already holds it — 2026-12-02 01:20:22 engineperf 70 EXC
01:20:26 comp rc=2 REFUSED: 'engineperf' already holds it — 2026-12-02 01:20:22 engineperf 70 EXC
01:20:27 comp rc=2 REFUSED: 'engineperf' already holds it — 2026-12-02 01:20:22 engineperf 70 EXC
01:20:28 comp rc=2 REFUSED: 'engineperf' already holds it — 2026-12-02 01:20:22 engineperf 70 EXC
01:20:30 comp rc=2 REFUSED: 'engineperf' already holds it — 2026-12-02 01:20:22 engineperf 70 EXC
01:20:31 comp rc=2 REFUSED: 'engineperf' already holds it — 2026-12-02 01:20:22 engineperf 70 EXC
01:20:32 comp rc=2 REFUSED: 'engineperf' already holds it — 2026-12-02 01:20:22 engineperf 70 EXC
01:20:33 comp rc=2 REFUSED: 'engineperf' already holds it — 2026-12-02 01:20:22 engineperf 70 EXC
01:20:34 comp rc=2 REFUSED: 'engineperf' already holds it — 2026-12-02 01:20:33 engineperf 40 EXC
01:20:35 comp rc=2 REFUSED: 'engineperf' already holds it — 2026-12-02 01:20:33 engineperf 40 EXC
01:20:36 comp rc=2 REFUSED: 'engineperf' already holds it — 2026-12-02 01:20:33 engineperf 40 EXC
01:20:37 comp rc=2 REFUSED: 'engineperf' already holds it — 2026-12-02 01:20:33 engineperf 40 EXC
01:20:38 comp rc=0 claimed: 2026-12-02 01:20:38 fakecomp 5 fake competitor
```
Result: the competitor was refused 15 times from 01:20:22 to 01:20:37, including the 6 s gap between boots
(01:20:27 to 01:20:33). It took the box at 01:20:38, right after the set's single RELEASE. The stub's slot1= field
reads empty: a parsing slip in the stub, not in the fix. The audit log is the record:
```
2026-12-02 01:20:22 CLAIM    by=engineperf id=c1796192422.479242.32008 mins=70 what=EXCLUSIVE: co-op server + 
2026-12-02 01:20:22 RENEW    by=engineperf slot=1 mins=70 past_expiry=-4200s what=EXCLUSIVE: co-op server + up
2026-12-02 01:20:33 RENEW    by=engineperf slot=1 mins=40 past_expiry=-4189s what=EXCLUSIVE: co-op server + up
2026-12-02 01:20:38 RELEASE  by=engineperf was=engineperf slot2=free
2026-12-02 01:20:38 CLAIM    by=fakecomp id=c1796192438.490199.29424 mins=5 what=fake competitor
```

## Test 2: the real new coop_series.sh in set mode, stub coop_load.sh
- A, nobody holds the claim: REFUSED, rc 3, coop_load never called.
- B, fakecomp holds slot 1: REFUSED, rc 3, coop_load never called.
- C, engineperf holds slot 1: the script ran, the stub server never got ready, FAIL after 180 s. Its exit trap called
  `coop_load stop` and released nothing: afterwards `clear engineperf` printed "you hold slot 1". The audit log shows
  no RELEASE by engineperf.
