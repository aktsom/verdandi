/*
 * companion_ipc.h (plug-in project, stage P1): the shared memory between the Verdandi Companion plug-in (in the DAW) and norns-companion.exe.
 * One header, plain C (also compiles as C++), no dependencies; included by the plug-in (plugin/src) and by norns-companion (matron/src/platform/windows/companion).
 * Same style as matron/src/platform/windows/audio/verdandi_bridge.h: a named mapping and named events on Windows (Local\), a POSIX shared memory with short sleeps elsewhere (the tests on Linux).
 *
 *   plug-in (host's audio thread)                                  norns-companion.exe (its pump thread)
 *   per host block: a descriptor (frames, tempo, position,  --->   waits for a descriptor, applies the clock and the MIDI of the block,
 *   play state, MIDI events), then an event                         runs the engine, writes the stereo result into the audio FIFO
 *   per host block: takes the same number of frames out of   <---   (the FIFO was primed with P frames of silence by the plug-in: that is the latency)
 *   the FIFO (never waits: a missing frame is silence)
 *
 * The plug-in's audio thread never waits, locks or allocates. The companion may wait (it is another program with its own thread).
 */
#ifndef VERDANDI_COMPANION_IPC_H
#define VERDANDI_COMPANION_IPC_H

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <fcntl.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define CIPC_MAGIC 0x31435056u /* "VPC1" */
#define CIPC_VERSION 16u
#define CIPC_DESC 64u    /* block descriptors in flight (power of two) */
#define CIPC_MIDI 1024u  /* MIDI events in flight (power of two) */
#define CIPC_MIDI_OUT 4096u /* P2v: MIDI events in flight from norns to the plug-in (power of two): a script that plays a thousand notes in one go does not drop one */
#define CIPC_FIFO 16384u /* frames of the audio FIFO (power of two) */
#define CIPC_MAX_BLOCK 8192u
#define CIPC_VOICES 6 /* version 11: softcut voices that can leave on their own outputs */
#define CIPC_TEXT 160
#define CIPC_DEVTEXT 640 /* P2b: the device record and the window lines about real grids and arcs */
#define CIPC_LMAP 16384 /* version 13 (LIVE MAP): the map text (slots, ids, names): at most this many bytes with its end */
#define CIPC_LM_SLOTS 128 /* LIVE MAP: host parameters ("Slot 001" .. "Slot 128") */
#define CIPC_LM_RING 1024u /* LIVE MAP: slot values in flight each way (power of two) */
#define CIPC_SNAP 196608 /* P2c: the snapshot of an instance's settings (text, at most this many bytes with its end) */

/* the companion's state, as it tells it */
enum { CIPC_ST_NONE = 0, CIPC_ST_STARTING = 1, CIPC_ST_READY = 2, CIPC_ST_RUNNING = 3, CIPC_ST_FAILED = 4, CIPC_ST_STOPPED = 5 };

/* the sound engine (SuperCollider) as the companion tells it: separate from the state above (the pump is ready long before the engine is) */
enum { CIPC_EN_NONE = 0, CIPC_EN_STARTING = 1, CIPC_EN_UP = 2, CIPC_EN_FAILED = 3 };

/* descriptor flags */
enum { CIPC_F_PLAYING = 1, CIPC_F_LOOPING = 2, CIPC_F_JUMP = 4, CIPC_F_TEMPO = 8, CIPC_F_POS = 16, CIPC_F_RECORDING = 32,
       CIPC_F_INPUT = 64 /* version 10 (S3): this block brought `frames` frames of the Sidechain input, they are in in_fifo (in the order of the blocks); without the flag nothing was written for it and the input of this block is silence */ };

typedef struct {
    uint32_t frames;       /* the host block */
    uint32_t flags;        /* CIPC_F_* */
    double tempo;          /* quarter notes per minute (0 = not given) */
    double ppq;            /* position of the first frame of the block, in quarter notes (valid with CIPC_F_POS) */
    double bar_ppq;        /* position of the start of the bar */
    int64_t proj_samples;  /* project time in samples */
    uint64_t host_time_us; /* vb_now_us() style monotonic clock (QueryPerformanceCounter, microseconds) when the plug-in's process() was called */
    int32_t ts_num, ts_den;
    uint32_t midi_first;   /* index (counted, not wrapped) of the first MIDI event of this block in the MIDI ring */
    uint32_t midi_count;
    uint64_t block_no;
} cipc_desc;

/* version 13 (LIVE MAP): one slot value. slot = 0..127 (the host parameter "Slot slot+1"), value = 0..1 (the host's normalised value) */
typedef struct {
    uint32_t slot;
    float value;
} cipc_lm_ev;

typedef struct {
    uint8_t status, d1, d2, pad; /* MIDI bytes: 0x90 | channel ... (channel 0 based) */
    uint16_t offset;             /* frame offset in the block */
    uint16_t pad2;
    uint64_t block_no;
} cipc_midi;

