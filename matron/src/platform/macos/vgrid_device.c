/*
 * vgrid_device.c: see vgrid_device.h
 */

// ptsname() / posix_openpt() on glibc (the waf build defines it too)
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include <errno.h>
#include <time.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include "vgrid_device.h"
#ifdef NORNS_LINUX_DESKTOP
#include "../common/vgrid_features.h"
#endif

struct vgrid_device {
    int linked;
    int master;
    int slave; // kept open: without a slave the master reports hangup and never blocks
    char dir[64];
    char path[96];
    pthread_t thread;
    volatile int stop;
    pthread_mutex_t lock;
    vgrid_proto_t proto;
    void (*on_change)(void *ctx);
    void *ctx;
#ifdef VGRID_SHARE
    // M71 (as in vgrid_device_win.c, M57): shared with another program over OSC: keys and turns go to the sink, the LEDs come from vgrid_win_feed
    void (*sink)(void *sctx, int ev, int a, int b);
    void *sink_ctx;
#endif
    FILE *rec; // CI only (VERDANDI_TEST_HOOKS=1): what a fake grid was sent, one line per message (as on Windows)
    int seq;   // CI only: the number of a fake grid (its serial m100000<seq>)
};

static void *run(void *arg) {
    vgrid_device_t *g = (vgrid_device_t *)arg;
    uint8_t in[256], reply[256];
    while (!g->stop) {
        struct pollfd pfd = {g->master, POLLIN, 0};
        if (poll(&pfd, 1, 100) <= 0) {
            continue;
        }
        ssize_t n = read(g->master, in, sizeof in);
        if (n <= 0) {
            // no one has the device open (EIO): wait for libmonome
            usleep(20000);
            continue;
        }
        int changed;
        pthread_mutex_lock(&g->lock);
        size_t r = vgrid_proto_feed(&g->proto, in, (size_t)n, reply, sizeof reply, &changed);
        pthread_mutex_unlock(&g->lock);
        if (changed && g->rec != NULL) {
            int lit = 0;
            pthread_mutex_lock(&g->lock);
            for (int y = 0; y < VGRID_MAX; y++) {
                for (int x = 0; x < VGRID_MAX; x++) {
                    lit += g->proto.level[y][x] != 0;
                }
            }
            pthread_mutex_unlock(&g->lock);
            fprintf(g->rec, "%lld leds lit=%d bytes=%zd\n", (long long)time(NULL), lit, n);
            fflush(g->rec);
        }
        if (r > 0 && write(g->master, reply, r) < 0) {
            perror("vgrid: write");
        }
        if (changed && g->on_change) {
            g->on_change(g->ctx);
        }
    }
    return NULL;
}

// rings > 0: an arc, otherwise a grid of cols x rows
static int fake_seq_next = 0; // CI only: set by vgrid_open_fake for the one call of open_device that follows

static vgrid_device_t *open_device(const char *id, int cols, int rows, int rings, void (*on_change)(void *ctx),
                                   void *ctx) {
    vgrid_device_t *g = (vgrid_device_t *)calloc(1, sizeof *g);
    if (g == NULL) {
        return NULL;
    }
    g->slave = -1;
    g->master = posix_openpt(O_RDWR | O_NOCTTY);
    if (g->master < 0 || grantpt(g->master) < 0 || unlockpt(g->master) < 0) {
        goto fail;
    }
    const char *slave = ptsname(g->master);
    if (slave == NULL) {
        goto fail;
    }
    // raw, so nothing on the way is translated
    g->slave = open(slave, O_RDWR | O_NOCTTY);
    if (g->slave < 0) {
        goto fail;
    }
    struct termios t;
    if (tcgetattr(g->slave, &t) == 0) {
        cfmakeraw(&t);
        tcsetattr(g->slave, TCSANOW, &t);
    }
    // a private directory: only this process can put things in it
    snprintf(g->dir, sizeof g->dir, "/tmp/nornsgridXXXXXX");
    if (mkdtemp(g->dir) == NULL) {
        goto fail;
    }
    // distinct serials, so a grid and an arc can be plugged in at the same time
    if (fake_seq_next > 0) {
        // a fake grid of the CI: a serial of its own (m100000<n>), so that it counts as a real grid, as on Windows
        g->seq = fake_seq_next;
        snprintf(g->path, sizeof g->path, "%s/grid-m100000%d", g->dir, g->seq % 10);
        const char *home = getenv("HOME");
        if (home != NULL) {
            char rp[512];
            snprintf(rp, sizeof rp, "%s/fakedev-grid-%d.log", home, g->seq);
            g->rec = fopen(rp, "a");
        }
    } else {
        snprintf(g->path, sizeof g->path, rings > 0 ? "%s/arc-m0000002" : "%s/grid-m0000001", g->dir);
    }
    if (symlink(slave, g->path) < 0) {
        rmdir(g->dir);
        goto fail;
    }
    g->linked = 1;
    pthread_mutex_init(&g->lock, NULL);
    if (rings > 0) {
        vgrid_proto_init_arc(&g->proto, id, rings);
    } else {
        vgrid_proto_init(&g->proto, id, cols, rows);
    }
    g->on_change = on_change;
    g->ctx = ctx;
    if (pthread_create(&g->thread, NULL, run, g) != 0) {
        unlink(g->path);
        rmdir(g->dir);
        goto fail;
    }
    return g;

fail:
    if (g->slave >= 0) {
        close(g->slave);
    }
    if (g->master >= 0) {
        close(g->master);
    }
    free(g);
    return NULL;
}

vgrid_device_t *vgrid_open(const char *id, int cols, int rows, void (*on_change)(void *ctx), void *ctx) {
    return open_device(id, cols, rows, 0, on_change, ctx);
}

