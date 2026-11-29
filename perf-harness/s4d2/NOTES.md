# s4d2 notes (2026-11-27, desk only)

These notes go with PREREG-s4d2-npc-pose-DRAFT.md, s4d2_score.py, s4d2_selftest.sh and s4d2_run.sh. Nothing in this
folder has run against the engine. Code: wt-simtick perf/tick-4d c216081fd plus the uncommitted W1 edits (the "W1
commit" to be: uu, pj, pa form I, N5, N6; plan-facts/stage4d2-w1-code-notes-2026-11-27.md). Never compiled.

## 1. How to read the new witness columns
Line lengths: 58 tokens is build 1 (b1off2); 138 is build 2 with `-det_synth_pose` as the W1 commit prints it (uu and
pj). 126 (c216081fd, no W1) and 132 (W1 without pj) are still parsed so that their absence fails or reports by name.
Every reader strips `\r`, because engine files under Wine may be CRLF.

| column | values (sim_pose.cpp:630-740) | read it as |
|---|---|---|
| `p` (6) | neval nlerp nguard nsnap nro_diff nro_equal | per-frame counts. The last two are F5: render-only recalcs that differ from or equal cur |
| `pw` (19) | form u ptick ctick hd hl hp hc hu hdu jd(3) jp(3) jc(3) | first marked skeleton evaluated this frame. Form L: blended. Sn, Sb, Sg, Ss: stock with a reason |
| `up` (2) | hu hl | first skinned leaf uploaded this frame, any skeleton. Stock means hu == hl |
| `pn` (5) | form u hd hl hsim | the named NPC; `X` = found but not evaluated |
| `pa` (26) | kind form cls ba bb u wd(3) ws(3) hd(3) hr(3) ld(3) ls(3) hx hxe | the NPC's active item at its first placement of the frame. Forms: C, R = bone corrections; **I** = corrected with C = identity (bones drawn as read, only the parent moved: c216081fd's S1 path, review F1), NOT a bone correction; O, P, S uncorrected |
| `uu` (4, W1) | nu nud nus nposed | per frame: unmarked-skeleton leaf uploads; of them, leaves handed any matrix that is not the live bone itself (address compare); of them, leaves whose skeleton holds storage; unmarked SKELETONS whose live pose differs from their upload in the immediately previous frame |
| `pj` (4, W2) | bone jw(3) | the witness NPC's bip01_r_hand (else last bone) joint as its mesh is drawn, in world; 4 dashes unless pn is L and the NPC's drawn matrix was set this frame. Compare with pa hd when pa ba == bone |

## 2. Known traps
- **ld == ls is a tautology** (re-review N2). It is only reported. The real check (PA2) is that ld is CONSTANT per
  (kind, ba, bb) across frames, because then it equals the item's offset in its drawn placement frame.
- **pw is comparable only within one run, line by line.** Which skeleton comes "first" changes with exe and switch set
  (S4b review O2).
- **Compare hu with hdu, never with hd.** hu hashes `count` matrices of one leaf; hd hashes all bones.
- **`up` hu == hl holds by construction when the draw is stock** (LL_GetTransform_R = mRenderTransform). It proves
  nothing about WHICH skeleton was uploaded. That is why W1 is needed.
- **pa is present in off runs too.** The child rule runs on every gated frame. Off-arm pa is kind `-`, form P or S,
  cls `-`, u `-`.
- **Absent values are dashes, with fixed counts:** pw 19, pn 5, pa 26, up `- -`. A pw with form L must carry its tick
  pair (the scorer enforces this).
- **Hashes are 16 lowercase hex digits; compare them as strings.**
- **The F5 counters are written only while captures run.** They are 0 in off runs by design, not as evidence.
- **tools/det_run.sh does not move `synth_<tag>.txt`** (lines 44-47). The series script must (prereg 1.4 item 6).
- **Build 1 (SimTick18) does not parse the pose switches** (git grep at 6acb77044). It gets the same command line and
  prints 58 tokens. SimTick18 itself does not exist yet in run/bin (only SimTick14-17 and Stance14).
- **`nposed` can be inflated by a reused skeleton address after a free** (same bone count, consecutive frames). It is
  only a count floor, never a pass condition. A full 32-slot table can only lower it.
- **`nposed` compares consecutive frames only.** A skeleton not uploaded in the previous frame is not counted in this
  one. On an n=0 frame no tick ran since the previous frame's upload (det serial: ticks, bones thread and game thread
  run before the render), so a count there is posing between ticks.
