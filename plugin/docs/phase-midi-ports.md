# MIDI ports, step 1 (Windows plug-in only): output ports as devices, hanging notes

Approach note, written before the code. Branch `plugin` only. Plan: `design-midi-ports.md` (kept; this step builds its steps 2 and 4 in a smaller form). Owner's goal: one Live MIDI track per MIDI channel from the same script. Live 12.4 lists one MIDI output per VST3 plug-in (probe `plugin/probe/midi/NOTES.md`), so the script writes to a real loopMIDI port, channels unchanged; each Live track takes the port as MIDI From and picks a channel in Live's own chooser. Tags: **[code]** read in code, **[test]** covered by a test here, **[assumption]** not verified here.

## What was built
1. **Every output port of the system is a row in SYSTEM > DEVICES > MIDI of the plug-in** [code: `midi_monitor.cc`, scan], for its OUTPUT only (the input side stays closed unless a MIDI MAP row names the port: the old rule), **off until switched on** (E3, the same word `on` / `off` as today). The standalone lists exactly what it listed before: the new rule is only active when the companion gives the monitor the file name (`vmidi_monitor_set_outputs`) [test: `midi_ports_test` step 0; the old `midi_onoff_test`, `midi_allow_test` still pass].
2. **Per project.** The `on` list is one small file in the instance's own home, `midi_outputs.conf` (`on=<port name>`), and the file is part of the project's snapshot (`lua/core/companion_snapshot.lua`), so it is saved with the project and restored with it [test: `companion_snapshot_test`, `midi_ports_test`]. Nothing is saved for the user as a whole. The slot a port sits in is saved the way every slot is (`system.state`, already part of the snapshot).
3. **Output side opens only when on.** A port that is on opens through the existing device layer (`vmidi_port_open` with no input index) [code]. Two or more ports open at once, each its own slot [test: Verdandi and Verdandi 2 both open, the first untouched when the second goes on].
4. **Hanging notes.** `midi_port.cc` keeps, per output port of the plug-in, the notes that are on (16 x 128), the sustain pedals that are down and the channels used. A flush sends note-off for every held note, CC 64 = 0 where the pedal was down, CC 123 on the channels concerned; nothing for a port with nothing hanging. It runs when the port closes (switched off, device removed, instance ending in an orderly way) and when a script stops or another loads (the existing `host_midi_flush` call in `lua/core/script.lua`) [test: flush, close order, running status, velocity-0 note-offs, system exclusive passes, nothing without the flag]. Only plug-in ports have the flag: the standalone's ports track and send nothing extra [test].
5. **Held by another program.** The existing words "held by another program (its output)" and the retry every 3 s are used unchanged [code: `midi_port.cc`, `midi_monitor.cc`]; the line is on the MIDI routes page (entry "midi: n held") and in the log [test: the port layer says it]. norns and the audio never wait for it (the open happens on the device thread).
6. **"Verdandi host" keeps slot 1.** norns puts a new device in the first free slot. With every output port listed, the host device is added FIRST (it has no system port), so a new instance still has it in slot 1 as before; the ports follow in the order Windows lists them. A project that already has slots keeps them (the names are saved). [test: `midi_ports_test`]
7. Page text is unchanged: no new pages, rows or fonts. The new rows are ordinary port rows.

## Changes to the design (`design-midi-ports.md`), D1 to D6
* **D1 (what is listed, what starts on):** as recommended (a): all ports listed, outputs start off. **Changed:** the switch is stored per project in the instance's own file, not in the user-wide `midi_devices.conf` (the owner's rule: nothing global). A port that a MIDI MAP row names is not an output-only row: it follows the old rules and the user-wide switch.
* **D2 (input side):** as recommended (a): only if a MIDI MAP row names the port.
* **D3 (one switch per row):** as recommended; E3 switches the row's output.
* **D4 (ownership):** (a), first come first served, "held by another program" and retry; no gate.
* **D5 (flush when a script ends):** **changed:** only in the plug-in; the standalone is as before (the owner: nothing may change there).
* **D6:** no loop guard beyond the switch. A port that only scripts write to has no input open in Verdandi, so no loop by construction.
* Step "probe" (design section 9, step 1) is not built; the owner's check in the report covers two instances on one port.

## Several instances (or the standalone and the plug-in) on one port: NOT proven
`midi_winmm.c` treats `MMSYSERR_ALLOCATED` as busy [code]. Whether a loopMIDI port answers that to a second program is **not verified** [assumption]. What the owner would see: (a) the port is exclusive: the second instance (switching it on) shows "midi: 1 held" on the MIDI routes page and nothing plays from it; it retries every 3 s, and gets the port when the first lets go (switched off, removed). (b) the port is shared: both open, no message, what both send goes into one stream. The owner's check is in `HARDWARE-CHECKLIST.md`.

## Not covered
A companion that is killed or crashes (nothing runs, Windows closes the handles); a driver that is gone; what loopMIDI and Live do with note-offs from a closed port [assumption]; the Windows build of this code (compiled by CI only); real latency through loopMIDI.

## Nothing else changed
macOS, Linux, the standalone (Windows MIDI code runs the same: the new rules need `vmidi_monitor_set_outputs`, called only by the companion), the plug-in's audio, LIVE MAP, the protocol (version 14), the probe plug-ins.
