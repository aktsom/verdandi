# M64: the Push 2 encoder touch trail feels fluid (touch release path only)

## What the owner measured (Windows, build 01007c6 = M63, ARC TRAIL 31, Push 2 encoder 2)
- Touch off came 79, 128, 151 and 167 ms after the last turn: the real Push 2 delay is about 80 to 170 ms. The trail started every time (the 0.20 s grace works).
- The release speed was 14, 943, 5529 and 7143 ticks/s for flicks that felt alike: the speed came from the last 70 ms of turns only.
- It feels wrong in two ways: the ring stands still for 80 to 170 ms after the finger lifts and then starts (a "stick"), and it takes force to be sure of a trail.

## What changed (touch release only; the mouse drag path is as before)
All in `matron/src/platform/linux/arc_trail.h` (`arc_trail_touch`, `arc_trail_advance`), the log line in `sdl_bridge.cc` (`arc_trail_touched`).

A. **Steadier speed.** The speed is the strongest of the 70 ms speeds whose window ends up to `ARC_TRAIL_TOUCH_STRETCH` = 0.15 s before the last turn, in the direction of the last motion (a turn back at the end is not trailed the old way round), capped at
   `ARC_TRAIL_TOUCH_CAP` = 4000 ticks/s (about 4 turns a second; the mouse cap `ARC_TRAIL_CAP` of 6000 is unchanged). One small final tick no longer gives no trail; a very hard flick no longer gives 7143.
B. **No stick.** The touch note comes `gap` after the last turn (the ring did not move meanwhile). The trail starts *as if it had begun at the last turn*: the distance it would have gone in the gap is the **catch-up**
   (`v * tau * (1 - exp(-gap/tau))`, at number 64 `v * gap`), delivered over `ARC_TRAIL_CATCHUP_TIME` = 0.04 s with the shape of half a sine (no jump at either end), and the trail goes on from the speed the gap decayed
   (`v * exp(-gap/tau)`). The whole run (catch-up plus trail) is as long as a trail begun at the last turn, whatever the gap. The ticks go out through `arc_turn` like every other turn: scripts and SHARE ARC get them, the
   fractions are carried by the window's accumulator. A finger held and still starts nothing (only a touch off starts a trail); a touch on, a turn or a press ends a running trail and its catch-up at once.
C. **Log.** The touch off line now says the speed window used and the rest (the numbers in this example are illustrative, not a measurement):
   `arc trail: touch off, ring 1, number 31, 15 turns noted, last turn 128 ms before, release speed 2143 ticks/s (the strongest 70 ms window within 150 ms of the last turn, it ended 0 ms before it; used 2143), catch-up 70.8 ticks, speed at start 1537 ticks/s: trail STARTED`
   - `release speed` = the strongest 70 ms speed found (before the cap); `it ended N ms before` = how long before the last turn that window ended; `used` = after the cap; `catch-up` = the ticks of the gap; `speed at start` = the speed after the gap's decay.
D. **Not changed:** the mouse (the history is larger now, 128 samples, but the mouse release still looks at its last 32: tested), the grace (0.20 s), the stop rules, number 64's no cut-off, OFF.

## Choices I made (the brief left them to me)
- "Strongest recent motion" = the peak of the 70 ms windows (not the average of the stretch): it keeps the speed at what the hand did, and the cap tames the peaks.
- The touch cap is 4000, separate from the mouse's 6000: one constant, `ARC_TRAIL_TOUCH_CAP`. If a hard flick feels too slow or too wild, that is the number to move.
- A hand that sped up, slowed down and lifted within the grace still trails at the strongest speed of the last 150 ms. The device cannot tell a slow hand from a late sensor; 0.15 s is the compromise (`ARC_TRAIL_TOUCH_STRETCH`).

## Tests
- `linux/tests/arc_trail_test.c` (also run against mutants: no catch-up, no stretch, no cap each fail it): catch-up distance, whole run equals a trail begun at the last turn for gaps 80 to 190 ms, no step above the smooth bound, catch-up in within 40 ms, number 64, a weak last tick, the cap, the direction, the stops, held and still, the mouse unchanged.
- Linux real window (`probe_arc_drag.lua`, `run_all.sh`): the weak-last-tick flick, 0.1 s gap: log line with speed used, catch-up and start speed, and the wheel turns after the release.
- Windows CI (`maiden_probe.py`): `arc-push-m64-100`, `arc-push-m64-160` (catch-up and whole run against the expected value from the log), `arc-push-m64-same-length`, `arc-push-m64-weak`; `arc-push-lag-*` (M63) still run, `arc-push-lag-late` (no trail after a long stop) too.

## Not measured
The feel. The numbers (stretch 0.15 s, cap 4000, catch-up 0.04 s) are mine; the owner's log lines will say what the Push 2 really does.
