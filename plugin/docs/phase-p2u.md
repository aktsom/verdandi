# Phase P2u: plan for real MIDI output ports (documentation only)

No code was changed. The plan is `design-midi-ports.md`; the decisions are at its end.

What was read (all in `matron/src/platform/windows/midi/` unless named): `midi_winmm.c` (WinMM list, open, send, close), `midi_port.cc/.h` (port pair, `vmidi_port_send`), `midi_core.h` (`parse_name`, `group`, `looks_virtual`), `midi_monitor.cc/.h` (scan, allow list, `ALLPORTS`, per-port switch), `midi_win.cc` (companion start, `vmidi_win_host_allow`, `vmidi_win_host_ports`), `device_midi_win.inc` (`dev_midi_init`, `dev_midi_send`, Push gate), `device_list.cc` (per-port add), `weaver.cc` (`_midi_send`), `lua/core/midi.lua`, `lua/core/midimap_settings.lua` (`host_ports_sync`), `lua/core/menu/midimap.lua`, `docs/port/phase-m4.md`, `linux/tests/midi_port_test.cpp`.

What was not possible here: running anything against real WinMM ports, loopMIDI or Live. Every statement in the plan is tagged code, test or assumption. One web search on loopMIDI and several clients on one WinMM port found no clear statement (it is listed as an assumption with a probe as the first build step).

Findings of the spikes are recorded in `design-midi-devices.md` and the "Verdandi host as a MIDI output" plan there is marked dropped.
