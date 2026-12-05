# PREREG sv1j: what stalker vision is made of (measure only)

Written 2026-12-05, before any 1j boot. Overseer order of 2026-12-05 (sv1i ruling, point 2): choose the next target from
measured cost, registration first, measure before fixing with a not-worth-it line, read once.

## 1. Why this target

- Measured (READING-svstalker-1c.md): `st_vision` grows by 3.36 / 3.20 ms/s per player on the co-op server, 36 to 42 %
  of the stalker slope. It is the largest per-player piece that was never split below one timer.
- The threading design for vision was dropped by the Overseer on 2026-12-02 (the rays draw `::Random`; the only
  det-equal shape was predicted under its line). This step is NOT that. It is a lap split, as in 1g and 1i, to see
  whether vision holds work whose result is thrown away.
- The same code runs in single player (`CCustomMonster::Exec_Visibility`, `Feel::Vision`). A fix here could be proven
  end to end with det_mode on the single-player line, which the co-op fixes could not.
- Everything else left on either line is closed, under its line, or waits on Caden (list sent to the Overseer
  2026-12-05).

## 2. What is measured

Build `perf/loadgen-1j-m` 807b3f9ac (parent de443d989, the 1i fix build). It adds counters and sampled laps; it reads
state and writes none. Active only with `-coop_svprof`. CodeRabbit: no findings (`out/cr_1j_m.txt`).

The stalker update's vision call alternates two stages per stalker:
- stage 0: `eye_pp_s0` (bones, eye matrix), `eye_pp_s1` (frustum query of the spatial tree, relevance test, sort);
- stage 1: `eye_pp_s2` -> `feel_vision_update` (two set differences, then `o_trace`: per item in view a point on the
  target, one ray with a result cache, then an "object pass": `q_ray` of the spatial tree and a `_RayQuery` on each
  object found, which can only turn a visible ray into an invisible one).

One vision call in 7 is timed; counters cover all calls. The object pass is timed apart for rays that the first ray
had already put under the visibility threshold.

### Named candidate C1 (the only one with a rule)

`Feel_Vision.cpp`, `o_trace`: after the ray, `if (collision_found) feel_params.vis = 0.f;` is the object pass's only
effect on the result, and the code after it only asks `feel_params.vis < feel_params.vis_threshold`. If the ray is
already under the threshold, the pass cannot change the answer. Whether skipping it is PURE is not settled: a
`_RayQuery` on a skeleton collision form may update that form's bone state, and `r_spatial` / `RQR` are scratch. That
is a desk read, and it happens only if the measurement says the piece is worth it. No fix is designed here.

## 3. Runs

Set J: `COOP_BIN=bin_sv1jm tools/coop_set.sh j1:-coop_svprof j2:-coop_svprof` (own EXCLUSIVE claim, about 35 min,
windows n0a n0b n1 n2 n4 n8 as before). One retry at most, never after a GPU or NVML death; a refused claim spends
none.

Read once: `python3 -I tools/sv1j_read.py measure out/coop_j1 out/coop_j2 > out/sv1j_stdout.txt`. Gates and the rule
are in the reader's header (COMPLETE rc 3; CALIBRATION and TRUST rc 4). No re-score after a reader fix.

## 4. Rule

On C1 = `v_t_qray_b + v_t_obj_b`, estimated for all rays, slope in ms/s per player, mean of the two boots:
- 0.5 or more: FOR A PURITY DESK READ (then a proposal to the Overseer; no code before it).
- under 0.25: CLOSED.
- between: the Overseer's call.

0.5 ms/s per player is the lever line already in force on this line. Every other piece is reported as information.
If C1 is closed and no other piece shows discarded work, I say that vision is closed on this line and that the co-op
per-player cost has nothing left short of Caden's decisions.

## 5. Predictions (n8 unless said; each names what it rests on)

| quantity | guess (interval) | rests on |
|---|---|---|
| `st_vision` slope, ms/s per player | 3.2 (2.4-4.2) | 1c: 3.36 / 3.20; f1 raw line 2.9 |
| stage 0 share of vision time | 35 % (15-60) | one skeleton compute and a tree query per call; no number |
| stage 1 share | 65 % (40-85) | rays are the costly part by the 12-02 code read |
| the ray lap (`v_t_ray`) share of vision | 30 % (10-55) | cache hits should be common for standing targets |
| whole object pass share of vision | 20 % (5-45) | a tree query per ray plus a few model tests |
| rays per stage-1 call | 10 (3-30) | items in view; the squad list caps at 128 |
| share of rays answered from the cache | 45 % (15-85) | weakest guess |
| share of rays already blocked before the object pass | 40 % (15-75) | NPCs indoors; no number |
| share of collisions that changed the outcome | 50 % (10-90) | no basis; wide on purpose |
| C1 slope, ms/s per player | 0.30 (0.05-0.90) | 20 % x 40 % x 3.2 = 0.26, a little more because blocked rays may be longer |
| lap clock, ns | 58 (50-70) | 1g to 1i: 56-61 |
| stages / `st_vision` | 0.95 (0.80-1.10) | untimed call overhead and counters |

Outcomes: both boots rc 0 at the first try 88 %; all gates pass 75 % (a new sampling scheme: the stage-share and
rays-per-call trust gates are the likeliest to fail); then C1 FOR A DESK READ 25 %, BETWEEN 30 %, CLOSED 45 %.

## 6. Limits known before the run

1. n = 2 boots, one save. Earlier pairs differed a lot between boots on the network side; vision agreed to 5 %.
2. One call in 7 is timed, a systematic sample. The trust gates compare the sample's make-up with all calls.
3. The estimate scales timed laps by counts. A piece whose cost per unit differs between timed and untimed calls is
   mis-scaled; the gates catch only make-up, not that.
4. A measured size for C1 says nothing about purity. That is a separate desk read.
5. Only stalkers are covered (the call from `CAI_Stalker::shedule_Update`). Monster vision uses the same code and is
   not timed here.
6. The base build has the export fix but not the import fix. Vision does not depend on either.
7. Per-player slopes carry the f1/f2 `net_update` gap as a stated limit on any per-player number.

## 7. Pin

To be appended before the first boot: exe hash of `coopload/bin_sv1jm`, reader and `coop_load.sh` hashes, Security's
SAFE and VERIFIED.

Appended 2026-12-05 06:40:56, before any 1j boot:
- `coopload/bin_sv1jm/OurDedicatedDX8.exe` 816fabd49fc883182c5c71bcf62bc84aecf1a9392db4b66af2f3ec2aeff9fc17
  (CI run 47513649461, head 807b3f9ac), pdb 83c6849d20d7c51f9b2cc0d85a1adfdd66bd019269f3515dfd58c81cf92b9a81.
- `tools/sv1j_read.py` 03df5c2875c6045cde1783063d98fc75d69da04a67b691bda6eaa06b1267a165 (self-test 9 of 9).
- `tools/coop_load.sh` 7e33d51d4b687140f3c145b93bf9f0f1f2c1268679f9a7123f66f73d44acfd86.
- Security: SAFE 3f1d0ec, VERIFIED 0feb159 (its own re-download byte-equal; pin 10/10).
- This file before the pin was appended: 0a4615ebfa888b505f586dde4de50182ccda4d95eb056388a3eb335dec781d2a (commit 5ceb58df5).
