# M63: the Push 2 touch trail never started (bug fix)

## What the owner saw (Windows build b5736ba, Push 2 in user mode)
- WATCH shows touch note 4 ON at the touch and OFF at the release, on "Ableton Push 2 2", channel 1; A1 is CC 75 "rel 2s"; the label "TOUCH NOTE OF A1" appears, so the pairing works.
- Whatever the ARC TRAIL number (64 too), turning A1 fast and lifting the finger while it turns gives no trail. The mouse trail works at every number.

## The cause, in plain words
The turns of a mapped encoder reach the same release-speed tracker as the mouse drag (`arc_trail_turn_in` -> `arc_trail_note` -> `arc_trail_sample`; the CI probe `arc-push-trail-runs` proves it when the note off comes right after the last turn).
The release speed is the ticks of the last **70 ms before the release** divided by 70 ms. For the mouse, the release is the button-up and it is exact. For a Push 2, the "release" is the **touch note off**, and the touch sensor
reports the lifted finger **later than the knob stops turning** (the knob has no mass: it stops the moment the hand leaves it; the sensor needs a moment to see the finger go). So at the moment the note off arrives, the last 70 ms
hold **no turn at all**: speed 0, which is under the stop speed, and no trail starts, at every number, 64 included. A note off 80 ms or later after the last turn is enough (`docs/port/m63-without.txt` shows the old tracker: a trail
starts up to 60 ms after the last turn and not at 80 ms or later).

What I have NOT measured: the real delay of a Push 2's note off (no Push 2 here). The cause is shown by the code and by the tests (the old tracker reproduces the owner's symptom with any delay of 80 ms or more), and the new log lines
(below) show the real number on the owner's machine ("last turn N ms before").

## The fix
- The touch release is measured **at the last turn**, not at the moment the note arrives: `arc_trail_touch` (`platform/linux/arc_trail.h`) takes the speed of the 70 ms up to the last turn if the touch ends within
  `ARC_TRAIL_TOUCH_GRACE` = 0.20 s of it. A later end means the hand had stopped before it let go: no trail, as for a mouse held still. (One constant, one place.)
- The mouse is unchanged (`arc_trail_release`: the window ends at the button-up).
- Everything else of M60/M62 stays: a new touch, a new turn, a press, a closed window, SHARE ARC, a script load all stop the trail; number 64 has no cut-off.

## The log lines (norns.log)
- `arc trail: touch on, ring N` (and "(a running trail stopped)")
- `arc trail: first turn of ring N (T ticks), number S`  (once per touch)
- `arc trail: touch off, ring N, number S, K turns noted, last turn X ms before, release speed V ticks/s: trail STARTED`
  or `... NOT started: <reason>`; the reasons: ARC TRAIL is OFF / no turn since the touch began / the last turn was too long before the touch ended (the hand had stopped) / too slow.

## Tests
- `linux/tests/arc_trail_test.c`: touch off 0 to 190 ms after the last turn at numbers 1 and 64 starts the trail at the speed of the last turns; 300 ms: none; the mouse is unchanged; the reasons of the log.
- `linux/tests/run_all.sh` + `probe_arc_drag.lua` (real window, Linux): touch off 0.1 s after the last turn starts the trail (log line and turns after the release); 0.5 s: none.
- `windows/ci/maiden_probe.py`: `arc-push-lag-100`, `arc-push-lag-150`, `arc-push-lag-late`, `arc-push-lag-64` (CC 75 turns, then note 4 off after a busy wait; the log line and the ticks are checked).
