#include <assert.h>
#include <monome.h>
#include <pthread.h>
#include <search.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../args.h"
#include "../events.h"

#include "device.h"
#include "device_monome.h"
#ifdef VGRID_SHARE
#include "../platform/windows/osc_front/osc_front.h" // M71: a shared grid's keys go to the front
#endif
#ifdef NORNS_WINDOWS
extern "C" int monome_platform_flush(monome_t *monome); // windows/libmonome/flush.patch
#endif

// set when norns is ending (desktop): Lua can no longer light anything
static volatile int g_frozen = 0;
extern "C" void dev_monome_freeze(void) {
#ifdef NORNS_WINDOWS
    // CI only: the program as it was before this phase (nothing is frozen), to show in the CI what the freeze prevents
    const char *hooks = getenv("VERDANDI_TEST_HOOKS"), *old = getenv("VERDANDI_TEST_NO_FREEZE");
    if (hooks != NULL && old != NULL && strcmp(hooks, "1") == 0 && strcmp(old, "1") == 0) {
        return;
    }
#endif
    g_frozen = 1;
}
#ifdef NORNS_WINDOWS
#include "platform/windows/grid/grid_reader.h"
#endif

#define clamp_upper(value, max) ((value) < (max) ? (value) : (max))
#define clamp_lower(value, min) ((value) > (min) ? (value) : (min))
#define clamp_range(value, min, max) clamp_lower(min, clamp_upper(value, max))

// quad offset defaults
static const int quad_xoff[] = {0, 8, 0, 8};
static const int quad_yoff[] = {0, 0, 8, 8};

//------------------------
//-- static functions
static void dev_monome_handle_press(const monome_event_t *e, void *p);
static void dev_monome_handle_lift(const monome_event_t *e, void *p);
static void dev_monome_handle_encoder_delta(const monome_event_t *e, void *p);
static void dev_monome_handle_encoder_press(const monome_event_t *e, void *p);
static void dev_monome_handle_encoder_lift(const monome_event_t *e, void *p);
static void dev_monome_handle_tilt(const monome_event_t *e, void *p);

//-------------------------
//--- monome device class

// allocate and initialize a new device
int dev_monome_init(void *self) {
    struct dev_monome *md = (struct dev_monome *)self;
    struct dev_common *base = (struct dev_common *)self;
    const char *name;
    const char *serial;
    monome_t *m;

    m = monome_open(md->dev.path);

    if (!m) {
        fprintf(stderr, "error: couldn't open monome device at %s\n", md->dev.path);
        return -1;
    }

    md->m = m;

    memset(md->data, 0, sizeof(md->data));
    memset(md->dirty, 0, sizeof(md->dirty));
    pthread_mutex_init(&md->io, NULL);

    md->rows = monome_get_rows(md->m);
    md->cols = monome_get_cols(md->m);

    if (md->rows == 0 && md->cols == 0) {
        fprintf(stderr, "monome device reporing zero rows/cols; assuming arc\n");
        md->type = DEVICE_MONOME_TYPE_ARC;
        md->quads = 4;

    } else {
        md->type = DEVICE_MONOME_TYPE_GRID;
        md->quads = (md->rows * md->cols) / 64;
        fprintf(stderr, "monome device appears to be a grid; rows=%d; cols=%d; quads=%d\n", md->rows, md->cols,
                md->quads);
    }

    memcpy(md->quad_xoff, quad_xoff, sizeof(quad_xoff));
    memcpy(md->quad_yoff, quad_yoff, sizeof(quad_yoff));

    monome_register_handler(m, MONOME_BUTTON_DOWN, dev_monome_handle_press, md);
    monome_register_handler(m, MONOME_BUTTON_UP, dev_monome_handle_lift, md);
    monome_register_handler(m, MONOME_ENCODER_DELTA, dev_monome_handle_encoder_delta, md);
    monome_register_handler(m, MONOME_ENCODER_KEY_DOWN, dev_monome_handle_encoder_press, md);
    monome_register_handler(m, MONOME_ENCODER_KEY_UP, dev_monome_handle_encoder_lift, md);
    monome_register_handler(m, MONOME_TILT, dev_monome_handle_tilt, md);

    // drop the name set by udev and use libmonome-provided name
    free(base->name);
    name = monome_get_friendly_name(m);
    base->name = strdup(name != NULL ? name : "monome");

    serial = monome_get_serial(m);
    base->serial = strdup(serial != NULL ? serial : "");

    base->start = &dev_monome_start;
    base->deinit = &dev_monome_deinit;

    return 0;
}

