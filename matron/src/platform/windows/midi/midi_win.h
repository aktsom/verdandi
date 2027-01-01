// midi_win.h: what the rest of norns.exe asks of the Windows MIDI layer (glue in midi_win.cc)
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/* the monitor of the MIDI devices (called by dev_monitor_init / _scan / _deinit in stubs_win.cc) */
void vmidi_win_monitor_init(void);
void vmidi_win_monitor_start(void);
void vmidi_win_monitor_deinit(void);
/* the monitor of the grids (platform/windows/grid/grid_win.cc), started and stopped with the MIDI one; the device-change notice reaches both */
void vgrid_win_monitor_init(void);
void vgrid_win_install_serial_hook(void); /* plugin stage P2a: the companion's virtual grid and arc need it, the monitor stays off */
void vgrid_win_monitor_start(void);
void vgrid_win_monitor_deinit(void);
void vgrid_win_poke(void);
int vgrid_win_status(char *buf, size_t n);
void vgrid_win_leds_off(void);
/* serialosc (a process or a service) holds grid ports: its state for the grid page (key=value lines), stopping it (returns what is still running) */
int vgrid_win_serialosc_status(char *buf, size_t n);
int vgrid_win_serialosc_stop(void);
/* P2r: does this port label ("Name", "Name 2") or device name belong to a MIDI device that is switched off (also one that is not connected)? 1 yes. Used by the MIDI MAP DEVICE row for "(off)" */
int vmidi_win_port_off(const char *label);
int vmidi_win_port_out_only(const char *label);
int vmidi_win_port_named(const char *label);
/* MIDI PORTS step 1 (the plug-in only): lets go of the notes and pedals that are on at the output ports (a script stopped). returns the number of messages written */
unsigned vmidi_win_flush_outputs(void);
/* MIDI PORTS step 1 (the plug-in only): one line to companion-test.log (and norns.log) */
void vmidi_win_log(const char *line);
/* MIDI PANIC (the plug-in only): asks for it (the PANIC row of the DEVICES page); the worker thread silences every enabled MIDI output */
void vmidi_win_panic(void);
/* MIDI PORTS step 1 (the plug-in only): switch an output row by its label ("loopMIDI", "Name 2"); 1 done, 0 no such row, -1 not written. For a row that has no device because its port did not open */
int vmidi_win_set_off_label(const char *label, int off);
/* the UDP port of the OSC input (audio.conf osc_in_port=, default 9201, 0 = off) */
int vmidi_win_osc_port(void);
/* the MIDI layer in one table for the DEVICES page: devices, virtual cables, notes ("name: text\n..."), the OSC port, the clock statistics, the last route test. one text, "key=value" lines */
int vmidi_win_status(char *buf, size_t n);
/* route test (docs/port/phase-m4.md, "Measuring the routes"): kind "midi" with the device name of a device that has an input and an output joined by a cable (a loopMIDI port, a Windows MIDI Services loopback
 * endpoint), or "osc" (the OSC input of this program through the loopback of the machine). runs in the background; the result is in vmidi_win_status ("route_*") */
int vmidi_win_route_test(const char *kind, const char *device, char *msg, size_t n);
#ifdef __cplusplus
}
#endif
