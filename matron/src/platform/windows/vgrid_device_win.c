/*
 * vgrid_device_win.c: the virtual arc on Windows. same interface as platform/macos/vgrid_device.c (see vgrid_device.h), where the
 * device is a pseudo terminal that libmonome opens like a USB arc. Windows has no pseudo terminals: here it is a named pipe,
 * \\.\pipe\verdandi-arc-<process id>-m0000002, that libmonome opens through the same CreateFile call as for a COM port
 * (windows/libmonome/pipe-device.patch: no baud rate, no comm events for a pipe). the protocol on it is the unchanged mext protocol
 * of vgrid_proto.c, so norns's own monome code, arc.lua and the scripts see an arc like a real one.
 *
 * the virtual grid is the same device with the size of the window's grid (M50 stage 1, docs/port/phase-m50-1.md): \\.\pipe\verdandi-grid-<process id>-<n>-m0000001. before M50 it was not built on Windows
 * (docs/port/phase-m13.md): vgrid_open returned NULL.
 */

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "platform/macos/vgrid_device.h"
#include "device/device.h"
#include "device/device_list.h"
#ifdef VERDANDI_COMPANION
#include "platform/windows/companion/comp_devices.h" /* plugin stage P2a: what passes between the window's virtual grid / arc and norns is counted for the plug-in's window */
#define CD_IN(g, n) cdev_note_in((g)->proto.rings > 0 ? CDEV_ARC : CDEV_GRID, (n))
#define CD_LEDS(g) cdev_note_leds((g)->proto.rings > 0 ? CDEV_ARC : CDEV_GRID)
#else
#define CD_IN(g, n) ((void)0)
#define CD_LEDS(g) ((void)0)
#endif

struct vgrid_device {
    HANDLE pipe;
    HANDLE thread;
    volatile LONG stop;
    volatile LONG connected;
    CRITICAL_SECTION lock;       // the LEDs (proto) between the device thread and the window
    CRITICAL_SECTION write_lock; // one write at a time (the window thread and the device thread's answers)
    char path[96];
    volatile LONG stall; // CI only: the device stops reading (a grid that does not answer)
    FILE *rec;           // CI only (VERDANDI_TEST_HOOKS=1): what this device was sent, one line per message, flushed at once
    vgrid_proto_t proto;
    void (*on_change)(void *ctx);
    void *ctx;
    // M57: the device is shared with another program over OSC (osc_front): keys and turns go to the sink instead of the pipe, and the LEDs come from vgrid_win_feed
    void (*sink)(void *sctx, int ev, int a, int b);
    void *sink_ctx;
};

// wait for an overlapped call, a tenth of a second at a time, so that a close is noticed. 1: done, 0: stopped
static int wait_overlapped(vgrid_device_t *g, HANDLE pipe, OVERLAPPED *ov) {
    for (;;) {
        DWORD w = WaitForSingleObject(ov->hEvent, 100);
        if (w == WAIT_OBJECT_0) {
            return 1;
        }
        if (g->stop || w != WAIT_TIMEOUT) {
            CancelIoEx(pipe, ov);
            WaitForSingleObject(ov->hEvent, 1000);
            return 0;
        }
    }
}

static int test_hooks(void) {
    const char *e = getenv("VERDANDI_TEST_HOOKS");
    return e != NULL && strcmp(e, "1") == 0;
}

// the number of LEDs that are lit (the proto's levels are kept under g->lock)
static int lit_count(vgrid_device_t *g) {
    int n = 0;
    if (g->proto.rings > 0) {
        for (int r = 0; r < VARC_RINGS; r++) {
            for (int i = 0; i < VARC_LEDS; i++) {
                n += g->proto.ring[r][i] != 0;
            }
        }
    } else {
        for (int y = 0; y < VGRID_MAX; y++) {
            for (int x = 0; x < VGRID_MAX; x++) {
                n += g->proto.level[y][x] != 0;
            }
        }
    }
    return n;
}

static void rec_line(vgrid_device_t *g, const char *what, int lit, size_t bytes) {
    if (g->rec == NULL) {
        return;
    }
    fprintf(g->rec, "%llu %s lit=%d bytes=%zu\n", (unsigned long long)GetTickCount64(), what, lit, bytes);
    fflush(g->rec);
}

// bytes to the host (libmonome). nothing is sent while no one has the pipe open
static void send_bytes(vgrid_device_t *g, const uint8_t *m, size_t n) {
    if (!g->connected) {
        return;
    }
    EnterCriticalSection(&g->write_lock);
    OVERLAPPED ov;
    memset(&ov, 0, sizeof ov);
    ov.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (ov.hEvent != NULL) {
        DWORD done = 0;
        if (!WriteFile(g->pipe, m, (DWORD)n, &done, &ov) && GetLastError() == ERROR_IO_PENDING) {
            if (WaitForSingleObject(ov.hEvent, 1000) != WAIT_OBJECT_0) {
                CancelIoEx(g->pipe, &ov);
                WaitForSingleObject(ov.hEvent, 1000);
            }
        }
        CloseHandle(ov.hEvent);
    }
    LeaveCriticalSection(&g->write_lock);
}