// calculate quadrant number given x/y
static inline uint8_t dev_monome_quad_idx(struct dev_monome *md, uint8_t x, uint8_t y) {
    // are we a 16x8 grid AND rotated 90 or 270 degrees?
    if (md->quads == 2 && md->quad_yoff[1] == 8)
        return ((x > 7) << 1) | (y > 7);
    return ((y > 7) << 1) | (x > 7);
}
// calcalate offset into quad data given x/y
static inline uint8_t dev_monome_quad_offset(uint8_t x, uint8_t y) {
    return ((y & 7) * 8) + (x & 7);
}

// set grid rotation
void dev_monome_set_rotation(struct dev_monome *md, uint8_t rotation) {
    // for 16x8 grid, only update relevant quads which must change with rotation
    if (md->quads == 2) {
        if (rotation == 0 || rotation == 2) {
            md->quad_xoff[1] = 8;
            md->quad_yoff[1] = 0;
        } else {
            md->quad_xoff[1] = 0;
            md->quad_yoff[1] = 8;
        }
    }
    monome_set_rotation(md->m, (monome_rotate_t)rotation);
}

static void refresh_raw(struct dev_monome *md);
#ifdef VGRID_SWITCH
// M43: the LEDs of one grid shown on another (a switch between the real grid and the virtual one). the data is by quad in the script's coordinates; the copy goes key by key for the part the two have in common
int dev_monome_copy_leds(struct dev_monome *src, struct dev_monome *dst) {
    if (src == NULL || dst == NULL || src == dst || src->m == NULL || dst->m == NULL || src->type != DEVICE_MONOME_TYPE_GRID || dst->type != DEVICE_MONOME_TYPE_GRID) {
        return 0;
    }
    uint8_t snap[16][16];
    memset(snap, 0, sizeof snap);
    pthread_mutex_lock(&src->io);
    for (int y = 0; y < src->rows && y < 16; y++) {
        for (int x = 0; x < src->cols && x < 16; x++) {
            snap[y][x] = src->data[dev_monome_quad_idx(src, (uint8_t)x, (uint8_t)y)][dev_monome_quad_offset((uint8_t)x, (uint8_t)y)];
        }
    }
    pthread_mutex_unlock(&src->io);
    pthread_mutex_lock(&dst->io);
    for (uint8_t q = 0; q < dst->quads && q < 4; q++) {
        memset(dst->data[q], 0, 64);
        dst->dirty[q] = true;
    }
    for (int y = 0; y < dst->rows && y < 16; y++) {
        for (int x = 0; x < dst->cols && x < 16; x++) {
            dst->data[dev_monome_quad_idx(dst, (uint8_t)x, (uint8_t)y)][dev_monome_quad_offset((uint8_t)x, (uint8_t)y)] = snap[y][x];
        }
    }
    if (!g_frozen) {
        refresh_raw(dst);
    }
    pthread_mutex_unlock(&dst->io);
    return 1;
}
#endif

// enable/disable grid tilt
void dev_monome_tilt_enable(struct dev_monome *md, uint8_t sensor) {
    monome_tilt_enable(md->m, sensor);
}
void dev_monome_tilt_disable(struct dev_monome *md, uint8_t sensor) {
    monome_tilt_disable(md->m, sensor);
}