- **`nud` is an address compare, not a byte compare.** A draw array with bytes equal to the live bones still counts.
- **Form I is not a correction.** PROBE_PA_CR, the probe's attach rule and PA2's count use C and R only. TWB32 and PA1
  include I (the break fires on it; PA1 checks I has cls c/p, u = a and hd = hr).
- **The unmarked skeletons headless:** only the first-person HUD hands and HUD item models are expected to be posed
  between ticks, and they are drawn only while an attached item needs rendering (player_hud.cpp:1338-1341). Without
  s4d1 R1 (an active item) expect nposed about 0 and the probe's `optin` stop.

## 3. Code changes (made 2026-11-27, uncommitted, in wt-simtick src/xrEngine and src/xrGame only)
- **W1 (required):** the `uu` column in sim_pose_wit_upload / sim_pose_witness_print (prereg 1.3). Reset with the
  other per-frame counts; the 32-slot table is static and never reset.
- **W2 (optional, done):** the `pj` column (prereg 10.3). Reported in the scorer, not gated.
- **F1:** pa form `I` for the S1 path. **N5:** that path draws `parent_draw * L` without the multiply by identity
  (SimAttachInfo::c_identity). **N6:** the comment at the top of sim_pose.cpp.
- **R2 (series script, harness):** s4d2_run.sh written, `bash -n` only.
- **Still possible, decided by the probe:**
  - the F5 fix in xrGame (design D6) if share > 50 %;
  - the camera-heading lever (design D9) if `pose` stops;
  - a different slot list or an item spawn in the stimulus if `item` stops (prereg 2.2.1); s4d1 R1 itself is now
    the switch `-det_synth_item` on every boot.
