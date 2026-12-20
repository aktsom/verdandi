/*
 * audio_backend_pump.c (plugin stage P1): the "sound card" of norns-companion.exe. It is a vaud_backend (audio_device.h) with no card behind it: a pump thread waits for the plug-in's host blocks
 * in named shared memory (plugin/ipc/companion_ipc.h) and runs crone's callback in the card's place, so crone, the bridge, scsynth and softcut run exactly as in the standalone, at the host's clock.
 * It never touches PortAudio, WASAPI, ASIO or any MIDI hardware. Compiled only with the companion (VERDANDI_COMPANION), and by the Linux test next to linux/tests/audio_chain_test.c.
 *
 * Threading: ONE pump thread. It is the only writer of the audio FIFO, of the observed host state and of the companion's block counters, and the only caller of the crone callback. It reads the
 * plug-in's descriptors and MIDI (single consumer). Everything it shares with other threads (host state for the clock, the MIDI callback) goes through a seqlock or an atomic pointer.
 * Blocks: crone runs in fixed blocks of the engine period (cfg->period, default 256). A host block of any size is made from them (leftover frames wait for the next host block): a delay of up
 * to one engine block, reported to the window as the engine delay, not added to the plug-in's latency.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "audio_device.h"
#include "companion_host.h"
#include "companion_ipc.h"
#include "vcomp_clockgen.h"
#include "../companion/comp_devices.h"

#ifdef _WIN32
#include <windows.h>
#else
#include <pthread.h>
#endif

#define CHUNK_MAX 4096

static cipc_t C;
static int is_companion, mapped;
static char shm_name[200];
static unsigned c_rate = 48000, c_max_block = 1024, c_instance, c_port_base;
static uint32_t c_id;

/* ---- the command line ---- */
int vcomp_parse_args(int argc, char **argv) {
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--companion") && i + 1 < argc) {
            snprintf(shm_name, sizeof shm_name, "%s", argv[++i]);
            is_companion = 1;
        } else if (!strcmp(a, "--rate") && i + 1 < argc) c_rate = (unsigned)strtoul(argv[++i], NULL, 10);
        else if (!strcmp(a, "--max-block") && i + 1 < argc) c_max_block = (unsigned)strtoul(argv[++i], NULL, 10);
        else if (!strcmp(a, "--instance") && i + 1 < argc) c_instance = (unsigned)strtoul(argv[++i], NULL, 10);
        else if (!strcmp(a, "--id") && i + 1 < argc) c_id = (uint32_t)strtoul(argv[++i], NULL, 16);
        else if (!strcmp(a, "--port-base") && i + 1 < argc) c_port_base = (unsigned)strtoul(argv[++i], NULL, 10);
    }
    if (!is_companion) return 0;
    if (c_rate < 8000 || c_rate > 384000) c_rate = 48000;
    return 0;
}
int vcomp_is_companion(void) { return is_companion; }
const char *vcomp_shm_name(void) { return shm_name; }
unsigned vcomp_rate(void) { return c_rate; }
unsigned vcomp_instance(void) { return c_instance; }
unsigned vcomp_id(void) { return (unsigned)c_id; }
unsigned vcomp_port_base(void) { return c_port_base; }

/* ---- host state: written by the pump, read by the clock (a seqlock) ---- */
static volatile uint32_t hs_seq;
static vcomp_host_state HS;

static void hs_write(const vcomp_host_state *s) {
    __atomic_store_n(&hs_seq, hs_seq + 1, __ATOMIC_RELEASE);
    HS = *s;
    __atomic_store_n(&hs_seq, hs_seq + 1, __ATOMIC_RELEASE);
}
void vcomp_get_host_state(vcomp_host_state *out) {
    for (int i = 0; i < 100; i++) {
        uint32_t a = __atomic_load_n(&hs_seq, __ATOMIC_ACQUIRE);
        if (a & 1u) continue;
        *out = HS;
        if (__atomic_load_n(&hs_seq, __ATOMIC_ACQUIRE) == a) return;
    }
    *out = HS;
}