/* P2v: what a script or mod sends to the device "Verdandi host" (companion -> plug-in). Channel messages only: no clock, start, stop or other real-time message, no system exclusive. status = 0x80..0xEF with the channel,
   d1 / d2 = the data bytes (a program change and a channel pressure have d2 = 0). time_us = cipc_now_us() when norns sent it: the plug-in puts the event into a host block at the same distance from the others */
typedef struct {
    uint8_t status, d1, d2, pad;
    uint32_t pad2;
    uint64_t time_us;
} cipc_midi_out;

typedef struct {
    uint32_t magic, version, size, reserved;
    uint32_t instance_no, instance_id, rate, max_block;
    uint64_t plugin_pid;
    /* ---- written by the companion */
    volatile uint64_t comp_pid;
    volatile uint64_t comp_state;        /* CIPC_ST_* */
    volatile uint64_t comp_heartbeat;    /* +1 every 100 ms or so, whatever it does */
    volatile uint64_t comp_blocks;       /* descriptors handled */
    volatile uint64_t comp_frames;       /* frames produced */
    volatile uint64_t comp_engine_frames;/* the delay the engine adds (re-blocking + the bridge to scsynth), frames */
    volatile uint64_t comp_fifo_overruns;
    volatile uint64_t comp_midi_in;      /* MIDI events handed to norns */
    volatile uint64_t comp_midi_dropped;
    /* what the companion saw last (for the window, the log and the tests) */
    volatile double obs_tempo, obs_ppq;
    volatile uint64_t obs_flags;
    volatile uint64_t obs_last_midi;     /* status | d1 << 8 | d2 << 16 */
    volatile uint64_t obs_jumps;
    char comp_text[CIPC_TEXT];           /* the last words of the companion: why it failed, what it does */
    volatile uint64_t comp_engine;       /* CIPC_EN_*: sclang and scsynth */
    volatile uint64_t comp_engine_ms;    /* milliseconds from the start of the companion until the engine answered (CIPC_EN_UP) */
    char engine_text[CIPC_TEXT];         /* the engine's last words: why it failed, or what it does */
    /* fix round 3: what became of the host's MIDI and clock inside norns (for the window and the log) */
    volatile uint64_t comp_midi_delivered; /* MIDI events handed to the device "Verdandi host" */
    volatile uint64_t comp_midi_nodev;     /* MIDI events that found no device to take them (norns had not opened it yet) */
    volatile uint64_t comp_clock_ticks, comp_clock_starts, comp_clock_stops, comp_clock_spps; /* MIDI clock made from the host's tempo and transport */
    volatile uint64_t comp_clock_nodev;    /* clock messages that found no device */
    volatile uint64_t comp_midi_notes_on, comp_midi_notes_off, comp_midi_pressure, comp_midi_ctrl; /* host MIDI by kind */
    /* P2a: this instance's grids and arcs (comp_devices.h): 0 = closed, else the size */
    volatile uint64_t comp_dev_vgrid;      /* the virtual grid: number of keys (64, 128, 256) or 0 */
    volatile uint64_t comp_dev_varc;       /* the virtual arc: number of rings or 0 */
    volatile uint64_t comp_dev_real;       /* real grids and arcs this instance holds (P2b) */
    volatile uint64_t comp_dev_grid_in, comp_dev_grid_leds, comp_dev_arc_in, comp_dev_arc_leds; /* keys / turns into norns, LED frames out of it */
    /* P2b (version 5): real grids and arcs. have_dev = the choice of this instance in the words of norns' slots (the plug-in saves it in the project); comp_dev_text = the window's lines about real devices.
       Both are written with a sequence number (odd while being written): cipc_text_put / cipc_text_get */
    volatile uint64_t have_dev_seq, comp_dev_text_seq;
    char have_dev[CIPC_DEVTEXT];
    char comp_dev_text[CIPC_DEVTEXT];
    /* P2c (version 6): the snapshot of this instance's settings (companion -> plug-in; the plug-in keeps it in the project) */
    volatile uint64_t have_snap_seq;
    char have_snap[CIPC_SNAP];
    /* ---- written by the plug-in */
    volatile uint64_t want_dev_set;      /* P2b: 1 once want_dev holds the project's record of this instance's real devices (an empty record "v1" is a record: no real device) */
    char want_dev[CIPC_DEVTEXT];         /* plug-in -> companion: the project's record, written before the companion starts */
    volatile uint64_t want_snap_set;     /* P2c: 1 once want_snap holds the project's snapshot (an empty text is a snapshot: nothing to restore) */
    char want_snap[CIPC_SNAP];           /* plug-in -> companion: the project's snapshot, written before the companion starts */
    volatile uint64_t plug_heartbeat;    /* +1 per process() call */
    volatile uint64_t plug_stop;         /* 1: end now */
    volatile uint64_t plug_show_seq;     /* P2h (version 7): +1 per press of the plug-in's button "Show or hide the norns window" (the companion flips the window at every count) */
    volatile uint64_t comp_win_hidden;   /* P2h: 1 while the companion's norns window is hidden (the X hides it; written by the companion, shown by the plug-in's window) */
    volatile uint64_t plug_push_pass;    /* P2o (version 8): 1 = this instance may read the Push's own MIDI port (it is the active instance, or no instance is yet); 0 = it is not the active instance: what the Push sends is held a moment, then dropped. Written by the plug-in (1 at creation) */
    volatile uint64_t comp_push_reader;  /* P2o: how many Push ports this instance has open for reading (0 = it never takes part in the choice of the active instance) */
    volatile uint64_t comp_push_dropped, comp_push_replayed; /* P2o: messages of the Push's port dropped because this instance was not the active one / held a moment and then given to norns when it became the active one */
    /* P2v (version 9): MIDI out of the plug-in ("Verdandi host" as a device norns can send to) */
    volatile uint64_t out_w, out_r;      /* MIDI events, counted: written by the companion, read by the plug-in (audio thread) */
    volatile uint64_t comp_out_sent;     /* events queued for the plug-in */
    volatile uint64_t comp_out_dropped;  /* events that did not fit (the ring was full) */
    volatile uint64_t comp_out_off;      /* sends that were ignored because the device is switched off */
    volatile uint64_t comp_out_flushes;  /* hanging notes let go by the companion (a script stopped, the device was switched off): number of note offs made */
    /* S3 (version 10): audio from the host's Sidechain input bus into norns' audio input (plug-in -> companion). A block that carries input has CIPC_F_INPUT in its descriptor and `frames` frames in in_fifo */
    volatile uint64_t in_w, in_r;        /* frames, counted: written by the plug-in (audio thread), read by the companion for the blocks that carry the flag */
    volatile uint64_t plug_in_blocks;    /* blocks that carried input */
    volatile uint64_t plug_in_dropped;   /* blocks whose input did not fit (the companion is behind): they ran with silent input */
    volatile uint64_t comp_in_blocks;    /* blocks the companion took input from */
    volatile uint64_t comp_in_short;     /* blocks whose input was shorter than announced (should stay 0) */
    volatile uint64_t comp_in_live;      /* 1 while the last block carried input, 0 when it did not (for the AUDIO page and the log) */
    /* version 11, 12 (voice outputs of the SINGLE plug-in; 12 took the pre/post field out): softcut's six voices on the extra outputs. The voices travel in vfifo with the SAME indices as the main pair (pushed and popped together, so they have exactly the main output's latency) */
    volatile uint64_t plug_voice_cap;    /* 1: this plug-in has voice outputs (the SINGLE plug-in); 0: the two older variants (nothing below is used) */
    volatile uint64_t plug_voice_mask;   /* bit v (0..5): the output of voice v+1 is in use in the host (its mono bus or its stereo pair is switched on); written by the plug-in when the host switches buses */
    volatile uint64_t comp_voice_out;    /* bit v: voice v+1 is taken out of the main mix right now (for the window and the AUDIO page) */
    volatile uint64_t comp_voice_mode;   /* 0 main mix (nothing on the extra outputs), 1 separate, 2 main + out (as norns' setting says; for the window) */
    /* version 13 (LIVE MAP, the SINGLE plug-in only): norns parameters as host parameters. The map (which norns parameter sits in which slot, the names) is text; the plug-in keeps it in the project.
       Values travel in two rings of cipc_lm_ev: Live -> norns (lm_in: written by the plug-in's audio thread) and norns -> Live (lm_out: read by the plug-in's audio thread, which gives them to the host as output parameter changes) */
    volatile uint64_t plug_lmap_cap;     /* 1: this plug-in has LIVE MAP (the SINGLE plug-in); written when the memory is made, before the companion starts */
    volatile uint64_t want_lmap_set;     /* plug-in -> companion: 1 once want_lmap holds the project's map (an empty text is a map: nothing mapped) */
    char want_lmap[CIPC_LMAP];
    volatile uint64_t have_lmap_seq;     /* companion -> plug-in: the map as norns has it now (cipc_text_put / cipc_text_get) */
    char have_lmap[CIPC_LMAP];
    volatile uint64_t lm_polls;          /* companion -> plug-in: how often norns' LIVE MAP tick has run (diagnosis) */
    volatile uint64_t lm_touch_seq;      /* companion -> plug-in: +1 per request "touch these slots" (bit n of lm_touch_mask[n / 64] = slot n + 1); written mask first, then the count */
    volatile uint64_t lm_touch_mask[2];
    volatile uint64_t plug_lm_ack;       /* plug-in -> companion: the request count it has finished */
    volatile uint64_t plug_lm_asked, plug_lm_ok, plug_lm_echo, plug_lm_blocked; /* the last pass: slots asked for, slots the host answered OK for, slots whose edit came back to the plug-in, 1 = refused (Live is recording, or there is no host handler) */
    volatile uint64_t lm_in_w, lm_in_r, lm_out_w, lm_out_r;
    volatile uint64_t lm_in_dropped, lm_out_dropped; /* values that did not fit (counted) */
    cipc_lm_ev lm_in[CIPC_LM_RING];
    cipc_lm_ev lm_out[CIPC_LM_RING];
    volatile uint64_t plug_panic_seq;    /* version 15 (MIDI panic): +1 per press of the plug-in's host parameter "MIDI panic" (the change from 0 to 1; released and pressed again counts again). The companion silences every MIDI output at each count */
    volatile uint64_t comp_panic_seq;    /* version 16: companion -> plug-in: +1 each time norns fired the panic itself (the PARAMS entry "MIDI PANIC", a mapped controller). The plug-in then touches the host parameter "MIDI panic" (begin / perform / end edit) so that Live lists it in Configure; the touch is not a press */
    volatile uint64_t plug_offline;      /* 1: the host renders offline: no descriptors are sent */
    volatile uint64_t plug_dropped_blocks; /* descriptors the plug-in could not queue (the companion is behind) */
    volatile uint64_t plug_underruns;    /* host blocks that found the FIFO short */
    volatile uint64_t desc_w, desc_r;    /* descriptors, counted */
    volatile uint64_t midi_w, midi_r;    /* MIDI events, counted */
    volatile uint64_t fifo_w, fifo_r;    /* frames, counted */
    cipc_desc desc[CIPC_DESC];
    cipc_midi midi[CIPC_MIDI];
    cipc_midi_out out[CIPC_MIDI_OUT];
    float fifo[2][CIPC_FIFO];
    float in_fifo[2][CIPC_FIFO];         /* S3: the Sidechain's frames */
    float vfifo[CIPC_VOICES][CIPC_FIFO]; /* version 11: the six voices, one mono channel each, same indices as fifo */
} cipc_shared;

