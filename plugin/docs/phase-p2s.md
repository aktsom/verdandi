# Phase P2s: one MIDI switch per row, redraw, MIDI-out spike

## A1: each row switches only itself
Before (P2r) the switch was per physical device: three Midronome ports or two Push ports changed together. Now the unit is the port.
- Identity: the exact port name Windows gives. Identical names share a switch (D-P2S-1).
- File: `ports=1`, `off=<port name>`, legacy `off_device=`, `off*=`. A P2r file keeps working (D-P2S-2).
- Monitor: `vmidi_found.port_off[]`; `vmidi_monitor_set_off(key, port_index, off)`; a changed port is taken out and put back through `remove_port`; the other ports of the device stay open.
- Lua: unchanged logic; the row's own device object is switched.
- Tests: `midi_devices_conf_test` (Push two ports, three Midronome ports, P2r file migration, identical names), `midi_onoff_test` (opens/closes per port, restart in a child process, ANY, new device), `midi_onoff_page_test`.

## A2: redraw
The DEVICES list word follows the shared file, so the half-second poll sees an external switch before the slot's device is replaced. MIDI MAP DEVICE has a one-second timer comparing the labels.

## B: the MIDI-out spike (an experiment, not the feature)
- Build flag `COMPANION_MIDI_SPIKE` (CMake option, OFF). The normal build does not contain any of it: no event output bus, no code. The spike build declares `addEventOutput("MIDI out", 16)` next to the event input; the plug-in stays an instrument.
- Inert unless the Windows user environment variable `VERDANDI_MIDI_SPIKE=1` is set (read when the plug-in is created). Without it the spike build only differs from the normal one by the declared bus.
- With it, `process()` sends, sample-accurate at the start of each second: note 60 on channel 1 or note 64 on channel 2 (alternating), the note off 200 ms later, controller 1 on channel 1 (new value every second), a pitch bend on channel 2 (new value every second). Every event is logged (`SPIKE sent ...`, with the plug-in's own sample clock), and the bus declaration is logged when the plug-in is created.
- Test: `companion_test_host <module> ... spike 0` checks the bus (1 bus, 16 channels), the events and their timing over 5 s, the log lines, and that nothing is sent without the variable. It runs on Linux and in the Windows CI job (own build folder `build-spike`).
- Zip: `Verdandi-Companion-Spike-<commit>.zip` = the normal zip of the same commit with the two plug-in folders replaced (`plugin/ci/package-spike.sh`), published under its own name with `.sha256` and `BUILD-SPIKE.txt` (`plugin/ci/publish-spike.sh`). No `-latest` copy; the normal `-latest` copies and the standalone zip are not touched by it.
- How a real B2 would differ: (1) MIDI would come from the companion (norns scripts sending to the "Verdandi host" port) over a new MIDI ring companion to plug-in in `companion_ipc.h` (protocol version bump, a ring the audio thread drains without waiting), instead of being made in the process block; (2) today `vmidi_port_send` returns -1 for a port with no backend, so a script sending to "Verdandi host" gets nothing: B2 needs a backend for that port that writes to the ring; (3) the channel and the 3-byte messages arrive from the script as they are (the spike makes VST3 events itself, and has to translate: note on/off to note events, CC and pitch bend to `kLegacyMIDICCOutEvent`); (4) hanging notes: B2 must send note-offs for every note still on when the script stops, the instance is removed, Live stops, or the companion dies (the spike has only its own 200 ms notes); (5) one instance per track: the ring and the ports are per instance.
