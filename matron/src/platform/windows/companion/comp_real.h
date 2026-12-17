/*
 * comp_real.h (plugin stage P2b): the real monome grids and arcs of ONE plug-in instance (one norns-companion.exe).
 * See plugin/docs/phase-p2b.md. Plain C++, no windows.h: plugin/tests/comp_real_test.cc runs it on Linux with fake serial devices (a fake port list, a fake probe, a fake device list, a fake claim registry shared by
 * several managers = several instances).
 *
 * The rule: this instance opens exactly the real devices that one of its grid or arc slots names (the last word of the slot's name is the device's serial: "monome 128 m1000123"). A device is
 *   1. CLAIMED first (the registry is the system-wide record of which instance holds which device; Windows: a named object, comp_claim_win.c),
 *   2. then probed and added to norns' device list exactly as the standalone does (grid_win.cc: probe = a short exclusive open and the monome query; the device list opens it through libmonome),
 *   3. and removed and released when no slot names it any more, when it is unplugged (the claim is kept: it comes back on whatever port), or when the instance ends.
 * Nothing is opened for a device that no slot names. The port list (SetupAPI) opens nothing.
 */
#ifndef VERDANDI_COMP_REAL_H
#define VERDANDI_COMP_REAL_H

#include <stddef.h>

#include "../grid/grid_monitor.h"

#ifdef __cplusplus
extern "C" {
#endif

/* who holds which device, system-wide. key = the device's serial (or "m0@COM6" for a grid without one) */
typedef struct creal_registry {
    /* 0 = claimed now (or already mine), 1 = another instance holds it (holder: who, in words), 2 = trouble (holder: why) */
    int (*claim)(void *user, const char *key, char *holder, size_t holder_n);
    /* 1 = somebody else holds it (holder: who), 0 = free or mine */
    int (*peek)(void *user, const char *key, char *holder, size_t holder_n);
    void (*release)(void *user, const char *key);
    void *user;
    /* P2c: the LEDs of the device at this port go off (a slot was cleared: the grid keeps no picture). May be NULL. Not called when a device is unplugged */
    void (*leds_off)(const char *port);
} creal_registry;

typedef struct creal_manager creal_manager;

/* me: how this instance calls itself in messages ("instance 2"). rules: audio.conf's monome_serial / monome_ignore (may be NULL) */
creal_manager *creal_new(const vgrid_backend *be, const vgrid_sink *sink, const creal_registry *reg, const char *me, const char *monome_serial, const char *monome_ignore);
void creal_free(creal_manager *m);

/* the slots of this instance: kind "grid" or "arc", names = the four slot names separated by '\n' ("none" and virtual names are skipped). Cheap: it only stores them and wakes the thread */
void creal_set_wanted(creal_manager *m, const char *kind, const char *names);

/* one pass, `now` in seconds (any steady clock). returns the number of devices added and removed. The thread calls it; tests call it directly */
int creal_scan(creal_manager *m, double now);

/* text for Lua and the window (written into buf, returns the length):
 *   candidates: one line "label<TAB>token<TAB>port<TAB>friendly" per device that is plugged in and free (not held by an instance, not mine)
 *   note_for:   the note of the device a slot name refers to ("in use by instance 2", "not plugged in (kept for this instance)", ...), "" when it works or is not known
 *   status:     the window's lines: "Real grid: ...", "Real arc: ...", then one line per wanted device that does not work */
int creal_candidates(creal_manager *m, char *buf, size_t n);
int creal_note_for(creal_manager *m, const char *slot_name, char *buf, size_t n);
int creal_status(creal_manager *m, char *buf, size_t n);

/* the instance ends or the claims are given up: every device is removed from the list and released */
void creal_release_all(creal_manager *m);

/* a thread that scans every 2 s and when poked. start once; stop releases everything */
int creal_start(creal_manager *m);
void creal_poke(creal_manager *m);
void creal_stop(creal_manager *m);

/* what the thread calls after a change of what the window shows (the companion publishes the status text); may be NULL */
typedef void (*creal_changed_fn)(const char *status, void *user);
void creal_set_changed(creal_manager *m, creal_changed_fn fn, void *user);

#ifdef __cplusplus
}
#endif
#endif
