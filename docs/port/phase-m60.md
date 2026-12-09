# M60: arc window fixes, ARC TRAIL live, trail for Push 2 encoders (Windows and Linux)

Findings from the owner's hands-on test of 0.10.22 (4ca818c). The macOS code paths are not touched (the Mac gets no-op stubs of the two new bridge functions, like M58 and M59).

## 1. The key button follows ring 1 (A1)

- **What was wrong.** The button was placed in the lower left corner of the window at every ROT angle, and at 30 units across with its centre 30 units from the two edges it was 3.5 units from ring 1's rim.
- **What it is now.** The button is part of the box. In the unturned box it sits in the corner next to ring 1 (bottom left) and it turns with the box. At 90 degrees ring 1 is on top, so the button is in the top left corner; at 180 it is top right; at 270 bottom right.
- **Spacing (my arithmetic, so it can be checked).** Ring 1's centre is 94 units from each of the two box edges (14 margin plus half a cell of 160). With the button's centre `c` units from both edges, its distance to ring 1's centre is `sqrt(2) (94 - c)`. The three gaps (edge, edge, rim of ring 1 at radius 72) are equal when `sqrt(2) (94 - c) - 72 - r = c - r`, so `c = (sqrt(2) 94 - 72) / (1 + sqrt(2)) = 25.24`. The button is **26 units across** (radius 13, was 30), and each of the three gaps is **12.24 units**. The values are in `varc_flat.c` (`varc_flat_btn_inset`); the numbers 26 and 160 are the owner's, `25.24` and `12.24` follow from them.
- **Test (written first).** `linux/tests/varc_flat_test.c` now checks at all four angles: the gaps to the two box edges and to ring 1's rim are equal (within 0.01 units) and between 8 and 16 units; the button is beside ring 1 and in the corner that ring 1 is in. The earlier version of the test passed only because it did not look at the rim gap. On the old geometry the same test fails (`m60-geometry-without.txt`: rim gap 3.5 at 0 and 270 degrees, button on the far side of the box at 90 and 180).
- **Real window.** `probe_arc_drag.lua` (Xvfb with xdotool) clicks the button where it now is at 0, 90 and 180 degrees (35,173; 35,35; 653,35).

## 2. ARC TRAIL changed while running did nothing until a restart

- **Cause.** The MIDI MAP page saves a setting with `S.set_arc_trail`, which writes `midimap.conf` and bumps a version counter. The settings were handed to the window (`_norns.arc_trail_config`, `arc_drag_config`, `arc_keys_config`) only by `push_arc_config`, and that ran in `sync()`, which only the next *MIDI message* (or a load at start-up) called. A change in the menu was saved and the window kept the old step. The probes and the Linux scenario called the C function or `mm.changed()` themselves, which is why nothing caught it.
- **Fix.** `midimap_settings.lua` has a hook `M.on_save`, called by `M.save()` through `pcall` (an error in the hand-over never stops a save). `midimap.lua` sets it to `push_arc_config`. Every saved change now reaches the window at once.
- **Other settings on that page.** ARC DRAG (`arc_drag_config`) and the arc keys' acceleration (`arc_keys_config`) were passed the same way and behaved the same way; the hook fixes both. The A1 to A4 gain is not passed to the window: the Lua layer applies it to each turn, so it was live already. ARC KEYS on/off is read by the Lua layer. ARC LEDS and ARC BOX (M59) are applied at once by `ui_settings.lua`.
- **Tests.** `arc_touch_test.lua` (a saved ARC TRAIL, ARC DRAG and acceleration reach the window at once; the new hook survives an error); `midimap_page_test.lua` (E3 and K3 on the real ARC TRAIL and ARC DRAG rows tell the window at once, with no MIDI message between); on the Windows probe `arc-trail-live-off` and `arc-trail-live-on` (the settings module is called while norns runs, nothing else tells the window); on Linux (Xvfb, real mouse events) the same with `S.set_arc_trail` and no `mm.changed()`. `m60-without.txt` has the failures on the old code.

## 3. Trail for Push 2 encoders mapped to A1 to A4 (touch signal)

### Step one: what is known (research, not tried on a Push 2 here)

