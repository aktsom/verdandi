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

## B: spike
See the end of this file once built.