// set a given LED value
void dev_monome_grid_set_led(struct dev_monome *md, uint8_t x, uint8_t y, int8_t val, bool rel) {
    if (g_frozen) {
        return;
    }
    uint8_t q = dev_monome_quad_idx(md, x, y);
    if (rel) {
        md->data[q][dev_monome_quad_offset(x, y)] =
            clamp_range(md->data[q][dev_monome_quad_offset(x, y)] + val, 0, 15);
    } else
        md->data[q][dev_monome_quad_offset(x, y)] = val;
    md->dirty[q] = true;
}

// set a given LED value
void dev_monome_arc_set_led(struct dev_monome *md, uint8_t n, uint8_t x, int8_t val, bool rel) {
    if (g_frozen) {
        return;
    }
    if (rel)
        md->data[n & 3][x & 63] = clamp_range(md->data[n & 3][x & 63] + val, 0, 15);
    else
        md->data[n & 3][x & 63] = val;
    md->dirty[n & 3] = true;
}

// set all LEDs to value
static void all_led_raw(struct dev_monome *md, int8_t val, bool rel);
void dev_monome_all_led(struct dev_monome *md, int8_t val, bool rel) {
    if (g_frozen) {
        return;
    }
    all_led_raw(md, val, rel);
}

static void all_led_raw(struct dev_monome *md, int8_t val, bool rel) {
    if (rel) {
        for (uint8_t q = 0; q < md->quads; q++) {
            for (uint8_t i = 0; i < 64; i++) {
                md->data[q][i] = clamp_range(md->data[q][i] + val, 0, 15);
            }
            md->dirty[q] = true;
        }
    } else {
        for (uint8_t q = 0; q < md->quads; q++) {
            for (uint8_t i = 0; i < 64; i++) {
                md->data[q][i] = val;
            }
            md->dirty[q] = true;
        }
    }
}

// transmit all dirty quads (the caller holds md->io)
static void refresh_raw(struct dev_monome *md) {
    if (md->m == NULL) {
        return;
    }

    for (int quad = 0; quad < md->quads; quad++) {
        if (md->dirty[quad]) {
            if (md->type == DEVICE_MONOME_TYPE_ARC) {
                monome_led_ring_map(md->m, quad, md->data[quad]);
            } else {
                monome_led_level_map(md->m, md->quad_xoff[quad], md->quad_yoff[quad], md->data[quad]);
            }
            md->dirty[quad] = false;
        }
    }
}

void dev_monome_refresh(struct dev_monome *md) {
    if (md->m == NULL) {
        return;
    }
#ifdef VGRID_SHARE
    if (md->shared) {
        return; // M71: the LEDs belong to the other program
    }
#endif
    pthread_mutex_lock(&md->io);
    if (!g_frozen) {
        refresh_raw(md);
    }
    pthread_mutex_unlock(&md->io);
}

int dev_monome_leds_off(struct dev_monome *md) {
    if (md->m == NULL) {
        return 0;
    }
    pthread_mutex_lock(&md->io);
    all_led_raw(md, 0, false);
    refresh_raw(md);
    if (md->type == DEVICE_MONOME_TYPE_GRID) {
        monome_led_all(md->m, 0); // a grid without levels takes this one
    }
#ifdef NORNS_WINDOWS
    monome_platform_flush(md->m); // really out of the computer before the port is closed or the process ends
#endif
    pthread_mutex_unlock(&md->io);
    return 1;
}

// intensity
void dev_monome_intensity(struct dev_monome *md, uint8_t i) {
    if (g_frozen) {
        return;
    }
    if (i > 15)
        i = 15;
    if (md->type == DEVICE_MONOME_TYPE_ARC)
        monome_led_ring_intensity(md->m, i);
    else
        monome_led_intensity(md->m, i);
}

//--------------------
//--- static functions

