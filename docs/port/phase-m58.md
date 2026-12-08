# M58: virtual arc feel, a finer GAIN scale and an optional TRAIL (Windows and Linux)

Branch `linux-port`. The Mac build defines neither `NORNS_LINUX_DESKTOP` nor `NORNS_WINDOWS`, so the trail code is inert there; the gain scale is Lua and only touches the A1 to A4 rows of MIDI MAP.

## 1. GAIN scale (A1 to A4 rows, range 1 to 64, no new setting)
- Factor (ticks per unit of the MIDI controller), `V.gain_factor(g)` in `lua/core/midimap_value.lua`:
  - 16 = exactly the old 1; 64 = exactly the old 64; 17 to 63: `64^((g-16)/48)`; 1 to 15: each step 0.8 times the one above (1 = 0.8^15 = 0.035, about 1/28 of the old 1).
- New default 16 (was 8). The built-in PUSH 2 preset gain 3 became 29.
- **Saved values are converted once.** A `midimap.conf` or preset without `gain_scale=2` is on the old scale. Old n becomes the nearest new step to `16 + 48 ln(n)/ln(64)` (old 1 -> 16, 2 -> 24, 3 -> 29, 8 -> 40, 64 -> 64: the feel does not change). Only A1 to A4 rows present in the file are converted; a mapped row with no gain line (or a damaged value) counts as the old default 8, so 40; a row not in the file gets the new default 16; a file with no arc rows is not rewritten. The file is written again with `gain_scale=2` and one log line; it is never converted twice.
- **Fractions are carried** (`st.acc` in `V.arc_step`): at gain 1 one unit is 0.035 ticks, so a slow turn adds up (first tick after 29 units, a hundred units give 3), also back and forth and in the negative direction.
- Raw turns to scripts and shared programs (SHARE ARC) have no gain, as before.

## 2. Ticks of one drag (assumptions marked)
Reference: **1024 ticks per revolution** (assumption: monome docs for arc 2 and later; the 2025 arc lists no resolution, assumed the same; a 2011 interview talks of 256 steps per revolution: the sources disagree, I did not change the agreed scale).
- Drag round the ring (CIRCLE): one lap of the pointer = 256 ticks = a quarter of a 1024 revolution (existing, unchanged).
- UP/DOWN: 12 ticks per window unit; a 1024 revolution is about 85 units. Wheel notch: 2 ticks.
- Mapped encoders at gain 16: a drag of u controller units gives u ticks (factor 1); a full drag round the ring in CIRCLE is 256 units of the controller scale only if the controller sends one unit per tick. So at gain 16 a lap of the pointer is 256 ticks, 1/4 of 1024. Gain 64 is 64 times that, gain 1 is 0.035 times.

## 3. TRAIL (off by default, next to ARC DRAG)
- Setting `arc_trail` in midimap.conf; MIDI MAP row ARC TRAIL: OFF, SHORT, MEDIUM, LONG, LONGEST (K3 cycles, E3 steps). Names in `M.TRAILS` (`midimap_settings.lua`), time constants in `ARC_TRAIL_TAU` (`matron/src/platform/linux/arc_trail.h`) = {0, 0.035, 0.09, 0.20, 0.40} s.
- Model: release speed from the last 70 ms of the drag; `v(t) = v0 exp(-t/tau)` on a fixed 200 Hz clock (SDL timer, user event 31); fractions carried; ends under 6 ticks/s; speed capped at 6000/s. From a flick of 3000/s (1024 reference, about 3 turns/s, assumption): SHORT about 0.22 s, MEDIUM 0.56 s, LONG 1.2 s, LONGEST 2.5 s. Tune by feel in `ARC_TRAIL_TAU`.
- Emitted as ordinary encoder turns through the path that dragging uses. Each wheel independent.
- Stops at once: closing the arc window, SHARE ARC on/off, script/share switch, a press on that wheel. A new press or drag takes over.
- **Mouse-wheel notch decision:** a notch starts no trail (it is a discrete 2-tick step, no release speed), but it stops a running one on that wheel.

## Tests
`linux/tests/arc_gain_test.lua` (scale, conversion, carry, setting, push), `arc_trail_test.c` (decay, no overshoot, ends, stop on press), updated midimap tests. Proof they fail on old code: `m58-gain-without.txt`.

## Not tested here
Feel with a real hand, real arc or a Max device through SHARE ARC: `HARDWARE-CHECKLIST.md`.