- **TOL_LD** is now set by the probe (prereg 7.1): CONST `PROBE_TOL_LD` (0 = PA2's cluster part reported only).

## 4. Verified vs assumed
**Verified at the desk (file:line read at c216081fd, or by mechanical count):**
- the column formats and their absent-dash counts;
- the log line formats;
- u = clamp(alpha) = the witness a;
- the mask and break ranges;
- the break 16 and 32 write sites;
- the opt-in mark path;
- the SimPoseState allocation site (sim_pose.cpp:316), and the layout members (GameObject.h:258, Kinematics.h:130);
- build 1 parses no pose switch;
- det_run.sh does not move the witness file;
- (W1 commit) the HUD hands' render path reaches the upload hook only through render_hud with an attached item; the HUD
  models are re-posed every gated frame in sim_view_present; renderer_r4 in the det profile.

**Assumed [G]:**
- every per-boot time beyond the s4d1 figures, and the ~1 ms/frame hashing cost;
- that NPCs are drawn and blended headless;
- that the Duty NPC is armed and in view;
- that render-only recalcs are byte-equal (F5);
- that the HUD hands are posed between ticks and drawn only with an active item;
- TOL_LD's noise and signal levels (the probe now measures both: PROBE_LD_NOISE, PROBE_HAND_STEP);
- that the actor's body and legs are posed in ticks only (they would add to nposed otherwise);
- that break 32 does not reduce form-C frames;
- every probability in prereg 2.4 and 9.

The probe exists to settle the first five.

**Not verified at all:** that the code compiles, and any real byte the engine writes.

## 5. Differences from the s4d1 template
- There is no part L. PAT re-checks the lever pattern on every part-S witness instead.
- PAT is a gated check but not a harness check, so a missing witness fails by name and does not cascade to NO
  VERDICT.
- New gated checks:
  - SC (on = off, same exe);
  - LB (build 2 bit-off = build 1, gated, build-1 side SimTick18);
  - TWB16, TWB32 (must-fail, per frame);
  - P1-P4, U1, PA1, PA2.
- BENCH_TIMEOUT is 2000 s, not s4d1's 1900 s: 1900 s would be 4.9x the K=3 guess after the added hashing.

## 6. The self-test
`nice -n 19 bash s4d2_selftest.sh` builds synthetic fixtures. Each case must change exactly the verdicts listed for
it. The scorer copy the self-test imports writes a `__pycache__` into its stamp folder; remove it by literal path. The
cases include:
- the counters-differ-with-tripwires-clean case (SC FAIL naming "heap layout" and sim_pose.cpp:316) and its LB
  sibling (naming GameObject.h:258);
- missing-file-by-name, CRLF and absent-dash cases;
- the three must-fails passing (each a FAIL);
- the W1/W2/F1 cases (form I in the good set; I-only corrections fail PA2 and stop the probe's attach rule; U1 storage
  and never-posed; TWB32 on an I frame; pj mismatch reported, pj absent, pj without pn L malformed; PROBE_TOL_LD 0);
- 16 probe cases (TOL_LD rule branches a, b, c included).

Fixtures are synthetic. The self-test must be re-run with a case built on the probe's real bytes before registration.

## 7. Self-test result
`S4D2 SELFTEST: PASS (76/76)`, re-run 2026-11-28 00:19:00 with nice -n 19 after the second-review fixes (the scorer and
this self-test are unchanged; only s4d2_run.sh changed, which this self-test does not run). **That run started 12 s
after rootsim took an EXCLUSIVE claim (00:18:48)**: the check before it found EXCLUSIVE in QUIET-REQUIRED, but the
check was not used as a gate (my error; reported). Folder:
/home/caden/Projects/StalkerGameEngine/wt-render-split/perf-harness/s4d2/selftest-runs/20261128-001900-1524685 (22 MB);
the previous folder 20261127-233722-880626 was removed by its literal path.
Shared box checks (v2): `BOX SELFTEST: PASS (143/143)`, 2026-11-28 00:15:17 (no EXCLUSIVE then), folder
/home/caden/Projects/StalkerGameEngine/wt-render-split/perf-harness/common/selftest-runs/20261128-001517-1467978. The
folders 20261127-234139-942947 and the reviewer's 20261127-235147-1082074 were removed by their literal paths; the
failed first v2 run 20261128-001450-1457920 (140/141, a test-side false positive, fixed) is still there.

## 8. The series script s4d2_run.sh (revised 2026-11-27 after the review and the shared-checks order)
- Modes `probe`, `probe_b`, `probe_fix <n>`, `series`; state in `out/s4d2_state/<mode>[<n>]/` (new each time).
  `--preflight-only` alone: only the shared box checks; `<mode> --preflight-only`: every start check of the mode.
- Box checks come from perf-harness/common/box_preflight.sh (pinned sha256, marker and version checked; see
  common/README.md). No private copy of them is left in the script. Real modes refuse while any BOX_* input or
  S4D2_BOX_LIB(_SHA) is set.
- Refuses while any PIN_ME_ remains (exe names and hashes, Stance14 and user_det full hashes), and in series mode
  while any REG_ME_ remains. The stimulus pin is filled: 1777fb68... (with `-det_synth_item`).
- `-det_synth_item` is on every boot (ITEM in the script, after BASE). After every boot the item line must be one
  `slot N section S` line, the same as the run's first boot.
- det_run.sh (e2980094..., retrofitted 2026-11-27, revised 2026-11-28 twice) gets DET_BOX_TOKEN / DET_BOX_CLASS=shared / BENCH_SAVE=bench1 /
  DET_BOX_WORKER / BENCH_DISPLAY=:141 and runs the shared box checks itself before it touches anything, again on the
  line before each of its writes under run/, and touches nothing under run/ after a stop; its rc 3 is a box stop here.
- Display :141 only, free before every boot. Shared claim with a per-run token, renewed by the same claim before every
  boot, wait capped at 6 h, `want` re-sent each poll.
- Options file restored before every boot (sf1's reason: each exe rewrites its version line).
- Moves `run/appdata/logs/synth_<tag>.txt` into `out/det_<tag>/` after every boot (inside box_guarded: title, Sober,
  engine, play lock on the line before; the options copy likewise);
  a lever boot without it stops by name. Needs det_alife_counts and det_counters at cp1, cp2, cp3.
- Stops on the first crash dump, timeout, box condition (before or during a boot), failed pre-check, missing file,
  item NONE, or failed in-run preflight (after s4p_off2a and after the probe). One retry `<tag>_r1` in the whole
  series, only for an early exit (rc 4).
- No `rm`. Times from `date`. Not run: `bash -n`, plus its `--preflight-only` box mode inside the common self-test
  (fixtures).

Review findings (plan-facts/stage4d2-w1-and-runscript-review-2026-11-27.md), what was done:
| finding | done |
|---|---|
| B2-1 play lock, own claim, Roblox before each boot | shared file checks, before start / claim / every boot / during a boot |
| S2-1 title fails open | shared box_ok_title: any exit but 1 refuses |
| S2-2 claim granted with CLAIMED=0 on a signal | TERM/INT/HUP held over every claim call (`held`); release decided from the claim's receipt (claim-id), not CLAIMED |
| S2-3 det_run in the foreground | background + `wait`; finish TERMs it, KILL after 180 s (third review S3-7), reaps; HUP trapped |
| S2-4 plan on stdin | `read -u 3 ... 3< plan.txt`; every child `</dev/null` |
| S2-5 probe_b renames before the gates | rename inside the loop after every gate passed |
| S2-6 probe_b not gated | needs the first reading ending in STOP with only npc / attach codes |
| S2-7 unbounded wait, `want` once | 6 h cap (class=box), `want` every poll |
| S2-8 saves not pinned | bench1.scop / .scoc pinned (sf1 values, matched 2026-11-27) |
| N2-1 GO anywhere | last non-empty line, CR stripped, exact |
| N2-2 unanchored greps | whole-token command-line match; full-line det_synth and pose lines with the boot's own k, wallclock, break, mask |
| N2-3 retry-path mv unchecked | checked and logged (a failure is logged, not a stop: the retry's file name cannot clash) |
| N2-4 leftover dump | refused at start and before every boot |
| N2-5 prefix pins | full-hash PIN_ME_ placeholders, today's values in the comments |
| N2-6 mismatches 2-4 | `probe_fix <n>`, the reading chain, all six counter files |
| N2-7 options restore, notify | both done, reasons in the header |
| N2-8 resume | prereg 6.4: not resumed; a new full series after the Overseer's word |
| mismatch 5 (in-run regex) | exact k, wallclock, break, mask |

Second review (plan-facts/box-preflight-second-review-2026-11-27.md), in this script: box_preflight.sh v2 (no `check`
call, claim records read from the tool's files, Sober by flatpak, title linger, PTC_* refused); the options copy and
the witness moves inside box_guarded (B-1/B-2); after det_run.sh ends or is KILLed, `wineserver -k` in run/prefix and a
60-s wait from date until no engine of the run tree uses it, else the claim is NOT released and the pids are logged
(S-2); `want` only when no entry under engineperf exists, `withdraw` only of an entry this run made while exactly one
exists (S-3, known limit in common/README.md); the TERM grace counted from date (N-14); done.txt for completed boots
only, boots.txt for every boot with its rc (N-13); the claim tool's tuning variables dropped for its calls.

## 9. Exit paths of s4d2_run.sh (what each one releases and stops)
"Own claim" = released by its claim-id from claim_calls.txt; with no id, by name only if the claim carrying this run's
token is the only claim under engineperf; else left to expire (<= one claim period, CLAIM_MIN, section 11). "Own child" =
this run's det_run.sh (BP) and its sleep (SP); nothing else is signalled.

| exit path | when | stop record | queue entry | claim | child | notify |
|---|---|---|---|---|---|---|
| refusal before the state folder (exit 2; box-only mode 1/2/3) | usage, BENCH_DISPLAY, shared file bad, overrides in a real run, placeholders, box check, pins, cfg0, display, dump, folders, reading chain | none (no folder yet) | none made | none made | none started | no |
| `--preflight-only` / `<mode> --preflight-only` (exit 0) | all checks clear | none | none | none | none | no |
| claim wait capped (6 h) | box never clear or claim refused | class=box | withdrawn only if this run made the entry and it is the only one under engineperf | none unless a claim call committed one: then own claim | none | yes |
| gate stop before a boot | box check, claim renewal, display, cfg0, pins, dump, options restore, folders | class=box or fault | none (left the queue at the claim) | own claim | none running | yes |
| box condition during a boot | play lock, title, Sober, another claim of ours, EXCLUSIVE (every ~5 s) | class=box, the reason names the check and the boot | none | own claim, only once no engine is left in run/prefix (else NOT released, pids logged) | TERM det_run.sh (on a signal its cleanup touches nothing under run/: wineserver -k in run/prefix, its own Xvfb/openbox, the files left listed by name; user.ltx is NOT restored), KILL after 180 s (from date), reaped; then wineserver -k in run/prefix if an engine is left | yes |
| boot result stop | rc 3, 4 (second), 5, other, crash dump (9) | class=box (rc 3) or fault | none | own claim | already ended | yes |
| after-boot stop | missing file, item NONE / different, a box refusal before a move (nothing moved), in-run preflight | class=fault (box for a box refusal) | none | own claim | already ended | yes |
| TERM / INT / HUP at any point after the state folder | the trap | class=box, `interrupted=<tag>` if a boot ran | as "claim wait capped" | own claim (a signal during a claim call is held until the call returns, so its receipt is on disk) | as "during a boot" | yes |
| a signal during finish | ignored (`trap '' TERM INT HUP` at its start) | finish completes | | | | |
| normal end | plan finished | class=done | none | own claim | none | yes |
| bash dies another way (KILL of the driver) | cannot be trapped | not written | left (the queue's TTL) | left to expire | det_run.sh keeps running to its own end or timeout: NOT covered | no |

No memory file was written under ~/Documents: the brief forbids writing there.

## 10. Fix round 2026-11-28 (plan-facts/s4d1-driver-review-2026-11-28.md: S-1, S-2, S-3, N-1, N-5 hold here too)
s4d2_run.sh was then sha256 65d13233... (f885501efda874ce6d6bd1b6084eec730cd9458294107d5ab2c05de5fc0bd29d with the exe pins of d32946fee; was 2777c68f...; now fd07a9c4..., section 11), the same changes
as s4d1_run.sh (s4d1/NOTES.md 9.8):
- S-1: one `claim` per call (acquire); before every boot `renew engineperf <min>` with QR_CLAIM_ID = that claim's id
  (quiet-required.sh renew_own extends exactly that record when nested, keeps the id with one record), never a second
  `claim`; finish()'s release_mine releases every distinct `claim-id:` in claim_calls.txt. Section 9's "own claim" now
  means all of them. (Superseded in section 11: only the call's own claim id is released.)
- S-2: box_claim_has_token in box_gate and watch_boot: a lost claim is a box stop.
- S-3: engines_gone right after det_run.sh returns (rc 10 = fault stop "an engine still used run/prefix").
- N-1: TERM/INT/HUP held from the launch until BP is set. N-5: deadline before every claim attempt, sleep cut to it.
Not changed here: CLAIM_MIN (one boot's timeout + 10 min, renewed before every boot), test content, modes.
Checked: `bash -n`; `--preflight-only` box mode on fixtures rc 0; `probe --preflight-only` refuses by name on the
PIN_ME_ placeholders as before; common/box_preflight_selftest.sh (which runs this driver's refusals and its structure
test) re-run, result in s4d1/NOTES.md 9.8 / the coordinator's report.

## 11. Re-check 2026-11-28 (plan-facts/s4d1-driver-review-2026-11-28.md "Re-check after fixes", R-1)
s4d2_run.sh is now sha256 fd07a9c4a6cb3eeab34de532370e348855a3d29f06265679d92bfda2c28cdada (edited over the pinned f885501e...,
the exe pins kept). Same R-1 change as s4d1_run.sh (s4d1/NOTES.md 9.9), plus the claim period and the watch cap:
- **Renew id:** renew_call keeps the tool's output (renew_last.txt, all in renew_calls.txt) and compares the last
  `claim-id:` with CLAIM_ID0; another id or none is a box stop before the boot (nothing under run/ touched).
- **Release:** only CLAIM_ID0 (or, before it was set, the acquire claim's one printed id); never an id a renewal
  printed. Section 9's "own claim" means that one id.
- **Claim period:** s4d1's renewal-to-renewal formula, each term for this driver: GATE_AFTER_S 150 (display wait 20 +
  cfg0 / pins 10 + box_gate 40 + the options copy's box_fresh 40 + the last box_gate 40), BENCH_TIMEOUT + WATCH_EXTRA_S
  1020 + one watch pass (5 + 30), the stop (CHILD_GRACE_S 180 + 1 + box_wine_kill 60 + ENG_GONE_S 60), AFTER_BOOT_S 80
  (the witness move's box_fresh 40 + the next box_gate 40): BENCH_TIMEOUT + 1586 s in whole minutes. Probe and a 2000-s
  series: 60 min per period. Refused above 180 min, so BENCH_TIMEOUT may be up to 9180 s (PROBE_BOOT_S up to
  ~1836 s, against ~390 s [G]). Each period covers one boot (renewed before every boot), so the series' total time is
  not bounded by 180 min: the draft's 6.3 estimate is ~1 h 24 min for the 16 scored boots, ~1 h 31 min with the probe.
- **Watch cap:** watch_boot stops a boot still running BENCH_TIMEOUT + WATCH_EXTRA_S after its start, class fault.
  WATCH_EXTRA_S 1020 = 1.5x det_run.sh's own worst time outside its LIMIT for this driver's call (no claim, no
  -det_save): <= ~382 s before the engine start + <= ~296 s after LIMIT (derivation in the script). Flagged: under 2x.
- **Not changed, flagged:** CHILD_GRACE_S 180 against det_run.sh's cleanup after a TERM of up to ~166 s by the same
  bounds (the command in flight, up to wineserver -w 30 s, then stop_wine <= 131 s and its own kills ~5 s): 1.08x.
  s4d1 uses 250 s for the same cleanup. Raising it would lengthen the claim period by the same amount.
- Fixture checks (sub-second, nice 19): box-only rc 0; probe preflight rc 0 printing CLAIM_MIN=60; TIMEOUT_PROBE 9180
  gives 180 and passes, 9240 is refused by name (181 min); series preflight refuses the four REG_ME_ values by name;
  renew_call and release_mine alone against a fake claim tool: our id rc 0, a foreign id rc 3, no id rc 3, a refusal
  rc 1, and in every case only our id released. Not tested: the wall cap firing, the real claim tool, any real mode.

## Teardown witness line (2026-11-28 04:16, scorer change after build 1's probe)
- **What happened:** build 1's probe (s4d1, 2 boots, 03:56-04:08) was stopped by the pattern rule: "F 16270 follows
  F 16249" (probe15: F 16252 after F 16231). The engine writes ONE witness line during teardown, after "- Disconnect":
  cp3 was at F 16247, two normal lines follow, then one line 21 frames later with no actor (s2 all dashes). The
  fixtures never had this real tail. This scorer has the same pattern rule and reads the same witness, so it would have
  stopped build 2's probe the same way.
- **Change (both scorers, same code):** TEARDOWN_MAX = 2. The trailing block of witness lines that are after the cp3
  frame AND have no actor is dropped before any rule reads it, when it has 1 or 2 lines; the count per run is printed.
  More than 2, no cp3 line, or a no-actor line that is not trailing: nothing dropped, the old rules read them.
  Bound: observed 1 per boot on 2 of 2 real boots; 2 = exactly 2x (flagged: not above 2x).
- **Self-test:** fixture = the real last 30 witness lines + matching log lines of both boots (sha256 checked in the
  test). Cases: real tail passes with 1 dropped; the old rule (TEARDOWN_MAX 0 copy) fails on it with "follows"; 3
  trailing lines, a no-actor line before cp3 or at cp3, a jump with actor columns, and no cp3 all fail.
  Result read by me: S4D2 SELFTEST: PASS (86/86), folder selftest-runs/20261128-041630-563632.
  No existing case was changed. Hashes now (not registered): s4d2_score.py fa79a3f31102c8f2..., s4d2_selftest.sh
  8e7e33a93d3e1713....
- **Not covered:** a contiguous no-actor line at or before cp3 passes as before (no new rule). Build 2's own probe has
  not run; whether its teardown also writes exactly one line is build 1's observation carried over, checked there.

## Self-test exit code (2026-11-28, after the fault found in s4d1 at its registration)
s4d2_selftest.sh exited 0 after a Python crash and after failed cases: its last command was an `echo`, the Python ran
as `python3 | tee` and the pipe's status was not read, and the Python printed FAIL (n/m) without a non-zero exit.
Earlier results were read from the printed `PASS (n/n)` line, which was right, so they stand. Fixed the same way as
s4d1: finish() exits 1 unless every case passed; the wrapper reads PIPESTATUS and ends with a FAIL line and exit 1.
Two cases added, selfcheck_crash and selfcheck_fail: they re-run this same file with S4D2_SELFTEST_SELFCHECK=crash|fail
and require exit 1 and the wrapper's FAIL last line. No existing expectation changed. Result read by me:
S4D2 SELFTEST: PASS (88/88), exit 0, 5.4 s, folder selftest-runs/20261128-125740-3233760; by hand, crash exit 1 and
fail exit 1. s4d2_selftest.sh is now sha256 d957480e8e0da44e7eac05ac23939b4bfdc91c6d5c6399d821078ff36dc4b2a3
(was 8e7e33a93d3e1713...). Scorer and driver unchanged.
common/box_preflight_selftest.sh ended on an `echo` too (exit 0 on a FAIL; bash only, no hidden crash): FIXED
2026-11-28 evening, see the hold section below (195/195, and FAIL exit 1 shown with a one-case-short copy).

## Hold between boots, ported into s4d2_run.sh (2026-11-28, desk only; the driver is still a DRAFT, nothing booted)
- Limits first. Not registered; Security has not seen this driver revision; no series has used hold mode anywhere.
  Not tested: the withdraw timeout inside finish() (same 60 s bound as the release, which has a case); the modes probe_b
  and probe_fix in the hold fixture (probe and series were run); a real 21:00 stop and a park across a DST change; the
  few ms between the last flag check and the launch of det_run.sh. The re-probe's rename of out/det_s4p_probe happens
  inside the gates, before the last flag check: after a park the gates run again and skip the rename (read in the code,
  no case). The flag is not checked before the first claim (s4d1 NOTES 12, N-7).
- s4d2_run.sh: fd07a9c4... (commit 5629ef4c) -> sha256 2c5b8ac6b37bbedee514154becfdb431aa9d90423d9cadeaa51d1d4419a7cb0e,
  239 changed lines in 16 hunks. The hold section is s4d1_run_hold.sh revision 4 (s4d1 NOTES 12), flag file
  out/s4d2_state/HOLD (set: mkdir -p out/s4d2_state && echo "reason" > out/s4d2_state/HOLD; clear: rm that
  file. The mkdir matters only on a clean tree before the first start).
- New against revision 4, possible because this driver is not registered: finish()'s own release and withdraw run under
  the same 60 s bound (QR_TO set in finish; helper qr_said names a timeout in the log). A claim tool that hangs for good
  no longer hangs the stop path: the log says "claim <id> NOT released: the claim tool gave no answer within 60s; it
  expires by itself".
- Lines changed outside the hold section: qr() (optional timeout prefix, empty except in the park path and finish),
  qr_said(), release_mine (after a park only a granted claim's id; timeout text), finish (bound, closes an open park,
  hold counters in the end and notify lines), on_sig wording, a comment at CLAIM_ID0, withdraw_mine (timeout text).
  Nothing about any boot: the fixture case noflag_vs_registered runs the pre-port driver (git show 5629ef4c, checked by
  sha256) beside the new one; boot lines, plan.txt, boots.txt, done.txt and the stub boot order are identical.
- s4d2_hold_selftest.sh sha256 f1f8ee199f87cf6dba8557acd15538d7a5e41bf33a3bf34b74b75e724df092d0: 55/55 (31 cases, 24
  mutants), exit 0, my own run 19:42-20:19 (wall 2222 s), folder s4d2/selftest-runs/hold-20261128-194243-1130213.
  s4d2 has one boot in probe mode, so the cases that need a second boot run in series mode.
- Test expectations changed during the port with the driver unchanged (two failed full runs before the passing one):
  mutant runs got their own case folders; the flag-during-gates case checks for a boot before it waits for a park (in
  probe mode the mutant boots once and ends without parking, so waiting for a park first timed out).
- s4d2_selftest.sh (scorer only; it does not read the driver) unchanged d957480e...: 88/88, exit 0, folder
  s4d2/selftest-runs/20261128-194238-1129043.
- common/box_preflight_selftest.sh DOES read this driver (preflight-only forms, a text scan, functions taken out by
  text): 195/195 against the ported driver, folder common/selftest-runs/20261128-201955-1708830. Its exit code now
  follows the result (it ended on an echo: exit 0 even on FAIL); shown by a copy with one case subtracted: FAIL
  (194/195), exit 1.
- To do before registration: Security on the new driver hash; the PREREG's stop rules need the hold rules (sightings
  while parked are logged, not stops; the 21:00 cap; release at the park and re-claim; never resume unclaimed).

## Hold mode revision 5 in s4d2_run.sh (2026-11-28 night, desk only; after CodeRabbit's review of the hold commits)
- Limits first. Still a draft: not registered, Security has not seen it, no series has used hold mode. Not tested:
  probe_fix mode in the hold fixture; a real 21:00 stop or one across a DST change; the real claim tool (stubs only);
  the withdraw retry inside finish() (the retry at the next flagged poll has a case). The flag-removal time in the
  fixture is the renamed file's ctime, which can read a few ms before the move, so the boot-after-removal check is
  weaker by that much. The withdraw retry tells "our" queue entry by its line; a want by another job of the same worker
  in the same second would write an identical line.
- Review record: plan-facts/coderabbit-hold-mode-2026-11-28.txt (20 findings on 0ff9602c5..a062f7b3d). Every finding
  that points at s4d2 was confirmed against the code and fixed here, each with a case and a mutant where one is possible:
  1. A re-claim granted at or after the 21:00 cap (the call began before it) is not used: box stop, finish() releases it.
  2. A stop while parked never looks at or kills engines in run/prefix (before: stop_child ran engines_gone, and
     box_wine_kill would have run `wineserver -k` on the next job's engines; the parked driver holds no claim).
  3. The re-claim's id is stored inside the held call, so a signal held during a granted re-claim releases it by id.
  4. The re-probe's rename of out/det_s4p_probe moved from gates() to pre_boot(), after the last flag check (a stop
     while parked after the rename left a state that probe_b's start refuses). PREREG 2.1 has the restart step.
  5. The flag is checked again after the box checks, before the claim call: back = no claim, no want.
  6. A withdraw that timed out stays pending and is retried, only while the queue entry is the line this run wrote.
  7. The by-name release logs "released" only when the token is verified gone.
  8. Header: the HOLD command with `mkdir -p`. Fixture: non-cap cases get a cap about 24 h away (they failed when run
     near 21:00), the removal time is the rename's ctime, stub children are ended by pid and start time, and the
     historical driver is loaded only by the case that uses it.
- Files: s4d2_run.sh sha256 76703a14daf1e865ecf0677bb420e213211e0b261fde6733abf43354f7a83803 (75 changed lines against
  2c5b8ac6...); s4d2_hold_selftest.sh sha256 12b0f8a4b396fff567899154a2360f24e099ec77de2ce405cccc79606eb88771.
- My own runs, 23:25-00:15: s4d2_selftest.sh 88/88 (folder selftest-runs/20261128-232548-2470102), common box self-test
  195/195 (common/selftest-runs/20261128-232553-2471166), hold fixture 71/71 (39 cases, 32 mutants; wall 2957 s; folder
  selftest-runs/hold-20261128-232605-2481197). All exit 0. Earlier run folders named above in this file were deleted as
  superseded.
- Test expectation changed with the driver unchanged: mutant reflag_ignored now also deletes the new flag check before
  the claim call. That check is a second defence and masked the mutant (first full run of revision 5: 70/71).
- s4d1/s4d1_run_hold.sh (revision 4) is NOT fixed and keeps these defects; it is frozen as a superseded reference.

## PREREG 6.4.1 checked against s4d2_run.sh 76703a14 (2026-11-29, desk; text only, no code change)
Each sentence of 6.4.1 with the code that makes it true (line numbers in 76703a14):
| 6.4.1 statement | code |
|---|---|
| parks between boots, series goes on | main loop 942-946: hold_wait returns 0, then gates, boot |
| flag = any kind of file out/s4d2_state/HOLD | 231 `HOLD=$ST/HOLD`; 786 hold_present (`-e` or `-L`) |
| read at the top of each slot, after the previous boot is recorded | 942 hold_wait is the first step of the slot loop; after() and inrun_check end the previous pass |
| read again after all gates; only pre_boot between it and the boot | 943 gates, 944 hold_present -> continue, 945 pre_boot, 946 boot |
| first slot and a _r1 retry pass the same checks | the retry does `continue` inside the same loop (rc 4 branch) |
| the first claim is taken before the first check | acquire runs before the main loop (N-7, a known cost) |
| a boot in progress is never touched | no hold read in inrun_check, watch_boot, boot (722-785) |
| claim released by id at the park; none held, nothing renewed | 798-809 park_release (`qr release $W "$id"`, verified by token, CLAIM_ID0 emptied); renewals only in gates (667) |
| logged, not stops, while flagged: play lock, title, Roblox, engine, EXCLUSIVE | hold_wait loop `for c in play_lock title roblox engine exclusive` |
| a stop while parked checks no prefix, stops no engine | 498 stop_child, PARKED branch |
| flag gone: waits for title and Roblox, memory included | hold_wait `elif ! box_ok_title` / `elif ! box_ok_roblox`; 810 title_mem_left |
| new shared claim by the start's steps; refused = parked, retry every 60 s | 842 reclaim_pass (box_preflight_all shared, reclaim_call, want_call); 232 RECLAIM_POLL_S=60 |
| never resumes unclaimed | hold_wait leaves its loop only at `rp = 0` with CLAIM_ID0 set (reclaim_pass returns 2 without an id) |
| flag back before the boot returns to the park; a just-granted claim is released | reclaim_pass `hold_present && return 3`; hold_wait "flag set again during the re-claim" -> park_release; 944 |
| gates run in full after the re-claim; a refusal is a normal stop | 943 `gates ... || finish` |
| park ends as a box stop at the first 21:00 after it began | 233 HOLD_UNTIL_HHMM=2100; 865 hold_until_epoch; hold_wait `now -ge HOLD_UNTIL` -> halt box |
| a grant at or after the cap is not used | hold_wait, after the grant: `date -ge HOLD_UNTIL` -> halt box |
| stops while parked (signal; cap; unverified release; grant without a usable id; timed-out claim that cannot be undone or told) | 551 on_sig (halt box); park_release return 1; reclaim_pass return 2; 831 reclaim_orphan |
| end line reports holds, seconds parked, refused re-claims | 548, 549 |
| the log names the tags of each park | hold_wait "parked before $t"; 792 park_end |
Corrected in the draft: (1) the second check is not the very last step (pre_boot follows it); (2) "a queue head of
another worker" is not in the logged list, and the park poll does look for engines (it never stops one), so the sentence
now speaks only of the stop path; (3) the list of stops while parked now names each case the code has.
