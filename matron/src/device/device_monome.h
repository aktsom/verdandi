
#pragma once

#include <pthread.h>
#include <stdbool.h>
#include <stdint.h>

#include "device_common.h"
#include <monome.h>
#ifdef NORNS_LINUX_DESKTOP
#include "../platform/common/vgrid_features.h" // VGRID_SWITCH (M50)
#endif
#ifdef NORNS_LINUX_DESKTOP
#include "../platform/common/vgrid_features.h" // VGRID_SWITCH (M50)
#endif

#ifdef VGRID_SHARE
#include "../platform/macos/vgrid_proto.h" // M71: the shadow of a shared grid's LEDs
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    DEVICE_MONOME_TYPE_GRID,
    DEVICE_MONOME_TYPE_ARC,
} device_monome_type_t;

// monome device data structure.
struct dev_monome {
    struct dev_common dev;
    device_monome_type_t type;
    monome_t *m;
    uint8_t data[4][64]; // led data by quad
    bool dirty[4];       // quad-dirty flags
    int cols;
    int rows;
    int quads;
    int quad_xoff[4];
    int quad_yoff[4];
#ifdef VGRID_SHARE
    // M71 (docs/port/phase-m71.md): this grid is shared with another program (SHARE): its keys go to the OSC front, its LEDs come from the front, scripts do not have it
    volatile int shared;
    int share_slot;
    int saved_rotation;
    int shadow_intensity;
    vgrid_proto_t *shadow; // the LEDs the other program set (the mext protocol of the front, run through the same code as the virtual grid)
#endif
    pthread_mutex_t io; // one writer at a time to the LEDs of this device (a script's refresh and the quit's "all off")
};

// set a single grid led
extern void dev_monome_grid_set_led(struct dev_monome *md, uint8_t x, uint8_t y, int8_t val, bool rel);
// set a single arc led
extern void dev_monome_arc_set_led(struct dev_monome *md, uint8_t n, uint8_t x, int8_t val, bool rel);
// set all led
extern void dev_monome_all_led(struct dev_monome *md, int8_t val, bool rel);
// set all data for a quad
extern void dev_monome_set_quad(struct dev_monome *md, uint8_t quad, uint8_t *data);
// transmit data for all dirty quads
extern void dev_monome_refresh(struct dev_monome *md);
extern int dev_monome_grid_rows(struct dev_monome *md);
extern int dev_monome_grid_cols(struct dev_monome *md);
// desktop: norns is ending. from now on the LED calls of Lua (set, all, refresh, intensity) change nothing, so that a script or a mod that goes on drawing cannot light a grid again after the "all off" (docs/port/phase-m17.md)
extern void dev_monome_freeze(void);
#ifdef VGRID_SHARE
extern int dev_monome_share_begin(struct dev_monome *md, int slot); // 1 if the grid is shared now
extern void dev_monome_share_end(struct dev_monome *md);
extern void dev_monome_share_drop(struct dev_monome *md); // the grid is gone: the share is forgotten, nothing is written
extern void dev_monome_share_feed(void *md, const uint8_t *bytes, size_t n); // bytes of the mext protocol from the other program: the grid shows them
#endif
// every LED of this device off and really written out (on Windows the port's buffers are flushed); bypasses the freeze. 1 if it was sent
extern int dev_monome_leds_off(struct dev_monome *md);
// intensity
extern void dev_monome_intensity(struct dev_monome *md, uint8_t i);

#ifdef VGRID_SWITCH
// M43 (docs/port/phase-m43.md): the grid that becomes the active one shows what the script has drawn: the LEDs of src are copied to dst (the part both have in common; the rest of dst is dark) and
// written out. grids only. 1 when done
extern int dev_monome_copy_leds(struct dev_monome *src, struct dev_monome *dst);
#endif

// set grid rotation
extern void dev_monome_set_rotation(struct dev_monome *md, uint8_t val);

// grid tilt enable/disable
extern void dev_monome_tilt_enable(struct dev_monome *md, uint8_t val);
extern void dev_monome_tilt_disable(struct dev_monome *md, uint8_t val);

// device management
extern int dev_monome_init(void *self);
extern void dev_monome_deinit(void *self);

extern void *dev_monome_start(void *self);

#ifdef __cplusplus
}
#endif
