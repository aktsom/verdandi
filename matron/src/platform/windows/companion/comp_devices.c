/* comp_devices.c (plugin stage P2a): see comp_devices.h */
#include "comp_devices.h"

#include <stdio.h>
#include <string.h>

typedef struct {
    int used;
    cdev_kind kind;
    cdev_source source;
    int cols, rows; /* grid: keys across and down; arc: cols = rings */
    char path[160], name[64], serial[48];
} slot_t;

static slot_t SLOTS[CDEV_MAX];
static volatile int LOCK;
static cdev_claim_fn CLAIM;
static void *CLAIM_USER;
static volatile uint64_t N_GRID_IN, N_GRID_LEDS, N_ARC_IN, N_ARC_LEDS;

static void lock(void) {
    while (__sync_lock_test_and_set(&LOCK, 1)) {
    }
}
static void unlock(void) { __sync_lock_release(&LOCK); }

static const char *kind_name(const slot_t *s) {
    return s->kind == CDEV_GRID ? (s->source == CDEV_VIRTUAL ? "virtual grid" : "grid") : (s->source == CDEV_VIRTUAL ? "virtual arc" : "arc");
}

void cdev_set_claim_check(cdev_claim_fn fn, void *user) {
    lock();
    CLAIM = fn;
    CLAIM_USER = user;
    unlock();
}

int cdev_add(cdev_kind kind, cdev_source source, const char *path, const char *name, const char *serial, int cols_or_rings, int rows) {
    if (path == NULL || path[0] == '\0') {
        return -1;
    }
    if (source == CDEV_REAL) {
        cdev_claim_fn fn;
        void *u;
        lock();
        fn = CLAIM;
        u = CLAIM_USER;
        unlock();
        if (fn != NULL && !fn(kind, serial ? serial : "", u)) {
            fprintf(stderr, "devices: %s %s (%s) was NOT taken: another instance or program holds it\n", kind == CDEV_GRID ? "grid" : "arc", name ? name : "?", serial ? serial : "?");
            return -1;
        }
    }
    int slot = -1;
    lock();
    for (int i = 0; i < CDEV_MAX; i++) { /* the same path again: the same slot (a re-plug) */
        if (SLOTS[i].used && strcmp(SLOTS[i].path, path) == 0) {
            slot = i;
            break;
        }
    }
    for (int i = 0; slot < 0 && i < CDEV_MAX; i++) {
        if (!SLOTS[i].used) {
            slot = i;
        }
    }
    if (slot >= 0) {
        slot_t *s = &SLOTS[slot];
        memset(s, 0, sizeof *s);
        s->used = 1;
        s->kind = kind;
        s->source = source;
        s->cols = cols_or_rings;
        s->rows = rows;
        snprintf(s->path, sizeof s->path, "%s", path);
        snprintf(s->name, sizeof s->name, "%s", name ? name : "");
        snprintf(s->serial, sizeof s->serial, "%s", serial ? serial : "");
    }
    unlock();
    if (slot < 0) {
        fprintf(stderr, "devices: no room for %s\n", path);
        return -1;
    }
    if (kind == CDEV_GRID) {
        fprintf(stderr, "devices: %s '%s' %dx%d (%d keys) is plugged in for this instance\n", source == CDEV_VIRTUAL ? "virtual grid" : "grid", name ? name : "", cols_or_rings, rows, cols_or_rings * rows);
    } else {
        fprintf(stderr, "devices: %s '%s' (%d rings) is plugged in for this instance\n", source == CDEV_VIRTUAL ? "virtual arc" : "arc", name ? name : "", cols_or_rings);
    }
    return slot;
}

int cdev_remove(const char *path) {
    int found = 0;
    char name[64] = "";
    const char *what = "device";
    lock();
    for (int i = 0; path && i < CDEV_MAX; i++) {
        if (SLOTS[i].used && strcmp(SLOTS[i].path, path) == 0) {
            found = 1;
            snprintf(name, sizeof name, "%s", SLOTS[i].name);
            what = kind_name(&SLOTS[i]);
            SLOTS[i].used = 0;
        }
    }
    unlock();
    if (found) {
        fprintf(stderr, "devices: %s '%s' is gone from this instance\n", what, name);
    }
    return found;
}

void cdev_note_in(cdev_kind kind, int n) {
    if (n <= 0) {
        return;
    }
    if (kind == CDEV_GRID) {
        __sync_fetch_and_add(&N_GRID_IN, (uint64_t)n);
    } else {
        __sync_fetch_and_add(&N_ARC_IN, (uint64_t)n);
    }
}

void cdev_note_leds(cdev_kind kind) {
    if (kind == CDEV_GRID) {
        __sync_fetch_and_add(&N_GRID_LEDS, 1);
    } else {
        __sync_fetch_and_add(&N_ARC_LEDS, 1);
    }
}

void cdev_snapshot(cdev_stats *out) {
    memset(out, 0, sizeof *out);
    lock();
    for (int i = 0; i < CDEV_MAX; i++) {
        const slot_t *s = &SLOTS[i];
        if (!s->used) {
            continue;
        }
        if (s->kind == CDEV_GRID) {
            if (s->source == CDEV_VIRTUAL) {
                out->virt_grid_size = (uint32_t)(s->cols * s->rows);
            } else {
                out->real_grids++;
            }
        } else if (s->source == CDEV_VIRTUAL) {
            out->virt_arc_rings = (uint32_t)s->cols;
        } else {
            out->real_arcs++;
        }
    }
    unlock();
    out->grid_in = N_GRID_IN;
    out->grid_leds = N_GRID_LEDS;
    out->arc_in = N_ARC_IN;
    out->arc_leds = N_ARC_LEDS;
}

int cdev_describe(char *buf, size_t n) {
    size_t used = 0;
    int any = 0;
    if (n == 0) {
        return 0;
    }
    buf[0] = '\0';
    lock();
    for (int i = 0; i < CDEV_MAX; i++) {
        const slot_t *s = &SLOTS[i];
        if (!s->used) {
            continue;
        }
        any = 1;
        int w;
        if (s->kind == CDEV_GRID) {
            w = snprintf(buf + used, n - used, "%s%s '%s' %dx%d (%d keys)", used ? "; " : "", kind_name(s), s->name, s->cols, s->rows, s->cols * s->rows);
        } else {
            w = snprintf(buf + used, n - used, "%s%s '%s' (%d rings)", used ? "; " : "", kind_name(s), s->name, s->cols);
        }
        if (w < 0 || (size_t)w >= n - used) {
            used = n - 1;
            break;
        }
        used += (size_t)w;
    }
    unlock();
    if (!any) {
        snprintf(buf, n, "none");
        used = strlen(buf);
    }
    return (int)used;
}

void cdev_reset_for_test(void) {
    lock();
    memset(SLOTS, 0, sizeof SLOTS);
    CLAIM = NULL;
    CLAIM_USER = NULL;
    unlock();
    N_GRID_IN = N_GRID_LEDS = N_ARC_IN = N_ARC_LEDS = 0;
}