/* why cipc_guest_open failed (cipc_t.why) */
enum { CIPC_WHY_NONE = 0, CIPC_WHY_NO_MEMORY = 1, CIPC_WHY_VERSION = 2, CIPC_WHY_SIZE = 3 };
/* the exit code of norns-companion when the plug-in's shared memory is from another version of the protocol: the plug-in tells it in the window instead of starting the program again and again */
#define CIPC_EXIT_VERSION 78

typedef struct {
    cipc_shared *sh;
    int host; /* the plug-in creates, the companion opens */
    int why;            /* CIPC_WHY_*: what the last cipc_guest_open found */
    uint32_t found_version; /* the version the memory had (CIPC_WHY_VERSION) */
#ifdef _WIN32
    HANDLE map, event;
#else
    char name[96];
#endif
} cipc_t;

/* ---- counters with the barriers a one writer / one reader ring needs ---- */
#ifdef _WIN32
static inline uint64_t cipc_load(volatile uint64_t *p) { return (uint64_t)InterlockedCompareExchange64((volatile LONG64 *)p, 0, 0); }
static inline void cipc_store(volatile uint64_t *p, uint64_t v) { InterlockedExchange64((volatile LONG64 *)p, (LONG64)v); }
static inline uint64_t cipc_add(volatile uint64_t *p, uint64_t v) { return (uint64_t)InterlockedExchangeAdd64((volatile LONG64 *)p, (LONG64)v) + v; }
#else
static inline uint64_t cipc_load(volatile uint64_t *p) { return __atomic_load_n(p, __ATOMIC_ACQUIRE); }
static inline void cipc_store(volatile uint64_t *p, uint64_t v) { __atomic_store_n(p, v, __ATOMIC_RELEASE); }
static inline uint64_t cipc_add(volatile uint64_t *p, uint64_t v) { return __atomic_add_fetch(p, v, __ATOMIC_ACQ_REL); }
#endif

