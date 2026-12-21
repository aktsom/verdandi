# Phase P2l: DEVICE and the box look come back, ANY replaces ANY OPEN

The owner's hand test of P2k (659e7d6): verified and not changed: hashes, direct Push port (DEVICE = ABLETON PUSH 2 2: slow nudges feel like the standalone), F11 attached, restart keeping window, mods and screen colour, the DEVICE list with closed ports, port sharing with Live (Track ON, both orders, no "held by another program").

## Task 1: DEVICE is saved with the instance
**Cause:** P2k put `midimap.conf` into the snapshot as a restart-only entry, and the plug-in leaves restart-only entries out when it saves a project. A reopened project gave the instance an empty working folder, so `midimap.conf` was missing, and an instance without it starts as a new one (`plugin_fresh`: preset PUSH 2 on "Verdandi host"). Nothing reset the DEVICE on load; the file was just never there.
**Fix:** `midimap.conf` is now a normal entry of the snapshot (the project keeps it): the top DEVICE row, every control's device and every action's device come back after a restart and after a project reopen. A new instance still starts on "Verdandi host".
**Port not there:** a few seconds after the start (when the system's ports have been listed) every saved port (top row, controls, actions) that is not among them goes back to "Verdandi host". Log: `MIDI MAP: the MIDI port(s) saved with this instance are not here: …`. The MIDI MAP page shows `PORT NOT FOUND: <NAME>. USING VERDANDI HOST` as the hint line while the DEVICE row is selected. The file is not rewritten by the check (the next change of a MIDI MAP setting writes it).

## Task 2: the look of the box comes back
Where it lives: `box.conf` (style, pixel look, the five colours, show buttons), written by `core/box_settings.lua` on each change; the screen colour is `ui.conf` (separate; that one came back).
- **After a project reopen (certain cause):** `box.conf` was restart-only in P2k, so the project did not keep it. It is a normal snapshot entry now.
- **After a restart (cause NOT proved):** `box.conf` was in the snapshot (the test shows it comes back as the file), and the owner saw the screen colour, window and mods return. The style came back as aluminium although the file should say pixel. The most likely reason is that the box look is told to the window with one event at the very start of norns, and that event can be lost while the window is not ready (the screen colour uses its own way and was not lost). Fix: five seconds after the start the companion tells the window the saved look again (`companion_snapshot.lua after_start`, log line `box look told to the window again: style … preset …`). If the style is still wrong after a restart, that log line shows what the file said.
- **Test:** `plugin/tests/companion_snapshot_test.lua` + `comp_snap_test.cc` set style pixel and a black box, make the snapshot, restore it as a restart (whole snapshot) and as a reopened project (restart-only entries dropped), and compare `box.conf` and `midimap.conf` file by file (the screen window's place comes back only after a restart); the Lua test also checks the window is told the style and the colour again after 5 ticks.

## Task 3: ANY replaces ANY OPEN
ANY OPEN is gone. ANY (top row) and ANY (a control's "any device", stored as `*`) now open **every real MIDI input port** (and "Verdandi host" stays on), as in the standalone: the companion's allow list gets a `*` line (`vmidi_monitor_set_allow`), which opens everything, and takes back to single ports when the list names ports again. Single ports stay selectable.
Ports the owner may not want (LOOP ports, MIDRONOME, UC MIDI): with ANY they are opened like in the standalone, so notes and controllers from them reach the mapping, and a port another program holds is reported as busy. `midi_ignore` (audio.conf, or `VERDANDI_MIDI_IGNORE`) keeps ports out, the standalone's way, and now also in the plug-in. The host clock: norns' MIDI clock input (PARAMS > CLOCK > midi clock in) listens to "all" devices by default; with ANY, a clock from a real port (a MIDI clock box such as the Midronome, a loopMIDI clock) reaches norns as well as the host clock. Choose "Verdandi host" there, or a single port as DEVICE, or `midi_ignore` the box, if only the host should lead. A saved `ANY` (every preset except PUSH 2 sets it) therefore opens all ports now; a new instance (Verdandi host) does not.

## Task 4: docs
The port sharing result is in `phase-p2k.md` and `README-zip.txt`; the "Track off" advice is gone and replaced by the short general note (some drivers allow one program per port; the owner's Push allowed both). The Push user port with Live open is "ABLETON PUSH 2 2"; with Live closed the numbering can differ.

## Later list (nothing built)
One Windows installer for standalone and plug-in; Live macro parameters; a show/hide norns button in Live's header; shared mods list and shared look (design H, incl. a new instance starting with the owner's preferred device and look); softcut stems; adapting the four probe scripts to the right-click menu.

## Not tested here
Ableton, a real Push, real WinMM ports, a real restart of the companion, the Windows UI. Done by tests: the snapshot round trip (restart and reopen), the allow list with `*`, the fallback and the DEVICE list in Lua.
