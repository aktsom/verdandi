# M65: the Push 2 encoder touch motion is fluid like a real arc (touch path only; the mouse path is as before)

## What the owner measured and asked (Windows, build 7a8f300 = M64)
- The trail starts and feels better, but there is a lag when aiming for a trail, and the ring in the arc window looks choppy while turning. The ring should already feel in motion while turning and carry on at the lift with no cut or seam.
- The touch note off of a Push 2 comes 80 to 170 ms after the knob stopped (M63/M64 logs). That is too late to start anything: any design that waits for it has a still gap. The owner's answer to my question about this ("touch-free lift") is the design below.

## The design (all in `matron/src/platform/linux/arc_trail.h` and `matron/src/platform/macos/sdl_bridge.cc`; nothing on the Mac)
Two separate things, so that scripts keep the raw turns and only the picture is smoothed:

1. **Scripts and SHARE ARC get the raw turns, as before.** The ticks go through `arc_turn` -> the window's accumulator -> `vgrid_enc`. The sum of what the scripts got is `arc_turns[n]` (whole ticks, in turns): the **script position**.
2. **The drawn ring is a follower of the script position** (`arc_follow_t`, `arc_follow_step`). It is critically damped (no overshoot, no wobble), and it is stepped with the exact solution over the REAL time since the last frame, so it is the same at
   any frame rate. It is drawn with a sub-tick angle (`arc_shown`, in turns, a double). It runs on its own frame clock (`arc_frame_tick`, an SDL timer of `ARC_TRAIL_FRAME_MS` = 8 ms that draws the window each tick while a ring is on its way;
   the draw is as fast as the display lets it be), not on the 200 Hz trail clock and not on the turns. When the drawn ring is closer than `ARC_TRAIL_SETTLE_TICKS` (0.02 ticks) to the script position and almost still, it **lands on the script position exactly**
   and the clock stops. So the window position always ends equal to the script tick total: there is no second counter that could drift.
   - Steady turning: the drawn ring is `ARC_TRAIL_FOLLOW_TIME` (20 ms) behind the script position. That is the added delay (plus up to one frame, 8 ms).
   - The script position stops (a grab): the drawn ring brakes in about 2 to 3 follow times, never goes past the script position and lands on it (shown by the unit test and the CI probes).
   - The script position turns back (a reversal): the follower reverses with its speed passing through zero continuously (its speed is a state, it cannot jump).
   - Only turns from a controller's encoder (`ARC_TURN` events) and the coast are followed. The mouse drag, the wheel, the keys and the mouse trail snap (the drawn ring is the script position at once, `arc_turn(..., smooth = false)`): unchanged.

3. **The flywheel and the coast (touch path).** Every turn of a mapped encoder feeds a flywheel (`arc_trail_fly_turn`): `fly_acc` = the ticks of the last `ARC_TRAIL_FLY_TIME` (40 ms), each turn decays it by `exp(-dt / FLY_TIME)`, so the speed is
   `fly_acc / FLY_TIME`. When no turn has come for `ARC_TRAIL_COAST_GAP` (20 ms), the wheel is "let go" (`arc_trail_fly_coast`, asked by the 200 Hz clock): if the speed at the last turn is at least `ARC_TRAIL_COAST_MIN` (300 ticks/s) the wheel **coasts at once
   at that speed with the friction of the ARC TRAIL number** (number 64: none). Under the minimum there is no coast and no extra tick: a slow turn sends only its own ticks. The coast's clock starts at the last turn (the 20 ms gap is run at once),
   so there is no pause and no catch-up: it is simply a coast that began at the last turn. The coast ticks go through `arc_turn` like every turn, so scripts and SHARE ARC get them, fractions carried.
   - **The touch note OFF is ignored** (logged only). **A touch note ON** stops the coast for the scripts at once, empties the flywheel, and the drawn ring brakes through the follower.
   - **A turn while a coast runs** ends the coast at once. **The same way** it is a push: the flywheel goes on from the coast's speed. **The other way** it is a grab (the owner's wish: precise, the wheel can be stopped and set to a point, at 64 too): the wheel stops for the scripts at once and the new motion starts from rest, so one small turn against a fast wheel stops it with no coast (under the minimum speed) and a sustained turn runs it up the other way. The scripts see the stop; the drawn ring does the smooth part (it brakes through the follower, no snap).
     A turn that arrives before the touch note on is handled the same (the touch note on then empties the flywheel, the next turns count in the new direction).
   - **A controller that sends no touch notes** works the same except there is no grab by touch (a turn still grabs).
   - The ARC TRAIL OFF setting: no coast, the turns still go to scripts and the drawn ring follows smoothly.
   - Stops unchanged: a press on the ring, closing the arc window, SHARE ARC switching, a script load or unload (`arc_trail_stop_all` / `_stop_ring`).