static inline uint64_t cipc_now_us(void) {
#ifdef _WIN32
    static LARGE_INTEGER f;
    LARGE_INTEGER c;
    if (!f.QuadPart) QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (uint64_t)((double)c.QuadPart * 1e6 / (double)f.QuadPart);
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)ts.tv_nsec / 1000ull;
#endif
}

/* ---- the operating system part ---- */
#ifdef _WIN32
static inline int cipc_os_open(cipc_t *b, const char *name, int create) {
    char map[160], ev[160];
    snprintf(map, sizeof map, "Local\\%s", name);
    snprintf(ev, sizeof ev, "Local\\%s.ev", name);
    if (create) {
        b->map = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, (DWORD)sizeof(cipc_shared), map);
        b->event = CreateEventA(NULL, FALSE, FALSE, ev);
    } else {
        b->map = OpenFileMappingA(FILE_MAP_ALL_ACCESS, FALSE, map);
        b->event = OpenEventA(SYNCHRONIZE | EVENT_MODIFY_STATE, FALSE, ev);
    }
    if (!b->map || !b->event) return -1;
    b->sh = (cipc_shared *)MapViewOfFile(b->map, FILE_MAP_ALL_ACCESS, 0, 0, create ? sizeof(cipc_shared) : 0); /* (the whole mapping, whatever its size: a memory of another version is then seen and told apart from no memory) */
    return b->sh ? 0 : -1;
}
static inline void cipc_os_close(cipc_t *b) {
    if (b->sh) UnmapViewOfFile(b->sh);
    if (b->map) CloseHandle(b->map);
    if (b->event) CloseHandle(b->event);
    b->sh = NULL, b->map = b->event = NULL;
}
static inline void cipc_signal(cipc_t *b) { if (b->event) SetEvent(b->event); }
static inline void cipc_wait(cipc_t *b, unsigned ms) { WaitForSingleObject(b->event, ms); }
static inline void cipc_sleep_ms(unsigned ms) { Sleep(ms); }
#else
static inline int cipc_os_open(cipc_t *b, const char *name, int create) {
    snprintf(b->name, sizeof b->name, "/%s", name);
    int fd = shm_open(b->name, create ? (O_RDWR | O_CREAT | O_TRUNC) : O_RDWR, 0600);
    if (fd < 0) return -1;
    if (create && ftruncate(fd, (off_t)sizeof(cipc_shared)) != 0) {
        close(fd);
        return -1;
    }
    void *m = mmap(NULL, sizeof(cipc_shared), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (m == MAP_FAILED) return -1;
    b->sh = (cipc_shared *)m;
    return 0;
}
static inline void cipc_os_close(cipc_t *b) {
    if (b->sh) munmap((void *)b->sh, sizeof(cipc_shared));
    if (b->host && b->name[0]) shm_unlink(b->name);
    b->sh = NULL;
}
static inline void cipc_signal(cipc_t *b) { (void)b; }
static inline void cipc_wait(cipc_t *b, unsigned ms) {
    (void)b;
    struct timespec ts = {0, (ms > 1 ? 1 : ms) * 500000L};
    nanosleep(&ts, NULL);
}
static inline void cipc_sleep_ms(unsigned ms) {
    struct timespec ts = {(time_t)(ms / 1000), (long)(ms % 1000) * 1000000L};
    nanosleep(&ts, NULL);
}
#endif

/* ---- the plug-in side ---- */
/* creates the memory (zeroed), writes the header, primes the FIFO with `prime` frames of silence. -1: the name is in use or cannot be made (not allocation free: not for the audio thread) */
static inline int cipc_host_create(cipc_t *b, const char *name, uint32_t instance_no, uint32_t instance_id, uint32_t rate, uint32_t max_block, uint32_t prime) {
    memset(b, 0, sizeof *b);
    b->host = 1;
    if (cipc_os_open(b, name, 1) != 0) return -1;
    memset((void *)b->sh, 0, sizeof(cipc_shared));
    cipc_shared *s = b->sh;
    s->version = CIPC_VERSION;
    s->size = (uint32_t)sizeof(cipc_shared);
    s->instance_no = instance_no;
    s->instance_id = instance_id;
    s->rate = rate;
    s->max_block = max_block;
    s->plug_push_pass = 1; /* P2o: until the plug-in says otherwise this instance reads the Push's port (as before P2o) */
    if (prime > CIPC_FIFO / 2) prime = CIPC_FIFO / 2;
    s->fifo_w = prime; /* the zeros are already there */
    s->magic = CIPC_MAGIC; /* last: the companion accepts the memory only with the magic */
    return 0;
}

/* audio thread: queue one host block. returns 0 = queued, -1 = the companion is behind (the block is dropped and counted) */
static inline int cipc_plugin_push_block(cipc_t *b, const cipc_desc *d, const cipc_midi *ev, uint32_t nev) {
    cipc_shared *s = b->sh;
    uint64_t w = cipc_load(&s->desc_w), r = cipc_load(&s->desc_r);
    uint64_t mw = cipc_load(&s->midi_w), mr = cipc_load(&s->midi_r);
    if (w - r >= CIPC_DESC || mw - mr + nev > CIPC_MIDI) {
        cipc_add(&s->plug_dropped_blocks, 1);
        return -1;
    }
    for (uint32_t i = 0; i < nev; i++) s->midi[(mw + i) % CIPC_MIDI] = ev[i];
    cipc_desc *slot = &s->desc[w % CIPC_DESC];
    *slot = *d;
    slot->midi_first = (uint32_t)mw;
    slot->midi_count = nev;
    cipc_store(&s->midi_w, mw + nev);
    cipc_store(&s->desc_w, w + 1);
    cipc_signal(b);
    return 0;
}

/* S3, audio thread: like cipc_plugin_push_block, and the block's Sidechain input goes with it: `nin` frames (inl / inr; a NULL pointer = silence for that channel). The input is written BEFORE the descriptor
 * is published (the companion reads it only for a descriptor that has CIPC_F_INPUT) and is taken back when the descriptor could not be queued. nin = 0: exactly cipc_plugin_push_block. Never waits, never allocates. */
static inline int cipc_plugin_push_block_in(cipc_t *b, const cipc_desc *d, const cipc_midi *ev, uint32_t nev, const float *inl, const float *inr, uint32_t nin) {
    if (nin == 0) return cipc_plugin_push_block(b, d, ev, nev);
    cipc_shared *s = b->sh;
    const uint64_t iw = cipc_load(&s->in_w), ir = cipc_load(&s->in_r);
    cipc_desc d2 = *d;
    int put = 0;
    if (nin <= CIPC_MAX_BLOCK && iw - ir + nin <= CIPC_FIFO) {
        for (uint32_t i = 0; i < nin; i++) {
            const uint32_t k = (uint32_t)((iw + i) % CIPC_FIFO);
            s->in_fifo[0][k] = inl ? inl[i] : 0.f;
            s->in_fifo[1][k] = inr ? inr[i] : 0.f;
        }
        cipc_store(&s->in_w, iw + nin);
        d2.flags |= CIPC_F_INPUT;
        put = 1;
    } else {
        cipc_add(&s->plug_in_dropped, 1);
    }
    const int rc = cipc_plugin_push_block(b, &d2, ev, nev);
    if (put) {
        if (rc == 0) cipc_add(&s->plug_in_blocks, 1);
        else cipc_store(&s->in_w, iw); /* the block did not go: nobody reads this input */
    }
    return rc;
}
/* S3: the plug-in forgets the input that is still queued (the companion began again, or the host rendered offline) */
static inline void cipc_plugin_input_reset(cipc_t *b) { cipc_store(&b->sh->in_r, cipc_load(&b->sh->in_w)); }

/* S3, companion side: the Sidechain frames of one block that has CIPC_F_INPUT: `frames` frames into l / r (what was not there is zeroed). returns the frames that were really there */
static inline uint32_t cipc_comp_pop_input(cipc_t *b, float *l, float *r, uint32_t frames) {
    cipc_shared *s = b->sh;
    uint64_t rd = cipc_load(&s->in_r), wr = cipc_load(&s->in_w);
    uint64_t have = wr - rd;
    uint32_t n = have < frames ? (uint32_t)have : frames;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t k = (uint32_t)((rd + i) % CIPC_FIFO);
        l[i] = s->in_fifo[0][k];
        r[i] = s->in_fifo[1][k];
    }
    for (uint32_t i = n; i < frames; i++) l[i] = r[i] = 0.f;
    cipc_store(&s->in_r, rd + n);
    cipc_add(&s->comp_in_blocks, 1);
    if (n < frames) cipc_add(&s->comp_in_short, 1);
    return n;
}