static DWORD WINAPI run(LPVOID arg) {
    vgrid_device_t *g = (vgrid_device_t *)arg;
    uint8_t in[256], reply[256];
    OVERLAPPED ov;
    memset(&ov, 0, sizeof ov);
    ov.hEvent = CreateEventA(NULL, TRUE, FALSE, NULL);
    if (ov.hEvent == NULL) {
        return 1;
    }
    while (!g->stop) {
        // wait for libmonome to open the pipe
        ResetEvent(ov.hEvent);
        if (!ConnectNamedPipe(g->pipe, &ov)) {
            DWORD e = GetLastError();
            if (e == ERROR_IO_PENDING) {
                if (!wait_overlapped(g, g->pipe, &ov)) {
                    continue;
                }
            } else if (e != ERROR_PIPE_CONNECTED) {
                Sleep(100);
                continue;
            }
        }
        g->connected = 1;
        rec_line(g, "connected", 0, 0);
        while (!g->stop) {
            if (g->stall) {
                Sleep(20); // a device that does not read: its pipe fills up and the writer waits
                continue;
            }
            ResetEvent(ov.hEvent);
            DWORD n = 0;
            if (!ReadFile(g->pipe, in, sizeof in, &n, &ov)) {
                if (GetLastError() != ERROR_IO_PENDING) {
                    break; // the client closed it
                }
                if (!wait_overlapped(g, g->pipe, &ov)) {
                    continue;
                }
                if (!GetOverlappedResult(g->pipe, &ov, &n, FALSE)) {
                    break;
                }
            }
            if (n == 0) {
                continue;
            }
            int changed = 0, lit;
            EnterCriticalSection(&g->lock);
            size_t r = vgrid_proto_feed(&g->proto, in, n, reply, sizeof reply, &changed);
            lit = lit_count(g);
            LeaveCriticalSection(&g->lock);
            if (changed) {
                rec_line(g, "leds", lit, n);
                CD_LEDS(g);
            }
            if (r > 0) {
                send_bytes(g, reply, r);
            }
            if (changed && g->on_change) {
                g->on_change(g->ctx);
            }
        }
        g->connected = 0;
        rec_line(g, "closed", 0, 0);
        DisconnectNamedPipe(g->pipe); // libmonome closed it (or we are closing): the next client can come
    }
    CloseHandle(ov.hEvent);
    return 0;
}

static int g_seq = 0; // the grids and arcs of this process, for names and serials
static int force_seq = 0; // CI only: a fake grid that is plugged in again takes its old number (so: the same serial and the same log)

// rings > 0: an arc, otherwise a grid of cols x rows. virt: the virtual grid of the window (serial m0000001, the serial the Linux virtual grid has); the CI's fake grids have their own serials
static vgrid_device_t *open_device(const char *id, int cols, int rows, int rings, int virt, void (*on_change)(void *ctx), void *ctx) {
    vgrid_device_t *g = (vgrid_device_t *)calloc(1, sizeof *g);
    if (g == NULL) {
        return NULL;
    }
    // the serial after the last '-' is what libmonome is told (grid_win.cc, serial hook): m0000002 for the arc (the serial the Linux virtual arc has), m100000n for a fake grid of the CI
    int seq = force_seq > 0 ? force_seq : ++g_seq;
    if (rings > 0) {
        snprintf(g->path, sizeof g->path, "pipe\\verdandi-arc-%lu-%d-m0000002", (unsigned long)GetCurrentProcessId(), seq);
    } else if (virt) {
        snprintf(g->path, sizeof g->path, "pipe\\verdandi-grid-%lu-%d-m0000001", (unsigned long)GetCurrentProcessId(), seq);
    } else {
        snprintf(g->path, sizeof g->path, "pipe\\verdandi-grid-%lu-%d-m100000%d", (unsigned long)GetCurrentProcessId(), seq, seq % 10);
    }
    char full[128];
    snprintf(full, sizeof full, "\\\\.\\%s", g->path);
    g->pipe = CreateNamedPipeA(full, PIPE_ACCESS_DUPLEX | FILE_FLAG_OVERLAPPED | FILE_FLAG_FIRST_PIPE_INSTANCE,
                               PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS, 1, 4096,
                               4096, 0, NULL);
    if (g->pipe == INVALID_HANDLE_VALUE) {
        fprintf(stderr, "vgrid: the pipe for the virtual device could not be made (error %lu)\n",
                (unsigned long)GetLastError());
        free(g);
        return NULL;
    }
    InitializeCriticalSection(&g->lock);
    InitializeCriticalSection(&g->write_lock);
    if (rings > 0) {
        vgrid_proto_init_arc(&g->proto, id, rings);
    } else {
        vgrid_proto_init(&g->proto, id, cols, rows);
    }
    if (test_hooks()) {
        const char *home = getenv("HOME");
        if (home != NULL) {
            char rp[MAX_PATH + 64];
            snprintf(rp, sizeof rp, "%s/fakedev-%s-%d.log", home, rings > 0 ? "arc" : "grid", seq);
            g->rec = fopen(rp, "a");
        }
    }
    g->on_change = on_change;
    g->ctx = ctx;
    g->thread = CreateThread(NULL, 0, run, g, 0, NULL);
    if (g->thread == NULL) {
        CloseHandle(g->pipe);
        DeleteCriticalSection(&g->lock);
        DeleteCriticalSection(&g->write_lock);
        if (g->rec) {
            fclose(g->rec);
        }
        free(g);
        return NULL;
    }
    return g;
}

