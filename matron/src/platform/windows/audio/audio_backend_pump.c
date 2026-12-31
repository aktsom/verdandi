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
#include <sched.h>
#endif

#define CHUNK_MAX 4096
#include "voice_tap.h" /* crone/src (version 11): the voices tap */
vtap_t g_vtap;          /* (the one definition: crone's SoftcutClient.cpp, audio_device.c and this file share it; all of them in the plug-in's companion only) */

static cipc_t C;
static int is_companion, mapped;
static char shm_name[200];
static unsigned c_rate = 48000, c_max_block = 1024, c_instance, c_port_base;
static uint32_t c_id;

static void mismatch_exit(void);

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
uint64_t vcomp_panic_seq(void) {
    return mapped ? cipc_load(&C.sh->plug_panic_seq) : 0;
}
/* version 16: norns fired the panic itself (PARAMS > MIDI PANIC, a mapped controller): the plug-in touches its host parameter "MIDI panic" so that Live lists it in Configure */
void vcomp_panic_touch(void) {
    if (mapped) cipc_add(&C.sh->comp_panic_seq, 1);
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
        if (cipc_guest_open(&C, shm_name, 5000) != 0) {
            if (C.why == CIPC_WHY_VERSION || C.why == CIPC_WHY_SIZE) mismatch_exit();
            return NULL;
        }
        mapped = 1;
    }
    return cipc_load(&C.sh->want_snap_set) ? C.sh->want_snap : NULL;
}
void vcomp_snap_put(const char *text) {
    if (mapped && text && strlen(text) < CIPC_SNAP) cipc_text_put(&C.sh->have_snap_seq, C.sh->have_snap, CIPC_SNAP, text);
}
/* version 13 (LIVE MAP, the SINGLE plug-in only; companion_host.h). Called from norns' Lua thread. The map text is the project's (want) and norns' own (have); values and touches travel in the rings and
   fields of companion_ipc.h */