vgrid_device_t *vgrid_open_arc(const char *id, int rings, void (*on_change)(void *ctx), void *ctx) {
    return open_device(id, 0, 0, rings, on_change, ctx);
}

void vgrid_close(vgrid_device_t *g) {
    if (g == NULL) {
        return;
    }
    g->stop = 1;
    pthread_join(g->thread, NULL);
    close(g->slave);
    close(g->master);
    vgrid_unlink(g);
    pthread_mutex_destroy(&g->lock);
    if (g->rec != NULL) {
        fclose(g->rec);
    }
    free(g);
}

const char *vgrid_path(const vgrid_device_t *g) {
    return g->path;
}

void vgrid_unlink(vgrid_device_t *g) {
    if (g->linked) {
        unlink(g->path);
        rmdir(g->dir);
        g->linked = 0;
    }
}

static void send_bytes(vgrid_device_t *g, const uint8_t *m, size_t n) {
    if (write(g->master, m, n) < 0) {
        perror("vgrid: write");
    }
}

#ifdef VGRID_SHARE
// M71: the keys and turns of this device go to the OSC front (sink) instead of the device, or back (sink NULL). ev: 0 key (a = x | y << 8, b = down), 1 turn (a = ring, b = delta), 2 push (a = ring, b = down)
void vgrid_win_set_sink(vgrid_device_t *g, void (*sink)(void *sctx, int ev, int a, int b), void *sctx) {
    g->sink_ctx = sctx;
    g->sink = sink;
}

// M71: bytes of the mext protocol as if the host had written them to the device: the LEDs of the other program (osc_front). the window is told, as for a script's LEDs
void vgrid_win_feed(vgrid_device_t *g, const uint8_t *bytes, size_t n) {
    uint8_t reply[256];
    int changed = 0;
    pthread_mutex_lock(&g->lock);
    vgrid_proto_feed(&g->proto, bytes, n, reply, sizeof reply, &changed);
    pthread_mutex_unlock(&g->lock);
    if (changed && g->on_change) {
        g->on_change(g->ctx);
    }
}
#endif

void vgrid_key(vgrid_device_t *g, int x, int y, int down) {
#ifdef VGRID_SHARE
    if (g->sink) {
        g->sink(g->sink_ctx, 0, (x & 0xff) | ((y & 0xff) << 8), down);
        return;
    }
#endif
    uint8_t m[3];
    vgrid_proto_key(x, y, down, m);
    send_bytes(g, m, 3);
}

#ifdef VGRID_WINDOW
void vgrid_key_batch(vgrid_device_t *g, const uint8_t (*xy)[2], int n, int down) {
#ifdef VGRID_SHARE
    if (g->sink) {
        for (int i = 0; i < n; i++) {
            g->sink(g->sink_ctx, 0, (xy[i][0] & 0xff) | ((xy[i][1] & 0xff) << 8), down);
        }
        return;
    }
#endif
    uint8_t m[3 * 256];
    int used = 0;
    for (int i = 0; i < n && used + 3 <= (int)sizeof m; i++) {
        vgrid_proto_key(xy[i][0], xy[i][1], down, m + used);
        used += 3;
    }
    if (used > 0) {
        send_bytes(g, m, used);
    }
}
#endif

void vgrid_enc(vgrid_device_t *g, int n, int delta) {
#ifdef VGRID_SHARE
    if (g->sink) {
        g->sink(g->sink_ctx, 1, n, delta);
        return;
    }
#endif
    // one message carries -128..127
    while (delta != 0) {
        int d = delta < -128 ? -128 : (delta > 127 ? 127 : delta);
        uint8_t m[3];
        vgrid_proto_enc(n, d, m);
        send_bytes(g, m, 3);
        delta -= d;
    }
}

void vgrid_enc_key(vgrid_device_t *g, int n, int down) {
#ifdef VGRID_SHARE
    if (g->sink) {
        g->sink(g->sink_ctx, 2, n, down);
        return;
    }
#endif
    uint8_t m[2];
    vgrid_proto_enc_key(n, down, m);
    send_bytes(g, m, 2);
}

void vgrid_levels(vgrid_device_t *g, uint8_t level[VGRID_MAX][VGRID_MAX], int *intensity) {
    pthread_mutex_lock(&g->lock);
    memcpy(level, g->proto.level, sizeof g->proto.level);
    *intensity = g->proto.intensity;
    pthread_mutex_unlock(&g->lock);
}

void vgrid_rings(vgrid_device_t *g, uint8_t ring[VARC_RINGS][VARC_LEDS], int *intensity) {
    pthread_mutex_lock(&g->lock);
    memcpy(ring, g->proto.ring, sizeof g->proto.ring);
    *intensity = g->proto.intensity;
    pthread_mutex_unlock(&g->lock);
}

#ifdef VGRID_SHARE
// ---- M71, CI only (VERDANDI_TEST_HOOKS=1): fake grids that the program lists like real ones (the same hooks as the Windows build: fake_grid, fake_grid_key, fake_grid_plug, fake_grid_leds)
#include "device/device.h"
#include "device/device_list.h"

#define FAKE_MAX 4
static vgrid_device_t *fakes[FAKE_MAX];
static int fake_cols[FAKE_MAX], fake_rows[FAKE_MAX];
static char fake_name[FAKE_MAX][64];
static int fake_seq_used = 0;

static int fake_hooks(void) {
    const char *e = getenv("VERDANDI_TEST_HOOKS");
    return e != NULL && strcmp(e, "1") == 0;
}

static vgrid_device_t *fake_open(int i) {
    fake_seq_next = i + 1;
    vgrid_device_t *g = open_device(fake_name[i], fake_cols[i], fake_rows[i], 0, NULL, NULL);
    fake_seq_next = 0;
    return g;
}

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
