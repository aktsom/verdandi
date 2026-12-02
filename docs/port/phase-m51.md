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
