# M51: the passthrough flood (a script's MIDI wrapper stays after the script is closed)

Owner's choice: A and B together, Linux and Windows only, macOS unchanged.

## What happened
Cheat codes 2 loads its own copy of the "passthrough" library. The library replaces `_norns.midi.event` with a wrapper that calls the old handler and then uses globals of the script. `Script.clear` (lua/core/script.lua) did not put the handler back, so after the script was closed the wrapper stayed, found its globals gone (nil) and raised an error for every MIDI message; matron wrote one line per message. Opened again, the script wrapped the wrapper (they stack). Upstream norns does the same (nothing restores the handler there).

## A: the handler is restored (Linux desktop and Windows)
- `Script.load` takes a snapshot of `_norns.midi.event` right after its clear and before the script runs (`Script.midi_event_pre`).
- `Script.clear` puts the snapshot back. Reopening restores first, then takes the same snapshot again: one wrapper only. A load that fails after wrapping is cleared the same way.
- A handler that was installed before any script ran (a mod, at start) is part of the snapshot and is kept.
- Only for `desktop` (NORNS_PLATFORM set); the Mac is as before.

## B: the same error is written once, with a count (Linux desktop and Windows)
`matron/src/lua_eval.cc` (`l_message`) used `msg_dedupe.h` on Windows only. It now runs on Linux too (`NORNS_LINUX_DESKTOP`, which Windows defines as well; not the Mac). The count was said only when another message was written, so a flood that just stopped was never counted; now `vmsg_dedupe_progress` also says "(the error above was repeated N more times so far)" at most every 10 seconds while it goes on, and the count at the end holds only what was not said yet.

## Tests
- `linux/tests/midi_event_restore_test.lua` (Linux, Windows, and the Mac as "unchanged"). On the code before: 7 checks fail on both desktops (`phase-m51-without.txt`).
- `linux/tests/dedupe_test.c` extended (progress every 10 s, the end count). The old header does not build the new test.

## Not changed
`_norns.midi.event` handling itself, MIDI devices, the passthrough library (the script's own).

## C: the load watchdog's metro (owner agreed: free it when the load ends; Linux and Windows)
`Script.run` (desktop only) takes a script metro for the 15 s load watchdog (`Script.load_metro`). `load_done` and `load_stop` only stopped it, so it stayed assigned for the whole run and a script had 29 of the 30 script metros (upstream: 30). Now both give it back with `metro.free` (`end_load_metro` in lua/core/script.lua). The Mac has no watchdog metro and is unchanged. Test `linux/tests/metro_watchdog_test.lua` (4 checks fail on the code before: `phase-m51-without.txt`).

Cheat codes 2 (dndrks/cheat_codes_2, read from a shallow clone, not run): 3 env_counter + 3 slew_counter + rec_state_watcher + hardware_redraw + 3 grid_pat + 12 arc_pat + 3 midi_pat + one counter for each of the two LFO groups (macro LFOs, bank LFOs) = 28 metros asked in its init (it also writes to the reserved metro[31] and calls no `metro.free`). Libraries it includes from dust (passthrough, namesizer, midigrid, nb) were not read.

## D: a slot chosen on SYSTEM > DEVICES is saved at once (grid, MIDI, arc, HID; Linux and Windows)
Owner's report (Linux laptop, package 0.10.22-3688): the real 128 put in slot 2 (slot 1 none) was in slot 1 again after a restart. `system.state` was written only by `state.save_state` at a script load, SLEEP, RESTART (and, since M50 stage 4, a change of the virtual grid slot); the DEVICES menu changed the slots in memory only (upstream norns does the same). A Verdandi that is closed after the choice starts with the file's old slots: the device is added first and takes the first free slot (slot 1), and the file that is read afterwards had the old names.
Now `lua/core/menu/devices.lua` calls `norns.state.save_state` right after `update_devices` for each of the four types (`keep_slots`, desktop only; a failing save is logged, the choice stands). The Mac and the device keep the upstream way.
Test `linux/tests/devices_slots_save_test.lua` (the menu code path for each type, the file content right after, the restart read; Mac: nothing written). It fails on the code before (`phase-m51-without.txt`).
Not found: why a script load would move the grid to slot 1 (the real grid.lua, state.lua and script.lua together keep slot 2 through a load). If it still happens, the owner sends `system.state` and the "grid added" log lines.
