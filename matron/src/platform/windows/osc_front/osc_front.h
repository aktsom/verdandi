/*
 * osc_front.h: Verdandi plays serialosc, for other programs (docs/port/phase-m57.md). two independent switches, SHARE GRID and SHARE ARC (SYSTEM > PORTS), hand the virtual grid and the virtual arc to
 * programs that speak the monome OSC protocol (Max for Live devices, anything serialosc-aware), on this computer only: 127.0.0.1.
 *   port 12002   discovery, as serialosc: /serialosc/list, /serialosc/notify, and the notifications /serialosc/add and /serialosc/remove. open while a switch is on
 *   own port     one UDP port per shared device (the OS picks it), with the device protocol: /sys/port, /sys/host, /sys/prefix, /sys/rotation, /sys/info (answered with /sys/id, /sys/size, /sys/host, /sys/port,
 *                /sys/prefix, /sys/rotation), the grid and ring messages in, /<prefix>/grid/key, /enc/delta and /enc/key out
 * the front knows nothing of the window or of norns: the host (sdl_bridge.cc, osc_front_win.cc) gives it what it needs (osc_front_host_t) and tells it when a device exists (osc_front_attach / detach). LED messages
 * become the bytes of the mext protocol the virtual devices already understand (vgrid_proto.c), so a message does exactly what it does for a script on norns. portable C++ with liblo, so that it is tested on Linux
 * (linux/tests/osc_front_test.cc).
 */

#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define OSC_FRONT_PORT 12002
enum { OSC_FRONT_GRID = 0, OSC_FRONT_ARC = 1, OSC_FRONT_KINDS = 2 };
// M71 (docs/port/phase-m71.md): more devices than the two virtual ones: every real grid that is shared is a device of its own (own id, own name, own UDP port). a slot is a number from 0 to OSC_FRONT_MAX - 1:
// 0 and 1 are the virtual grid and arc, the others are given by osc_front_slot_for(key) to a real device (the grid's serial). every function that takes a kind takes any slot
enum { OSC_FRONT_MAX = 10 };
// what a device event is (osc_front_device_event)
enum { OSC_FRONT_EV_KEY = 0, OSC_FRONT_EV_ENC = 1, OSC_FRONT_EV_ENC_KEY = 2 };

typedef struct {
    // mext bytes for the device (what a script's grid:led would have written to it): the host feeds them to the device's state. called with the front's lock held
    void (*feed)(void *device, const uint8_t *bytes, size_t n);
    // who holds this UDP port on 127.0.0.1: the program's name into name, 1 if known. NULL: "another program"
    int (*owner)(int port, char *name, size_t cap);
    // a switch changed: the host brings the window and the norns device in line (on its own thread)
    void (*changed)(void);
} osc_front_host_t;

extern void osc_front_init(const osc_front_host_t *host);
// every socket closed, the thread stopped
extern void osc_front_shutdown(void);

// a switch. 1: on, 0: off, -1: blocked (the port is held by another program: the switch stays off, the name is in osc_front_state)
extern int osc_front_set_share(int kind, int on);
// "off", "on" or "blocked: <program>" into buf (the port is tried again while the switch is off and no switch is on)
extern const char *osc_front_state(int kind, char *buf, size_t cap);
extern int osc_front_wanted(int kind);  // the switch is on
extern int osc_front_attached(int kind); // a device is announced

// M71: the slot of a real device, by its key (the serial of the grid): the same key gets the same slot for the whole run. -1 when no slot is left. the slot starts off (set it with osc_front_set_share)
extern int osc_front_slot_for(const char *key);
// the key of a slot ("" for the two virtual ones and for a free slot), and whether any real slot exists: for Lua's list of the grids that are shared
extern const char *osc_front_slot_key(int slot);
// attach a real device: id (the serial, "m1000123": what a program sees as the device's id), type (the name, "monome 128"), feed (the bytes of the mext protocol that the other program sent: the host writes them to the
// device). NULL feed: the host's feed. returns the port the device listens on, 0 if it could not be attached (the switch is off, or the discovery port is gone)
extern int osc_front_attach_real(int slot, int cols, int rows, void *device, const char *id, const char *type, void (*feed)(void *device, const uint8_t *bytes, size_t n));

// the device exists (cols x rows for a grid, 0 x 0 for an arc; device is what the host's feed gets back): announced to the programs that asked
extern int osc_front_attach(int kind, int cols, int rows, void *device);
// the device is gone (or the share ends): /serialosc/remove, its port closed. when no switch is on and no device is left the discovery port is closed
extern void osc_front_detach(int kind);

// a key or an encoder of the device (ctx is the kind, as an intptr_t)
extern void osc_front_device_event(void *ctx, int ev, int a, int b);

// tests: the type and the id of the device of this kind as announced, and the port it listens on (0: none)
extern int osc_front_device_port(int kind);
extern const char *osc_front_device_id(int kind);

#ifdef __cplusplus
}
#endif