int vcomp_lmap_cap(void) {
    return (mapped && cipc_load(&C.sh->plug_lmap_cap)) ? 1 : 0;
}
const char *vcomp_lmap_wanted(void) {
    return (mapped && cipc_load(&C.sh->want_lmap_set)) ? C.sh->want_lmap : NULL;
}
void vcomp_lmap_put(const char *text) {
    if (mapped && text && strlen(text) < CIPC_LMAP) cipc_text_put(&C.sh->have_lmap_seq, C.sh->have_lmap, CIPC_LMAP, text);
}
int vcomp_lmap_value(unsigned slot, float value) { /* slot 0..127: norns changed a mapped parameter; the plug-in gives it to the host */
    if (!mapped || slot > (unsigned)CIPC_LM_SLOTS) return -1; /* slot 128 = the "norns is ready" mark */
    return cipc_lm_push_out(&C, slot, value);
}
unsigned vcomp_lmap_poll(unsigned *slots, float *values, unsigned max) { /* the values the host changed since the last call (oldest first) */
    cipc_lm_ev ev[256];
    unsigned n = 0;
    if (!mapped) return 0;
    cipc_add(&C.sh->lm_polls, 1); /* norns' tick is running (the plug-in's window shows the count) */
    while (n < max) {
        unsigned want = max - n < 256u ? max - n : 256u;
        unsigned got = cipc_lm_pop_in(&C, ev, want);
        for (unsigned i = 0; i < got; i++) {
            slots[n + i] = ev[i].slot;
            values[n + i] = ev[i].value;
        }
        n += got;
        if (got < want) break;
    }
    return n;
}
unsigned long long vcomp_lmap_touch(unsigned long long lo, unsigned long long hi) { /* slots 1..64 are the bits of lo, 65..128 of hi; returns the request's number (the plug-in answers with it) */
    if (!mapped) return 0;
    cipc_store(&C.sh->lm_touch_mask[0], lo);
    cipc_store(&C.sh->lm_touch_mask[1], hi);
    return (unsigned long long)cipc_add(&C.sh->lm_touch_seq, 1);
}
void vcomp_lmap_touch_state(unsigned long long *ack, unsigned long long *asked, unsigned long long *ok, unsigned long long *echo, unsigned long long *blocked) {
    if (!mapped) {
        *ack = *asked = *ok = *echo = *blocked = 0;
        return;
    }
    *ack = cipc_load(&C.sh->plug_lm_ack);
    *asked = cipc_load(&C.sh->plug_lm_asked);
    *ok = cipc_load(&C.sh->plug_lm_ok);
    *echo = cipc_load(&C.sh->plug_lm_echo);
    *blocked = cipc_load(&C.sh->plug_lm_blocked);
}
void vcomp_dev_set_choice(const char *text) {
    if (mapped) cipc_text_put(&C.sh->have_dev_seq, C.sh->have_dev, CIPC_DEVTEXT, text);
}
void vcomp_dev_set_status(const char *text) {
    if (mapped) cipc_text_put(&C.sh->comp_dev_text_seq, C.sh->comp_dev_text, CIPC_DEVTEXT, text);
}
/* P2o: the gate of the Push port (companion_host.h) */
int vcomp_push_pass(void) {
    return mapped ? cipc_load(&C.sh->plug_push_pass) != 0 : 1;
}
static volatile long push_readers;
void vcomp_push_readers(int delta) {
    long v = __atomic_add_fetch(&push_readers, delta, __ATOMIC_ACQ_REL);
    if (mapped) cipc_store(&C.sh->comp_push_reader, (uint64_t)(v < 0 ? 0 : v));
}
void vcomp_push_counts(unsigned long long dropped, unsigned long long replayed) {
    if (!mapped) return;
    cipc_store(&C.sh->comp_push_reader, (uint64_t)(__atomic_load_n(&push_readers, __ATOMIC_ACQUIRE) < 0 ? 0 : __atomic_load_n(&push_readers, __ATOMIC_ACQUIRE)));
    cipc_store(&C.sh->comp_push_dropped, dropped);
    cipc_store(&C.sh->comp_push_replayed, replayed);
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

/* P2v: the plug-in's shared memory is from another version of the protocol (a plug-in and a norns-companion.exe from different zips): say so in plain words and end with the exit code the plug-in knows (CIPC_EXIT_VERSION),
 * so that its window tells the owner what to do instead of the program being started again and again. Nothing is read from a memory whose layout is not this program's */
static void mismatch_exit(void) {
    char buf[400];
    fprintf(stderr, "companion: %s\n", cipc_why_text(&C, buf, sizeof buf));
    fflush(stderr);
    if (exit_fn) exit_fn(CIPC_EXIT_VERSION);
    exit(CIPC_EXIT_VERSION);
}

#ifdef _WIN32
static HANDLE thread;
#else
static pthread_t thread;
#endif

/* version 11 (voice outputs of the SINGLE plug-in): softcut's six voices, in step with `carry` (the same frames, so they leave with exactly the main output's latency) */
static float vcarry[VTAP_VOICES][CHUNK_MAX + 8192];
static float carry[2 * (CHUNK_MAX + 8192)]; /* interleaved: what crone made but the host has not asked for yet */
static unsigned carry_n;
/* S3: the Sidechain's frames, interleaved, in the order of the host blocks. The engine runs ahead of the host by up to one chunk (it makes `carry`), so the input is read one chunk late: the queue starts with one
 * chunk of silence and never runs dry (the engine has taken at most one chunk more than the host has given). */
static float in_carry[2 * (CHUNK_MAX + 8192)];
static unsigned in_carry_n;

/* P2h/P2i, Push encoder feel. Norns' time-based encoder acceleration (x6 under 5 ms between two turns of one knob, x4 under 10, x3 under 20, x2 under 30) reads the clock at the moment a message reaches Lua. Live hands
 * the MIDI of a block over together, and Live itself calls the plug-in in bursts, so messages that were spaced in real time arrived (almost) at once: knobs jumped. P2i: the controllers (0xB0) of the host feed
 * get their time inside the host's block timeline (the frames of all blocks so far + the event's sample offset) and are handed to norns at that time (plus a small fixed delay), through the port's delayed push.
 * The timeline is anchored to the clock by the block that is the latest against it (a jitter buffer that follows: it falls by 0.1 % of the time, and starts over if a block comes more than 30 ms earlier than the timeline says).
 * Only controllers are delayed; notes, program changes, pitch bend and the rest go at once as before. VERDANDI_HOST_CC_PACE_US: the fixed delay in microseconds, default 3000, 0 = no pacing (the P2h behaviour), at most 20000.
 * The stats of the log line (norns.log, every 5 s while controllers come): for one controller number, the gap to the previous message as norns would have seen it without pacing ("before": the arrival) and with it ("after":
 * the time it is handed over); how many of them are under 5 ms, and the smallest. */
typedef struct {
    int have;
    double base_us;      /* the timeline's offset to the clock: clock time of frame 0 of the timeline */
    uint64_t cum;        /* frames of the blocks before this one */
    double last_due_us;  /* the last due time handed out (never goes back) */
} vcomp_pace;
static vcomp_pace PACE;
static double pace_fixed_us = -1;
static int push_trace = -1; /* P2j: VERDANDI_PUSH_TRACE=1: one line per host controller message (norns.log, capped like the other logs) */
static int trace_on(void) {
    if (push_trace < 0) {
        const char *e = getenv("VERDANDI_PUSH_TRACE");
        push_trace = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return push_trace;
}
static double pace_delay_us; /* of the event being handed over: read by the callback through vcomp_midi_event_delay_us() */
double vcomp_midi_event_delay_us(void) { return pace_delay_us; }

static double pace_setting(void) {
    if (pace_fixed_us < 0) {
        pace_fixed_us = 3000;
        const char *e = getenv("VERDANDI_HOST_CC_PACE_US");
        if (e && *e) {
            double v = atof(e);
            pace_fixed_us = v < 0 ? 0 : v > 20000 ? 20000 : v;
        }
    }
    return pace_fixed_us;
}
/* a block comes: where is its start on the timeline (call once per block, before its events) */
static void pace_block(vcomp_pace *P, uint64_t host_time_us, unsigned frames, unsigned rate) {
    double lag = (double)host_time_us - (double)P->cum * 1e6 / (double)rate; /* the clock time at which frame 0 of the timeline would have to start for this block to be on time */
    double blk = (double)frames * 1e6 / (double)rate;
    if (!P->have || lag > P->base_us || P->base_us - lag > 30000.0) P->base_us = lag;
    else P->base_us -= blk * 0.001;
    P->have = 1;
    (void)blk;
}
/* the delay (microseconds from `now_us`) of an event at `offset` frames into the block that starts after P->cum frames; call pace_block first. fixed_us = 0: no pacing */
static double pace_event(vcomp_pace *P, unsigned offset, unsigned rate, double fixed_us, double now_us) {
    if (fixed_us <= 0) return 0;
    double due = P->base_us + ((double)P->cum + (double)offset) * 1e6 / (double)rate + fixed_us;
    if (due < P->last_due_us) due = P->last_due_us;
    if (due < now_us) due = now_us;
    if (due - now_us > 30000.0) due = now_us + 30000.0;
    P->last_due_us = due;
    return due - now_us;
}

static struct {
    uint64_t start_us;
    uint32_t cc_total, blocks_cc, blocks_multi, max_in_block, fmin, fmax, max_spread;
    uint32_t gaps, gaps_before_lt5, gaps_after_lt5;
    double min_before_us, min_after_us, max_delay_us, sum_delay_us;
    double last_arr[128], last_due[128];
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
/* one controller message: arrival and due time, for the gaps of the same controller number */
static void pm_gap(unsigned cc, double arr_us, double due_us) {
    cc &= 0x7f;
    double dd = due_us - arr_us;
    if (dd > PM.max_delay_us) PM.max_delay_us = dd;
    PM.sum_delay_us += dd;
    if (PM.last_arr[cc] > 0) {
        double gb = arr_us - PM.last_arr[cc], ga = due_us - PM.last_due[cc];
        PM.gaps++;
        if (gb < 5000.0) PM.gaps_before_lt5++;
        if (ga < 5000.0) PM.gaps_after_lt5++;
        if (PM.gaps == 1 || gb < PM.min_before_us) PM.min_before_us = gb;
        if (PM.gaps == 1 || ga < PM.min_after_us) PM.min_after_us = ga;
    }
    PM.last_arr[cc] = arr_us;
    PM.last_due[cc] = due_us;
}
static void pm_report(uint64_t now) {
    if (PM.start_us == 0 || now - PM.start_us < 5000000ull) return;
    fprintf(stderr, "companion: push-measure: %u controller messages in %u host blocks; %u blocks held two or more; the most in one block %u; block size %u to %u frames; widest spread inside one block %u frames (%.1f ms at %u Hz)\n",
            PM.cc_total, PM.blocks_cc, PM.blocks_multi, PM.max_in_block, PM.fmin, PM.fmax, PM.max_spread, PM.max_spread * 1000.0 / (double)c_rate, c_rate);
    fprintf(stderr, "companion: push-pace: delay setting %.0f us (%s); same-knob gaps %u: under 5 ms before pacing %u, after pacing %u; smallest gap before %.0f us, after %.0f us; mean delay %.0f us, largest %.0f us\n",
            pace_setting(), pace_setting() > 0 ? "on" : "OFF", PM.gaps, PM.gaps_before_lt5, PM.gaps_after_lt5, PM.min_before_us, PM.min_after_us,
            PM.cc_total ? PM.sum_delay_us / PM.cc_total : 0.0, PM.max_delay_us);
    fflush(stderr);
    memset(&PM, 0, sizeof PM);
}

/* ---- P2v: MIDI out. What a script or mod sends to the device "Verdandi host" is turned into channel messages (note on / off, pitch bend, channel and polyphonic pressure, program change, controllers) and queued in the
 * shared memory for the plug-in, which puts them into the host's blocks. No clock, start, stop, continue, active sensing, reset or system exclusive goes out: they are counted as ignored. The notes that are on and the
 * channels whose sustain pedal is down are tracked here, so that a script that stops, or a device that is switched off, lets them go (vcomp_host_midi_flush). The plug-in tracks what it really sent too (it ends hanging
 * notes when the host deactivates it). Callers: norns' Lua thread (_norns.midi_send), the device layer (switch off, close), the monitor thread (a switch made in another program); a tiny spin lock keeps them apart */
static volatile int out_lock;
static volatile int out_off;                 /* 1: the device is switched off: sends do nothing */
static uint32_t out_held[16][4];             /* per channel: bit n = note n is on */
static uint16_t out_sustain;                 /* bit c = the sustain pedal of channel c is down */
static uint64_t out_ignored_rt, out_ignored_other;
static void out_acquire(void) {
    while (__atomic_exchange_n(&out_lock, 1, __ATOMIC_ACQUIRE)) {
#ifdef _WIN32
        Sleep(0);
#else
        sched_yield();
#endif
    }
}
static void out_release(void) { __atomic_store_n(&out_lock, 0, __ATOMIC_RELEASE); }

/* (lock held) one channel message into the ring and into the tracking. returns 1 queued, 0 not */
static int out_emit(uint8_t status, uint8_t d1, uint8_t d2) {
    const unsigned ch = status & 0x0f;
    const uint8_t kind = status & 0xf0;
    if (kind == 0x90 && d2 == 0) { status = (uint8_t)(0x80 | ch); } /* a note on with velocity 0 is a note off */
    if (cipc_comp_push_out(&C, status, d1, d2, cipc_now_us()) != 0) return 0; /* the ring is full: counted by cipc; the note is not tracked, because it did not go */
    if ((status & 0xf0) == 0x90) out_held[ch][d1 >> 5] |= 1u << (d1 & 31);
    else if ((status & 0xf0) == 0x80) out_held[ch][d1 >> 5] &= ~(1u << (d1 & 31));
    else if (kind == 0xb0) {
        if (d1 == 64) { if (d2 >= 64) out_sustain |= (uint16_t)(1u << ch); else out_sustain &= (uint16_t)~(1u << ch); }
        else if (d1 == 123 || d1 == 120) memset(out_held[ch], 0, sizeof out_held[ch]); /* all notes off / all sound off: the receiver lets everything go */
    }
    return 1;
}

/* (lock held) lets go of every note that is on and every sustain pedal that is down. returns the number of messages made */
static unsigned out_flush_locked(void) {
    unsigned made = 0;
    for (unsigned ch = 0; ch < 16; ch++) {
        for (unsigned n = 0; n < 128; n++) {
            if (!(out_held[ch][n >> 5] & (1u << (n & 31)))) continue;
            if (cipc_comp_push_out(&C, (uint8_t)(0x80 | ch), (uint8_t)n, 0, cipc_now_us()) == 0) made++;
            out_held[ch][n >> 5] &= ~(1u << (n & 31)); /* (a note off that did not fit is lost: counted as dropped; the plug-in's own tracking lets the note go when the host deactivates it) */
        }
        if (out_sustain & (1u << ch)) {
            if (cipc_comp_push_out(&C, (uint8_t)(0xb0 | ch), 64, 0, cipc_now_us()) == 0) made++;
            out_sustain &= (uint16_t)~(1u << ch);
        }
    }
    return made;
}

int vcomp_host_midi_out(const uint8_t *data, size_t n) {
    if (!mapped || !data || n == 0) return -1;
    if (__atomic_load_n(&out_off, __ATOMIC_ACQUIRE)) {
        cipc_add(&C.sh->comp_out_off, 1);
        return -1;
    }
    size_t i = 0;
    uint8_t run = 0;
    out_acquire();
    while (i < n) {
        const uint8_t b = data[i];
        if (b >= 0xf8) { out_ignored_rt++; i++; continue; }            /* clock, start, continue, stop, active sensing, reset: not sent */
        if (b == 0xf0) {                                                /* system exclusive: not sent */
            while (i < n && data[i] != 0xf7) i++;
            i++;
            run = 0;
            out_ignored_other++;
            continue;
        }
        if (b >= 0xf1) {                                                /* the other system messages: not sent */
            i += (b == 0xf1 || b == 0xf3) ? 2 : (b == 0xf2 ? 3 : 1);
            run = 0;
            out_ignored_other++;
            continue;
        }
        uint8_t st;
        if (b & 0x80) { st = b; run = b; i++; }
        else if (run) st = run;                                         /* running status */
        else { i++; continue; }
        const size_t len = ((st & 0xf0) == 0xc0 || (st & 0xf0) == 0xd0) ? 1 : 2;
        if (i + len > n) break;                                          /* cut short: dropped */
        const uint8_t d1 = data[i] & 0x7f, d2 = len == 2 ? (data[i + 1] & 0x7f) : 0;
        i += len;
        out_emit(st, d1, d2);
    }
    out_release();
    return (int)n;
}

unsigned vcomp_host_midi_flush(void) {
    if (!mapped) return 0;
    out_acquire();
    unsigned made = out_flush_locked();
    out_release();
    if (made) cipc_add(&C.sh->comp_out_flushes, made);
    return made;
}

/* the switch of the device "Verdandi host" (SYSTEM > DEVICES > MIDI): off = sends do nothing, and what is hanging is let go first. Called again with the same value: nothing happens */
void vcomp_host_out_gate(int off) {
    off = off ? 1 : 0;
    if (__atomic_load_n(&out_off, __ATOMIC_ACQUIRE) == off) return;
    __atomic_store_n(&out_off, off, __ATOMIC_RELEASE); /* first: a send that comes now is refused; one that is being made holds the lock and is finished before the flush takes it */
    if (off) vcomp_host_midi_flush();
}
int vcomp_host_out_is_off(void) { return __atomic_load_n(&out_off, __ATOMIC_ACQUIRE); }
void vcomp_host_out_counts(uint64_t *ignored_rt, uint64_t *ignored_other) {
    if (ignored_rt) *ignored_rt = out_ignored_rt;
    if (ignored_other) *ignored_other = out_ignored_other;
}

static unsigned last_host_frames; /* P2y: the size of the host's last block, for the read-only AUDIO page (Lua: _norns.companion_audio_host) */
unsigned vcomp_handover(char *range, size_t n, int *sidechain_live) {
    if (!mapped) { snprintf(range, n, "%s", "not known"); if (sidechain_live) *sidechain_live = 0; return 0; }
    const uint64_t ef = cipc_load(&C.sh->comp_engine_frames);
    cipc_handover_range_text(range, n, ef, c_rate);
    if (sidechain_live) *sidechain_live = cipc_load(&C.sh->comp_in_live) ? 1 : 0;
    return cipc_handover_chunk(ef);
}
/* version 11, 12: norns' choice of "voice outputs" (mode 0 main mix, 1 separate, 2 main + out). Called from Lua when the param changes; harmless in a plug-in without voice outputs */
void vcomp_voice_set(int mode) {
    if (mode < 0 || mode > 2) mode = 0;
    g_vtap.mode = mode;
    if (mapped) cipc_store(&C.sh->comp_voice_mode, (uint64_t)mode);
}
/* what the AUDIO page says: 1 if this plug-in has voice outputs, which voices are in use (bits 0..5) and which are taken out of the main mix now */
int vcomp_voice_status(unsigned *inuse, unsigned *taken, int *mode) {
    if (inuse) *inuse = g_vtap.inuse;
    if (taken) *taken = g_vtap.taken;
    if (mode) *mode = g_vtap.mode;
    return (mapped && cipc_load(&C.sh->plug_voice_cap)) ? 1 : 0; /* (the plug-in sets it when it makes the memory, before the companion starts: it is known before Lua loads) */
}
unsigned vcomp_host_block_frames(void) { return __atomic_load_n(&last_host_frames, __ATOMIC_RELAXED); }

static void run_block(const cipc_desc *d, const cipc_midi *ev) {
    static float outL[CIPC_MAX_BLOCK], outR[CIPC_MAX_BLOCK], tmp[2 * CHUNK_MAX];
    unsigned n = d->frames > CIPC_MAX_BLOCK ? CIPC_MAX_BLOCK : d->frames;
    vcomp_midi_fn mf = __atomic_load_n(&midi_fn, __ATOMIC_ACQUIRE);
    __atomic_store_n(&last_host_frames, d->frames, __ATOMIC_RELAXED);
    pm_block(d, ev); /* (P2h, the measurement above: it only counts) */
    const double pace_us = pace_setting();
    pace_block(&PACE, d->host_time_us, d->frames, c_rate);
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
        pace_delay_us = 0;
        if ((b[0] & 0xf0) == 0xb0) {
            double now_us = (double)cipc_now_us();
            pace_delay_us = pace_event(&PACE, ev[i].offset, c_rate, pace_us, now_us);
            pm_gap(b[1], now_us, now_us + pace_delay_us);
            if (trace_on()) {
                static double t_first = -1, t_last[128];
                if (t_first < 0) t_first = now_us;
                unsigned cc = b[1] & 0x7f;
                fprintf(stderr, "companion: push-trace: t=%.3f ms block %llu cc %u value %u (raw %u) offset %u timeline %.3f ms delay %.0f us gap to the last cc %u %.1f ms; %s\n",
                        (now_us - t_first) / 1000.0, (unsigned long long)d->block_no, cc, (unsigned)b[2], (unsigned)ev[i].d2, (unsigned)ev[i].offset,
                        ((double)PACE.cum + (double)ev[i].offset) * 1000.0 / (double)c_rate, pace_delay_us, cc, t_last[cc] > 0 ? (now_us - t_last[cc]) / 1000.0 : -1.0,
                        mf ? (pace_delay_us > 0 ? "held for its time" : "handed over at once") : "NO DEVICE: lost");
                t_last[cc] = now_us;
            }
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
    pace_delay_us = 0;
    PACE.cum += d->frames; /* the timeline goes on by this block (P2i) */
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
    /* version 11: voice outputs: does this plug-in have them, and which voices' outputs are in use in the host (the plug-in writes the mask when Live switches buses) */
    g_vtap.active = cipc_load(&C.sh->plug_voice_cap) ? 1 : 0;
    g_vtap.inuse = (unsigned)cipc_load(&C.sh->plug_voice_mask) & 0x3Fu;
    /* S3: this block's Sidechain frames (CIPC_F_INPUT) or silence, appended to the queue in the order of the blocks */
    {
        static float inL[CIPC_MAX_BLOCK], inR[CIPC_MAX_BLOCK];
        if (d->flags & CIPC_F_INPUT) cipc_comp_pop_input(&C, inL, inR, n);
        else memset(inL, 0, sizeof(float) * n), memset(inR, 0, sizeof(float) * n);
        cipc_store(&C.sh->comp_in_live, (d->flags & CIPC_F_INPUT) ? 1 : 0);
        if (in_carry_n + n > sizeof in_carry / (2 * sizeof(float))) in_carry_n = 0; /* cannot happen (the queue holds more than the engine ever takes ahead); never overrun */
        for (unsigned i = 0; i < n; i++) {
            in_carry[2 * (size_t)(in_carry_n + i)] = inL[i];
            in_carry[2 * (size_t)(in_carry_n + i) + 1] = inR[i];
        }
        in_carry_n += n;
    }
    while (carry_n < n) { /* run crone in whole engine blocks */
        unsigned k = period;
        memset(tmp, 0, sizeof(float) * 2 * k);
        /* S3: the chunk's input: the oldest k frames of the queue (silence if there are none). All zero (no input): NULL, exactly as before this phase */
        const float *inp = NULL;
        static float in_chunk[2 * CHUNK_MAX];
        if (in_carry_n >= k) {
            memcpy(in_chunk, in_carry, sizeof(float) * 2 * k);
            for (unsigned i = 0; i < 2 * k; i++) if (in_chunk[i] != 0.f) { inp = in_chunk; break; }
            in_carry_n -= k;
            memmove(in_carry, in_carry + 2 * (size_t)k, sizeof(float) * 2 * (size_t)in_carry_n);
        }
        if (cb) cb(inp, tmp, k, cb_user);
        memcpy(carry + 2 * (size_t)carry_n, tmp, sizeof(float) * 2 * k);
        if (g_vtap.active) { /* the voices of this chunk, in step with the main pair: audio_device.c re-blocked them through the same fifo, or silence if it did not */
            for (int j = 0; j < VTAP_VOICES; j++) {
                if (g_vtap.out_frames == k) memcpy(vcarry[j] + carry_n, g_vtap.out[j], sizeof(float) * k);
                else memset(vcarry[j] + carry_n, 0, sizeof(float) * k);
            }
            g_vtap.out_frames = 0;
        }
        carry_n += k;
    }
    for (unsigned i = 0; i < n; i++) {
        outL[i] = carry[2 * i];
        outR[i] = carry[2 * i + 1];
    }
    carry_n -= n;
    memmove(carry, carry + 2 * (size_t)n, sizeof(float) * 2 * (size_t)carry_n);
    if (g_vtap.active) {
        static float vout[VTAP_VOICES][CIPC_MAX_BLOCK];
        const float *vp[VTAP_VOICES];
        for (int j = 0; j < VTAP_VOICES; j++) {
            memcpy(vout[j], vcarry[j], sizeof(float) * n);
            memmove(vcarry[j], vcarry[j] + n, sizeof(float) * carry_n);
            vp[j] = vout[j];
        }
        cipc_store(&C.sh->comp_voice_out, g_vtap.taken);
        cipc_comp_push_audio_v(&C, outL, outR, vp, n);
    } else {
        cipc_comp_push_audio(&C, outL, outR, n);
    }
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
            if (C.why == CIPC_WHY_VERSION || C.why == CIPC_WHY_SIZE) mismatch_exit();
            snprintf(err, errn, "cannot open the plug-in's shared memory %s", shm_name);
            return VAUD_NOT_FOUND;
        }
        mapped = 1;
    }
    cb = c;
    cb_user = user;
    period = req->frames ? req->frames : 256;
    if (period > CHUNK_MAX) period = CHUNK_MAX;
    in_carry_n = period; /* S3: one chunk of silence in front (static memory: zeros) */
    memset(in_carry, 0, sizeof(float) * 2 * (size_t)period);
    memset(res, 0, sizeof *res);
    res->in_active = 1; /* S3: the callback is given the Sidechain as its input (the companion switches the input on: audio_win.c) */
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