static vcomp_midi_fn midi_fn;
static void *midi_user;
void vcomp_set_midi_callback(vcomp_midi_fn fn, void *user) {
    midi_user = user;
    __atomic_store_n(&midi_fn, fn, __ATOMIC_RELEASE);
}

void vcomp_clear_midi_callback(void *user) {
    if (midi_user == user) __atomic_store_n(&midi_fn, (vcomp_midi_fn)0, __ATOMIC_RELEASE);
}

static vcomp_clock_fn clock_fn;
static void *clock_user;
void vcomp_set_clock_callback(vcomp_clock_fn fn, void *user) {
    clock_user = user;
    __atomic_store_n(&clock_fn, fn, __ATOMIC_RELEASE);
}
void vcomp_clear_clock_callback(void *user) {
    if (clock_user == user) __atomic_store_n(&clock_fn, (vcomp_clock_fn)0, __ATOMIC_RELEASE);
}
uint64_t vcomp_now_us(void) { return cipc_now_us(); }

/* counters of the host's MIDI and clock: written by the pump thread only, read (racily, they are only numbers for a log) by another */
static vcomp_midi_stats MS;
static vcg_t clockgen;
void vcomp_get_midi_stats(vcomp_midi_stats *out) {
    *out = MS;
    out->midi_cb = __atomic_load_n(&midi_fn, __ATOMIC_ACQUIRE) != 0;
    out->clock_cb = __atomic_load_n(&clock_fn, __ATOMIC_ACQUIRE) != 0;
}

static vcomp_block_fn block_fn;
static void *block_user;
void vcomp_set_block_callback(vcomp_block_fn fn, void *user) {
    block_user = user;
    __atomic_store_n(&block_fn, fn, __ATOMIC_RELEASE);
}

void vcomp_set_state(int state) {
    if (!mapped) return;
    /* "starting" never takes back "ready" or "running": the audio start (READY) can come before main asks for STARTING, and the plug-in sends blocks only from READY on */
    if (state == CIPC_ST_STARTING && cipc_load(&C.sh->comp_state) >= CIPC_ST_READY && cipc_load(&C.sh->comp_state) != CIPC_ST_FAILED && cipc_load(&C.sh->comp_state) != CIPC_ST_STOPPED) return;
    cipc_store(&C.sh->comp_state, (uint64_t)state);
}
void vcomp_set_text(const char *text) {
    if (mapped) cipc_set_text(&C, text);
}
/* P2h: the plug-in's button "Show or hide the norns window" (a counter), and whether the window is hidden (for the plug-in's window) */
uint64_t vcomp_show_seq(void) {
    return mapped ? cipc_load(&C.sh->plug_show_seq) : 0;
}
void vcomp_set_window_hidden(int hidden) {
    if (mapped) cipc_store(&C.sh->comp_win_hidden, hidden ? 1u : 0u);
}
void vcomp_set_engine(int state, const char *text, unsigned ms) {
    if (!mapped) return;
    if (text) cipc_set_engine_text(&C, text);
    if (state == CIPC_EN_UP) cipc_store(&C.sh->comp_engine_ms, ms);
    cipc_store(&C.sh->comp_engine, (uint64_t)state);
}
/* P2b: real grids and arcs of this instance (companion_host.h) */
int vcomp_dev_wanted(char *buf, size_t n) {
    if (!mapped || !cipc_load(&C.sh->want_dev_set)) return 0;
    snprintf(buf, n, "%s", C.sh->want_dev);
    return 1;
}
/* P2c: the project's snapshot of this instance's settings. Asked for in vcomp_engine_prepare(), before the audio backend opens the shared memory: it is opened here (the plug-in made it before it started this program) */
const char *vcomp_snap_wanted(void) {
    if (!is_companion) return NULL;
    if (!mapped) {
        if (cipc_guest_open(&C, shm_name, 5000) != 0) return NULL;
        mapped = 1;
    }
    return cipc_load(&C.sh->want_snap_set) ? C.sh->want_snap : NULL;
}
void vcomp_snap_put(const char *text) {
    if (mapped && text && strlen(text) < CIPC_SNAP) cipc_text_put(&C.sh->have_snap_seq, C.sh->have_snap, CIPC_SNAP, text);
}
void vcomp_dev_set_choice(const char *text) {
    if (mapped) cipc_text_put(&C.sh->have_dev_seq, C.sh->have_dev, CIPC_DEVTEXT, text);
}
void vcomp_dev_set_status(const char *text) {
    if (mapped) cipc_text_put(&C.sh->comp_dev_text_seq, C.sh->comp_dev_text, CIPC_DEVTEXT, text);
}
static void (*stop_hook)(void);
void vcomp_set_stop_hook(void (*fn)(void)) { stop_hook = fn; }

