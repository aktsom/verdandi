# the left-button drag in the real arc window under Xvfb, with real mouse events from xdotool (docs/port/phase-m14.md): ARC DRAG up and down (up is clockwise, 12 ticks a pixel at 1:1, a lap of 1024 ticks
# in 85 pixels) and round the ring (unchanged: a quarter turn of the pointer is 64 ticks), the drag goes on outside the window until the button is let go (the mouse is captured), nothing moves the window, nothing turns after the release.
# M59: the arc window is 688 x 240 pixels here (varc_flat.c: four cells of 160 units, 14 of margin, 10 of window margin, the ROT button under the box); ring n is centred at x 104 + 160 (n - 1), y 104; the key button is at 35,173 (M60: 25.2 units from the two edges, equal gaps) and ROT at 344,217. the script is window_probe.lua (it prints "PROBE arcdelta ring delta")
#sleep 5
norns.script.load("code/probe/window_probe.lua")
#sleep 3
mm = norns.midimap
S = require "core/midimap_settings"
print("PROBE default", S.state.arc_drag)
-- (the default of new settings is up and down since M25; the first step is round the ring, so it is chosen here, as MIDI MAP > ARC DRAG does)
S.set_arc_drag("circle")
mm.changed()
_norns.grid_window("arc")
#sleep 2
#xdo search --name ^arc$ windowfocus
#sleep 0.5
#sh xdotool search --name '^arc$' getwindowgeometry --shell | tr '\n' ' ' > "$MARKS.geom0"
# 1. round the ring (chosen above): from the top of ring 1 to its right side, a quarter turn, in steps of 15 degrees on a circle of 40 pixels (one xdotool call a step with a short pause: xdotool's own chained moves right after a press lose one)
#sh ID=$(xdotool search --name '^arc$' | head -1); xdotool mousemove --window $ID 104 64 mousedown 1; for d in 15 30 45 60 75 90; do x=$(awk -v d=$d 'BEGIN { printf "%d", 104 + 40 * sin(d * 3.14159265 / 180) }'); y=$(awk -v d=$d 'BEGIN { printf "%d", 104 - 40 * cos(d * 3.14159265 / 180) }'); xdotool mousemove --window $ID $x $y; sleep 0.05; done; xdotool mouseup 1
#sleep 0.5
print("PROBE circle done")
# 2. switch to up and down (what MIDI MAP > ARC DRAG does) and drag: 86 pixels up, then 86 down, in steps of 2 pixels
S.set_arc_drag("updown")
mm.changed()
print("PROBE setting", S.state.arc_drag, mm.arc_drag_updown())
#sh cp "$NORNS_HOME/midimap.conf" "$NORNS_HOME/midimap.during"
#sleep 0.5
#sh ID=$(xdotool search --name '^arc$' | head -1); a="mousemove --window $ID 104 124 mousedown 1"; for i in $(seq 43); do a="$a mousemove_relative -- 0 -2"; done; xdotool $a mouseup 1
#sleep 0.5
print("PROBE up done")
#sh ID=$(xdotool search --name '^arc$' | head -1); a="mousemove --window $ID 104 74 mousedown 1"; for i in $(seq 43); do a="$a mousemove_relative -- 0 2"; done; xdotool $a mouseup 1
#sleep 0.5
print("PROBE down done")
# 3. (no Shift step here: xdotool's Shift under Xvfb reached SDL only part of the way through the drag in about one run in seven, so a check on it would be a coin toss. Shift is checked by the C numbers
#     (arc_input_test.c) and, in the real program, by the Windows CI hook with SDL_SetModState; the real key is on the owner's checklist)
print("PROBE shift done")
# 4. the mouse leaves the window: from y 150 straight up 200 pixels (the top of the window is 150 pixels up: 50 pixels outside), the pointer is over another window or the root, still counted; released there
#sh ID=$(xdotool search --name '^arc$' | head -1); a="mousemove --window $ID 104 124 mousedown 1"; for i in $(seq 100); do a="$a mousemove_relative -- 0 -2"; done; xdotool $a mouseup 1
#sleep 0.5
print("PROBE outside done")
# 5. after the release nothing turns: move over the ring with no button
#sh ID=$(xdotool search --name '^arc$' | head -1); a="mousemove --window $ID 104 170"; for i in $(seq 20); do a="$a mousemove_relative -- 0 -2"; done; xdotool $a
#sleep 0.5
print("PROBE free move done")
# 6. a drag on ring 3 (centre x 424), straight down 20 pixels: -240 on ring 3 only
#sh ID=$(xdotool search --name '^arc$' | head -1); a="mousemove --window $ID 424 84 mousedown 1"; for i in $(seq 10); do a="$a mousemove_relative -- 0 2"; done; xdotool $a mouseup 1
#sleep 0.5
print("PROBE ring3 done")
# 7. the right button still pushes (down and up are keys, nothing turns), the wheel still turns by 2 a notch
#sh ID=$(xdotool search --name '^arc$' | head -1); xdotool mousemove --window $ID 104 124 mousedown 3 mousemove_relative -- 0 -30 mouseup 3 click 4
#sleep 0.5
print("PROBE push wheel done")
# 8. back to round the ring: a drag straight down on the right side of ring 1 is a turn clockwise (about 26 degrees, 19 ticks), and the file has the setting
S.set_arc_drag("circle")
mm.changed()
#sh ID=$(xdotool search --name '^arc$' | head -1); xdotool mousemove --window $ID 144 104 mousedown 1; for i in $(seq 10); do xdotool mousemove_relative -- 0 2; sleep 0.03; done; xdotool mouseup 1
#sleep 0.5
print("PROBE circle again done")
# 9. M25: Ctrl is the four times faster turn on Linux as on Windows (the Super key opens the desktop's menu when it is let go): one wheel notch is 2 ticks, with Ctrl held 8
#sh ID=$(xdotool search --name '^arc$' | head -1); xdotool mousemove --window $ID 104 124; sleep 0.3; xdotool keydown ctrl; sleep 0.4; xdotool click 4; sleep 0.4; xdotool keyup ctrl; sleep 0.3
print("PROBE ctrl wheel done")
#sh xdotool click 4
#sleep 0.5
print("PROBE plain wheel done")
#sh cp "$NORNS_HOME/midimap.conf" "$NORNS_HOME/midimap.after"
#sh xdotool search --name '^arc$' getwindowgeometry --shell | tr '\n' ' ' > "$MARKS.geom1"
print("PROBE arc drag done")
# M59 (docs/port/phase-m59.md): the trail, the key button and ROT with real mouse events. the window is 688 x 240 pixels at 1:1 here
S.set_arc_drag("circle")
S.set_arc_trail(31)
# a flick: a quarter turn round ring 1 in 15 degree steps ten milliseconds apart, released while it moves. the trail (LONGEST) goes on by itself
print("PROBE flick 1 start")
#sh ID=$(xdotool search --name '^arc$' | head -1); a="mousemove --window $ID 104 64 mousedown 1"; for d in 15 30 45 60 75 90; do x=$(awk -v d=$d 'BEGIN { printf "%d", 104 + 40 * sin(d * 3.14159265 / 180) }'); y=$(awk -v d=$d 'BEGIN { printf "%d", 104 - 40 * cos(d * 3.14159265 / 180) }'); a="$a mousemove --window $ID $x $y sleep 0.01"; done; xdotool $a mouseup 1
print("PROBE flick released")
#sleep 1.2
print("PROBE trail 1.2")
#sleep 3.0
print("PROBE trail ended")
#sleep 1.5
print("PROBE trail still")
# a left click on the ring while it trails stops it: a second flick, 0.3 s on, a click on the ring
print("PROBE flick 2 start")
#sh ID=$(xdotool search --name '^arc$' | head -1); a="mousemove --window $ID 104 64 mousedown 1"; for d in 15 30 45 60 75 90; do x=$(awk -v d=$d 'BEGIN { printf "%d", 104 + 40 * sin(d * 3.14159265 / 180) }'); y=$(awk -v d=$d 'BEGIN { printf "%d", 104 - 40 * cos(d * 3.14159265 / 180) }'); a="$a mousemove --window $ID $x $y sleep 0.01"; done; xdotool $a mouseup 1; sleep 0.3; xdotool mousemove --window $ID 104 124 click 1
print("PROBE pressed left")
#sleep 0.4
print("PROBE pressed left settled")
#sleep 2.5
print("PROBE after left press")
# the right click on the ring (its push) stops a trail too
print("PROBE flick 3 start")
#sh ID=$(xdotool search --name '^arc$' | head -1); a="mousemove --window $ID 104 64 mousedown 1"; for d in 15 30 45 60 75 90; do x=$(awk -v d=$d 'BEGIN { printf "%d", 104 + 40 * sin(d * 3.14159265 / 180) }'); y=$(awk -v d=$d 'BEGIN { printf "%d", 104 - 40 * cos(d * 3.14159265 / 180) }'); a="$a mousemove --window $ID $x $y sleep 0.01"; done; xdotool $a mouseup 1; sleep 0.3; xdotool mousemove --window $ID 104 124 click 3
print("PROBE pressed right")
#sleep 0.4
print("PROBE pressed right settled")
#sleep 2.5
print("PROBE after right press")
# a click on the key button is not a press on a wheel: the trail goes on
print("PROBE flick 4 start")
#sh ID=$(xdotool search --name '^arc$' | head -1); a="mousemove --window $ID 104 64 mousedown 1"; for d in 15 30 45 60 75 90; do x=$(awk -v d=$d 'BEGIN { printf "%d", 104 + 40 * sin(d * 3.14159265 / 180) }'); y=$(awk -v d=$d 'BEGIN { printf "%d", 104 - 40 * cos(d * 3.14159265 / 180) }'); a="$a mousemove --window $ID $x $y sleep 0.01"; done; xdotool $a mouseup 1; sleep 0.3; xdotool mousemove --window $ID 35 173 click 1
print("PROBE pressed button")
#sleep 0.4
print("PROBE pressed button settled")
#sleep 3.0
print("PROBE after button press")
S.set_arc_trail(0)
# M60: ARC TRAIL changed while norns runs reaches the window at once, with no mm.changed() and no MIDI message (the menu's page saves through this function): OFF and a flick has no trail, LONGEST and it has
print("PROBE live off start")
#sh ID=$(xdotool search --name '^arc$' | head -1); a="mousemove --window $ID 104 64 mousedown 1"; for d in 15 30 45 60 75 90; do x=$(awk -v d=$d 'BEGIN { printf "%d", 104 + 40 * sin(d * 3.14159265 / 180) }'); y=$(awk -v d=$d 'BEGIN { printf "%d", 104 - 40 * cos(d * 3.14159265 / 180) }'); a="$a mousemove --window $ID $x $y sleep 0.01"; done; xdotool $a mouseup 1
#sleep 3.0
print("PROBE live off done")
S.set_arc_trail(31)
#sleep 0.5
print("PROBE live on start")
#sh ID=$(xdotool search --name '^arc$' | head -1); a="mousemove --window $ID 104 64 mousedown 1"; for d in 15 30 45 60 75 90; do x=$(awk -v d=$d 'BEGIN { printf "%d", 104 + 40 * sin(d * 3.14159265 / 180) }'); y=$(awk -v d=$d 'BEGIN { printf "%d", 104 - 40 * cos(d * 3.14159265 / 180) }'); a="$a mousemove --window $ID $x $y sleep 0.01"; done; xdotool $a mouseup 1
#sleep 4.5
print("PROBE live on done")
S.set_arc_trail(0)
# the key button: the left button is momentary, the right one latches (the first right click holds the key, the next lets it go)
#sh ID=$(xdotool search --name '^arc$' | head -1); xdotool mousemove --window $ID 35 173 mousedown 1; sleep 0.3; xdotool mouseup 1
print("PROBE button left")
#sh ID=$(xdotool search --name '^arc$' | head -1); xdotool mousemove --window $ID 35 173 click 3
#sleep 0.4
print("PROBE button latched")
#sleep 0.4
#sh ID=$(xdotool search --name '^arc$' | head -1); xdotool mousemove --window $ID 35 173 click 3
#sleep 0.4
print("PROBE button released")
# ROT: three clicks (90, 180 degrees; at 90 the rings stand up: ring 1 on top, ring 4 at the bottom, the key button in the box's top left corner, beside ring 1, at 35,35; at 180 degrees in the top right corner at 653,35), the program sees the same ring numbers: a wheel notch over each ring's new place, a click on the button
#sh ID=$(xdotool search --name '^arc$' | head -1); xdotool mousemove --window $ID 344 217 click 1
#sleep 1.0
#sh xdotool search --name '^arc$' getwindowgeometry --shell | tr '\n' ' ' > "$MARKS.geom90"
print("PROBE rot 90")
#sh ID=$(xdotool search --name '^arc$' | head -1); xdotool mousemove --window $ID 104 104 click 4 mousemove --window $ID 104 584 click 4 mousemove --window $ID 35 35 mousedown 1; sleep 0.2; xdotool mouseup 1
#sleep 0.5
print("PROBE rot 90 events")
#sh ID=$(xdotool search --name '^arc$' | head -1); xdotool mousemove --window $ID 104 697 click 1
#sleep 1.0
#sh cp "$NORNS_HOME/.varc-rotation" "$NORNS_HOME/varc.rot2" 2> /dev/null
print("PROBE rot 180")
#sh ID=$(xdotool search --name '^arc$' | head -1); xdotool mousemove --window $ID 584 104 click 4 mousemove --window $ID 104 104 click 4 mousemove --window $ID 653 35 mousedown 1; sleep 0.2; xdotool mouseup 1
#sleep 0.5
print("PROBE rot 180 events")
# two more clicks: back to 0, and the file says 0
#sh ID=$(xdotool search --name '^arc$' | head -1); xdotool mousemove --window $ID 344 217 click 1; sleep 0.6; xdotool search --name '^arc$' getwindowgeometry --shell | tr '\n' ' ' > "$MARKS.geom270"; xdotool mousemove --window $ID 104 697 click 1
#sleep 1.0
#sh xdotool search --name '^arc$' getwindowgeometry --shell | tr '\n' ' ' > "$MARKS.geom0again"; cp "$NORNS_HOME/.varc-rotation" "$NORNS_HOME/varc.rot0" 2> /dev/null
print("PROBE arc m59 done")
-- M62 (docs/port/phase-m62.md): ARC KEY, a MIDI button mapped to the arc's round button, through the real layer and the real window (the messages are the ones midi.lua hands to the layer), HOLD and LATCH
S.clear("ak"); S.assign("ak", "cc", 40, "ANY"); S.set("ak", "mode", "hold"); mm.changed()
PAD = {name = "Test Pad", id = 78, port = 78}
mm.enabled = true
print("PROBE m62 hold start")
mm.event(PAD, {0xB0, 40, 127})
#sleep 0.4
print("PROBE m62 hold down")
mm.event(PAD, {0xB0, 40, 0})
#sleep 0.4
print("PROBE m62 hold done")
S.set("ak", "mode", "latch"); mm.changed()
mm.event(PAD, {0xB0, 40, 127}); mm.event(PAD, {0xB0, 40, 0})
#sleep 0.4
print("PROBE m62 latch 1")
mm.event(PAD, {0xB0, 40, 127}); mm.event(PAD, {0xB0, 40, 0})
#sleep 0.4
print("PROBE m62 latch done")
S.clear("ak"); mm.changed()
-- ARC TRAIL 64: no friction. a flick and the release; five seconds later the wheel still turns; a click on the ring stops it, and nothing turns after that
S.set_arc_drag("circle")
S.set_arc_trail(64)
print("PROBE n64 start")
#sh ID=$(xdotool search --name '^arc$' | head -1); a="mousemove --window $ID 104 64 mousedown 1"; for d in 15 30 45 60 75 90; do x=$(awk -v d=$d 'BEGIN { printf "%d", 104 + 40 * sin(d * 3.14159265 / 180) }'); y=$(awk -v d=$d 'BEGIN { printf "%d", 104 - 40 * cos(d * 3.14159265 / 180) }'); a="$a mousemove --window $ID $x $y sleep 0.01"; done; xdotool $a mouseup 1
print("PROBE n64 released")
#sleep 1.5
print("PROBE n64 early")
#sleep 4.0
print("PROBE n64 late")
#sh ID=$(xdotool search --name '^arc$' | head -1); xdotool mousemove --window $ID 104 124 click 1
print("PROBE n64 pressed")
#sleep 0.5
print("PROBE n64 pressed settled")
#sleep 2.0
print("PROBE n64 after")
-- 64 and a script that is loaded while it trails: the trail must not run into the next script (the probe script counts what the window sends; the new one starts at zero)
print("PROBE n64b start")
#sh ID=$(xdotool search --name '^arc$' | head -1); a="mousemove --window $ID 104 64 mousedown 1"; for d in 15 30 45 60 75 90; do x=$(awk -v d=$d 'BEGIN { printf "%d", 104 + 40 * sin(d * 3.14159265 / 180) }'); y=$(awk -v d=$d 'BEGIN { printf "%d", 104 - 40 * cos(d * 3.14159265 / 180) }'); a="$a mousemove --window $ID $x $y sleep 0.01"; done; xdotool $a mouseup 1
#sleep 1.0
norns.script.load("code/probe/window_probe.lua")
#sleep 4
print("PROBE n64b loaded")
#sleep 3
print("PROBE n64b after")
S.set_arc_trail(0)
-- M65 (docs/port/phase-m65.md): the touch path is a flywheel. the wheel is let go when the TURNS stop (the touch note off is ignored: a Push 2 sends it 80 to 170 ms late): it coasts at once at the speed of the turns with the
-- friction of the number, if the speed is over the minimum. a touch note ON stops it, a turn the other way reverses it
mm = norns.midimap; S = require("core/midimap_settings") -- (a script was loaded above: its globals are gone)
mm.enabled = true
S.select_preset("PUSH 2")
S.set_arc_trail(31)
mm.changed()
PUSHD = {name = "Ableton Push 2 Live Port", id = 77, port = 77}
-- 1: a flick; the touch note off comes 0.1 s after the last turn and changes nothing: the coast began at the last turn
mm.event(PUSHD, {0x90, 4, 127}); for i = 1, 15 do mm.event(PUSHD, {0xB0, 75, 5}) end
print("PROBE m65 flick turned")
#sleep 0.1
mm.event(PUSHD, {0x80, 4, 0})
print("PROBE m65 flick released")
#sleep 5
print("PROBE m65 flick after")
-- 2: one small turn: under the minimum speed, no coast, no extra ticks
mm.event(PUSHD, {0x90, 4, 127}); mm.event(PUSHD, {0xB0, 75, 1})
#sleep 0.5
mm.event(PUSHD, {0x80, 4, 0})
print("PROBE m65 slow released")
#sleep 1.5
print("PROBE m65 slow after")
-- 3: a touch on, 0.15 s after a flick, stops the coast at once
mm.event(PUSHD, {0x90, 4, 127}); for i = 1, 15 do mm.event(PUSHD, {0xB0, 75, 5}) end
#sleep 0.15
mm.event(PUSHD, {0x90, 4, 127})
print("PROBE m65 grabbed")
#sleep 0.5
print("PROBE m65 grab settled")
#sleep 2
print("PROBE m65 grab after")
mm.event(PUSHD, {0x80, 4, 0})
-- 4: no touch notes at all (a controller without them): the same flick coasts, and a turn the other way, 0.15 s into the coast, reverses it
for i = 1, 15 do mm.event(PUSHD, {0xB0, 75, 5}) end
#sleep 0.15
print("PROBE m65 reversing")
for i = 1, 15 do mm.event(PUSHD, {0xB0, 75, 123}) end
print("PROBE m65 reversed")
#sleep 4
print("PROBE m65 reverse after")
S.set_arc_trail(0)