- **Does a Push 2 send touch notes?** Yes. Ableton's User Mode help says touching the top of an encoder sends a MIDI note and turning it sends a control change, mappable separately. The Push 2 MIDI documentation (as quoted by users of it) says the touch is a note on with velocity 127 and a note off (or note on with velocity 0) when it is let go. The notes of the eight track encoders are **0 to 7** (a user's MIDI monitor reading agrees); the turns are CC 71 to 78. Tempo, swing and master encoders have touch notes 10, 9 and 8 and CC 14, 15 and 79 (from my memory of the manual, not checked; they are not looked at).
- **Can the MIDI MAP path receive them?** Yes. `lua/core/midimap.lua` gets every note and CC from `midi.lua` (`M.event`). Before this change it looked at notes only for K keys mapped as `note` and for actions.
- **Does the built-in PUSH 2 preset know them?** No. It maps only the turns (A1 to A4 are CC 75 to 78 with gain 29 in the preset). The touch notes are not in it.
- **What is unverified.** That the owner's Push 2, in the mode used for the mapping (User mode), sends the touch notes, with these numbers. That has to be checked on the hardware (HARDWARE-CHECKLIST). If it does not, nothing changes for the owner (no touch, no trail, the encoders stop dead as before).

### Design (no new menu rows)

- **Pairing is automatic.** An A1 to A4 row whose source is a CC from 71 to 78 has the touch note `CC - 71`, on the row's device and channel (`matches`, the same filter as the turn). With the preset: A1 (CC 75) is note 4, A2 note 5, A3 note 6, A4 note 7. `M.touch_note` in `midimap.lua`. A row on another CC has none. No preset is needed, no row in the menu, nothing to map by hand.
- **Note on** (velocity above 0): `_norns.arc_touch(ring, 1)`: the hand is on the wheel, a trail running on that ring stops at once. **Note off** (or note on with velocity 0): `_norns.arc_touch(ring, 0)`: the let-go; the trail starts at the speed of the last 70 ms of turns.
- **The turns are sampled in the window.** Every mapped turn (`_norns.arc_turn`, through the SDL thread) is noted for the release speed in the same per-ring trail state that the mouse uses (`arc_trail_note`), and a turn on a trailing ring stops the trail (a drag takes over from a trail: `arc_trail_sample` ends it). So the trail runs on **the ticks that went out after the A1 gain and acceleration**: the gain applies to it as it does to a normal turn. The trail comes out through the same `arc_turn` as the mouse trail, so it goes to the script, the knob drawing and SHARE ARC the same way, and the window closing or SHARE ARC changing stops it (as for the mouse).
- **Same model, same setting.** `arc_trail.h` is unchanged apart from one small function (`arc_trail_touch`: down stops, up releases). The steps and time constants are M58's; ARC TRAIL OFF means no trail.
- **A touch that ends more than 70 ms after the last turn gives no trail** (the encoder had stopped): that is what "the speed of the last 70 ms" means, and it is the deliberate stop. A trail is never started from "steps stopped arriving".

### Tests

- `arc_trail_test.c`: touch end starts a trail at the speed of the last turns; a new touch stops it at once; a new turn stops it at once; OFF gives none; a touch after a pause gives none; a touch without a turn gives none; the touch of one encoder does not start or stop another.
- `arc_touch_test.lua`: the touch notes of A1 to A4 (4 to 7), note on, note off and note on with velocity 0, the order turn-turn-touch-off, other notes do nothing, the row's device and channel decide, an A1 on a non-Push CC has none, MIDI MAP off does nothing, no `arc_touch` function (the Mac) breaks nothing.
- Windows probe: `arc-push-trail-off` (OFF: the turns arrive, no trail), `arc-push-trail-runs`, `arc-push-trail-fades`, `arc-push-trail-stop-touch`, `arc-push-trail-stop-turn`, `arc-push-trail-other-touch` (the touch of another encoder leaves it alone) and `arc-push-no-touch-end`. They send the messages `midimap.lua` gets from `midi.lua` (note on, 15 turns 7 ms apart through the real A1 mapping and arc path, note off).

## Values I chose

- The button: 26 across (the owner's), centre 25.24 from both edges, gaps 12.24 (follow from the owner's numbers).
- The touch notes `CC - 71` for CC 71 to 78 only.
- In the Windows probe: turns of value 5 at 7 ms, 0.25 s wait before the second event, tolerances of 80 percent and 115 percent for totals.

## Not tested here

A Push 2, its touch notes, and the feel of the trail on a real encoder (HARDWARE-CHECKLIST). The Linux probe does not reach the Push path (no real MIDI device in the container).
