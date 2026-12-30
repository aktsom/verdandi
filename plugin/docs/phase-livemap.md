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

## Round 2 (fix round after the owner's test of the first build)

Findings of the owner's test in Live 12.4 / Push 2: no value moved in either direction; Live kept its own old values on the first reopen; one slider changed without a touch by the owner; small and cut-off text on the LIVE MAP page; MAPPING came back ON after reopening.

**Cause and mechanism (norns to Live).** The first build gave norns' values to the host as the processor's output parameter changes. That is the part of VST3 that hosts are free to ignore for display, and the owner's test shows Live did (*assumption from the test result; not checked inside Live*). The slider moves in Live and on Push 2 only when the plug-in does what a knob in its own window does: beginEdit / performEdit / endEdit on the host's main thread. Round 2 does exactly that: the link thread takes norns' values out of the ring, the controller's 40 ms timer gives them to the host (`lmDeliver`). The processor no longer writes output parameter changes for slots. *Checked by test* (test host, scenario LM-D): the host handler sees begin/perform/end with norns' value. Whether Live then follows is the one thing only the owner can see.

**Loop breaking.** The host sends a value it was just given back to the processor. `SharedInfo::lmFromHost` drops it when it equals the value the plug-in holds (`lmValue`, which norns' value overwrites first). Only a real change goes to norns. *Checked by test* (LM-D: echo of norns' value reaches norns zero times, a real change of the same slot once).

**Live to norns.** The audio thread and the controller (`setParamNormalized`, in case the host tells only the controller) both note a changed slot (`lmFromHost`). The link thread is now the only writer of the ring to norns (it was the audio thread). Before the first build's cause is known the window shows counters: from Live, to norns, held back (touch / same value / before norns had loaded), norns ticks seen. *Checked by test* for both entry points (LM-D). Why the first build showed 0 in Live is not proven; the counters answer it in the next test.

**Load order, norns wins.** Norns says "loaded" (mark in the value ring, protocol 14) about 5 s after its start, after it has given its values to Live twice. Until then a value from the host (the host restoring its own copy) is held back and never reaches norns. After that, Live's values are the owner's moves. Touches are never moves: the touch gives back the value the host holds at that moment (it no longer uses the plug-in's own copy, which can be older), the slot is in `lmTouching`, and the test checks that a whole touch pass writes nothing into norns (LM-E).

**MAPPING starts OFF** every time: Lua never reads `on=` from the project (the hint flag is kept). While it is off, values from Live are taken out of the ring and thrown away, and norns pushes nothing. One line "LIVE MAP: n mapped params loaded" goes to the log and to the norns screen as a short banner (6 s) once loaded.

**Text.** LIVE MAP page only: font size 8 (the size of every other page), guide of at most two lines of 21 characters, hint and confirm rewritten as short lines. No shared page changed, so macOS and the standalone are untouched: the page exists only when `_norns.companion_lmap_cap()` is true. *Checked by test* (width limits in livemap_test.lua).

## Step 2: script params (build after d37e7cc)

Request: map the loaded script's params like system params; types number / control / taper / binary toggle; short names; saved by script and param id; missing slots; right load order; hidden test parameters; readable text.

**Where things are.**
- `lua/core/livemap.lua`: `scope_of(id)` (`sys` for the fixed list, else `norns.state.shortname`), `children(parent)` (the tree walk of PARAMS > EDIT, one function for the top and for groups; a group is skipped as a block of `n` entries, so groups in groups and separators inside groups work), `why_not(p)` (the word for "Not offered: ..."), `shorten/default_name` (names), `target(slot)` (the param a slot points at *now*, nil when the script or id is missing), `missing_counts()`, `script_ready()`, `report()`.
- `lua/core/menu/livemap.lua`: the list is the actions, `SYSTEM >` and the script's tree; K3 opens a group, K2 goes back; `MISSING` row appears when slots are missing; the guide has two lines (line 1 = the name of the row in full, line 2 = what K3 does; a name over 21 characters takes both lines).
- `lua/core/script.lua` (gated): `rehook(params.count)` records where norns' own params end; `script_ready()` after `init()`.
- `plugin/src/controller.cpp`: Gain, Test value, Test tones get `kIsHidden` (no `kCanAutomate`) when `kLiveMap`.

**Load order.** Script params exist only after the script's `init()`. `script_ready()` hooks the slots of that script (when mapping is on), schedules the two re-pushes (1.5 s, 5 s) and the report (5 s). The report says the "norns is ready" mark once (the plug-in holds back the host's values until then) and prints/banners "LIVE MAP: n mapped params loaded[, m missing]". With no script the report comes 10 s after norns' start. Nothing is sent from Lua for a missing slot; apply-from-Live ignores it.

**No value by itself.** Lua only calls `set/set_raw` for a value from Live while mapping is ON and the slot is hooked; touches and loads move values only on the plug-in side (checked by test: `livemap_test.lua` "a touch does not change a value in norns", "load and the again pushes ..."; `test_host.cpp` LM-E: a whole touch pass writes nothing into norns).

**Names.** Own `short` text, else: script prefix at the start, then common words (level, feedback, frequency, resonance, output, input; never the only word), then a vowel at the end of each word (last word first), then cut to 12; every step stops as soon as the name fits; a name that fits is kept. Uniqueness: "level", "level 2" ...

**Format.** Unchanged (`LM1`, scope field). A map from d37e7cc loads (test "a map of the first build loads as before").