static inline void grid_key_event(const monome_event_t *e, void *p, int state) {
    struct dev_monome *md = (struct dev_monome *)p;
#ifdef VGRID_SHARE
    if (md->shared) {
        // M71: the key belongs to the other program (as serialosc would send it: raw x, y)
        osc_front_device_event((void *)(intptr_t)md->share_slot, OSC_FRONT_EV_KEY, (e->grid.x & 0xff) | ((e->grid.y & 0xff) << 8), state);
        return;
    }
#endif
    union event_data *ev = event_data_new(EVENT_GRID_KEY);
    ev->grid_key.id = md->dev.id;
    ev->grid_key.x = e->grid.x;
    ev->grid_key.y = e->grid.y;
    ev->grid_key.state = state;
    event_post(ev);
}

void dev_monome_handle_press(const monome_event_t *e, void *p) {
    grid_key_event(e, p, 1);
}

void dev_monome_handle_lift(const monome_event_t *e, void *p) {
    grid_key_event(e, p, 0);
}

void dev_monome_handle_tilt(const monome_event_t *e, void *p) {
    struct dev_monome *md = (struct dev_monome *)p;
    union event_data *ev = event_data_new(EVENT_GRID_TILT);
    ev->grid_tilt.id = md->dev.id;
    ev->grid_tilt.sensor = e->tilt.sensor;
    ev->grid_tilt.x = e->tilt.x;
    ev->grid_tilt.y = e->tilt.y;
    ev->grid_tilt.z = e->tilt.z;
    event_post(ev);
}

void dev_monome_handle_encoder_delta(const monome_event_t *e, void *p) {
    struct dev_monome *md = (struct dev_monome *)p;
    union event_data *ev = event_data_new(EVENT_ARC_ENCODER_DELTA);
    ev->arc_encoder_delta.id = md->dev.id;
    ev->arc_encoder_delta.number = e->encoder.number;
    ev->arc_encoder_delta.delta = e->encoder.delta;
    event_post(ev);
}

void dev_monome_handle_encoder_press(const monome_event_t *e, void *p) {
    struct dev_monome *md = (struct dev_monome *)p;
    union event_data *ev = event_data_new(EVENT_ARC_ENCODER_KEY);
    ev->arc_encoder_key.id = md->dev.id;
    ev->arc_encoder_key.number = e->encoder.number;
    ev->arc_encoder_key.state = 1;
    event_post(ev);
}

void dev_monome_handle_encoder_lift(const monome_event_t *e, void *p) {
    struct dev_monome *md = (struct dev_monome *)p;
    union event_data *ev = event_data_new(EVENT_ARC_ENCODER_KEY);
    ev->arc_encoder_key.id = md->dev.id;
    ev->arc_encoder_key.number = e->encoder.number;
    ev->arc_encoder_key.state = 0;
    event_post(ev);
}

int dev_monome_grid_rows(struct dev_monome *md) {
    return monome_get_rows(md->m);
}

int dev_monome_grid_cols(struct dev_monome *md) {
    return monome_get_cols(md->m);
}

void *dev_monome_start(void *md) {
#ifdef NORNS_WINDOWS
    // Windows: libmonome has no event loop here (monome_event_loop prints "unimplemented"): the keys are read in slices that look at the cancel flag (platform/windows/grid/grid_reader.h)
    static volatile int never = 0;
    int r = vgrid_read_loop(((struct dev_monome *)md)->m, &never);
    if (r < 0) {
        fprintf(stderr, "monome: %s stopped answering; it leaves the list when its port is gone\n", ((struct dev_monome *)md)->dev.name != NULL ? ((struct dev_monome *)md)->dev.name : "a grid");
    }
    return NULL;
#else
    monome_event_loop(((struct dev_monome *)md)->m);
    return NULL;
#endif
}