int vcomp_get_engine(void) { return mapped ? (int)cipc_load(&C.sh->comp_engine) : 0; }
void vcomp_set_engine_frames(unsigned frames) {
    if (mapped) cipc_store(&C.sh->comp_engine_frames, frames);
}

/* ---- the pump ---- */
static vaud_callback cb;
static void *cb_user;
static unsigned period;
static volatile int running, stop_pump;
static int (*exit_fn)(int);
#ifdef _WIN32
static HANDLE thread;
#else
static pthread_t thread;
#endif

static float carry[2 * (CHUNK_MAX + 8192)]; /* interleaved: what crone made but the host has not asked for yet */
static unsigned carry_n;

/* P2h, Push encoder feel, step 1: a MEASUREMENT, log only. How the host's controller messages (0xB0) are spread over the host blocks: Live gives the MIDI of one block together, and run_block hands them to norns in one loop.
 * Every 5 seconds in which a controller message came, one line in norns.log: the blocks with controller messages, how many held two or more, the most in one block, the block sizes, and the widest spread (in frames,
 * from the events' own sample offsets) between the first and the last controller message of one block. It changes nothing a script or norns sees. */
static struct {
    uint64_t start_us;
    uint32_t cc_total, blocks_cc, blocks_multi, max_in_block, fmin, fmax, max_spread;
} PM;
static void pm_block(const cipc_desc *d, const cipc_midi *ev) {
    uint32_t n = 0, lo = 0xffffffffu, hi = 0;
    for (uint32_t i = 0; i < d->midi_count; i++) {
        if ((ev[i].status & 0xf0) != 0xb0) continue;
        n++;
        if (ev[i].offset < lo) lo = ev[i].offset;
        if (ev[i].offset > hi) hi = ev[i].offset;
    }
    if (n == 0) return;
    if (PM.start_us == 0) PM.start_us = cipc_now_us();
    PM.cc_total += n;
    PM.blocks_cc++;
    if (n >= 2) PM.blocks_multi++;
    if (n > PM.max_in_block) PM.max_in_block = n;
    if (PM.fmin == 0 || d->frames < PM.fmin) PM.fmin = d->frames;
    if (d->frames > PM.fmax) PM.fmax = d->frames;
    if (hi - lo > PM.max_spread) PM.max_spread = hi - lo;
}
static void pm_report(uint64_t now) {
    if (PM.start_us == 0 || now - PM.start_us < 5000000ull) return;
    fprintf(stderr, "companion: push-measure: %u controller messages in %u host blocks; %u blocks held two or more; the most in one block %u; block size %u to %u frames; widest spread inside one block %u frames (%.1f ms at 48 kHz)\n",
            PM.cc_total, PM.blocks_cc, PM.blocks_multi, PM.max_in_block, PM.fmin, PM.fmax, PM.max_spread, PM.max_spread * 1000.0 / 48000.0);
    fflush(stderr);
    memset(&PM, 0, sizeof PM);
}

