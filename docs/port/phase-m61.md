# M61: MIDI MAP > WATCH shows notes (the Push 2 touch question)

## The question
The owner (Windows, build 0.10.22 34368fc, Push 2 in user mode, MIDI MAP device "Ableton Push 2 2") sees CC numbers in WATCH when a track encoder turns, but nothing when a pad is pressed or an encoder touched.

## Findings
1. **WATCH was CC-only.** `M.event` (`lua/core/midimap.lua`) recorded only status 0xB0 while WATCH was open. A note on or off was dropped by that branch, so nothing could show.
2. **No filtering before WATCH.** Path read end to end: WinMM `in_proc` (`midi_winmm.c`) -> `midi_port.cc rx` -> `device_midi.cc` -> `lua/core/midi.lua _norns.midi.event` -> `norns.midimap.event`. Nothing on it drops notes, checks a port, or looks at the DEVICE or CHANNEL rows: those rows are only read by the mapped controls (and by the touch pairing, see below). Verdandi opens every WinMM input port it lists, each as its own device ("name N"), so a note arrives from whichever port the Push 2 sent it on. The touch pairing (`arc_touch` in `act()`) does check the A row's device and channel, so a touch is only paired when the note comes from the same device (same stored name) and channel as the row.
3. **Which port.** "Ableton Push 2 1" is the Live port, "Ableton Push 2 2" the User port (established in `phase-m12.md`, `HARDWARE-CHECKLIST.md`, and the owner's mapped encoders, which turn in user mode on port 2). Not verified here (no Windows, no Push 2). Whether the Push 2 sends touch and pad notes on the User port in user mode is from the Push 2 documentation and web research, not measured.

## Change
- WATCH records note on and note off (a note on with velocity 0 is OFF) in the same list of the last six values, with its own entry per device, channel and note: `V.watch_add_note`, `V.watch_view` returns `note` instead of `cc`.
- The page shows the device line, then "CH n  NOTE m", then ON and OFF values and the verdict "A NOTE, NOT A CC".
- If the note is the touch note of an A1 to A4 row (`M.touch_note`) on that row's device and channel, the verdict reads "TOUCH NOTE OF A1" (hint "ITS TRAIL USES IT").
- Nothing else changed: while WATCH is open nothing acts, as before.

## Tests
`midimap_layer_test.lua`, `arc_touch_test.lua` section 3 (touch verdicts on the right and the wrong device or channel), `midimap_page_test.lua` (the redraw, widths). Proof against the old code: `docs/port/m61-without.txt`.

## Not verified
Real Push 2 behaviour (which port carries touch and pad notes, and the touch note numbers) is for the owner (HARDWARE-CHECKLIST M61).
