# LIVE MAP, first build (step S) — approach note

Scope (owner's request): norns parameters shown to the DAW as host parameters ("slots"), so Live can automate them, put them on a macro or on Push 2. **SINGLE plug-in only** ("Test 6 mono" and "Test 3 stereo" are unchanged, as with the voice outputs). Nothing changes for macOS, Linux or the standalone: every new C function, the new shared-memory fields, the Lua module and the menu row exist only behind `VERDANDI_COMPANION` / `COMPANION_SINGLE` / `_norns.companion_lmap_cap()`.

## What the owner sees
- PARAMS has a fourth row **LIVE >** (page title "LIVE MAP") only in the SINGLE plug-in's norns. ("MAP >" already exists for norns' MIDI mapping, so the new row has another label.)
- Page rows: MAPPING on/off, SEND TOUCHES (n waiting), re-touch all mapped, SLOTS (16×8 overview), clear all slots, free retired, then the system params that can be mapped with their slot number on the right. A guide line at the bottom changes with the row ("K3: add this param to slot 12", "Turn on Configure in Live, then press SEND TOUCHES", "Mapping is off: switch it on to add params"). The first time mapping is switched on a short hint is shown (once per project).
- K3 on a free param adds it to the lowest never-used slot. K3 on a mapped param removes it: the slot becomes **retired** (empty, "Slot nnn" again) and is not given to anything else until the owner frees it (K3 on the retired cell in SLOTS, or "free retired"). K1+K3 renames (text entry, 12 characters, names unique: "level", "level 2").
- "clear all slots" asks: "Clear all LIVE MAP slots? Automation in Live is kept but will drive nothing." K3 = yes, K2 = cancel. All mapped slots become retired.

## What is mapped (step S)
System params only, types number / control / taper and binary toggle (36 are in the list; each one is checked at run time for existence and type). Options (reverb/compressor on-off, monitor mode, voice outputs, clock source), triggers, text, files, separators and groups are not offered. All slots are continuous 0..1 for the host (number params are rounded in norns; if rounding changes the value, Live is told the real one).

## The map (saved with the Live project, never in a pset)
Text, one line per slot (format in `lua/core/livemap.lua` and `plugin/src/lmap.h`; one golden text, `plugin/tests/lmap_golden.txt`, is read by the Lua test and the C++ test): header `h on hint`, slot lines `s n state(M|R) scope id name touched`. Free slots have no line. `scope` is `sys` now and a script's short name later, so script params can be added without changing the format. A slot whose param does not exist (any more) is **kept** ("missing"): not followed, not shown as offered, never deleted, no crash.

The plug-in keeps the text and the 128 slot values in the state as a new chunk `VLMP` (older builds skip it; a cut or wrong chunk is ignored). At the companion's start the plug-in hands the project's map over (`want_lmap`); norns tells its map back when it changes (`have_lmap`), the plug-in keeps it and raises the "project needs saving" flag.

## Values
- Live → norns: the audio thread puts the last value of a slot in a block into a ring in the shared memory (`lm_in`); norns' 40 ms tick takes them and sets the param, with no echo back.
- norns → Live: a hook on each mapped param object (new objects after a script load are hooked again) queues the value; the tick sends it through a ring (`lm_out`); the audio thread writes it as an **output parameter change** of the slot. *Not verified in Live* (the probe did not cover this path).
- On load norns' own values win: norns gives all mapped values to Live at start, again after 1.5 s and 5 s (when the project's saved params have been applied), and says "LIVE MAP: n mapped params loaded".

## Names and touches (what the probe taught)
Slot titles are changed on the main thread and announced with the "titles changed" restart flag (plain method A: enough in Live 12.4 / Push 2). A slider appears in Live's device / on Push only after the parameter has been touched while Configure is on. So: touches wait in a queue until the owner presses SEND TOUCHES (or re-touch all). The plug-in then touches the slots one per timer tick: beginEdit, performEdit(value), performEdit(value ± 0.04), performEdit(value), endEdit; the slot keeps its value, and what the host sends back during the touch is dropped (counted as "echo") so norns never sees the movement. **A touch is refused while the host reports recording** (transport flag); norns shows why.

## 128-slot check
A button in the plug-in window ("LIVE MAP test") names all 128 slots "test 001".."test 128", touches them all and writes into the window and the log how many the host answered OK for and for how many it sent the edit back. "Accepted" here means the host's answers; how many sliders Live really lists the owner counts in Live / Push 2.

## Protocol
`CIPC_VERSION` 12 → 13 (new fields only; plug-in and companion are in the same zip; a mismatch is detected as before).

## What can not be tested here
Live, Push 2, the Win32 timer and window, the output-parameter path into Live, whether the touch is enough for Live to list a slider, what Live does with 128 sliders in one device. Listed in `docs/port/HARDWARE-CHECKLIST.md`.
