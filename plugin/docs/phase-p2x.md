# Phase P2x: documentation and planning only (no code, no zips)

Branch `plugin`. Nothing in the plug-in, the companion, Lua or CI was changed.

## Part A: the P2w test results recorded and closed
- `phase-p2w.md`: new section "Results of the owner's tests of the P2w build (a0899e7)", with the six results, the web sources (not opened here), the decisions D-P2W-2 (keep the event log, off by default), D-P2W-3 (no declaration change), D-P2W-4 (channels through Live are not usable: one instance = one stream; separate sources need separate instances or real ports), and **option C** (spread events of the same controller number over following blocks): timing effect, risks, test plan, effort (1 to 1.5 days, 0.5 day for a probe first). Not built.
- `design-midi-devices.md`: the findings summarised; `design-midi-ports.md` stays parked.
- `plugin/install/README-zip.txt`: a "What to expect" section for MIDI out (replaces the earlier "Known from the earlier tests" line); each statement says whether it was tested or is an assumption.
- `STATUS.md`, `DECISIONS.md` updated.

## Part B: the plan for the plug-in's audio and menus
`design-plugin-audio.md`: what the plug-in does with audio input today (no input bus; norns' ADC is digital silence in the plug-in, checked in `processor.cpp`, `audio_backend_pump.c`, `audio_device.c`), a sidechain bus on the instrument (recommended) against an effect variant, the bus-layout risk (plug-in id and output layout unchanged), the hard rule for norns-internal routing, the menu audit of every entry with keep / hide / change, a before and after mock-up, the steps S1 to S5 with effort (about 4 to 5 days) and the decisions D-P2X-1 to D-P2X-6.

## What was checked and what was not
Checked in code: the bus declaration and `setBusArrangements`; the pump's input handling; the path from the callback to `cap_l`/`cap_r`; the SYSTEM list (no WIFI or UPDATE in the Windows list); the HOME entries and what SLEEP does in Lua; the AUDIO page rows; the restart exit code. **Not checked, needs the owner or later work:** what Live does with an instrument that declares a sidechain; what the Windows build does with the "shutdown" action inside the companion; whether the AUDIO page in the plug-in writes the standalone's `audio.conf`; what the window's input button shows in the plug-in; the web sources' content.