/* the hand-over from norns to the host, in words, for the AUDIO page (inside norns) and the plug-in's window: ONE function, so that both say the same. engine_frames = comp_engine_frames = two chunks
 * of the pump (the most a note can wait); one chunk is the least. "5-11 ms" for a 256 frame chunk at 48000 Hz. */
static inline uint32_t cipc_handover_chunk(uint64_t engine_frames) { return (uint32_t)(engine_frames / 2); }
static inline void cipc_handover_range_text(char *buf, size_t n, uint64_t engine_frames, uint32_t rate) {
    if (!rate || !engine_frames) { snprintf(buf, n, "%s", "not known"); return; }
    const double lo = 1000.0 * (double)cipc_handover_chunk(engine_frames) / (double)rate, hi = 1000.0 * (double)engine_frames / (double)rate;
    const int a = (int)(lo + 0.5), b = (int)(hi + 0.5);
    if (a == b) snprintf(buf, n, "~%d ms", a);
    else snprintf(buf, n, "%d-%d ms", a, b);
}

/* audio thread: `frames` frames into l / r. returns the frames that were really there (the rest of l / r is zeroed). never waits */
/* version 11: like cipc_plugin_pop_audio, and the six voices of the same frames go to v[0..5] (a NULL v, or a NULL v[i], takes nothing; what was not there is zeroed) */
static inline uint32_t cipc_plugin_pop_audio_v(cipc_t *b, float *l, float *r, float *const *v, uint32_t frames) {
    cipc_shared *s = b->sh;
    uint64_t rd = cipc_load(&s->fifo_r), wr = cipc_load(&s->fifo_w);
    uint64_t have = wr - rd;
    uint32_t n = have < frames ? (uint32_t)have : frames;
    for (uint32_t i = 0; i < n; i++) {
        uint32_t k = (uint32_t)((rd + i) % CIPC_FIFO);
        l[i] = s->fifo[0][k];
        r[i] = s->fifo[1][k];
    }
    for (uint32_t i = n; i < frames; i++) l[i] = r[i] = 0.f;
    if (v) {
        for (int j = 0; j < CIPC_VOICES; j++) {
            if (!v[j]) continue;
            for (uint32_t i = 0; i < n; i++) v[j][i] = s->vfifo[j][(uint32_t)((rd + i) % CIPC_FIFO)];
            for (uint32_t i = n; i < frames; i++) v[j][i] = 0.f;
        }
    }
    cipc_store(&s->fifo_r, rd + n);
    return n;
}
static inline uint32_t cipc_plugin_pop_audio(cipc_t *b, float *l, float *r, uint32_t frames) { return cipc_plugin_pop_audio_v(b, l, r, NULL, frames); }
static inline uint32_t cipc_plugin_fifo_level(cipc_t *b) { return (uint32_t)(cipc_load(&b->sh->fifo_w) - cipc_load(&b->sh->fifo_r)); }