#ifdef VGRID_SHARE
// ---- M71: a real grid shared with another program (docs/port/phase-m71.md)
// the 16x16 levels of the shadow to the grid (every 8x8 block of its size), the intensity when it changed. the caller holds md->io
static void share_push(struct dev_monome *md, int force_intensity) {
    vgrid_proto_t *p = md->shadow;
    if (p == NULL || md->m == NULL || md->type != DEVICE_MONOME_TYPE_GRID) {
        return;
    }
    if (force_intensity || p->intensity != md->shadow_intensity) {
        monome_led_intensity(md->m, p->intensity);
        md->shadow_intensity = p->intensity;
    }
    for (int by = 0; by < md->rows && by < VGRID_MAX; by += 8) {
        for (int bx = 0; bx < md->cols && bx < VGRID_MAX; bx += 8) {
            uint8_t block[64];
            for (int y = 0; y < 8; y++) {
                for (int x = 0; x < 8; x++) {
                    block[y * 8 + x] = p->level[by + y][bx + x];
                }
            }
            monome_led_level_map(md->m, bx, by, block);
        }
    }
#ifdef NORNS_WINDOWS
    monome_platform_flush(md->m); // M72: out of the computer now, not at the next write
#endif
}

int dev_monome_share_begin(struct dev_monome *md, int slot) {
    if (md == NULL || md->m == NULL || md->type != DEVICE_MONOME_TYPE_GRID || md->shared) {
        return 0;
    }
    vgrid_proto_t *p = (vgrid_proto_t *)calloc(1, sizeof *p);
    if (p == NULL) {
        return 0;
    }
    pthread_mutex_lock(&md->io);
    vgrid_proto_init(p, md->dev.serial != NULL ? md->dev.serial : "", md->cols, md->rows);
    md->shadow = p;
    md->saved_rotation = (int)monome_get_rotation(md->m);
    monome_set_rotation(md->m, MONOME_ROTATE_0); // raw, as serialosc passes a grid on
    md->share_slot = slot;
    md->shadow_intensity = -1;
    md->shared = 1;
    // M72: the script's picture goes out at once (no key press needed); the other program's lights appear as it sends them
    monome_led_all(md->m, 0);
#ifdef NORNS_WINDOWS
    monome_platform_flush(md->m);
#endif
    pthread_mutex_unlock(&md->io);
    return 1;
}

void dev_monome_share_end(struct dev_monome *md) {
    if (md == NULL || !md->shared) {
        return;
    }
    pthread_mutex_lock(&md->io);
    md->shared = 0;
    vgrid_proto_t *p = md->shadow;
    md->shadow = NULL;
    if (md->m != NULL) {
        monome_led_all(md->m, 0); // what the other program drew does not stay
        monome_led_intensity(md->m, 15);
        monome_set_rotation(md->m, (monome_rotate_t)md->saved_rotation);
        // M72: the script's layout (still in data) is drawn again at once, not at the script's next redraw
        for (int q = 0; q < 4; q++) {
            md->dirty[q] = true;
        }
        if (!g_frozen) {
            refresh_raw(md);
        }
#ifdef NORNS_WINDOWS
        monome_platform_flush(md->m);
#endif
    }
    pthread_mutex_unlock(&md->io);
    free(p);
}

// the device is gone (unplugged): nothing is written to it, only the share is forgotten
void dev_monome_share_drop(struct dev_monome *md) {
    if (md == NULL || !md->shared) {
        return;
    }
    pthread_mutex_lock(&md->io);
    md->shared = 0;
    vgrid_proto_t *p = md->shadow;
    md->shadow = NULL;
    pthread_mutex_unlock(&md->io);
    free(p);
}

void dev_monome_share_feed(void *dev, const uint8_t *bytes, size_t n) {
    struct dev_monome *md = (struct dev_monome *)dev;
    if (md == NULL) {
        return;
    }
    pthread_mutex_lock(&md->io);
    if (md->shared && md->shadow != NULL && md->m != NULL) {
        uint8_t reply[256];
        int changed = 0;
        vgrid_proto_feed(md->shadow, bytes, n, reply, sizeof reply, &changed);
        if (changed) {
            share_push(md, 0);
        }
    }
    pthread_mutex_unlock(&md->io);
}
#endif

void dev_monome_deinit(void *self) {
    struct dev_monome *md = (struct dev_monome *)self;
    monome_close(md->m); // libmonome frees the monome_t pointer
    md->m = NULL;
}
