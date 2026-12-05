# Stalker engine speed: what is waiting on you

2026-12-05. Ten items, biggest gain first. SP = single player, CO-OP = co-op server only.
Everything else on both lines is done, closed, or too small to be worth it.

## 1. Co-op server build with the two fixes (CO-OP)
- **You would notice:** nothing in play. The server has more room before it slows down.
- **Gain, measured:** 42 to 57 ms of every second of server time, with nobody connected (30.6 to 45.6 from one fix,
  11.5 from the other). About the same with 8 players. Bench box, one save, 2 boots each.
- **Proof:** the old and new versions of the changed tests gave the same answer every time, about 350 million
  comparisons per boot, 74 object types, zero differences. Nothing that gets written changes.
- **Not proven:** there is no whole-game old-against-new comparison for co-op. 11 monster types and 11 other object
  types were checked by reading the code only.
- **Question: put these two fixes into the co-op server build? Yes or no.**

## 2. One server program per busy map (CO-OP)
- **You would notice:** players on different maps stop slowing each other down. Map changes hand you to another
  server program.
- **Gain:** not measured. Estimate: with 8 players over 2 or 3 maps, each program carries 6 to 12 less of the 19 ms
  per second each player costs. Zero gain if everyone is on one map.
- **Proof:** none. High risk: A-Life across maps, saves and map changes all need new work.
- **Question: should I plan this (plan only, no code)? Yes, no, or later.**

## 3. Fixed game tick, separate from drawing (SP, and co-op clients)
- **You would notice:** more frames per second. Possibly a slightly different feel in aiming and movement; that is
  what the test is for.
- **Gain, measured:** at 60 ticks a second, 168 to 203 frames a second; typical frame 5.66 to 4.10 ms; game logic 360
  to 215 ms per second. Bench box, one scene.
- **Cost, computed:** input-to-screen delay 8.9 to 14.2 ms.
- **Proof:** bench numbers, three tick rates, repeat runs within 1 % (the 30-tick runs 7 %). You said yes to the
  idea on 11-25 with a switch kept for feel tests.
- **Not proven:** how it feels. The test pack is built and staged; it is not in your game.
- **Question: say "ok stalker build" to get the test pack, or no.**

## 4. Fewer far-away NPCs awake per extra player (CO-OP)
- **You would notice:** with several players, NPCs far from everyone go to sleep sooner. Lives change.
- **Gain:** not measured. Estimate 3.4 ms per second per player (1.5 to 5) if the awake distance for extra players
  drops to 0.7 of today's.
- **Proof:** none for the size. It is known that most of each player's cost is NPCs woken around them.
- **Question: is a shorter awake distance for extra players acceptable? Yes, no, or a number (1.0 = today).**

## 5. How many nearby NPCs think at full speed (CO-OP)
- **You would notice:** if lowered, NPCs near players react a little slower.
- **Gain:** not measured in spread-out play. Estimate 2 to 8 ms per second per player. Today: up to 24 NPCs within
  150 m at 10 times a second.
- **Proof:** none; on my test save only 3 NPCs were inside the limit.
- **Question: may the limit go lower? Yes, no, or a number of NPCs.**

## 6. Player scripts from mods (SP)
- **You would notice:** depends on the mod; some mod features would update less often or be trimmed.
- **Gain, measured:** the player's script update costs 0.96 ms per frame in total. Per mod: missing.
- **Proof:** one bench measurement of the total. No per-mod split exists.
- **Question: do you want a list of what each mod costs, so you can pick? Yes or no.**

## 7. NPC stance-and-animation script, made cheaper with the same result (CO-OP, also runs in SP)
- **You would notice:** nothing, if done right. It needs changed script files in your play pack.
- **Gain:** the script costs 0.87 ms per second per player, measured. The saving is a paper estimate: 0.3 to 0.9.
  SP gain: missing.
- **Proof:** none yet. It would be tested old against new before you see it.
- **Question: may changed game scripts go into the play pack for this? Yes or no.**

## 8. Weapons get their own dice (CO-OP)
- **You would notice:** nothing you could point at, but the random rolls of the whole game come out in a different
  order, so a given save plays out differently than before.
- **Gain, measured:** 0.63 ms per second per player.
- **Proof:** the cost is measured. Keeping the game identical is impossible here by design.
- **Question: is a different order of random rolls acceptable for this gain? Yes or no.**

## 9. Server bug: NPC update rates depend on a camera that sits at the map's zero point (CO-OP)
- **You would notice:** fixing it changes how often NPCs far from the zero point update. Could be faster or slower.
- **Gain:** not measured; it can go either way.
- **Proof:** the bug is read in the code and is in the stock engine.
- **Question: fix it so rates follow the players? Yes or no.**

## 10. Server crash when one monster kills another (CO-OP, a bug, not speed)
- **You would notice:** the co-op server can die with a script error when mutants fight. Seen once in my test.
- **Gain:** none; it is a crash fix.
- **Proof:** one crash, cause read in the log. It is written up in BUGFIXES.md and not fixed.
- **Question: should it be fixed now? Yes or no.**

## Not on this list
Already closed, no decision needed: NPC vision (cannot be sped up without changing the game), NPC planning re-checks,
the weapon recompute without new dice, and everything under 0.5 ms per second per player.