/* ---- the companion side ---- */
/* opens an existing memory; waits up to timeout_ms for the plug-in to make it. 0 = ok */
static inline int cipc_guest_open(cipc_t *b, const char *name, unsigned timeout_ms) {
    memset(b, 0, sizeof *b);
    unsigned waited = 0;
    int why = CIPC_WHY_NO_MEMORY;
    uint32_t found = 0;
    for (;;) {
        if (cipc_os_open(b, name, 0) == 0 && b->sh->magic == CIPC_MAGIC) {
            /* the first words (magic, version, size) are the same in every version: a memory of another version is told apart from no memory (it is not used: its layout is another one) */
            if (b->sh->version == CIPC_VERSION && b->sh->size == sizeof(cipc_shared)) return 0;
            why = b->sh->version != CIPC_VERSION ? CIPC_WHY_VERSION : CIPC_WHY_SIZE;
            found = b->sh->version;
        }
        cipc_os_close(b);
        if (waited >= timeout_ms) {
            b->why = why;
            b->found_version = found;
            return -1;
        }
        cipc_sleep_ms(50);
        waited += 50;
    }
}

/* a sentence for the log or the window about a failed cipc_guest_open */
static inline const char *cipc_why_text(const cipc_t *b, char *buf, size_t n) {
    if (b->why == CIPC_WHY_VERSION) snprintf(buf, n, "the plug-in and norns-companion.exe come from different builds (protocol version %u in the plug-in's memory, %u in this program): install the plug-in and the program from the same zip", (unsigned)b->found_version, (unsigned)CIPC_VERSION);
    else if (b->why == CIPC_WHY_SIZE) snprintf(buf, n, "the plug-in's shared memory has another size than this program expects: install the plug-in and the program from the same zip");
    else snprintf(buf, n, "the plug-in's shared memory is not there");
    return buf;
}

