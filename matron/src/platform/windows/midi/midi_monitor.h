// midi_monitor.h: which MIDI devices are there, now and again: one scan of the backend's ports (midi_core.h groups them into devices), the difference to the list, and the thread that does it when the system says
// something changed and every 2 seconds besides. the list itself (norns' device list) is behind the sink, so that the tests can look at what would be added and removed. docs/port/phase-m4.md.
#pragma once

#include <stddef.h>
#include "midi_port.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct vmidi_sink {
    void (*add)(const char *key, const char *name);
    void (*remove)(const char *key);
    int (*ports_listed)(const char *key); /* how many ports of the device are in the list now */
    void (*remove_port)(const char *key, int port_index); /* P2s: take ONE port of the device out of the list (the others stay). NULL: the whole device is taken out and added again */
} vmidi_sink;

typedef struct vmidi_found {
    char name[96];
    int nports;
    int in_idx[32];
    int out_idx[32];
    int extra; /* not a MIDI driver's device (the OSC input): no indices */
    int off;   /* P2r: every port of the device is switched off */
    int port_out_only[32]; /* MIDI PORTS step 1 (the plug-in's companion): this port is listed for its OUTPUT only; its on/off is the instance's own file (vmidi_monitor_set_outputs) */
    int port_off[32]; /* P2s: this port is switched off: registered in its slot, nothing of it is opened */
    char base[96]; /* P2r: the name without the wrapper and without a number */
} vmidi_found;

void vmidi_monitor_init(const vmidi_backend *be, const vmidi_sink *sink, const char *ignore_setting);
/* an input that is not a driver's (path key, name): listed like the others, as long as it is set */
void vmidi_monitor_set_extra(const char *key, const char *name);
/* P2k (the plug-in's companion only): opens nothing by itself. The ports that are opened are the ones named in this list ("\n" separated, the names norns shows: "Name" for a device with one port, "Name 2" for port 2 of
   one with several; the name of the whole device allows every port of it). A line "*" opens every port (the plug-in's ANY). NULL: every port is opened (the standalone). The ports of the system are listed with vmidi_monitor_all_ports even when they are not opened. */
void vmidi_monitor_set_allow(const char *names_or_null);
/* MIDI PORTS step 1 (the plug-in's companion only; with the allow list set): every OUTPUT port of the system is listed in norns' device list too, for its output only (the input stays closed unless a mapping names it), off until
   it is switched on. The ones that are on are kept in this file (midi_outputs_conf.h: "on=<port name>"), which belongs to the instance and its project. NULL or "": nothing is listed beyond the old rules (the standalone, the tests). */
/* the plug-in's companion: a function that writes one line to the plug-in's log (companion-test.log); NULL = none (the standalone). Used for the switches of the output rows and the list of output ports. */
void vmidi_monitor_set_log(void (*fn)(const char *line));
void vmidi_monitor_set_outputs(const char *path_or_null);
/* the ports of the system that have an input, "\n" separated, in the names norns shows (opened or not). returns how many */
int vmidi_monitor_all_ports(char *buf, size_t n);
/* P2r (Windows): the file that says which devices are off (midi_devices_conf.h). NULL = no file: nothing is off (the Linux tests, and the old behaviour). The file is read again by every scan when it changed
   (another program may have written it). */
void vmidi_monitor_set_devices_conf(const char *path_or_null);
/* P2s: switch ONE PORT (port_index, 0 based) of the device with this key on or off: writes the file (atomically), takes effect within one scan (that port leaves norns' list and comes back in the same slot, the other ports of the device are not touched). returns 1 done, 0 not a port of the last scan, -1 the file could not be written */
int vmidi_monitor_set_off(const char *key, int port_index, int off);
int vmidi_monitor_label_set_off(const char *label, int off); /* MIDI PORTS step 1: an output-only row by its label (no device needed): 1 done, 0 no such row, -1 not written */
int vmidi_monitor_name_set_off(const char *name, int off); /* P2v: the plug-in's own device "Verdandi host", by its exact name: 1 done, 0 no file, -1 not written */
/* 1 if every port of the device with this key is off now (of the last scan) */
int vmidi_monitor_key_off(const char *key);
/* 1 if a port label ("Name", "Name 2" for port 2) or a device name belongs to a device that is off: also for one that is not connected (by the saved name) */
int vmidi_monitor_port_off(const char *label);
int vmidi_monitor_port_named(const char *label); /* fix round 5: 1 when a MIDI MAP mapping names this port */
int vmidi_monitor_port_out_only(const char *label); /* fix round 4: 1 when the port is an output-only row of this instance (no input) */
/* scan at once (the page asked), not after the short wait that follows a device-change notice */
void vmidi_monitor_poke_now(void);
/* one scan; returns the number of devices added and removed. also tries again devices that are not (fully) in the list yet, every 3 seconds */
int vmidi_monitor_scan(void);
int vmidi_monitor_find(const char *key, vmidi_found *out);
int vmidi_monitor_present(const char *key);
void vmidi_monitor_poke(void);
int vmidi_monitor_start(void);
void vmidi_monitor_stop(void);

/* what the DEVICES page says (plain words): one line per device that has a problem, "name: text", separated by "\n". returns the number of lines */
void vmidi_note_set(const char *key, const char *name, const char *text);
void vmidi_note_clear(const char *key);
int vmidi_notes_text(char *buf, size_t n);
/* the numbers: devices of drivers, of those the ones that look like a virtual cable */
void vmidi_monitor_counts(int *devices, int *virtual_cables);
/* the names of the virtual cables, "\n" separated */
int vmidi_monitor_virtual_names(char *buf, size_t n);

#ifdef __cplusplus
}
#endif
