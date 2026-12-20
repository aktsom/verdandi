# Phase P2j: slow Push turns, the CONTROLS menu, LEARN cancel, right-click menu, fullscreen

Approach note (written before the last code step; the code of tasks 1 to 5 is in the commits of this phase).

## Task 1: slow Push encoder turns in the plug-in
- **Trace** (`VERDANDI_PUSH_TRACE=1`, off by default, same log cap as everything): one line per host controller message in three places.
  Plug-in: `push-trace (plug-in): controller N value V of 127 (point P of Q ... plug-in block B)`.
  Companion: `push-trace: t=... block ... cc ... value ... (raw ...) offset ... timeline ... delay ... gap to the last cc ... ; held for its time / handed over at once / NO DEVICE: lost`.
  Port: `push-trace: delivered to norns: <status> <d1> <d2> after X us (planned Y us)`, and `RING FULL: DROPPED`.
- **What the pacing does with a message that has no successor:** it delays it by the fixed 3 ms from the block timeline (cap 30 ms), the port reader releases it when due. Nothing waits for a next message. Tested: `midi_push_clockin_test` (5 lone messages 200 ms apart, each released once, none held over 30 ms; burst of 40 in order) and `pace_test`. With `VERDANDI_HOST_CC_PACE_US=0` the message is handed over at once: the problem cannot come from the pacing, because it happens before the pacing.
- **What norns does with one message** (`push_slow_turn_test.lua`): at SENS 2 one relative message is 0.201 of a step; five messages are one step; the remainder is kept between messages (the same number of messages gives the same number of steps whatever the spacing). So 2 messages never move a row. This is the same in the standalone and in the plug-in, so it is not the cause of the difference.
- **Cause (inferred, not yet proved in a real host):** a VST3 host delivers MIDI controllers as parameter changes. A relative encoder sends the same value (1) for each click of a slow turn, and a host may send a parameter change only when the value changed, so repeated identical values arrive once. The trace shows it: plug-in lines are fewer than the Push's clicks.
- **Fix tried (experiment, on by default):** after the plug-in has read a controller's value it puts the hidden parameter back to 0 through the output parameter changes, so the next "1" is a change again. `VERDANDI_CC_RESET=0` switches it off; the status counter `midiCtrlReset` shows how often. Whether Live honours it is for the owner's test: if the slow turn is still short of messages the trace says so, and the next step is another route (see below).
- **Another way today, without code:** set DEVICE in the plug-in's CONTROLS > MIDI MAP to the Push's real port (when Live leaves it free); then the plug-in reads it like the standalone does.
- Tests: `push_slow_turn_test.lua` (windows and linux), `midi_push_clockin_test.cc`, `pace_test`, `pump_test`.