static void run_block(const cipc_desc *d, const cipc_midi *ev) {
    static float outL[CIPC_MAX_BLOCK], outR[CIPC_MAX_BLOCK], tmp[2 * CHUNK_MAX];
    unsigned n = d->frames > CIPC_MAX_BLOCK ? CIPC_MAX_BLOCK : d->frames;
    vcomp_midi_fn mf = __atomic_load_n(&midi_fn, __ATOMIC_ACQUIRE);
    pm_block(d, ev); /* (P2h, the measurement above: it only counts) */
    for (uint32_t i = 0; i < d->midi_count; i++) {
        uint8_t b[3] = {ev[i].status, ev[i].d1, ev[i].d2};
        int len = (b[0] >= 0xC0 && b[0] < 0xE0) ? 2 : 3; /* program change and channel pressure have one data byte */
        b[1] &= 0x7f; /* a data byte is never above 127: one that is would be read as the start of the next message */
        b[2] &= 0x7f;
        cipc_add(&C.sh->comp_midi_in, 1);
        cipc_store(&C.sh->obs_last_midi, (uint64_t)b[0] | ((uint64_t)b[1] << 8) | ((uint64_t)b[2] << 16));
        switch (b[0] & 0xf0) {
        case 0x90: if (b[2]) { MS.note_on++; cipc_add(&C.sh->comp_midi_notes_on, 1); } else { MS.note_off++; cipc_add(&C.sh->comp_midi_notes_off, 1); } break;
        case 0x80: MS.note_off++; cipc_add(&C.sh->comp_midi_notes_off, 1); break;
        case 0xa0: MS.pressure++; cipc_add(&C.sh->comp_midi_pressure, 1); break;
        case 0xb0: MS.ctrl++; cipc_add(&C.sh->comp_midi_ctrl, 1); break;
        default: MS.other++; break;
        }
        if (mf) {
            mf(b, len, midi_user);
            MS.delivered++;
            cipc_add(&C.sh->comp_midi_delivered, 1);
        } else {
            MS.nodev++; /* norns has not opened the device (yet): the event is lost, and it is counted so that nobody has to guess */
            cipc_add(&C.sh->comp_midi_nodev, 1);
        }
    }
    /* the host's tempo and transport as MIDI clock (a host that gives no position gives no clock) */
    if (d->flags & CIPC_F_POS || !(d->flags & CIPC_F_PLAYING)) {
        vcg_event ce[256];
        unsigned n0 = d->frames > CIPC_MAX_BLOCK ? CIPC_MAX_BLOCK : d->frames;
        int nc = vcg_block(&clockgen, d->tempo, d->ppq, d->flags, n0, c_rate, ce, 256);
        vcomp_clock_fn cf = __atomic_load_n(&clock_fn, __ATOMIC_ACQUIRE);
        for (int i = 0; i < nc; i++) {
            uint64_t t = d->host_time_us + (uint64_t)((double)ce[i].frame * 1e6 / (double)c_rate);
            switch (ce[i].kind) {
            case VCG_TICK: MS.ticks++; cipc_add(&C.sh->comp_clock_ticks, 1); break;
            case VCG_START: MS.starts++; cipc_add(&C.sh->comp_clock_starts, 1); break;
            case VCG_CONTINUE: MS.continues++; break;
            case VCG_STOP: MS.stops++; cipc_add(&C.sh->comp_clock_stops, 1); break;
            case VCG_SPP: MS.spps++; cipc_add(&C.sh->comp_clock_spps, 1); break;
            }
            if (cf) cf(ce[i].kind, ce[i].spp, t, clock_user);
            else {
                MS.clock_nodev++;
                cipc_add(&C.sh->comp_clock_nodev, 1);
            }
        }
        MS.resyncs = clockgen.resyncs;
    }
    {   /* P2a: what this instance's grids and arcs do (one look in 16 blocks is plenty for a window that shows it) */
        static unsigned dev_tick;
        if ((dev_tick++ & 15u) == 0) {
            cdev_stats ds;
            cdev_snapshot(&ds);
            cipc_store(&C.sh->comp_dev_vgrid, ds.virt_grid_size);
            cipc_store(&C.sh->comp_dev_varc, ds.virt_arc_rings);
            cipc_store(&C.sh->comp_dev_real, (uint64_t)ds.real_grids + ds.real_arcs);
            cipc_store(&C.sh->comp_dev_grid_in, ds.grid_in);
            cipc_store(&C.sh->comp_dev_grid_leds, ds.grid_leds);
            cipc_store(&C.sh->comp_dev_arc_in, ds.arc_in);
            cipc_store(&C.sh->comp_dev_arc_leds, ds.arc_leds);
        }
    }
    vcomp_host_state hs;
    hs.tempo = d->tempo;
    hs.ppq = d->ppq;
    hs.flags = d->flags;
    hs.host_time_us = d->host_time_us;
    hs.frames = n;
    hs.rate = c_rate;
    hs.block_no = d->block_no;
    hs.blocks = cipc_load(&C.sh->comp_blocks) + 1;
    hs_write(&hs);
    vcomp_block_fn bf = __atomic_load_n(&block_fn, __ATOMIC_ACQUIRE);
    if (bf) bf(&hs, block_user);
    C.sh->obs_tempo = d->tempo;
    C.sh->obs_ppq = d->ppq;
    cipc_store(&C.sh->obs_flags, d->flags);
    if (d->flags & CIPC_F_JUMP) cipc_add(&C.sh->obs_jumps, 1);
    while (carry_n < n) { /* run crone in whole engine blocks */
        unsigned k = period;
        memset(tmp, 0, sizeof(float) * 2 * k);
        if (cb) cb(NULL, tmp, k, cb_user);
        memcpy(carry + 2 * (size_t)carry_n, tmp, sizeof(float) * 2 * k);
        carry_n += k;
    }
    for (unsigned i = 0; i < n; i++) {
        outL[i] = carry[2 * i];
        outR[i] = carry[2 * i + 1];
    }
    carry_n -= n;
    memmove(carry, carry + 2 * (size_t)n, sizeof(float) * 2 * (size_t)carry_n);
    cipc_comp_push_audio(&C, outL, outR, n);
    if (cipc_add(&C.sh->comp_blocks, 1) == 1) { /* the first host block: from here on the plug-in shows RUNNING */
        cipc_set_text(&C, "Verdandi is running");
        cipc_store(&C.sh->comp_state, CIPC_ST_RUNNING);
    }
    cipc_add(&C.sh->comp_frames, n);
}