// the virtual grid of the window (M50 stage 1): a pipe that libmonome opens like a USB grid, exactly as for the virtual arc. what the window and the scripts see is the same as on Linux
vgrid_device_t *vgrid_open(const char *id, int cols, int rows, void (*on_change)(void *ctx), void *ctx) {
    return open_device(id, cols, rows, 0, 1, on_change, ctx);
}

vgrid_device_t *vgrid_open_arc(const char *id, int rings, void (*on_change)(void *ctx), void *ctx) {
    return open_device(id, 0, 0, rings, 0, on_change, ctx);
}

void vgrid_close(vgrid_device_t *g) {
    if (g == NULL) {
        return;
    }
    g->stop = 1;
    WaitForSingleObject(g->thread, 5000);
    CloseHandle(g->thread);
    CloseHandle(g->pipe);
    DeleteCriticalSection(&g->lock);
    DeleteCriticalSection(&g->write_lock);
    if (g->rec) {
        fclose(g->rec);
    }
    free(g);
}

// CI only: fake grids that the program lists like real ones (a 128 and a 256 are two of them), and one that stops reading
static vgrid_device_t *fakes[4];
static int fake_cols[4], fake_rows[4], fake_seq[4];
static char fake_name[4][64];
extern int dev_list_test_wedge(const char *path);

int vgrid_win_fake_grid(int cols, int rows, const char *name) {
    if (!test_hooks()) {
        return 0;
    }
    for (int i = 0; i < 4; i++) {
        if (fakes[i] == NULL) {
            fakes[i] = open_device(name, cols, rows, 0, 0, NULL, NULL);
            if (fakes[i] == NULL) {
                return 0;
            }
            fake_cols[i] = cols;
            fake_rows[i] = rows;
            fake_seq[i] = g_seq;
            snprintf(fake_name[i], sizeof fake_name[i], "%s", name);
            dev_list_add(DEV_TYPE_MONOME, vgrid_path(fakes[i]), strdup(name), NULL);
            return i + 1;
        }
    }
    return 0;
}

// M50 stage 3: a key of a fake grid goes down (1) or up (0): the fake grid is a real grid for the switch tests (a key held on the grid that is left)
int vgrid_win_fake_key(int index, int x, int y, int down) {
    if (!test_hooks() || index < 1 || index > 4 || fakes[index - 1] == NULL) {
        return 0;
    }
    vgrid_key(fakes[index - 1], x, y, down);
    return 1;
}

// M71, CI only: the plug of a fake grid. on 0: unplugged (the device goes, as a USB grid does). on 1: plugged in again with the same serial, name and log
int vgrid_win_fake_plug(int index, int on) {
    int i = index - 1;
    if (!test_hooks() || i < 0 || i >= 4 || fake_seq[i] == 0) {
        return 0;
    }
    if (!on && fakes[i] != NULL) {
        dev_list_remove(DEV_TYPE_MONOME, vgrid_path(fakes[i]));
        vgrid_close(fakes[i]);
        fakes[i] = NULL;
        return 1;
    }
    if (on && fakes[i] == NULL) {
        force_seq = fake_seq[i];
        fakes[i] = open_device(fake_name[i], fake_cols[i], fake_rows[i], 0, 0, NULL, NULL);
        force_seq = 0;
        if (fakes[i] == NULL) {
            return 0;
        }
        dev_list_add(DEV_TYPE_MONOME, vgrid_path(fakes[i]), strdup(fake_name[i]), NULL);
        return 1;
    }
    return 0;
}