/* waits for the next descriptor (up to timeout_ms). 1 = got it (copied to *d; the MIDI events of it are in ev[0..d->midi_count), at most max_ev), 0 = nothing, -1 = the plug-in asked to stop */
static inline int cipc_comp_next(cipc_t *b, unsigned timeout_ms, cipc_desc *d, cipc_midi *ev, uint32_t max_ev) {
    cipc_shared *s = b->sh;
    for (int pass = 0; pass < 2; pass++) {
        if (cipc_load(&s->plug_stop)) return -1;
        uint64_t r = cipc_load(&s->desc_r), w = cipc_load(&s->desc_w);
        if (r < w) {
            *d = s->desc[r % CIPC_DESC];
            uint32_t n = d->midi_count < max_ev ? d->midi_count : max_ev;
            for (uint32_t i = 0; i < n; i++) ev[i] = s->midi[(d->midi_first + i) % CIPC_MIDI];
            cipc_store(&s->midi_r, (uint64_t)d->midi_first + d->midi_count);
            cipc_store(&s->desc_r, r + 1);
            d->midi_count = n;
            return 1;
        }
        if (pass == 0 && timeout_ms) cipc_wait(b, timeout_ms);
    }
    return 0;
}

/* P2v, companion side: queue one channel message for the plug-in. one writer at a time (the caller holds a lock). 0 = queued, -1 = the ring is full (counted) */
static inline int cipc_comp_push_out(cipc_t *b, uint8_t status, uint8_t d1, uint8_t d2, uint64_t time_us) {
    cipc_shared *s = b->sh;
    uint64_t w = cipc_load(&s->out_w), r = cipc_load(&s->out_r);
    if (w - r >= CIPC_MIDI_OUT) {
        cipc_add(&s->comp_out_dropped, 1);
        return -1;
    }
    cipc_midi_out *e = &s->out[w % CIPC_MIDI_OUT];
    e->status = status;
    e->d1 = d1 & 0x7f;
    e->d2 = d2 & 0x7f;
    e->pad = 0;
    e->pad2 = 0;
    e->time_us = time_us;
    cipc_store(&s->out_w, w + 1);
    cipc_add(&s->comp_out_sent, 1);
    return 0;
}

/* P2v, plug-in side (audio thread, never waits): takes up to max queued events out of the ring. returns how many */
static inline uint32_t cipc_plugin_pop_out(cipc_t *b, cipc_midi_out *dst, uint32_t max) {
    cipc_shared *s = b->sh;
    uint64_t r = cipc_load(&s->out_r), w = cipc_load(&s->out_w);
    uint64_t have = w - r;
    uint32_t n = have < max ? (uint32_t)have : max;
    for (uint32_t i = 0; i < n; i++) dst[i] = s->out[(r + i) % CIPC_MIDI_OUT];
    cipc_store(&s->out_r, r + n);
    return n;
}