- **One click is not a flick** (found by the first Windows CI run of the grab): a Push 2 turn of 5 units is about 15 ticks, which the flywheel arithmetic turns into 375 ticks/s, over the minimum. So a coast also needs at least `ARC_TRAIL_COAST_TURNS` turns since the wheel was last still, and a grab by one click stops the wheel and starts nothing (log: `too few turns (a click, not a flick)`). A push (same way) counts as a flick.

## What was removed or kept from M63 and M64
- **Removed** (the touch path has none of them): `ARC_TRAIL_TOUCH_GRACE` (0.20 s), `ARC_TRAIL_TOUCH_STRETCH` (0.15 s), `ARC_TRAIL_TOUCH_CAP` (4000 ticks/s), `ARC_TRAIL_CATCHUP_TIME` and the catch-up (`catch_total`/`catch_el`), `arc_trail_touch`, the 128-sample history for the touch (the history is 32 samples now, which is all the mouse uses), the long touch off log line and its `why` reasons for the touch (`ARC_TRAIL_WHY_LATE` is kept for the mouse code).
- **Kept** (mouse path, bit for bit as in M58): `arc_trail_sample`, `arc_trail_release`, `arc_trail_release_at`, `ARC_TRAIL_WINDOW` (70 ms), `ARC_TRAIL_CAP` (6000), `ARC_TRAIL_STOP` (6 ticks/s: the coast also ends below it), `arc_trail_advance` (without the catch-up code), the fixed 200 Hz clock.

## Constants (`arc_trail.h`, each with a comment on which way to move it)
| constant | value | smaller | larger |
|---|---|---|---|
| `ARC_TRAIL_FLY_TIME` | 0.04 s | the coast follows the very last turns (nervous; a slowing hand gives a weak coast) | steadier speed that lags a hand speeding up or slowing down (a short flick gets only part of its speed) |
| `ARC_TRAIL_COAST_GAP` | 0.02 s | the coast begins sooner, but a gap between two turns of a slow hand may start it by mistake | a longer pause before the coast (the follower hides about 20 ms of it) |
| `ARC_TRAIL_COAST_MIN` | 300 ticks/s | a slow turn also coasts | only a real flick coasts |
| `ARC_TRAIL_COAST_TURNS` | 3 turns | a lone turn can start a coast | only a longer turn coasts |
| `ARC_TRAIL_FOLLOW_TIME` | 0.020 s | more immediate; the stairs of whole ticks show more | smoother, lags more (keep under 0.03 s) |
| `ARC_TRAIL_FRAME_MS` | 8 ms | not a feel setting (the frame clock) | |
| `ARC_TRAIL_SETTLE_TICKS` | 0.02 ticks | not a feel setting | |

The held-finger friction of the first design (about 60 ms) does not exist any more: with the touch off ignored there is nothing to lose speed while the finger is held. A finger held still after a slow approach starts nothing (the speed at the last turn is under the minimum);
a hand that turns fast and then stops dead while the finger stays down would still coast: the grab is the touch note on or a turn. That follows the owner's answer ("the touch off is ignored: no grace window, no catch-up, no hold-brake").

