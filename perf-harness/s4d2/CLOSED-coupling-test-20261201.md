# Closed: the real-clock coupling test (Overseer ruling (c), 2026-12-01)

Closes the line in `PREREG-s4d2-base2.md` section 8, `PREREG-s4d2-base3.md` section 9 and `PREREG-s4d2-couplea.md`.
Stage A ran once, read once: `couplea_reading.txt` (7ce8f896, fb90b113d). Its result was NO w QUALIFIES, so stage B
does not run and gets no registration.

## Limits
- Stage A decided nothing about the lever. No real-clock lever boot was ever made.
- What stands for Rule One on the fixed-tick lever is Route T only (`routet_reading.txt`, 6f9f169b4): NO GROSS EFFECT
  SEEN, PREFIX EXACT. That holds under the det seed, clock and serial-vision pins, does not cover real-clock effects or
  worker-task timing, and does not exclude a lever effect smaller than the stock spread.
- The real-clock coupling is therefore NOT tested. Caden's feel test (play pack, switch on and off) is the only
  check of it.

## Why it stops (Overseer)
- Real-clock stock already takes a rare branch on its own, about 1 boot in 9. Under the real clock the lever could
  only show up as a change in that branch rate, and seeing such a change would take dozens of boots per arm.
- A branch-aware rule written now would be fitted to s4c_h's branch after seeing it.
- The decision-relevant result is already in (Route T).

## On record (observations, they decide nothing)
- **Branch.** Every real-clock stock pair parts at t 165 ms. s4c_h is a branch of one: against every other boot it
  differs on enemy in 3.28 % of entity-updates, while the other eight agree to within 0.013 %. Pinned stock showed
  the same kind of split on enemy ({a, c, h}).
- **Spread.** With the clock and vision pins off, stock spreads no more than pinned stock: median share_any 23.5 %
  against 24.9 %. My prediction that it would be larger was wrong.
- **Open: wall time.** Real-clock stock boots took 152 to 158 s; pinned stock boots took 173 to 189 s (both include
  load). Not explained and not chased (Overseer).

## Loose ends
- Security nits on stage A, not fixed because no later file reuses them:
  - `couple_read.py` runs zstd from PATH;
  - `couplea_launch.sh` cites `AMEND-couplea-stop-leftovers.md`; the real note is `AMEND-routet-stop-leftovers.md`.
- Prune: the nine uncompressed stage-A logs are listed to the janitor (551.7 MB; my "531 MB" was MiB). The .zst
  files and `out/couplea_xraylog_sha256_before_zstd.txt` are kept.
