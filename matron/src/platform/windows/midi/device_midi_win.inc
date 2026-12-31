// -*- c++ -*-
// device_midi_win.inc: the MIDI devices of the Windows build for device_midi.cc (included in place of the ALSA functions, as the macOS build includes device_midi_coremidi.inc), so the byte parser above
// (running status, sysex chunks, events to Lua) stays the shared one. the system part is platform/windows/midi: midi_winmm.c (WinMM) behind midi_port.cc.
//
// device paths are "winmm:<name>" (all ports of one device; the port index picks one) and "osc:127.0.0.1:<port>" (the OSC input). input: the WinMM callback hands clock and song position to the clock at once and puts all
// bytes in a ring; dev_midi_start reads the ring on the device thread exactly like snd_rawmidi_read on Linux.

#include "platform/windows/midi/midi_monitor.h"
#include "platform/windows/midi/midi_port.h"
#include "platform/windows/midi/midi_win.h"
#include "platform/windows/midi/midi_winmm.h"
#include "platform/windows/midi/osc_in.h"

extern "C" void vmidi_win_port_opened(const char *key, const char *name, void *port);
extern "C" void vmidi_win_port_closed(void *port);

static void win_clock_msg(uint8_t m) { clock_midi_handle_message_at(m, clock_get_system_time()); }
static void win_clock_spp(uint16_t b) { clock_midi_handle_song_position(b); }
static void win_clock_msg_at(uint8_t m, double seconds) { clock_midi_handle_message_at(m, seconds); }
static const vmidi_hooks WIN_HOOKS = {win_clock_msg, win_clock_spp, win_clock_msg_at};

unsigned int dev_midi_port_count(const char *path) {
    vmidi_found f;
    if (path == NULL || !vmidi_monitor_find(path, &f)) {
        return 0;
    }
    return (unsigned int)f.nports;
}

int dev_midi_node_present(const char *path) {
    return path != NULL && vmidi_monitor_present(path);
}

#ifdef VERDANDI_COMPANION
#include "../audio/companion_host.h"
// P2o: the Push's own port is behind the gate of the active instance (plugin/src/push_active.h): only the instance the owner touched the Push for gets what it sends. Any port with "push" in its name (the Push's two ports);
// 80 ms is how long a message waits for the plug-in to say "this instance is the active one now" (a host block is 3 to 45 ms)
static int vcomp_push_gate_fn(void *) { return vcomp_push_pass(); }
static bool vcomp_name_is_push(const char *name) {
    for (const char *c = name; c && *c; c++) if (strncasecmp(c, "push", 4) == 0) return true;
    return false;
}
static void vcomp_midi_to_port(const uint8_t *bytes, int len, void *user) { vmidi_port_push_in((vmidi_port *)user, bytes, (size_t)len, vcomp_midi_event_delay_us()); }

// plugin stage P1, fix round 3: the host's tempo and transport arrive as real MIDI clock on this device (24 ppq, start, continue, stop, song position), as a hardware sequencer sends it, so that a norns with
// the clock source "midi" follows the DAW. The pump hands over the time each message belongs to on the plug-in's clock; norns' clock runs on another one, the difference of the two is measured at every call
// (both are read at the same moment, so the pump's own scheduling does not enter) and smoothed a little
static double vcomp_clock_offset(void) {
    static bool have;
    static double cur;
    double off = clock_get_system_time() - (double)vcomp_now_us() / 1e6;
    if (!have) {
        have = true;
        cur = off;
    } else {
        cur += (off - cur) * 0.05;
    }
    return cur;
}
static void vcomp_clock_to_port(int kind, unsigned spp, uint64_t time_us, void *user) {
    uint8_t b[3];
    size_t n = 1;
    switch (kind) {
    case 1: b[0] = 0xf8; break;                                   /* VCG_TICK */
    case 2: b[0] = 0xfa; break;                                   /* VCG_START */
    case 3: b[0] = 0xfb; break;                                   /* VCG_CONTINUE */
    case 4: b[0] = 0xfc; break;                                   /* VCG_STOP */
    case 5: b[0] = 0xf2; b[1] = (uint8_t)(spp & 0x7f); b[2] = (uint8_t)((spp >> 7) & 0x7f); n = 3; break; /* VCG_SPP */
    default: return;
    }
    vmidi_port_feed_timed((vmidi_port *)user, b, n, (double)time_us / 1e6 + vcomp_clock_offset(), (double)time_us);
}
#endif