/* version 13 (LIVE MAP). Live -> norns: the plug-in's audio thread pushes one slot value (never waits; a full ring drops the value and counts it) */
static inline int cipc_lm_push_in(cipc_t *b, uint32_t slot, float value) {
    cipc_shared *s = b->sh;
    uint64_t w = cipc_load(&s->lm_in_w), r = cipc_load(&s->lm_in_r);
    if (w - r >= CIPC_LM_RING) {
        cipc_add(&s->lm_in_dropped, 1);
        return -1;
    }
    cipc_lm_ev *e = &s->lm_in[w % CIPC_LM_RING];
    e->slot = slot;
    e->value = value;
    cipc_store(&s->lm_in_w, w + 1);
    return 0;
}
/* companion side: takes up to max queued values out (returns how many) */
static inline uint32_t cipc_lm_pop_in(cipc_t *b, cipc_lm_ev *dst, uint32_t max) {
    cipc_shared *s = b->sh;
    uint64_t r = cipc_load(&s->lm_in_r), w = cipc_load(&s->lm_in_w);
    uint64_t have = w - r;
    uint32_t n = have < max ? (uint32_t)have : max;
    for (uint32_t i = 0; i < n; i++) dst[i] = s->lm_in[(r + i) % CIPC_LM_RING];
    cipc_store(&s->lm_in_r, r + n);
    return n;
}
/* norns -> Live: the companion pushes one slot value (one writer at a time: the caller holds a lock or is one thread) */
static inline int cipc_lm_push_out(cipc_t *b, uint32_t slot, float value) {
    cipc_shared *s = b->sh;
    uint64_t w = cipc_load(&s->lm_out_w), r = cipc_load(&s->lm_out_r);
    if (w - r >= CIPC_LM_RING) {
        cipc_add(&s->lm_out_dropped, 1);
        return -1;
    }
    cipc_lm_ev *e = &s->lm_out[w % CIPC_LM_RING];
    e->slot = slot;
    e->value = value;
    cipc_store(&s->lm_out_w, w + 1);
    return 0;
}
/* plug-in side (audio thread, never waits): takes up to max queued values out */
static inline uint32_t cipc_lm_pop_out(cipc_t *b, cipc_lm_ev *dst, uint32_t max) {
    cipc_shared *s = b->sh;
    uint64_t r = cipc_load(&s->lm_out_r), w = cipc_load(&s->lm_out_w);
    uint64_t have = w - r;
    uint32_t n = have < max ? (uint32_t)have : max;
    for (uint32_t i = 0; i < n; i++) dst[i] = s->lm_out[(r + i) % CIPC_LM_RING];
    cipc_store(&s->lm_out_r, r + n);
    return n;
}

/* writes frames to the FIFO. false when it is full (counted as an overrun) */
/* version 11: the main pair and, with it, the six voices (v[0..5], one mono block each; NULL = the voices of these frames are silence) */
static inline int cipc_comp_push_audio_v(cipc_t *b, const float *l, const float *r, const float *const *v, uint32_t frames) {
    cipc_shared *s = b->sh;
    uint64_t wr = cipc_load(&s->fifo_w), rd = cipc_load(&s->fifo_r);
    if (wr - rd + frames > CIPC_FIFO) {
        cipc_add(&s->comp_fifo_overruns, 1);
        return 0;
    }
    for (uint32_t i = 0; i < frames; i++) {
        uint32_t k = (uint32_t)((wr + i) % CIPC_FIFO);
        s->fifo[0][k] = l[i];
        s->fifo[1][k] = r[i];
    }
    for (int j = 0; j < CIPC_VOICES; j++) {
        for (uint32_t i = 0; i < frames; i++) s->vfifo[j][(uint32_t)((wr + i) % CIPC_FIFO)] = (v && v[j]) ? v[j][i] : 0.f;
    }
    cipc_store(&s->fifo_w, wr + frames);
    cipc_add(&b->sh->comp_frames, frames);
    return 1;
}
static inline int cipc_comp_push_audio(cipc_t *b, const float *l, const float *r, uint32_t frames) { return cipc_comp_push_audio_v(b, l, r, NULL, frames); }

static inline void cipc_set_text(cipc_t *b, const char *text) {
    if (!b->sh) return;
    snprintf(b->sh->comp_text, CIPC_TEXT, "%s", text);
}

/* a text with a sequence number: the writer makes it odd while it copies, the reader tries again when it saw an odd number or a change. one writer per text */
static inline void cipc_text_put(volatile uint64_t *seq, char *dst, size_t cap, const char *text) {
    uint64_t q = cipc_load(seq);
    cipc_store(seq, q | 1u);
    snprintf(dst, cap, "%s", text ? text : "");
    cipc_store(seq, (q | 1u) + 1u);
}
static inline int cipc_text_get(volatile uint64_t *seq, const char *src, size_t cap, char *out, size_t n) {
    for (int i = 0; i < 8; i++) {
        uint64_t a = cipc_load(seq);
        if (a & 1u) continue;
        snprintf(out, n < cap ? n : cap, "%s", src);
        if (cipc_load(seq) == a) return 1;
    }
    if (n) out[0] = 0;
    return 0;
}

static inline void cipc_set_engine_text(cipc_t *b, const char *text) {
    if (!b->sh) return;
    snprintf(b->sh->engine_text, CIPC_TEXT, "%s", text);
}

static inline void cipc_close(cipc_t *b) {
    if (b->sh && b->host) cipc_store(&b->sh->plug_stop, 1);
    if (b->host) cipc_signal(b);
    cipc_os_close(b);
}

#ifdef __cplusplus
}
#endif
#endif
