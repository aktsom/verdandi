/*
 * vgrid_fake_linux.c (M71, CI only): fake grids for the test hooks on the Linux desktop, the same hooks as the Windows build (vgrid_device_win.c): fake_grid, fake_grid_key, fake_grid_plug, fake_grid_leds.
 * they need VERDANDI_TEST_HOOKS=1, are listed like real grids (serial m100000<n>, so they count as real) and are unplugged and plugged in again with the same serial.
 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/common/vgrid_features.h"
#ifdef VGRID_SHARE
#include "platform/macos/vgrid_device.h"
// ---- M71, CI only (VERDANDI_TEST_HOOKS=1): fake grids that the program lists like real ones (the same hooks as the Windows build: fake_grid, fake_grid_key, fake_grid_plug, fake_grid_leds)
#include "device/device.h"
#include "device/device_list.h"
extern vgrid_device_t *vgrid_open_fake(const char *id, int cols, int rows, int seq);

#define FAKE_MAX 4
static vgrid_device_t *fakes[FAKE_MAX];
static int fake_cols[FAKE_MAX], fake_rows[FAKE_MAX];
static char fake_name[FAKE_MAX][64];
static int fake_seq_used = 0;

static int fake_hooks(void) {
    const char *e = getenv("VERDANDI_TEST_HOOKS");
    return e != NULL && strcmp(e, "1") == 0;
}

static vgrid_device_t *fake_open(int i) { return vgrid_open_fake(fake_name[i], fake_cols[i], fake_rows[i], i + 1); }

int vgrid_win_fake_grid(int cols, int rows, const char *name) {
    if (!fake_hooks()) {
        return 0;
    }
    for (int i = 0; i < FAKE_MAX; i++) {
        if (fakes[i] == NULL && fake_seq_used <= i) {
            fake_cols[i] = cols;
            fake_rows[i] = rows;
            snprintf(fake_name[i], sizeof fake_name[i], "%s", name);
            fakes[i] = fake_open(i);
            if (fakes[i] == NULL) {
                return 0;
            }
            fake_seq_used = i + 1;
            dev_list_add(DEV_TYPE_MONOME, vgrid_path(fakes[i]), strdup(name), NULL);
            vgrid_unlink(fakes[i]);
            return i + 1;
        }
    }
    return 0;
}

int vgrid_win_fake_key(int index, int x, int y, int down) {
    if (!fake_hooks() || index < 1 || index > FAKE_MAX || fakes[index - 1] == NULL) {
        return 0;
    }
    vgrid_key(fakes[index - 1], x, y, down);
    return 1;
}

// the plug of a fake grid: on 0 = unplugged (the device goes, as a USB grid does), on 1 = plugged in again (the same serial and name)
int vgrid_win_fake_plug(int index, int on) {
    int i = index - 1;
    if (!fake_hooks() || i < 0 || i >= FAKE_MAX || fake_seq_used <= i) {
        return 0;
    }
    if (!on && fakes[i] != NULL) {
        dev_list_remove(DEV_TYPE_MONOME, vgrid_path(fakes[i]));
        vgrid_close(fakes[i]);
        fakes[i] = NULL;
        return 1;
    }
    if (on && fakes[i] == NULL) {
        fakes[i] = fake_open(i);
        if (fakes[i] == NULL) {
            return 0;
        }
        dev_list_add(DEV_TYPE_MONOME, vgrid_path(fakes[i]), strdup(fake_name[i]), NULL);
        vgrid_unlink(fakes[i]);
        return 1;
    }
    return 0;
}

// the lit keys of a fake grid as "x,y=level" words, at most 64. -1: no such grid
int vgrid_win_fake_leds(int index, char *out, size_t n) {
    uint8_t level[VGRID_MAX][VGRID_MAX];
    int intensity, count = 0;
    out[0] = 0;
    if (!fake_hooks() || index < 1 || index > FAKE_MAX || fakes[index - 1] == NULL) {
        return -1;
    }
    vgrid_levels(fakes[index - 1], level, &intensity);
    size_t used = 0;
    for (int y = 0; y < VGRID_MAX; y++) {
        for (int x = 0; x < VGRID_MAX; x++) {
            if (level[y][x] > 0) {
                count++;
                if (used + 16 < n) {
                    used += (size_t)snprintf(out + used, n - used, "%d,%d=%d ", x, y, level[y][x]);
                }
            }
        }
    }
    return count;
}
#endif