static void pump_loop(void) {
    vcg_init(&clockgen);
    static cipc_midi ev[256];
    cipc_desc d;
    memset(&d, 0, sizeof d);
    uint64_t hb_seen = cipc_load(&C.sh->plug_heartbeat);
    uint64_t hb_at = cipc_now_us();
    while (!stop_pump) {
        int r = cipc_comp_next(&C, 20, &d, ev, 256);
        uint64_t now = cipc_now_us();
        cipc_add(&C.sh->comp_heartbeat, 1);
        pm_report(now);
        uint64_t hb = cipc_load(&C.sh->plug_heartbeat);
        if (hb != hb_seen) {
            hb_seen = hb;
            hb_at = now;
        } else if (now - hb_at > 6000000ull) { /* the plug-in's supervisor is silent: the DAW is gone */
            cipc_set_text(&C, "the plug-in is gone: Verdandi ends");
            cipc_store(&C.sh->comp_state, CIPC_ST_STOPPED);
            break;
        }
        if (r < 0) {
            cipc_store(&C.sh->comp_state, CIPC_ST_STOPPED);
            break;
        }
        if (r == 0) continue;
        run_block(&d, ev);
    }
    running = 0;
    if (stop_hook) stop_hook(); /* P2b: the real grids and arcs are let go (LEDs off, claims given up) before the process ends */
    if (exit_fn) exit_fn(0);
}