int dev_midi_init(void *self, unsigned int port_index, bool multiport_device) {
    struct dev_midi *midi = (struct dev_midi *)self;
    struct dev_common *base = (struct dev_common *)self;
    vmidi_found f;

    midi->win_port = NULL;
    midi->win_osc = false;
    midi->win_push = false;
    midi->win_off = false;
    midi->port_index = port_index;
    midi->gone = 0;
    if (!vmidi_monitor_find(base->path, &f) || port_index >= (unsigned)f.nports) {
        return -1;
    }
    midi->clock_enabled = true;
    midi->clock_timed = true; // the clock gets its messages from the callback, with the time of arrival
    char shown[160];
    snprintf(shown, sizeof shown, multiport_device ? "%s %u" : "%s", f.name, port_index + 1);
    if (multiport_device) {
        char *with_port = strdup(shown);
        if (with_port == NULL) {
            return -1;
        }
        base->name = with_port;
    }
    if (!f.extra && port_index < 32 && f.port_off[port_index]) {
        // P2r/P2s: a port that is switched off is still registered in its slot (scripts keep their vport) but nothing of it is opened: no input, a send does nothing
        if (f.in_idx[port_index] < 0 && f.out_idx[port_index] < 0) {
            return -1;
        }
        vmidi_note_clear(base->path);
        midi->win_off = true;
        base->start = NULL;
        base->deinit = &dev_midi_deinit;
        fprintf(stderr, "midi: %s is off: in its slot, no port opened\n", shown);
        return 0;
    }
    char note[200] = "";
    vmidi_port *p;
#ifdef VERDANDI_COMPANION
    if (f.extra && strncmp(base->path, "host:", 5) == 0) {
        // plugin stage P1: the host's MIDI. the pump pushes the bytes of every event into this port (same path as the OSC input: clock bytes do not come, notes and controllers do)
        p = vmidi_port_new_push(&WIN_HOOKS, (const volatile uint8_t *)&midi->clock_enabled);
        if (p == NULL) return -1;
        vmidi_port_ref(p);
        vcomp_set_midi_callback(vcomp_midi_to_port, p);
        vcomp_set_clock_callback(vcomp_clock_to_port, p);
        fprintf(stderr, "midi: the host device '%s' is open: notes, controllers and the host's MIDI clock go to it\n", f.name);
        midi->win_osc = false;
    } else
#endif
    if (f.extra) {
        p = vmidi_port_new_push(&WIN_HOOKS, (const volatile uint8_t *)&midi->clock_enabled);
        if (p == NULL || vmidi_osc_start(p, vmidi_win_osc_port(), note, sizeof note) != 0) {
            vmidi_note_set(base->path, f.name, note[0] ? note : "the OSC input did not start");
            if (p != NULL) {
                vmidi_port_close(p);
                vmidi_port_unref(p);
            }
            return -1;
        }
        midi->win_osc = true;
    } else {
        p = vmidi_port_open(&vmidi_winmm_backend, f.in_idx[port_index], f.out_idx[port_index], &WIN_HOOKS, (const volatile uint8_t *)&midi->clock_enabled, note, sizeof note);
#ifdef VERDANDI_COMPANION
        if (vcomp_is_companion()) {   // MIDI PORTS step 1: every open of a port of the system and what WinMM answered, in companion-test.log
            char ll[480];
            snprintf(ll, sizeof ll, "open '%s' (WinMM input %d, output %d): %s%s%s", shown, f.in_idx[port_index], f.out_idx[port_index], p ? "OK" : "FAILED", p ? "" : ": ", p ? (note[0] ? note : "") : vmidi_port_last_open_error());
            vmidi_win_log(ll);
        }
#endif
        if (p == NULL) {
            char full[260];
            const char *le = vmidi_port_last_open_error();
            const char *cp = strstr(le, "(WinMM code");   // the number WinMM answered stays in the note (the page shows it in the row: "fail n"), also when the words are "held by another program"
            snprintf(full, sizeof full, "%s%s%s", note[0] ? note : "did not open", (cp && !strstr(note, "WinMM code")) ? " " : "", (cp && !strstr(note, "WinMM code")) ? cp : "");
            vmidi_note_set(base->path, shown, full);
            return -1;
        }
    }
    if (note[0]) {
        vmidi_note_set(base->path, shown, note); // opened with a part missing (an input held by another program): said on the DEVICES page
    } else {
        vmidi_note_clear(base->path);
    }
    midi->win_port = p;
    midi->win_push = false;
#ifdef VERDANDI_COMPANION
    if (vcomp_is_companion() && !f.extra) vmidi_port_set_flush(p, 1); // MIDI PORTS step 1: notes a script leaves on an output are let go when the port goes (switched off, removed, the instance ends) or the script stops
    if (vcomp_is_companion() && !f.extra && vmidi_port_has_input(p) && vcomp_name_is_push(f.name)) {
        vmidi_port_set_gate(p, vcomp_push_gate_fn, NULL, 80000.0);
        vcomp_push_readers(1);
        midi->win_push = true;
        fprintf(stderr, "midi: %s is a Push port: only the active instance reads it (the one the owner touched the Push for; nobody is active until the first touch)\n", shown);
    }
#endif
    vmidi_win_port_opened(base->path, f.name, p);
    if (!vmidi_port_has_output(p)) {
        fprintf(stderr, "midi: %s opened (only input)\n", shown);
    } else if (!vmidi_port_has_input(p)) {
        fprintf(stderr, "midi: %s opened (only output)\n", shown);
    } else {
        fprintf(stderr, "midi: %s opened (input and output)\n", shown);
    }
    base->start = vmidi_port_has_input(p) ? &dev_midi_start : NULL;
    base->deinit = &dev_midi_deinit;
    return 0;
}

