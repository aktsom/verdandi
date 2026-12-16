/*
 * comp_devices.h (plugin stage P2a): the grids and arcs of ONE plug-in instance (one norns-companion.exe), in one place.
 *
 * What a device is in norns: a path that libmonome can open, an entry in the device list (dev_list_add, DEV_TYPE_MONOME), and a name. The virtual grid and arc of the window are such devices (a named pipe, vgrid_device_win.c);
 * a real grid or arc is one too (a COM port, grid_win.cc). P2a puts the virtual ones through this layer; P2b puts the real ones through the SAME functions, plus the claim check below:
 *   cdev_add      a device is plugged in for this instance (virtual: the window opened; real: the instance claimed the device). The claim check may refuse it (a real device another instance holds).
 *   cdev_remove   it goes (window closed, device unplugged, claim given up).
 *   cdev_note_*   what passed between the device and norns (counts for the plug-in's window and the log: keys in, LED frames out).
 *   cdev_snapshot what the plug-in window shows: which devices this instance has and how much has happened on them.
 * Nothing here is shared between instances: each companion has its own table. What IS shared between instances (the registry of real devices and who holds them) is P2b's, and plugs in through cdev_set_claim_check.
 * Plain C, no windows.h: the unit test (plugin/tests/devices_test.c) runs on Linux.
 */
#ifndef VERDANDI_COMP_DEVICES_H
#define VERDANDI_COMP_DEVICES_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { CDEV_GRID = 0, CDEV_ARC = 1 } cdev_kind;
typedef enum { CDEV_VIRTUAL = 0, CDEV_REAL = 1 } cdev_source;

#define CDEV_MAX 8

typedef struct {
    uint32_t virt_grid_size; /* 0: the virtual grid is closed, else the number of keys: 64, 128 or 256 */
    uint32_t virt_arc_rings; /* 0: the virtual arc is closed, else the number of rings */
    uint32_t real_grids, real_arcs; /* P2b: real devices this instance holds */
    uint64_t grid_in, grid_leds;    /* keys that went from a grid (virtual or real) to norns; LED frames norns sent to a grid */
    uint64_t arc_in, arc_leds;      /* ring turns and pushes to norns; LED frames to an arc */
} cdev_stats;

/* a policy for real devices (P2b): return 0 to refuse the claim. serial is "" for a virtual device (those are never asked). Default: everything is allowed. */
typedef int (*cdev_claim_fn)(cdev_kind kind, const char *serial, void *user);
void cdev_set_claim_check(cdev_claim_fn fn, void *user);

/* a device joins this instance. cols x rows for a grid (0 x 0 when not known), rings for an arc. returns the slot (0..CDEV_MAX-1), or -1 when refused or the table is full. Adds one line to the log (stderr). */
int cdev_add(cdev_kind kind, cdev_source source, const char *path, const char *name, const char *serial, int cols_or_rings, int rows);
/* by the path that was given to cdev_add. returns 1 when it was there */
int cdev_remove(const char *path);

void cdev_note_in(cdev_kind kind, int n);   /* n events from the device into norns */
void cdev_note_leds(cdev_kind kind);        /* one LED frame from norns to the device */

void cdev_snapshot(cdev_stats *out);
/* text for the log and the window: one line per device ("virtual grid 'virtual grid' 16x8 (128 keys)"), "none" when there is none. returns the length */
int cdev_describe(char *buf, size_t n);
/* only for tests: forget everything */
void cdev_reset_for_test(void);

#ifdef __cplusplus
}
#endif
#endif