#ifdef _WIN32
static DWORD WINAPI pump_main(LPVOID p) {
    (void)p;
    pump_loop();
    return 0;
}
#else
static void *pump_main(void *p) {
    (void)p;
    pump_loop();
    return NULL;
}
#endif

/* the companion's main sets it to its own exit (verdandi_win_exit on Windows) */
void vcomp_set_exit(int (*fn)(int)) { exit_fn = fn; }

/* ---- the backend ---- */
static int be_list(vaud_device *out, int max) {
    if (max < 1) return 0;
    memset(&out[0], 0, sizeof out[0]);
    snprintf(out[0].uid, sizeof out[0].uid, "pump:host");
    snprintf(out[0].name, sizeof out[0].name, "Verdandi plug-in");
    snprintf(out[0].api, sizeof out[0].api, "PLUGIN");
    out[0].is_default = 1;
    out[0].out_channels = 2;
    out[0].in_channels = 0;
    out[0].default_rate = c_rate;
    return 1;
}

static vaud_error be_open(const vaud_open_req *req, vaud_callback c, void *user, vaud_opened *res, char *err, size_t errn) {
    if (!mapped) {
        if (cipc_guest_open(&C, shm_name, 5000) != 0) {
            snprintf(err, errn, "cannot open the plug-in's shared memory %s", shm_name);
            return VAUD_NOT_FOUND;
        }
        mapped = 1;
    }
    cb = c;
    cb_user = user;
    period = req->frames ? req->frames : 256;
    if (period > CHUNK_MAX) period = CHUNK_MAX;
    memset(res, 0, sizeof *res);
    snprintf(res->device_name, sizeof res->device_name, "Verdandi plug-in (host blocks)");
    snprintf(res->host_api, sizeof res->host_api, "plug-in pump");
    res->rate = c_rate;
    res->frames = period;
    res->host_frames = 0;
    res->device_rate = c_rate;
    vcomp_set_engine_frames(2 * period);
    return VAUD_OK;
}

static int be_start(char *err, size_t errn) {
    if (!mapped) {
        snprintf(err, errn, "not open");
        return 1;
    }
    if (running) return 0;
    stop_pump = 0;
    running = 1;
#ifdef _WIN32
    thread = CreateThread(NULL, 0, pump_main, NULL, 0, NULL);
    if (!thread) {
#else
    if (pthread_create(&thread, NULL, pump_main, NULL) != 0) {
#endif
        running = 0;
        snprintf(err, errn, "cannot start the pump thread");
        return 1;
    }
#ifdef _WIN32
    SetThreadPriority(thread, THREAD_PRIORITY_TIME_CRITICAL);
#endif
    cipc_set_text(&C, "norns is up, the sound engine is starting");
    cipc_store(&C.sh->comp_state, CIPC_ST_READY);
    return 0;
}

static void be_close(void) {
    if (!running) return;
    stop_pump = 1;
#ifdef _WIN32
    if (thread) {
        WaitForSingleObject(thread, 2000);
        CloseHandle(thread);
        thread = NULL;
    }
#else
    pthread_join(thread, NULL);
#endif
    running = 0;
}

static int be_open_sys(unsigned rate, unsigned frames, char *name, size_t namen, char *err, size_t errn) {
    (void)rate; (void)frames; (void)name; (void)namen;
    snprintf(err, errn, "no system sound in the plug-in");
    return 1;
}
static void be_close_sys(void) {}
static void be_describe(char *out, size_t n) { snprintf(out, n, "plug-in pump (norns-companion): no sound card, no ASIO, no WASAPI; host blocks through shared memory %s", shm_name); }

const vaud_backend vaud_backend_pump = {
    "pump", be_list, be_open, be_start, be_close, be_open_sys, be_close_sys, be_describe, 0, NULL, NULL, NULL,
};