int dev_midi_virtual_init(void *self) {
    (void)self;
    return -1; // the "virtual" device of the Linux build is a JACK port; here other programs' ports are ordinary devices (loopMIDI and others)
}

void dev_midi_deinit(void *self) {
    struct dev_midi *midi = (struct dev_midi *)self;
    if (midi->win_osc) {
        vmidi_osc_stop();
    }
#ifdef VERDANDI_COMPANION
    if (midi->win_port != NULL && strncmp(((struct dev_common *)self)->path, "host:", 5) == 0) {
        vcomp_clear_midi_callback(midi->win_port); // only if it is still this port's: a device that was opened again has set its own already
        vcomp_clear_clock_callback(midi->win_port);
        vcomp_host_midi_flush(); // P2v: a note that is on is let go when the device goes
        fprintf(stderr, "midi: the host device is closed\n");
    }
#endif
#ifdef VERDANDI_COMPANION
    if (midi->win_push) {
        midi->win_push = false;
        vcomp_push_readers(-1);
    }
#endif
    if (midi->win_port != NULL) {
        vmidi_win_port_closed(midi->win_port);
        vmidi_port_close((vmidi_port *)midi->win_port);
        vmidi_port_unref((vmidi_port *)midi->win_port);
        midi->win_port = NULL;
    }
}

void *dev_midi_start(void *self) {
    struct dev_midi *midi = (struct dev_midi *)self;
    struct dev_common *base = (struct dev_common *)self;
    midi_input_state_t state;
    long n;

    memset(&state, 0, sizeof state);
    if (midi->win_port == NULL) {
        fprintf(stderr, "starting a reader thread for a non-input MIDI device; shouldn't get here!\n");
        return NULL;
    }
    while ((n = vmidi_port_read((vmidi_port *)midi->win_port, state.buffer, DEV_MIDI_INPUT_BUFFER_SIZE)) > 0) {
        if (dev_midi_consume_buffer(&state, n, midi) != n) {
            fprintf(stderr, "midi inconsistency for device: %s\n", base->name);
        }
    }
    return NULL;
}

// P2r (Lua: _norns.midi_is_off): is this device switched off? -1 when it is not a device of the MIDI layer's list
int dev_midi_win_is_off(void *self) {
    struct dev_midi *midi = (struct dev_midi *)self;
    struct dev_common *base = (struct dev_common *)self;
#ifdef VERDANDI_COMPANION
    if (midi != NULL && base->path != NULL && strncmp(base->path, "host:", 5) == 0) {
        return vcomp_host_out_is_off() ? 1 : 0; // P2v: "Verdandi host": its output is switched (what a script sends); what the host sends in is not
    }
#endif
    if (midi == NULL || base->path == NULL || strncmp(base->path, "winmm:", 6) != 0) {
        return -1; // the OSC input is not switched
    }
    return midi->win_off ? 1 : 0;
}

// P2r/P2s (Lua: _norns.midi_set_off): switch THIS PORT (this row of the page) on or off (the file, then one scan: the port leaves and comes back in the same slot, no other port is touched). 1 done, 0 not a port, -1 not written
int dev_midi_win_set_off(void *self, int off) {
    struct dev_common *base = (struct dev_common *)self;
#ifdef VERDANDI_COMPANION
    if (base != NULL && base->path != NULL && strncmp(base->path, "host:", 5) == 0) {
        int r = vmidi_monitor_name_set_off("Verdandi host", off);
        if (r > 0) vcomp_host_out_gate(off); // at once (the notes that hang are let go first); the file is the same for every instance, the others see it at their next scan
        return r;
    }
#endif
    if (base == NULL || base->path == NULL || strncmp(base->path, "winmm:", 6) != 0) {
        return 0;
    }
#ifdef VERDANDI_COMPANION
    if (vcomp_is_companion()) {   // MIDI PORTS step 1: every switch the page asks for is in the log, before and whatever follows (a switch that is not seen in the log did not reach this function)
        char ll[300];
        snprintf(ll, sizeof ll, "the page asks: switch '%s' (key %s, port %u) %s", base->name ? base->name : "?", base->path, ((struct dev_midi *)self)->port_index + 1, off ? "OFF" : "ON");
        vmidi_win_log(ll);
    }
#endif
    return vmidi_monitor_set_off(base->path, (int)((struct dev_midi *)self)->port_index, off);
}

ssize_t dev_midi_send(void *self, uint8_t *data, size_t n) {
    struct dev_midi *midi = (struct dev_midi *)self;
#ifdef VERDANDI_COMPANION
    if (strncmp(((struct dev_common *)self)->path, "host:", 5) == 0) {
        return (ssize_t)vcomp_host_midi_out(data, n); // P2v: what a script sends to "Verdandi host" leaves the plug-in as MIDI events (the pump queues it for the plug-in)
    }
#endif
    if (midi->win_port == NULL) {
        return -1;
    }
    return (ssize_t)vmidi_port_send((vmidi_port *)midi->win_port, data, n);
}
