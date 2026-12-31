# Plan (nothing built): scripts and mods send MIDI to real Windows output ports (loopMIDI)

Status: **PARKED (P2v).** The owner decided to build ONE MIDI output per plug-in instance through the device "Verdandi host" first (`phase-p2v.md`, built). Real MIDI output ports for several outputs per instance come later, if needed; this plan stays as the record and is still valid for that later step (the ring, the note tracking and the flush of P2v are parts it would reuse). Original status: plan only, written in P2u, no code was changed. The owner decides first (section "Decisions"); then the steps in section 9 are built one by one.

Tags used on every statement: **[code]** read in the code (file named), **[test]** covered by a test that exists now, **[assumption]** not verified here (needs the owner on Windows, or the system's documentation).

## 0. What the owner wants, and what is dropped
Scripts and mods (for example sidvagn) inside Verdandi Companion send MIDI to **real Windows MIDI output ports**. The owner makes the ports in loopMIDI; each port feeds its own Live track (Live: that port as the input of a track). Verdandi does not create ports.
Dropped: "Verdandi host" as a MIDI output through the VST3 event bus. The two spikes (P2s, P2t) showed on Live 12.4.17: one plug-in output is offered as MIDI From with only Pre FX, Post FX and the plug-in itself and no channel chooser; CC 1 did not arrive in either spike; one output kept the channels, shifted by one; with four declared outputs Live listed one choice and merged all four into one stream (the bus number showed in the channel number). One plug-in gives one merged MIDI stream. (Findings: `design-midi-devices.md`.)

## 1. How the standalone sends to an output port today
- Backend: WinMM, `matron/src/platform/windows/midi/midi_winmm.c` [code]. List: `midiOutGetNumDevs` / `midiOutGetDevCapsW` (`wm_list`). Open: `midiOutOpen(..., CALLBACK_NULL)` (`wm_open_out`). Send: short messages by `midiOutShortMsg`, sysex by `midiOutPrepareHeader` + `midiOutLongMsg` (waits up to 500 ms for the buffer, `wm_send`). Close: `midiOutReset` then `midiOutClose` (`wm_close_out`) [code].
- Pairing: `midi_core.h` `group()` puts the input and the output of one name and port number into ONE device port (`in_idx[k]`, `out_idx[k]`); output-only devices are devices too (a device with only outputs is listed) [code]. A loopMIDI port has the same name as input and as output, so it is one row with both sides. loopMIDI names such as "loopMIDI Port 1" carry no WinMM wrapper, so each cable is its own device with one port [code: `parse_name` strips only `MIDIINn ( )`, `MIDIOUTn ( )` and `N- `].
- Opening: scan (`midi_monitor.cc` `vmidi_monitor_scan`) -> sink add -> `device_list.cc` `dev_list_add` (one `dev_new` per port) -> `dev_midi_init` in `device_midi_win.inc` -> `vmidi_port_open(&vmidi_winmm_backend, in_idx, out_idx, ...)` in `midi_port.cc`, which opens both sides; the log says "opened (input and output)" or "opened (only output)" [code].
- Send path from a script: `lua/core/midi.lua` `Midi:send` -> `_norns.midi_send` (`weaver.cc` `_midi_send`) -> `dev_midi_send` (end of `device_midi_win.inc`) -> `vmidi_port_send` (`midi_port.cc`; returns -1 when the port has no output) -> backend `send` [code].
- So: **a script can send to a real port in the standalone today**, if the port is in a vport slot (DEVICES > MIDI) [code]. The fake-backend test covers `vmidi_port_send` (`linux/tests/midi_port_test.cpp`) [test]. That it really makes Live hear a loopMIDI port on the owner's PC was not verified here; `docs/port/phase-m4.md` describes a loopMIDI cable as send on the output, back on the input, and the MIDI ROUTES test relies on it [code/doc], but I did not run it [assumption].
- "Verdandi host" is not a WinMM port: it has no backend, `vmidi_port_send` returns -1 for it (a script that sends there gets nothing, silently) [code].

## 2. Why the companion lists only inputs now, and what it would take
- The companion opens **no** port until a MIDI MAP row names it: `midi_win.cc` calls `vmidi_monitor_set_allow("")` at start; the names come from `lua/core/midimap_settings.lua` `host_ports_sync` -> `_norns.host_midi_allow` [code].
- In `vmidi_monitor_scan` a port that is not named has both `in_idx` and `out_idx` cleared, and a device with no named port is `continue`d: it is **not listed at all** in norns' device list. So DEVICES > MIDI in the plug-in holds "Verdandi host" and the ports a mapping names, nothing else, and a script cannot pick any other output [code].
- The list that the MIDI MAP DEVICE row shows as "closed" ports (`vmidi_monitor_all_ports`, `ALLPORTS`) is built from ports with an INPUT only (`d.in_idx[k] >= 0`); an output-only port can never appear there [code]. That is right for a row that reads MIDI. It must stay as it is (an output-only port must not be offered as something to listen to).
- A named loopMIDI port is opened with both sides, so a script that has it in a slot can send to it today, but only because a mapping named it as an input [code].
- What it takes: a second rule in the monitor: the OUTPUT side of a port is governed by the on/off switch (`midi_devices.conf`), the INPUT side stays governed by the allow list. Files and size:
  - `midi_monitor.cc` / `.h`: scan builds the device list from every port; per port `in_idx` is cleared unless named, `out_idx` is kept when the port is on; a separate list of ports for DEVICES (`vmidi_monitor_all_ports` stays inputs only). About 60 to 100 lines.
  - `midi_win.cc`: the companion start (`vmidi_monitor_set_allow("")` stays; the default for new outputs, decision D1). About 10 lines.
  - `device_midi_win.inc`: open the output side only (`vmidi_port_open` already takes `in_index = -1`); `base->start` stays NULL when there is no input [code: this branch exists]. About 10 lines.
  - Lua: none expected for DEVICES (`devices.lua` already lists what norns lists, with the on/off word) [code]; MIDI MAP row `(OFF)` follows the same switch.
  - Tests: extend `midi_onoff_test.cpp` (fake backend). About 100 lines.
  - Size: 2 days with tests (section 9).

## 3. Ownership: several instances and the standalone on one output port
- Several programs on one WinMM port: `midi_winmm.c` says in its header that a WinMM port has one client each with most drivers, and answers `MMSYSERR_ALLOCATED` as "busy"; `vmidi_port_open` turns that into "held by another program (its output)" on the DEVICES page, and opens the other side if it can [code].
- Does that hold for loopMIDI? **Not verified** [assumption]. A search found no statement that a loopMIDI port allows several WinMM clients; the sources conflict. Microsoft says Windows MIDI Services (Windows 11) lets WinMM programs share ports without vendor drivers, but it depends on the version and the rollout, and loopMIDI's dynamic ports had a known visibility issue (Microsoft rollout notes, February 2026) [assumption, from the web, not from code].
- Indirect evidence on the owner's PC: the P2o Push gate exists because several instances open the same Push port at once, so at least that port was shared on the owner's machine [code: `push_active.h`, `device_midi_win.inc`]; it says nothing about outputs or loopMIDI.
- Rule (recommended, simplest): **one owner at a time, first come first served.** Whoever opens the output first has it; the next gets "held by another program (its output)" on its row and tries again every 3 s (the existing retry for a device listed with fewer ports than it has) [code: `phase-m4.md`]. The owner hands a port over by switching it off in the one that has it (the existing switch). No gate like the Push's (that one decides between readers of one input; for outputs nothing needs deciding), and no new setting.
- What the owner has to see on Windows: the same loopMIDI port opened for output by two Verdandi processes, and by Verdandi and Live at the same time. That is a 10-line probe (section 9, step 1). I cannot run it here.

## 4. Feedback loop
- A loopMIDI port is a cable: what is sent to its output arrives at its input. In the standalone both sides of such a port are opened by one row, so what a script sends comes back to the same row's input events [code; `phase-m4.md` section on ROUTES].
- Nothing in Verdandi forwards input to output by itself; a loop needs a script or mod that sends back what it receives (a "thru"), or a clock that is sent out on a port that is also the clock source [code: Lua side; norns scripts do this on purpose].
- Proposal for the companion (safe default): **the output side of a port is opened when the port is on; the input side only when a MIDI MAP row names that port** (as now). A loopMIDI port that only scripts write to is then output-only in Verdandi: no loop is possible by construction. If the owner also names the same port as a MIDI MAP device, Verdandi reads what scripts send (that is the owner's choice and visible in the mapping) [code: the allow list already works per name].
- The per-port switch is the emergency stop: switching a port off closes both sides at once (P2s) [code, test: `midi_onoff_test`].
- Standalone: unchanged (opens both sides as today). Making it output-only there would change how it works; not proposed.
- Optional (not recommended): an echo filter that drops an incoming message identical to one sent on the same port a few ms earlier. It would also drop real data and is hard to get right; not in the plan.

## 5. How output ports appear, and how the switch applies
- **Standalone: nothing new appears.** Output ports are already rows in DEVICES > MIDI (output-only devices too), each with the on/off word and E3 [code: `devices.lua`, P2r/P2s].
- **Plug-in today** (DEVICES > MIDI):
```
  SYSTEM > DEVICES > MIDI
  1. Verdandi host
  2. (empty)
```
  plus a row for each port a MIDI MAP row names.
- **Plug-in proposed** (what the owner would see; needs the owner's yes, decision D1):
```
  SYSTEM > DEVICES > MIDI
  1. Verdandi host
  2. loopMIDI Port         off
  3. loopMIDI Port 1       off
  4. Midronome 1           off
  5. Midronome 2           off
```
  Every port of the system is a row to choose in a slot, with the same on/off word as today. E3 switches ONE row. A port that is on has its output open. No new words, no new rows beyond the ports, no pop-up.
- The MIDI MAP DEVICE row does **not** change: it still lists input ports only; `(OFF)` follows the same switch [code].
- Switch storage: `midi_devices.conf`, per exact Windows port name (the input's name, else the output's), as now [code: `midi_devices_conf.h`]. For a loopMIDI port the input and output names are the same, so the one switch covers both directions. One switch per row, both directions (decision D3).
- Slots (all as now): a new port takes the next free slot [code: `midi.lua` `update_devices`]; the slot keeps its number while the port is unplugged because `Midi.vports[i].name` persists [code, test: `midi_onoff_page_test.lua`]; a port that is off keeps its slot and opens nothing [test]. The default state of a port the file has never seen: standalone "on" (as now); in the plug-in see decision D1.
- Ports in the plug-in are shared by all instances through the same file (P2r): a port switched on in one instance is on in all, and the second one to open it gets "held by another program" (section 3) [code: the file is read by every instance].

## 6. Hanging notes
- Today: closing a port calls `midiOutReset` then `midiOutClose` [code]. Microsoft documents `midiOutReset` as turning off all notes on all channels, but what a driver does with it differs; for loopMIDI nothing is known here [assumption]. Verdandi itself sends no note-offs when a port closes [code].
- A port switched off (or on a device that goes away) is taken out of norns' list by the monitor and closed through `dev_midi_deinit` -> `vmidi_port_close` [code]. A plug-in instance that is removed: the companion process ends; its monitor thread is stopped (`dev_monitor_deinit` -> `vmidi_monitor_stop`) but nothing closes the ports in an orderly way [code]; Windows closes the handles when the process ends, and sends no note-offs [assumption].
- Plan (step 4): `midi_port.cc` keeps, per port, which notes are on (16 x 128 bits) and which channels have the sustain pedal (CC 64) down, updated in `vmidi_port_send`. A new `flush` sends note-off for each held note, CC 64 value 0 where it was down, and CC 123 on channels that were used, and runs (a) in `vmidi_port_close` before the backend closes, (b) when the companion shuts down in an orderly way, (c) for every output port when a script is stopped or another one is loaded (decision D5: this one changes behaviour a little in the standalone: a note held when a script ends is released). Nothing is sent for a port with no held note, so nothing changes where no note is hanging.
- Cannot be covered: a companion that crashes or is killed (nothing runs); a driver that is gone (a cable removed, nothing to write to). Tested with the fake backend on Linux; the real effect on loopMIDI and Live needs the owner [assumption].

## 7. What the owner sets up on Windows
1. Install loopMIDI. Make one port for each stream the owner wants in its own Live track, for example `verdandi 1`, `verdandi 2`, ... (loopMIDI: type the name, press +). Keep loopMIDI running (it can start with Windows).
2. Do not put the word "push" in a port name (the Push gate is chosen by that word [code: `vcomp_name_is_push`]). Names are cut at 31 characters by WinMM [code: `midi_winmm.c`].
3. Live: Settings > Link, Tempo & MIDI. For each `verdandi N` port: in the **Input** list switch **Track** on (Sync and Remote off). In the **Output** list leave Track, Sync and Remote **off**, so that Live does not hold the output side that Verdandi writes to [assumption: Live opens a port's output only when one of these is on].
4. Live: a MIDI track with MIDI From = `verdandi 1`, Monitor In (or Auto and the track armed), an instrument on the track.
5. Verdandi (plug-in or standalone): SYSTEM > DEVICES > MIDI: choose the port in a vport slot (K3), E3 until it says `on`. A script that sends to that vport now plays the Live track.
6. If the port says "held by another program (its output)": another Verdandi instance or Live has it; switch it off there, or give it another port.

## 8. Risks
- Single client per output port (section 3): [assumption] until probed. If loopMIDI ports turn out to be multi-client, "held" will not appear and two senders merge into one stream; harmless but unclear.
- The owner chooses the names in loopMIDI, so a "virtual" port cannot be told from a hardware port by name. The default in the plug-in must therefore not open outputs by name (decision D1); hardware outputs opened by an instance would block Live from them [code: one client; assumption for the drivers].
- `wm_send` is synchronous: a sysex waits up to 500 ms, and the call holds a critical section [code]; a stuck driver would hold the script thread. Not changed by this plan; mentioned so the owner knows where a stall would come from.
- No timestamps on WinMM output: notes go out when `midiOutShortMsg` is called; the timing is the script's [code].
- A script that sends to "Verdandi host" gets nothing (-1) [code]. Not changed.
- Latency or jitter through loopMIDI to Live was not measured [assumption].
- macOS/Linux: nothing changes; every change is under `NORNS_WINDOWS` / `VERDANDI_COMPANION` [plan; to be checked by the macOS-independent tests at build time].

## 9. Steps (each testable by the owner) and effort
Total about 5 to 7 days of work with tests, in six steps:
1. **Probe (0.5 to 1 day).** No behaviour change. A log line for every output side opened or refused, with the reason (busy, name, index); a small probe the owner can start twice (two processes) on the same loopMIDI port, and once with Live holding the output, to settle section 3. Owner test: run the probe, read the answer.
2. **Companion lists all ports; output side follows the switch (1.5 to 2 days).** Section 2 and 5. Owner test: two loopMIDI ports, a script in the plug-in sends notes to each, each plays its own Live track.
3. **Input side not opened unless named; log lines for a port that is both (0.5 day).** Section 4. Owner test: a script with a thru does not run away on a port that only scripts write to.
4. **Hanging notes flush (1 day).** Section 6. Owner test: hold a note, switch the port off, remove the instance; the note ends.
5. **"Held by another program" for outputs on the row, retry (0.5 to 1 day).** Section 3, reusing the existing note and 3 s retry. Owner test: standalone and plug-in on the same port.
6. **README setup steps and the hardware checklist (0.5 day).** Section 7.

## Splitting by channel with ports (added after the owner chose the loopMIDI fallback; nothing built)
The owner's goal: one Live track per MIDI channel from the same script. Two ways to use real ports:
* **Per port the script sends to (what sections 1 to 9 plan).** The script itself sends to several vports (DEVICES > MIDI), each one a loopMIDI port. The plug-in only has to open the output side of ports. Fits scripts and mods that already address several devices; it does NOT split one script that sends everything to one device by channel. About 2 days (step 2 above) plus the hanging-notes flush (step 4); the whole plan stays 5 to 7 days. **[assumption]** for the sizes.
* **Channel to port map (a norns page "channel -> port").** The script keeps sending to ONE device ("Verdandi host"); the send path (`dev_midi_send` for that device) looks at the channel of each channel message and writes it to the port the page names for that channel (16 rows, saved per project in the plug-in state, shown next to the "Verdandi host" row as "split by channel"). Needs everything of the first way (ports listed, output side opened, ownership, flush) plus: the router in C (about 100 lines, no clock/sysex as today), the page (about 200 lines of Lua, built like the MIDI MAP rows), the state chunk, and tests (fake backend). About 4 to 5 days in total, i.e. about 2 to 3 days on top of the first way. The channel is read from the status byte, which our code keeps exactly (test G in the test host). **[assumption]** for the sizes.
* **Which fits the goal:** only the second. The first splits by whatever the script addresses, not by channel. The second also leaves "all on one output" as the default (no port mapped = today's behaviour).
* Both need loopMIDI ports made by the owner (one per Live track), Windows first, and carry the open risks of section 3 (one port, several clients; not verified).

## Decisions for the owner
- **D1. Which ports does the plug-in list, and which start on?** (a) all ports listed, outputs start **off** the first time (the owner switches the loopMIDI ones on once; remembered for every instance) **[recommended]**; (b) all listed and on: simple, but an instance can take a hardware output away from Live; (c) only ports whose name looks like a cable: unreliable because the owner names them.
- **D2. Input side of a port whose output is on.** (a) opened only if a MIDI MAP row names it **[recommended]**; (b) always opened, as in the standalone (loop risk).
- **D3. One switch per row for both directions** **[recommended]**, or separate in/out switches (more rows, more to learn).
- **D4. Ownership.** (a) first come first served, "held by another program" on the row **[recommended]**; (b) a gate like the Push's (more code, nothing to decide between); (c) a port saved with the project (later).
- **D5. Flush hanging notes when a script ends** (changes the standalone a little): yes **[recommended]** / only on close and switch-off.
- **D6. Loop guard beyond the switch:** none **[recommended]** / echo filter.