// M71, CI only: the lit keys of a fake grid as "x,y=level" words (at most 64 are written); the count, or -1
int vgrid_win_fake_leds(int index, char *out, size_t n) {
    uint8_t level[VGRID_MAX][VGRID_MAX];
    int intensity, count = 0;
    out[0] = 0;
    if (!test_hooks() || index < 1 || index > 4 || fakes[index - 1] == NULL) {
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

int vgrid_win_fake_stall(int index, int on) {
    if (!test_hooks() || index < 1 || index > 4 || fakes[index - 1] == NULL) {
        return 0;
    }
    fakes[index - 1]->stall = on ? 1 : 0;
    if (on) {
        Sleep(300);
        dev_list_test_wedge(fakes[index - 1]->path); // the port is busy: a writer is stuck on it for good
    }
    return 1;
}

const char *vgrid_path(const vgrid_device_t *g) {
    return g->path;
}

// nothing to unlink: a pipe has no file
void vgrid_unlink(vgrid_device_t *g) {
    (void)g;
}

// M57: the keys and turns of this device go to the OSC front (sink) instead of the pipe, or back to the pipe (sink NULL). ev: 0 key (a = x | y << 8, b = down), 1 turn (a = ring, b = delta), 2 push (a = ring, b = down)
void vgrid_win_set_sink(vgrid_device_t *g, void (*sink)(void *sctx, int ev, int a, int b), void *sctx) {
    g->sink_ctx = sctx;
    g->sink = sink;
}

// M57: bytes of the mext protocol as if the host had written them to the pipe: the LEDs of the other program (osc_front). the window is told, as for a script's LEDs
void vgrid_win_feed(vgrid_device_t *g, const uint8_t *bytes, size_t n) {
    uint8_t reply[256];
    int changed = 0;
    EnterCriticalSection(&g->lock);
    vgrid_proto_feed(&g->proto, bytes, n, reply, sizeof reply, &changed);
    LeaveCriticalSection(&g->lock);
    if (changed && g->on_change) {
        g->on_change(g->ctx);
    }
}

void vgrid_key(vgrid_device_t *g, int x, int y, int down) {
    if (g->sink) {
        g->sink(g->sink_ctx, 0, (x & 0xff) | ((y & 0xff) << 8), down);
        return;
    }
    uint8_t m[3];
    vgrid_proto_key(x, y, down, m);
    CD_IN(g, 1);
    send_bytes(g, m, 3);
}

#ifdef VGRID_WINDOW
// M50 stage 2: several keys go down (1) or up (0) in ONE write to the pipe (the same as platform/macos/vgrid_device.c): a script that reads a gesture from keys that go down at nearly the same moment gets them in one go
void vgrid_key_batch(vgrid_device_t *g, const uint8_t (*xy)[2], int n, int down) {
    if (g->sink) {
        for (int i = 0; i < n; i++) {
            g->sink(g->sink_ctx, 0, (xy[i][0] & 0xff) | ((xy[i][1] & 0xff) << 8), down);
        }
        return;
    }
    uint8_t m[3 * 256];
    int used = 0;
    for (int i = 0; i < n && used + 3 <= (int)sizeof m; i++) {
        vgrid_proto_key(xy[i][0], xy[i][1], down, m + used);
        used += 3;
    }
    if (used > 0) {
        CD_IN(g, used / 3);
        send_bytes(g, m, (size_t)used);
    }
}
#endif

void vgrid_enc(vgrid_device_t *g, int n, int delta) {
    if (g->sink) {
        g->sink(g->sink_ctx, 1, n, delta);
        return;
    }
    // one message carries -128..127
    while (delta != 0) {
        int d = delta < -128 ? -128 : (delta > 127 ? 127 : delta);
        uint8_t m[3];
        vgrid_proto_enc(n, d, m);
        CD_IN(g, 1);
        send_bytes(g, m, 3);
        delta -= d;
    }
}

void vgrid_enc_key(vgrid_device_t *g, int n, int down) {
    if (g->sink) {
        g->sink(g->sink_ctx, 2, n, down);
        return;
    }
    uint8_t m[2];
    vgrid_proto_enc_key(n, down, m);
    CD_IN(g, 1);
    send_bytes(g, m, 2);
}

void vgrid_levels(vgrid_device_t *g, uint8_t level[VGRID_MAX][VGRID_MAX], int *intensity) {
    EnterCriticalSection(&g->lock);
    memcpy(level, g->proto.level, sizeof g->proto.level);
    *intensity = g->proto.intensity;
    LeaveCriticalSection(&g->lock);
}

void vgrid_rings(vgrid_device_t *g, uint8_t ring[VARC_RINGS][VARC_LEDS], int *intensity) {
    EnterCriticalSection(&g->lock);
    memcpy(ring, g->proto.ring, sizeof g->proto.ring);
    *intensity = g->proto.intensity;
    LeaveCriticalSection(&g->lock);
}
