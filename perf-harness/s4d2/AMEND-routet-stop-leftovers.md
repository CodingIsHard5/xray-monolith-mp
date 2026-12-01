# Amendment: what an ordered stop leaves behind (Route T), 2026-12-01

This sits beside `PREREG-s4d2-routet.md` and does not change it. It changes no measurement code: the driver,
reader, registration and exe are unchanged and pinned (`engineperf-s4d2-routet-20261130.sha256`).

## What happened
At 06:12:33 the launch wrapper stopped boot 1 (`s4t_s_a`) when the title check fired. The Overseer found the cause:
a Steam update of AppId 275850 started a short-lived wineserver. The check failed closed. Result: 0 boots, not a
retry. On the re-arm the wrapper waited 30 minutes for the gates, and then the driver's preflight refused because
of state the stop had left.

## The three kinds of leftover state
1. **Run outputs:** `out/det_s4t_<tag>/` (boot.start, wine_stderr.log) and the driver's stdout
   `out/s4d2_routet_driver_stdout.txt`. The wrapper refuses while either exists.
2. **Driver state folder:** `out/s4d2_state/routet/`. The driver refuses while it exists ("must be new").
3. **Files under `run/appdata/`:** the stopped boot's engine logs `run/appdata/logs/*s4t_<tag>*`, seven files. The
   trace `det_trace_s4t_<tag>.txt` has no boot suffix, so a new boot could append to it. Also
   `run/appdata/user.ltx` still holds the det settings: after a signal the driver skips the restore on purpose
   ("a signal is a stop; nothing under run/ is touched"). The next boot overwrites it before the engine starts,
   but until then the bench appdata is not stock.

## What a future stop needs (manual, after the Overseer's word)
- Move kinds 1 to 3 into `out/routet_stopped_<date>-<time>/`. Moves only, nothing deleted. Add a CAUSE.txt there.
- Restore `run/appdata/user.ltx` from `out/user.ltx.orig` once Caden is not playing, and check by sha256 that the
  two match.
- Re-arm the same wrapper.

The moves stay manual. They happen right after a stop, while a title may still be running, and the driver's own
rule is to touch nothing under `run/` after a stop.

## Wrapper change (`routet_launch.sh`; it was a scratch script until now)
- At start, before waiting on the gates, it refuses on any of the three: the state folder, any
  `run/appdata/logs/*s4t_*` file, or a `user.ltx` that differs from `.orig`. Before this, the refusal came only at
  preflight, after the gate wait.
- After a stop it prints the leftover list and the user.ltx state. It moves nothing.
- It contains no measurement code and changes no timing, cap or gate.

## Done on 2026-12-01 for the 06:12 stop (Overseer approved)
Moved into `out/routet_stopped_20261201-0612/`. Restored `user.ltx`: sha256 3efd38ee... equals `.orig`. The
at-stop copy is kept there as `user.ltx.at_stop`.
