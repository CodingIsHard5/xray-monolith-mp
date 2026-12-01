# Fixed-tick test, new build (leg fix + smoother drawing) — about 10 minutes

## Start
- Double-click `~/Projects/StalkerGameEngine/play/simtick-test.desktop` (or copy it to the desktop first).
- It loads a test save in Army Warehouses. It uses its own folder, settings and Wine prefix: your GAMMA install and saves are not touched.
- Loading in should be smooth (the A-Life warm-up is on). To compare without it, type `alife_warmup 0` in the console (~) and load a save.
- If nothing opens, a pop-up says why (most likely a benchmark of mine is running: try again in a few minutes).

## Switch
- **Numpad 9** = simulation at 30 per second. **Numpad 6** = 60. **Numpad 0** = off (the normal engine).
- It starts at 30. If a numpad key does nothing, open the console (~) and type `sim_tick 30`, `sim_tick 60` or `sim_tick 0`.
- New in this build: your own body, its shadow, tracers and the crosshair move smoothly between game ticks. To see them without that, type `sim_4d_mask 0` in the console; `sim_4d_mask 7` turns it back on.

## Look at (at 30, at 60, and off to compare)
- **Mouse look:** turn slowly and fast. Smooth as off, or stepping or lag?
- **Hands and weapon:** draw, reload, aim in, sprint, walk up to a wall. Anything jumping, detached or late?
- **Your body, shadow, tracers, crosshair (new):** look down at your body and its shadow while moving, fire a burst and watch the tracers, and watch the crosshair while you turn. Smooth, or stepping?
- **Other stalkers and mutants:** walking smooth or stepping? Do their weapons stay in their hands? The bug where a body or gun vanished with the tick on is fixed in this build. Do their legs and feet look right on slopes and stairs, with no jitter or sliding?
- **Shooting:** does the shot go where you aim? Does anything feel late (fire, reload, wheel, buttons)?

## Tell me:
- Which feels best: 30, 60 or off? Would you play at 30?
- Your body, shadow, tracers and crosshair moving smoothly between ticks: better, worse, or the same as `sim_4d_mask 0`?
- Did any stalker's body or gun vanish or sit in the wrong place?
- Anything that looked wrong, and which setting it was on.
- Known, no need to report: particles, lights on moving things, and NPC animation still step at the tick rate. If the held weapon's shadow jumps or flickers in sunlight (tick on), that is a suspected bug we know about.