## Task 2: SYSTEM > CONTROLS
- Windows and Linux only (the Mac keeps the old page as `lua/core/menu/midimap_legacy.lua`; `menu.lua` picks it on macOS).
- CONTROLS list: MIDI MAP (folder), ARC KEYS, ARC KEYS ACCEL, ARC DRAG, ARC ENC TRAIL LENGTH, ON CLASH.
- MIDI MAP folder: PRESET, DEVICE, CHANNEL, LEARN, E1 E2 E3, K1 K2 K3, A1 to A4, ARC KEY, UI BUTTONS, SAVE AS, SAVE AS PUSH 2, RESET PUSH 2 (on the PUSH 2 preset) or DELETE PRESET (else), MIDI MONITOR.
- RESET PUSH 2 removes the owner's own `push-2` preset file(s) and loads the shipped PUSH 2. DELETE PRESET deletes the preset and loads PUSH 2 at once (a built-in or CUSTOM preset says ONLY YOUR OWN PRESETS).
- UI BUTTONS: the 14 buttons MIX TAPE HOME PARAMS GRID ARC PIN MUTE DETACH INPUT MAIDEN MANUAL FULLSCREEN SCREENSHOT. ASSIGN ALL (it walked through the 14 actions asking for one MIDI message each) and CLEAR ALL are gone; each button has its own row.
- MIDI ACTIONS on/off row is gone: UI buttons are always active (a stored `actions=0` is ignored at load, one log line). Ctrl+Shift+M stays (it turns the buttons off and on for this run).
- Presets: SAVE AS and SAVE AS PUSH 2 also store `on_clash`, `arc_keys`, `arc_keys_accel`, `arc_drag`, `arc_trail`. Loading an older preset without them keeps the current values. SAVE AS PUSH 2 still writes no `.dev=` and no `.ch=`. The shipped PUSH 2 has `on_clash=params arc_keys=1 arc_keys_accel=0 arc_drag=updown arc_trail=42`.
- Help line: one line at the foot under a thin line, at most 24 characters, upper case, follows the row. The full list is in the report and in `m.HELP` of `lua/core/menu/midimap.lua`.
- What the rows really do (checked in the code): LEARN picks E1 to E3 and K1 to K3 by a click in the norns window and A1 to A4 by a click on a ring of the arc window; ARC KEY and the UI buttons are learned on their own pages (so the owner's belief is right and the text says "CLICK CONTROL, MOVE MIDI"). ARC DRAG: how a mouse drag turns a ring of the arc window (up and down, or round the ring). ARC ENC TRAIL LENGTH: how long a ring keeps turning after a flick (0 off, 64 no friction). MIDI MONITOR (old WATCH): shows the last MIDI message that came in.
- Status window: now a read-only field with a scroll bar (the text was cut off).

## Task 3: LEARN cancel
During a pick or listen: Esc on the computer keyboard (`keyboard.lua`) and a click on the norns screen (`sdl_bridge.cc`, kind "c") cancel. K2 is a control, so a click on it picks it, and a MIDI K2 maps. The countdown stays as the fallback. The hint line shows `ESC/CLICK SCREEN: CANCEL` during the countdown.

## Task 4: right-click menu (Windows and Linux; the Mac menu is its own file)
Two rows: Show dust folder, Show tape folder. Removed, and where each is reached: Screenshot (SCREENSHOT button, Ctrl+Shift+S), Record GIF (removed as asked; the key Ctrl+Shift+G still works), Virtual grid (GRID button, F6), Virtual arc (ARC button, F8), Always on top (PIN button, F7), Screen in its own window (DETACH button, F9), Open maiden (MAIDEN button), Open the manual (MANUAL button), Mute output (MUTE button, Ctrl+M), MIDI actions enabled (Ctrl+Shift+M), Input: microphone / all apps / off (the INPUT button cycles MIC, SYS, OFF), Ext folders (SYSTEM > FILES > EXT FOLDERS), Quit (Ctrl+Q).
Kept because there is no other way in, below a line: **Show the page buttons** (box.conf), on Linux **Open the file dialog when a script loads a file**, and on Linux **Input: sink monitor** and **Input: <one application>** (only present when they exist; the Windows standalone has no such rows).
The text scales with the window (skin scale times 1.8, never below 1).

## Task 5: FULLSCREEN
The control detaches the screen first (if attached), then the screen window goes fullscreen at once. The next press leaves fullscreen and, if it detached by itself, attaches again. If the screen was detached before, the first press goes fullscreen and the next leaves fullscreen only. The same code in the plug-in's norns window and the standalone.

## Task 6: notes
Push ports with Ableton open: "ABLETON PUSH 2 1" is the Live port (regular mode only) and "ABLETON PUSH 2 2" is the user port (user mode only). With Ableton closed it is the other way round. Nothing to change: the owner chooses the port himself in the standalone next to Ableton. Later list (nothing built): one Windows installer, Live macro parameters, a show/hide norns button in Live's device header, a shared mods list, softcut stems.

## Not tested here
A real Push, Live's handling of the parameter reset, real mouse and keyboard in the windows (Esc, click, fullscreen, the right-click menu, scroll bar), the Windows UI. The window probes of `linux/tests` that click the old right-click rows (`probe_menu.lua`, `probe_ui_look.lua`, `probe_file_dialog.lua`, `probe_detach.lua`) are not adapted; that workflow (linux-tests) does not run on the `plugin` branch.