## The log (`norns.log`)
- `arc trail: touch on, ring 1[ (a running coast stopped for the scripts)], drawn ring E ticks from the script position` (+ `arc trail: ring 1 coast stopped by the touch at V ticks/s`)
- `arc trail: first turn of ring 1 (T ticks), number N`
- `arc trail: let go, ring 1, number N, G ms after the last turn, flywheel speed V ticks/s (minimum 300): COAST started | under the minimum speed | ARC TRAIL is OFF`
- `arc trail: touch off, ring 1 (ignored), coasting|turning|not coasting, speed at the lift V ticks/s, drawn ring E ticks from the script position` (E = how far the drawn ring is from the script position at that moment, in ticks)

## Tests
- `linux/tests/arc_trail_test.c` (mutants without the seed from the coast speed and without the minimum speed fail it): the flick coasts from the speed of the turns for every number, not before 20 ms, with no touch off in the API; the minimum speed; a lone tick; a slowing hand; number 64 (no end); grab and reverse (the flywheel passes through zero with one turn's worth of change); a touch on empties it; the whole ticks sent plus the fraction carried equal what ran; the follower: the delay behind a steady turn is the follow time, it brakes without passing the target and is there within half a second, reverses without a jump of speed, and gives the same place at 60, 200 and 1000 frames a second; the mouse is unchanged (last 32 samples).
- Linux real window (`probe_arc_drag.lua`, `run_all.sh`; replaces the M63 and M64 blocks): a flick with the touch off 0.1 s later coasts (log lines, ticks), one small turn gives no coast and no ticks, a touch note on stops the coast (log line, no tick after), and with no touch notes a flick coasts and 15 turns the other way reverse it. `probe_arc_lag` (the arc window after 1500 fast turns): the last draw bound is now 400 ms (it was 100 ms when the knob was drawn at once; the follower lands about 0.2 s after a burst).
- Windows CI (`maiden_probe.py`, `smoke-m1.sh`): the window's own per-frame record of the drawn angle (CI hook `arc_test` 15/16, `arc_test` 14 prints the positions): `arc-push-smooth-flick` (frames, no dip at the lift, no jump, never ahead of the script, never backwards), `arc-push-smooth-final` (the drawn ring ends on the script position = the sum of the ticks the scripts got), `arc-push-log-lines`, `arc-push-lag-100/160/350` (the touch off at 100, 160 and 350 ms: the same coast, no rest gap), `arc-push-m65-same-length`, `arc-push-m65-weak`, `arc-push-held-still`, `arc-push-slow-no-coast`, `arc-push-grab`, `arc-push-reverse`, `arc-push-turn-before-touch`, `arc-push-no-touch-notes`, `arc-push-lag-64`.
  - **Updated or removed because they tested the old rules:** `arc-push-trail-stop-turn` and `arc-trail64-stop-turn` (a turn stopped the trail dead) are now `arc-push-trail-push-on` and `arc-trail64-push-on`: a turn the SAME way during a coast is a push on the wheel; a touch note on, a press, a window close, a script load or a turn the OTHER way takes it (new probes `arc-push-grab-by-turn`, `arc-trail64-stop-by-turn`; `arc-push-reverse`). At number 64 the wheel keeps running after a same-way turn. The recorded angles in the CI hook are relative to the script position at the start of the record (`arc_test` 15). The smooth-flick 'no dip' bound is 25% of the peak (the first CI run showed 37 to 40% because the coast of tau 0.39 s is about half of its start after 250 ms).
  - **Also updated or removed:** `arc-push-no-touch-end` (no trail without a touch off) is replaced by `arc-push-no-touch-notes` (the opposite: it coasts); `arc-push-lag-150` -> `arc-push-lag-160`; `arc-push-lag-late` (350 ms: no trail) is now `arc-push-lag-350` (same coast); `arc-push-m64-100/160/same-length/weak` (catch-up and speed window from the log) are removed, replaced by `arc-push-m65-same-length` and `arc-push-m65-weak`. `arc-push-trail-*`, `arc-push-lag-64` and the M62 number probes stay.

## Not measured / what I could not test here
The feel on a real Push 2 and a real display (the frame clock, the draw time of the window on the owner's PC). The constants are my choices from the arithmetic above. The Windows probes run in CI only; the frame rate on the CI machine is whatever its software renderer allows, so the probes check shape (no dip, no jump, never ahead, lands exactly) and not an absolute frame rate.
