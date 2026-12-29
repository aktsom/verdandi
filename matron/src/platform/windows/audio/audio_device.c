/* audio_device.c (M2, extended in M3): see audio_device.h. portable C11 + pthreads; the only operating system calls are in the backend. */
#include "audio_device.h"

#include <math.h>
#include <stdarg.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "audio_bridge_host.h"

extern void verdandi_jack_null_configure(unsigned rate, unsigned frames);
extern void verdandi_jack_null_external_clock(int on);
extern int verdandi_jack_null_process(unsigned nframes, const float *cap_l, const float *cap_r, float *play_l, float *play_r);

#define DEFAULT_RATE 48000u
#define DEFAULT_PERIOD 128u /* the ENGINE block (M3 round 2): independent of the card's buffer */
#define MAXF 2048u     /* the ENGINE's block at most */
#define CARDMAX 16384u /* the card's callback at most (M21: an ASIO buffer of 4096 or 8192 frames is sound, not silence) */

static vaud_state S;
static const vaud_backend *BE;
static int bridge_up;
static int sys_open;
static atomic_int in_mode; /* vaud_input_mode */
static float scratch_l[MAXF], scratch_r[MAXF], cap_l[MAXF], cap_r[MAXF], mic_tmp[2 * CARDMAX], sys_tmp[2 * CARDMAX];

/* ---- a ring of stereo frames between a thread of the backend (the input stream) and the card's callback: one writer, one reader. the reader keeps the fill near one block (clocks of two devices drift:
 * too much is dropped, too little is padded with silence and counted) ---- */
#define RING_FRAMES 16384u
typedef struct {
    float buf[2 * RING_FRAMES];
    atomic_uint w, r; /* frames written / read, free running */
    atomic_uint underruns, drops;
    atomic_int active;
} vring;
static vring mic_ring, sys_ring;

static void ring_reset(vring *g) {
    atomic_store(&g->w, 0);
    atomic_store(&g->r, 0);
    atomic_store(&g->underruns, 0);
    atomic_store(&g->drops, 0);
}
static void ring_push(vring *g, const float *x, unsigned n) {
    unsigned w = atomic_load(&g->w), r = atomic_load(&g->r);
    if (n > RING_FRAMES - (w - r)) { /* the reader is not there: keep the newest */
        atomic_store(&g->r, w - (RING_FRAMES / 2));
        atomic_fetch_add(&g->drops, 1);
    }
    for (unsigned i = 0; i < n; i++) {
        unsigned k = (w + i) % RING_FRAMES;
        g->buf[2 * k] = x[2 * i];
        g->buf[2 * k + 1] = x[2 * i + 1];
    }
    atomic_store(&g->w, w + n);
}
/* n frames into out (interleaved); returns 1 when it was complete */
static int ring_pull(vring *g, float *out, unsigned n) {
    unsigned w = atomic_load(&g->w), r = atomic_load(&g->r);
    unsigned fill = w - r;
    int complete = fill >= n;
    unsigned take = complete ? n : fill;
    for (unsigned i = 0; i < take; i++) {
        unsigned k = (r + i) % RING_FRAMES;
        out[2 * i] = g->buf[2 * k];
        out[2 * i + 1] = g->buf[2 * k + 1];
    }
    for (unsigned i = take; i < n; i++) {
        out[2 * i] = out[2 * i + 1] = 0.f;
    }
    r += take;
    if (!complete) {
        atomic_fetch_add(&g->underruns, 1);
    } else if (w - r > 2 * n) { /* more than two blocks waiting: this device runs faster than the card; drop the surplus */
        r = w - n;
        atomic_fetch_add(&g->drops, 1);
    }
    atomic_store(&g->r, r);
    return complete;
}

void vaud_push_mic(const float *interleaved, unsigned frames) {
    if (atomic_load(&mic_ring.active)) ring_push(&mic_ring, interleaved, frames);
}
void vaud_push_sys(const float *interleaved, unsigned frames) {
    if (atomic_load(&sys_ring.active)) ring_push(&sys_ring, interleaved, frames);
}

static void note_add(char *dst, size_t n, const char *fmt, ...) __attribute__((format(printf, 3, 4)));
static void note_add(char *dst, size_t n, const char *fmt, ...) {
    size_t len = strlen(dst);
    if (len >= n - 1) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(dst + len, n - len, fmt, ap);
    va_end(ap);
}

static int rate_ok(unsigned r) { return r == 44100 || r == 48000 || r == 88200 || r == 96000; }
static int period_ok(unsigned p) { return p >= 64 && p <= 1024 && p % 64 == 0; }
static int buffer_ok(unsigned b) { return b == 0 || (b >= 32 && b <= CARDMAX && b % 32 == 0); }
static const char *shown(const char *uid) {
    const char *c = strchr(uid, ':');
    return c ? c + 1 : uid;
}

void vaud_config_check(vaud_config *cfg) {
    /* "default" in every spelling is the Windows default device: no name */
    if (!strcmp(cfg->output, "default") || !strcmp(cfg->output, "wasapi:default") || !strcmp(cfg->output, "wasapi:")) {
        cfg->output[0] = 0;
    }
    if (!strcmp(cfg->input, "none") || !strcmp(cfg->input, "default") || !strcmp(cfg->input, "off")) {
        cfg->input[0] = 0;
    }
    if (!rate_ok(cfg->rate)) {
        if (cfg->rate != 0) {
            note_add(cfg->notes, sizeof cfg->notes, "rate %u is not 44100, 48000, 88200 or 96000: using %u. ", cfg->rate, DEFAULT_RATE);
        }
        cfg->rate = DEFAULT_RATE;
    }
    if (!period_ok(cfg->period)) {
        if (cfg->period != 0) {
            note_add(cfg->notes, sizeof cfg->notes, "block %u is not a multiple of 64 from 64 to 1024: using %u. ", cfg->period, DEFAULT_PERIOD);
        }
        cfg->period = DEFAULT_PERIOD;
    }
    if (!buffer_ok(cfg->buffer)) {
        note_add(cfg->notes, sizeof cfg->notes, "buffer %u is not auto or a multiple of 32 up to 16384: using auto. ", cfg->buffer);
        cfg->buffer = 0;
    }
    cfg->exclusive = cfg->exclusive ? 1 : 0;
    if (cfg->out_first < 1 || cfg->out_first > 64) {
        if (cfg->out_first != 0) note_add(cfg->notes, sizeof cfg->notes, "out_first %d is not a channel from 1 to 64: using 1. ", cfg->out_first);
        cfg->out_first = 1;
    }
    if (cfg->in_l < 1 || cfg->in_l > 64) {
        if (cfg->in_l != 0) note_add(cfg->notes, sizeof cfg->notes, "in_l %d is not a channel from 1 to 64: using 1. ", cfg->in_l);
        cfg->in_l = 1;
    }
    if (cfg->in_r < 1 || cfg->in_r > 64) {
        if (cfg->in_r != 0) note_add(cfg->notes, sizeof cfg->notes, "in_r %d is not a channel from 1 to 64: using %d. ", cfg->in_r, cfg->in_l + 1 > 64 ? 1 : cfg->in_l + 1);
        cfg->in_r = cfg->in_l + 1 > 64 ? 1 : cfg->in_l + 1;
    }
}

static void parse_line(vaud_config *cfg, char *line) {
    line[strcspn(line, "\r\n")] = 0;
    char *eq = strchr(line, '=');
    if (!eq) {
        return;
    }
    *eq = 0;
    const char *k = line, *v = eq + 1;
    if (!strcmp(k, "output")) {
        snprintf(cfg->output, sizeof cfg->output, "%s", v);
    } else if (!strcmp(k, "input")) {
        snprintf(cfg->input, sizeof cfg->input, "%s", v);
    } else if (!strcmp(k, "rate")) {
        cfg->rate = (unsigned)strtoul(v, NULL, 10);
    } else if (!strcmp(k, "block")) {
        cfg->period = (unsigned)strtoul(v, NULL, 10);
    } else if (!strcmp(k, "buffer")) {
        cfg->buffer = !strcmp(v, "auto") ? 0 : (unsigned)strtoul(v, NULL, 10);
    } else if (!strcmp(k, "exclusive")) {
        cfg->exclusive = atoi(v);
    } else if (!strcmp(k, "period")) {
        /* the key of versions up to 0.3: it was the card's block and the engine's at once. it is read no more (the engine block is block=, the card's buffer is buffer=; the AUDIO page writes both) */
        note_add(cfg->notes, sizeof cfg->notes, "period= is no longer used (block= is the engine block, buffer= the card's buffer; the AUDIO page writes them). ");
    } else if (!strcmp(k, "out_first")) {
        cfg->out_first = atoi(v);
    } else if (!strcmp(k, "in_l")) {
        cfg->in_l = atoi(v);
    } else if (!strcmp(k, "in_r")) {
        cfg->in_r = atoi(v);
    }
}

void vaud_config_parse_text(vaud_config *cfg, const char *text) {
    char line[512];
    const char *p = text;
    while (p && *p) {
        size_t n = strcspn(p, "\n");
        snprintf(line, sizeof line, "%.*s", (int)(n < sizeof line - 1 ? n : sizeof line - 1), p);
        parse_line(cfg, line);
        p += n;
        if (*p == '\n') {
            p++;
        }
    }
}

void vaud_config_load(vaud_config *cfg, const char *home) {
    memset(cfg, 0, sizeof *cfg);
    if (home && *home) {
        char path[1024];
        snprintf(path, sizeof path, "%s/audio.conf", home);
        FILE *f = fopen(path, "r");
        if (f) {
            char line[512];
            while (fgets(line, sizeof line, f)) {
                parse_line(cfg, line);
            }
            fclose(f);
        }
    }
    const char *e = getenv("VERDANDI_AUDIO");
    if (e && !strcmp(e, "null")) {
        cfg->force_null = 1;
    }
    if (!strcmp(cfg->output, "null")) {
        cfg->force_null = 1;
    }
    e = getenv("VERDANDI_AUDIO_OUTPUT"); /* tests and the launcher: the device by name, over audio.conf */
    if (e && *e) {
        snprintf(cfg->output, sizeof cfg->output, "%s", e);
    }
    e = getenv("VERDANDI_AUDIO_INPUT");
    if (e && *e) {
        snprintf(cfg->input, sizeof cfg->input, "%s", e);
    }
    e = getenv("VERDANDI_AUDIO_RATE");
    if (e && *e) {
        cfg->rate = (unsigned)strtoul(e, NULL, 10);
    }
    e = getenv("VERDANDI_AUDIO_PERIOD");
    if (e && *e) {
        cfg->period = (unsigned)strtoul(e, NULL, 10);
    }
    e = getenv("VERDANDI_AUDIO_BUFFER");
    if (e && *e) {
        cfg->buffer = !strcmp(e, "auto") ? 0 : (unsigned)strtoul(e, NULL, 10);
    }
    vaud_config_check(cfg);
}

/* ---- the card's callback ---- */
static volatile int measure_state;        /* 0 idle, 1 armed (the click goes out in the next block), 2 waiting for the answer */
static volatile unsigned measure_frames;  /* frames since the click */

static double to_db(double x) { return x <= 1e-6 ? -120.0 : 20.0 * log10(x); }

/* a fifo of stereo frames used by the card's thread only */
#define FIFO_FRAMES 40000u /* a card callback of CARDMAX frames plus an engine block must fit */
typedef struct {
    float l[FIFO_FRAMES], r[FIFO_FRAMES];
    unsigned head, n;
} vfifo;
static vfifo fi, fo;
static int fifos_primed;
#ifdef VERDANDI_COMPANION
/* version 11 (voice outputs of the SINGLE plug-in): softcut's six voices (crone/src/voice_tap.h) go through a fifo that is pushed and popped in step with `fo`, so they leave with exactly the main pair's delay
 * and re-blocking. Used only while g_vtap.active (the plug-in has voice outputs); not compiled anywhere else */
#include "voice_tap.h"
typedef struct {
    float v[VTAP_VOICES][FIFO_FRAMES];
    unsigned head, n;
} vvfifo;
static vvfifo vo;
static void vo_reset(void) { vo.head = vo.n = 0; }
static void vo_push_block(unsigned E, int have) { /* E frames of the voices of one engine block (silence if crone did not write them) */
    for (unsigned i = 0; i < E; i++) {
        if (vo.n >= FIFO_FRAMES) { vo.head = (vo.head + 1) % FIFO_FRAMES; vo.n--; }
        unsigned k = (vo.head + vo.n) % FIFO_FRAMES;
        for (int j = 0; j < VTAP_VOICES; j++) vo.v[j][k] = have ? g_vtap.buf[j][i] : 0.f;
        vo.n++;
    }
}
static void vo_push_silence(unsigned n) { vo_push_block(n, 0); }
#endif
static void fifo_reset(vfifo *f) { f->head = f->n = 0; }
static void fifo_push1(vfifo *f, float l, float r) {
    if (f->n >= FIFO_FRAMES) { /* cannot happen with blocks up to CARDMAX and 1024; if it does, the oldest frame goes */
        f->head = (f->head + 1) % FIFO_FRAMES;
        f->n--;
    }
    unsigned k = (f->head + f->n) % FIFO_FRAMES;
    f->l[k] = l;
    f->r[k] = r;
    f->n++;
}
static void fifo_pop1(vfifo *f, float *l, float *r) {
    *l = f->l[f->head];
    *r = f->r[f->head];
    f->head = (f->head + 1) % FIFO_FRAMES;
    f->n--;
}

/* the self-test (TEST without cables): the callbacks' timing and the engine's answers for two seconds */
static volatile int st_active;
static double st_sum_ms, st_t0_ms, st_last_ms;
static int st_n;
static unsigned long long st_blocks0, st_late0, st_x0;
static double mono_ms(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1e6;
}
static void selftest_tick(void) {
    double now = mono_ms();
    vaud_selftest *t = &S.selftest;
    if (st_last_ms > 0) {
        double dt = now - st_last_ms;
        st_sum_ms += dt;
        st_n++;
        if (dt > t->interval_max_ms) t->interval_max_ms = dt;
    }
    st_last_ms = now;
    t->callbacks++;
    if (now - st_t0_ms >= 2000.0) {
        unsigned long long to, from, under, drops;
        int att;
        verdandi_bridge_host_stats(&to, &from, &under, &drops, &att);
        t->interval_avg_ms = st_n ? st_sum_ms / st_n : 0.0;
        t->engine_blocks = from - st_blocks0;
        t->late = under - st_late0;
        t->glitches = S.card_xruns - st_x0;
        if (t->interval_max_ms > 3.0 * t->interval_expect_ms + 5.0) t->verdict = VAUD_ST_CARD_LATE;
        else if (t->glitches > 0) t->verdict = VAUD_ST_GLITCHES;
        else if (!att || t->engine_blocks == 0) t->verdict = VAUD_ST_NO_SCSYNTH;
        else if (t->late > 2) t->verdict = VAUD_ST_ENGINE_LATE;
        else t->verdict = VAUD_ST_OK;
        t->state = 2;
        st_active = 0;
    }
}

void vaud_selftest_start(void) {
    memset(&S.selftest, 0, sizeof S.selftest);
    if (S.mode != VAUD_MODE_DEVICE) {
        S.selftest.state = 2;
        S.selftest.verdict = VAUD_ST_NO_CARD;
        return;
    }
    unsigned long long to, from, under, drops;
    int att;
    verdandi_bridge_host_stats(&to, &from, &under, &drops, &att);
    st_blocks0 = from;
    st_late0 = under;
    st_x0 = S.card_xruns;
    st_sum_ms = 0;
    st_n = 0;
    st_last_ms = 0;
    st_t0_ms = mono_ms();
    S.selftest.interval_expect_ms = 1000.0 * (S.card_frames ? S.card_frames : S.frames) / (S.rate ? S.rate : 48000);
    S.selftest.state = 1;
    st_active = 1;
}

static vaud_config CUR; /* what runs now (defined again below: a tentative definition) */
static vaud_config WANT; /* the device the user chose (at the start, or applied on the AUDIO page): the fallbacks never change it */
static int want_set;
static void set_wanted_note(void);
static int away_backoff = 12; /* ticks of 250 ms between two looks for the chosen device while the sound plays elsewhere; doubles when a switch back did not work */
static int told_away;

/* ---- every underrun leaves a line in norns.log (M19). the card's callback must not log, lock or allocate: it only writes a record into a small ring; the watch thread (every 250 ms) turns the records into lines.
 * "u" on the AUDIO page counts the bridge's underruns (scsynth had no block ready when the card needed one: the engine's sound is silent for that block); "x" counts the card's glitches: the host API said the
 * output ran dry or the input overflowed, and the engine's own output fifo being short when the card wanted frames. each of them is one record here */
typedef struct {
    unsigned long long us; /* a monotonic clock (verdandi_bridge_now_us) */
    unsigned kind;         /* 1 the host API flagged it, 2 the engine's output was short */
    unsigned flags;        /* the host API's flags (PortAudio: 1 input underflow, 2 input overflow, 4 output underflow, 8 output overflow, 16 priming) */
    unsigned have, need;   /* kind 2: frames the engine fifo had, frames the card wanted */
    double gap_ms, expect_ms; /* the time since the callback before, and what it should have been */
    unsigned long long xr; /* the counter after this one */
} card_event;
#define CEV 64u
static card_event cev[CEV];
static atomic_ullong cev_w;
static unsigned long long last_cb_us;
static double last_gap_ms, last_expect_ms;

static void cev_put(unsigned kind, unsigned flags, unsigned have, unsigned need) {
    unsigned long long w = atomic_load(&cev_w);
    card_event *e = &cev[w % CEV];
    e->us = verdandi_bridge_now_us();
    e->kind = kind;
    e->flags = flags;
    e->have = have;
    e->need = need;
    e->gap_ms = last_gap_ms;
    e->expect_ms = last_expect_ms;
    e->xr = S.card_xruns;
    atomic_store(&cev_w, w + 1);
}

static void wall_text(unsigned long long ev_us, char *out, size_t n) {
    struct timespec rt;
    clock_gettime(CLOCK_REALTIME, &rt);
    long long ago_us = (long long)verdandi_bridge_now_us() - (long long)ev_us;
    long long ms = (long long)rt.tv_sec * 1000 + rt.tv_nsec / 1000000 - ago_us / 1000;
    time_t sec = (time_t)(ms / 1000);
    struct tm *tmv = localtime(&sec);
    if (tmv) snprintf(out, n, "%02d:%02d:%02d.%03d", tmv->tm_hour, tmv->tm_min, tmv->tm_sec, (int)(ms % 1000));
    else snprintf(out, n, "?");
}

static unsigned long long bev_cursor, cev_cursor;
static void drain_events(void) {
    static time_t window_start;
    static int shown, suppressed;
    time_t now = time(NULL);
    if (now != window_start) {
        if (suppressed > 0) {
            fprintf(stderr, "audio: %d more underruns or glitches in that second are not listed one by one (the counters on the AUDIO page count all of them)\n", suppressed);
        }
        window_start = now;
        shown = suppressed = 0;
    }
    char when[32];
    /* the bridge: scsynth had no block ready */
    verdandi_bridge_event be[16];
    unsigned long long lost = 0;
    int n;
    while ((n = verdandi_bridge_host_events(&bev_cursor, be, 16, &lost)) > 0 || lost > 0) {
        if (lost > 0) {
            fprintf(stderr, "audio: %llu underruns of the bridge were not kept in the list (more than 64 in 250 ms)\n", lost);
            lost = 0;
        }
        for (int i = 0; i < n; i++) {
            if (shown >= 20) {
                suppressed++;
                continue;
            }
            shown++;
            wall_text(be[i].tick_us, when, sizeof when);
            const char *why = !be[i].attached ? "scsynth is not attached to the bridge" : (be[i].pending > 1 ? "scsynth is behind: it still had our earlier blocks to take" : (be[i].pending == 1 ? "scsynth had our latest block and was still computing or just woke" : "scsynth was idle, waiting for a block: it woke late"));
            fprintf(stderr, "audio: UNDERRUN u%llu at %s: the engine's block was not ready (bridge call %llu): %s; our blocks not taken: %u, answers waiting: %u, hold-back %u blocks of %u frames, drops so far %llu, "
                            "scsynth has made %llu blocks; card buffer %u frames (%s), %s; last card callback %.1f ms after the one before (expected %.1f)\n",
                    be[i].underruns, when, be[i].call, why, be[i].pending, be[i].answers, be[i].lag, S.frames, be[i].drops, be[i].guest_blocks, S.card_frames, CUR.buffer ? "asked" : "auto", S.opened.host_api[0] ? S.opened.host_api : "?",
                    last_gap_ms, last_expect_ms);
        }
        if (n == 0) break;
    }
    /* the card: a glitch the host API flagged, or the engine's output was short for the card */
    unsigned long long w = atomic_load(&cev_w);
    if (w - cev_cursor > CEV) {
        fprintf(stderr, "audio: %llu card glitches were not kept in the list (more than 64 in 250 ms)\n", w - cev_cursor - CEV);
        cev_cursor = w - CEV;
    }
    for (; cev_cursor < w; cev_cursor++) {
        const card_event *e = &cev[cev_cursor % CEV];
        if (shown >= 20) {
            suppressed++;
            continue;
        }
        shown++;
        wall_text(e->us, when, sizeof when);
        if (e->kind == 3) {
            fprintf(stderr, "audio: WARNING at %s: the card really delivers about %llu Hz of sound, but the engine, softcut and tape run at %u Hz. Everything is played %s than it should (wrong pitch and speed). The card's clock and the engine's rate must be the same: set the "
                            "card to %u Hz (its settings window or the program that holds it), or restart Verdandi so that it follows the card\n",
                    when, (unsigned long long)e->flags, (unsigned)e->have, (double)e->flags > (double)e->have ? "faster" : "slower", (unsigned)e->have);
        } else if (e->kind == 1) {
            fprintf(stderr, "audio: CARD GLITCH x%llu at %s: the host API (%s) flagged %s%s%s%s; this callback came %.1f ms after the one before (expected %.1f); card buffer %u frames (%s)\n", e->xr, when,
                    S.opened.host_api[0] ? S.opened.host_api : "?", (e->flags & 4) ? "an output underflow (the card ran out of sound) " : "", (e->flags & 2) ? "an input overflow " : "", (e->flags & 1) ? "an input underflow " : "",
                    e->flags & ~7u ? "and other flags " : "", e->gap_ms, e->expect_ms, S.card_frames, CUR.buffer ? "asked" : "auto");
        } else {
            fprintf(stderr, "audio: CARD GLITCH x%llu at %s: the engine's output had %u of the %u frames the card wanted (the engine was late); this callback came %.1f ms after the one before (expected %.1f); engine block %u frames, card buffer %u frames\n",
                    e->xr, when, e->have, e->need, e->gap_ms, e->expect_ms, S.frames, S.card_frames);
        }
    }
}

static pthread_t watch_thread;
static volatile int watch_running;
static void *watch_run(void *arg);
static atomic_ullong cb_count; /* callbacks of the card since the start: the watchdog looks at it */

/* does the card deliver sound at the rate the engine runs at? frames per second of the PC's clock over windows of 3 s. 44100 against 48000 is 8 percent: two windows in a row more than 5 percent off is a warning (a stall of the
 * PC does not repeat in the next window). the sound then plays at the wrong pitch and speed, and nothing else in the program would notice */
static unsigned long long rw_t0;
static unsigned long long rw_frames;
static int rw_bad, rw_told;
static void rate_watch_reset(void) {
    rw_t0 = 0;
    rw_frames = 0;
    rw_bad = 0;
    rw_told = 0;
    S.card_rate_measured = 0;
    S.rate_warn = 0;
}
static void rate_watch(unsigned long long now_us, unsigned frames) {
    if (!rw_t0) {
        rw_t0 = now_us;
        rw_frames = 0;
        return;
    }
    rw_frames += frames;
    if (now_us - rw_t0 < 3000000ULL) {
        return;
    }
    double hz = (double)rw_frames * 1e6 / (double)(now_us - rw_t0);
    S.card_rate_measured = hz;
    rw_t0 = now_us;
    rw_frames = 0;
    double eng = S.rate ? (double)S.rate : 48000.0;
    if (hz > eng * 1.05 || hz < eng * 0.95) {
        rw_bad++;
    } else {
        rw_bad = 0;
        S.rate_warn = 0;
        rw_told = 0;
    }
    /* the plug-in's pump: the host's blocks ARE the clock (a host that is paused, slow, or renders in steps is no card with a wrong rate): measured and shown, never a warning */
    if (BE && BE->name && strcmp(BE->name, "pump") == 0) {
        rw_bad = 0;
        S.rate_warn = 0;
        return;
    }
    if (rw_bad >= 2) {
        S.rate_warn = 1;
        if (!rw_told) {
            rw_told = 1;
            cev_put(3, (unsigned long long)(hz + 0.5), S.rate, 0);
        }
    }
}

static void card_callback(const float *in, float *out, unsigned frames, void *user) {
    atomic_fetch_add(&cb_count, 1);
    {
        unsigned long long now = verdandi_bridge_now_us();
        last_gap_ms = last_cb_us ? (double)(now - last_cb_us) / 1000.0 : 0.0;
        last_expect_ms = 1000.0 * frames / (S.rate ? S.rate : 48000);
        last_cb_us = now;
        rate_watch(now, frames);
    }
    if (st_active) {
        selftest_tick();
    }
    (void)user;
    if (frames > CARDMAX) {
        static int told;
        if (!told) {
            told = 1;
            fprintf(stderr, "audio: the card called back with %u frames, more than the %u Verdandi can take at once: silence for those blocks\n", frames, CARDMAX);
        }
        memset(out, 0, (size_t)frames * 2 * sizeof(float));
        return;
    }
    /* the sources: a duplex stream gives `in`; a separate input stream arrives through the ring */
    const float *raw = in;
    if (!raw && atomic_load(&mic_ring.active)) {
        ring_pull(&mic_ring, mic_tmp, frames);
        raw = mic_tmp;
    }
    const float *src = NULL;
    int mode = atomic_load(&in_mode);
    if (mode == VAUD_IN_MIC) {
        src = raw;
    } else if (mode == VAUD_IN_SYS && atomic_load(&sys_ring.active)) {
        ring_pull(&sys_ring, sys_tmp, frames);
        src = sys_tmp;
    }
    double secs_fall = 12.0 * frames / (S.rate ? S.rate : 48000);
    if (src) {
        double peak = 0;
        for (unsigned i = 0; i < frames; i++) {
            double a = fabs(src[2 * i]), b = fabs(src[2 * i + 1]);
            if (a > peak) peak = a;
            if (b > peak) peak = b;
        }
        double db = to_db(peak), fall = S.in_peak_db - secs_fall;
        S.in_peak_db = db > fall ? db : fall;
    } else {
        double fall = S.in_peak_db - secs_fall;
        S.in_peak_db = fall < -120 ? -120 : fall;
    }
    /* the engine runs in blocks of its own size E (crone, scsynth and the bridge are configured for it); the card's callback has the size the card wants (480 on a 10 ms Windows period, 64 on an ASIO
     * buffer, 1024 ...). two small fifos re-block: the input is collected until a block of E is there, the blocks run, the output is handed out in the card's size. when E does not divide the card's size
     * the output is primed with E frames of silence once (one engine block of delay) so that the card never finds the fifo empty. no allocation, no logging, no lock but jack_null's own. */
    if (!fifos_primed) {
        fifos_primed = 1;
        unsigned prime = (frames % S.frames) ? S.frames : 0;
        fifo_reset(&fo);
        fifo_reset(&fi);
        for (unsigned i = 0; i < prime; i++) {
            fifo_push1(&fo, 0.f, 0.f);
        }
#ifdef VERDANDI_COMPANION
        vo_reset();
        vo_push_silence(prime);
#endif
        S.card_frames = frames;
        S.engine_prime = prime;
        unsigned hf = S.opened.host_frames > frames ? S.opened.host_frames : frames;
        if (S.opened.exclusive) {
            hf *= 2; /* an exclusive stream is double buffered by the host API: two periods can arrive together */
        } else if (hf > S.rate / 100) {
            /* shared mode: PortAudio reports the size of the whole host BUFFER (a Windows period of 10 ms and more: 1056 frames in the owner's log, hold-back 9, 49 ms), but what can arrive together is one
             * Windows period. the callbacks of an "auto" stream are that period anyway */
            hf = frames > S.rate / 100 ? frames : S.rate / 100;
        }
        S.engine_lag = (hf + S.frames - 1) / S.frames;
        /* scsynth is another program and needs a moment to wake and to compute: never less than about 5 ms of hold-back, whatever the card's buffer (a card buffer of 64 or 128 frames is 1.3 to 2.7 ms) */
        unsigned floor_lag = (S.rate / 200 + S.frames - 1) / S.frames;
        if (S.engine_lag < floor_lag) S.engine_lag = floor_lag;
        if (S.engine_lag < 1) S.engine_lag = 1;
        if (S.engine_lag > 12) S.engine_lag = 12; /* the ring holds 16 blocks, 14 of them can be held back (about 37 ms at 128) */
        verdandi_bridge_host_set_lag(S.engine_lag);
    }
    for (unsigned i = 0; i < frames; i++) {
        fifo_push1(&fi, src ? src[2 * i] : 0.f, src ? src[2 * i + 1] : 0.f);
    }
    while (fi.n >= S.frames) {
        unsigned E = S.frames;
        for (unsigned i = 0; i < E; i++) {
            fifo_pop1(&fi, &cap_l[i], &cap_r[i]);
        }
        if (verdandi_jack_null_process(E, cap_l, cap_r, scratch_l, scratch_r) != 0) {
            memset(scratch_l, 0, E * sizeof(float));
            memset(scratch_r, 0, E * sizeof(float));
        }
        for (unsigned i = 0; i < E; i++) {
            fifo_push1(&fo, scratch_l[i], scratch_r[i]);
        }
#ifdef VERDANDI_COMPANION
        if (g_vtap.active) { /* the voices of this engine block follow the main pair into their fifo; crone wrote them this block or not (then silence) */
            vo_push_block(E, g_vtap.frames == E);
            g_vtap.frames = 0;
        }
#endif
    }
    if (fo.n < frames) {
        S.card_xruns += 1; /* the engine did not deliver in time: silence for the missing part (counted as a glitch) */
        cev_put(2, 0, (unsigned)fo.n, frames);
    }
    for (unsigned i = 0; i < frames; i++) {
        float l = 0.f, r = 0.f;
#ifdef VERDANDI_COMPANION
        if (g_vtap.active) { /* the voices of this frame come out of their fifo exactly where the main pair comes out of its own (a missing frame is silence in both) */
            const int vhave = vo.n > 0 && fo.n > 0;
            if (frames <= VTAP_MAX) {
                for (int j = 0; j < VTAP_VOICES; j++) g_vtap.out[j][i] = vhave ? vo.v[j][vo.head] : 0.f;
            }
            if (vhave) { vo.head = (vo.head + 1) % FIFO_FRAMES; vo.n--; }
        }
#endif
        if (fo.n > 0) {
            fifo_pop1(&fo, &l, &r);
        }
        out[2 * i] = l;
        out[2 * i + 1] = r;
    }
#ifdef VERDANDI_COMPANION
    if (g_vtap.active) g_vtap.out_frames = frames <= VTAP_MAX ? frames : 0;
#endif
    /* the round trip: a click on the output, then the raw input is watched for it */
    if (measure_state == 1) {
        for (unsigned i = 0; i < 8 && i < frames; i++) {
            out[2 * i] = 0.9f;
            out[2 * i + 1] = 0.9f;
        }
        measure_state = 2;
        measure_frames = frames; /* the click is at the start of this block: the next block starts `frames` later */
    } else if (measure_state == 2) {
        if (raw) {
            for (unsigned i = 0; i < frames; i++) {
                if (fabsf(raw[2 * i]) > 0.3f || fabsf(raw[2 * i + 1]) > 0.3f) {
                    S.measured_ms = 1000.0 * (measure_frames + i) / (S.rate ? S.rate : 48000);
                    measure_state = 0;
                    return;
                }
            }
        }
        measure_frames += frames;
        if (measure_frames > 2u * (S.rate ? S.rate : 48000)) { /* two seconds: nothing came back */
            S.measured_ms = -2;
            measure_state = 0;
        }
    }
}

void vaud_card_xrun(unsigned n) { S.card_xruns += n; cev_put(1, 0, 0, 0); }
void vaud_card_xrun_flags(unsigned n, unsigned long flags) {
    S.card_xruns += n;
    cev_put(1, (unsigned)flags, 0, 0);
}

void vaud_measure_start(void) {
    S.measured_ms = -1;
    measure_state = (S.mode == VAUD_MODE_DEVICE) ? 1 : 0;
    if (S.mode != VAUD_MODE_DEVICE) {
        S.measured_ms = -2;
    }
}

static const char *error_words(vaud_error e) {
    switch (e) {
    case VAUD_NOT_FOUND: return "was not found";
    case VAUD_BUSY: return "is busy or in use by another program";
    case VAUD_BAD_RATE: return "does not accept this sample rate";
    case VAUD_CLOCK: {
        static char words[260];
        snprintf(words, sizeof words, "is not usable now: the card runs at %u Hz; another program set it (norns runs at %u Hz). Use the same rate in both (Windows Sound settings, Advanced), then SYSTEM > RESTART", S.clock_rate, S.rate);
        return words;
    }
    default: return "could not be opened";
    }
}

int vaud_list_text(const vaud_backend *be, char *out, size_t n) {
    vaud_device dev[96];
    int count = be->list(dev, 96);
    size_t len = 0;
    out[0] = 0;
    for (int i = 0; i < count && len + 700 < n; i++) {
        char bufs[80] = "", onames[1100] = "", inames[1100] = "";
        if (dev[i].buf_max > 0) snprintf(bufs, sizeof bufs, "%ld,%ld,%ld,%ld", dev[i].buf_min, dev[i].buf_max, dev[i].buf_pref, dev[i].buf_gran);
        /* the channel names, joined with "|" (columns 10 and 11): "Analog 1|Analog 2|...|SPDIF L|SPDIF R" */
        for (int k = 0; dev[i].out_names && k < dev[i].n_out_names && strlen(onames) + 30 < sizeof onames; k++) {
            snprintf(onames + strlen(onames), sizeof onames - strlen(onames), "%s%s", k ? "|" : "", dev[i].out_names[k]);
        }
        for (int k = 0; dev[i].in_names && k < dev[i].n_in_names && strlen(inames) + 30 < sizeof inames; k++) {
            snprintf(inames + strlen(inames), sizeof inames - strlen(inames), "%s%s", k ? "|" : "", dev[i].in_names[k]);
        }
        if (len + 700 + strlen(onames) + strlen(inames) >= n) break; /* (does not fit: the rest is left out, as before) */
        len += (size_t)snprintf(out + len, n - len, "%s\t%s%s\t%d\t%d\t%s\t%.1f\t%.1f\t%d\t%s\t%s\t%s\n", dev[i].uid, dev[i].name, dev[i].is_default ? " (default)" : "", dev[i].in_channels,
                                dev[i].out_channels, dev[i].api, dev[i].low_out_ms, dev[i].low_in_ms, dev[i].loopback, bufs, onames, inames);
    }
    return count;
}

/* the WASAPI device that is the same hardware as an ASIO driver: the same name, or the one the Windows default is. "" = the default */
static void wasapi_twin(const vaud_backend *be, const char *uid, int want_input, char *dst, size_t n) {
    dst[0] = 0;
    if (!uid[0]) {
        return;
    }
    vaud_device dev[96];
    int count = be->list(dev, 96);
    const char *name = shown(uid);
    for (int i = 0; i < count; i++) {
        if (!strcmp(dev[i].api, "WASAPI") && !dev[i].loopback && (want_input ? dev[i].in_channels > 0 : dev[i].out_channels > 0) &&
            (strstr(dev[i].name, name) || strstr(name, dev[i].name))) {
            snprintf(dst, n, "%s", dev[i].uid);
            return;
        }
    }
}

static vaud_config CUR; /* what runs now (the AUDIO page asks, vaud_apply starts from it) */

/* the rate a device runs at now ("" = the Windows default output), 0 when the list does not know it */
static double device_rate_of(const vaud_backend *be, const char *uid) {
    vaud_device dev[96];
    int count = be->list(dev, 96);
    for (int i = 0; i < count; i++) {
        if ((uid[0] && !strcmp(dev[i].uid, uid)) || (!uid[0] && dev[i].is_default && dev[i].out_channels > 0)) {
            return dev[i].default_rate;
        }
    }
    return 0;
}

/* the chain of decisions that turns a configuration into an open (not started) stream, or says why not: the chosen device -> (not found) the default device -> (rate refused) the device's own rate
 * (only when follow_rate: at the start; a live change must keep the engine's rate) -> (exclusive refused) normal mode -> (ASIO busy) the same hardware through WASAPI. notes in plain words go to `note`.
 * cfg is updated to what was really opened. */
static vaud_error open_chain(const vaud_backend *be, vaud_config *cfg, int follow_rate, vaud_opened *res, char *note, size_t noten, char *err, size_t errn) {
    vaud_open_req req;
    memset(&req, 0, sizeof req);
    snprintf(req.out_uid, sizeof req.out_uid, "%s", cfg->output);
    snprintf(req.in_uid, sizeof req.in_uid, "%s", cfg->input);
    req.rate = cfg->rate;
    req.frames = cfg->buffer;
    req.out_first = cfg->out_first;
    req.in_l = cfg->in_l;
    req.in_r = cfg->in_r;
    req.exclusive = cfg->exclusive;
    memset(res, 0, sizeof *res);
    if (follow_rate && (cfg->exclusive || !strncmp(cfg->output, "asio:", 5))) {
        /* exclusive mode and ASIO set the CLOCK of the device to the rate they ask for (the RME follows): so they ask for the rate the device runs at now, and norns follows it. shared mode never needs this */
        double dr = device_rate_of(be, cfg->output);
        if (dr > 0 && rate_ok((unsigned)dr) && (unsigned)dr != cfg->rate) {
            note_add(note, noten, "the device runs at %.0f Hz: norns follows it (%u Hz was asked for) so that its clock is not changed", dr, cfg->rate);
            cfg->rate = (unsigned)dr;
            req.rate = cfg->rate;
        }
    }
    vaud_error e = be->open(&req, card_callback, NULL, res, err, errn);
    S.clock_rate = 0;
    if (e != VAUD_OK && e != VAUD_CLOCK && be->card_clock && strncmp(cfg->output, "asio:", 5) != 0) {
        /* the card is there, but Windows refuses it: very often another program (an ASIO driver that is running) has set the card's clock to another rate, and the endpoint then answers "invalid device" or
         * "invalid sample rate" to any other. look at the devices again, then ask the card which rate it takes now */
        if (be->refresh) {
            be->refresh();
        }
        double clk = be->card_clock(cfg->output);
        if (clk > 0 && rate_ok((unsigned)clk) && (unsigned)clk != req.rate) {
            fprintf(stderr, "audio: '%s' was refused at %u Hz (%s); the card's clock is at %.0f Hz (another program set it)\n", cfg->output[0] ? shown(cfg->output) : "the default device", req.rate, err, clk);
            if (follow_rate) {
                unsigned asked = cfg->rate;
                cfg->rate = (unsigned)clk;
                req.rate = (unsigned)clk;
                e = be->open(&req, card_callback, NULL, res, err, errn);
                if (e == VAUD_OK) {
                    note_add(note, noten, "the card runs at %.0f Hz; another program set it: norns follows it (%u Hz was asked for)", clk, asked);
                    return VAUD_OK;
                }
                cfg->rate = asked;
            }
            S.clock_rate = (unsigned)clk;
            snprintf(err, errn, "the card runs at %.0f Hz, norns at %u Hz", clk, cfg->rate);
            return VAUD_CLOCK;
        }
    }
    if (e != VAUD_OK && req.exclusive) {
        fprintf(stderr, "audio: exclusive mode of '%s' %s (%s); trying the normal (shared) mode\n", cfg->output[0] ? shown(cfg->output) : "the default device", error_words(e), err);
        req.exclusive = 0;
        cfg->exclusive = 0;
        e = be->open(&req, card_callback, NULL, res, err, errn);
        if (e == VAUD_OK) {
            note_add(note, noten, "exclusive mode was refused (%.120s): normal mode is used", err[0] ? err : "another program has the device, or it takes no such format");
        }
    }
    if (e == VAUD_NOT_FOUND && cfg->output[0]) {
        /* the chosen device is not there (unplugged, renamed): the default device, and say so */
        fprintf(stderr, "audio: output '%s' %s (%s); trying the default device\n", cfg->output, error_words(e), err);
        vaud_open_req r2 = req;
        r2.out_uid[0] = 0;
        r2.out_first = 1;
        vaud_error e2 = be->open(&r2, card_callback, NULL, res, err, errn);
        if (e2 == VAUD_OK) {
            req = r2;
            note_add(note, noten, "audio device '%.60s' not found, using the default device", shown(cfg->output));
            cfg->output[0] = 0;
            cfg->out_first = 1;
        }
        e = e2;
    }
    if (e == VAUD_BAD_RATE && res->rate != 0 && follow_rate) {
        /* shared mode keeps the rate the device runs at: follow it */
        fprintf(stderr, "audio: the device does not take %u Hz; trying %u Hz\n", cfg->rate, res->rate);
        cfg->rate = res->rate;
        req.rate = res->rate;
        e = be->open(&req, card_callback, NULL, res, err, errn);
    }
    if ((e == VAUD_BUSY || e == VAUD_FAILED) && !strncmp(req.out_uid, "asio:", 5)) {
        /* an ASIO driver is normally used by one program at a time: the program that has it (the DAW) keeps it. the same hardware through WASAPI shared mode can be used next to it */
        char twin[192], twin_in[192];
        wasapi_twin(be, req.out_uid, 0, twin, sizeof twin);
        wasapi_twin(be, req.in_uid, 1, twin_in, sizeof twin_in);
        fprintf(stderr, "audio: ASIO driver '%s' %s (%s); trying WASAPI%s%s\n", shown(req.out_uid), error_words(e), err, twin[0] ? " on " : "", twin[0] ? shown(twin) : "");
        vaud_open_req r2 = req;
        snprintf(r2.out_uid, sizeof r2.out_uid, "%s", twin);
        snprintf(r2.in_uid, sizeof r2.in_uid, "%s", twin_in);
        r2.out_first = 1;
        r2.frames = 0;
        r2.exclusive = 0;
        vaud_error e2 = be->open(&r2, card_callback, NULL, res, err, errn);
        if (e2 == VAUD_OK) {
            note_add(note, noten, "ASIO driver '%.50s' is busy: another program has it (close its audio, or use the driver's multi-client mode). Using WASAPI%s%.50s instead", shown(req.out_uid),
                     twin[0] ? " on " : "", twin[0] ? shown(twin) : "");
            snprintf(cfg->output, sizeof cfg->output, "%s", twin);
            snprintf(cfg->input, sizeof cfg->input, "%s", twin_in);
            cfg->out_first = 1;
            cfg->buffer = 0;
            cfg->exclusive = 0;
        }
        e = e2;
    }
    return e;
}

/* how many frames one card callback may have: the callback runs that many frames in engine blocks of S.frames, one after the other, and the bridge to scsynth holds 16 blocks (12 of them can be in flight, the rest is
 * the hold-back): up to 2048 frames as always, and more when the engine block is larger (12 blocks of it). a bigger card buffer is refused with a plain sentence when it is opened, not played as noise */
static unsigned card_frames_max(void) {
    unsigned m = S.frames * 12u;
    return m < 2048u ? 2048u : (m > CARDMAX ? CARDMAX : m);
}
static int g_size_refused; /* the last open was refused for the size of the card's buffer: reopening cannot cure that */

/* the stream that was opened runs: the engine takes the card's clock. returns 0 = ok */
static int activate(const vaud_opened *res, const vaud_config *cfg, char *err, size_t errn) {
    g_size_refused = 0;
    if (res->frames > card_frames_max()) {
        snprintf(err, errn, "the card's buffer of %u frames is more than the engine can follow at a block of %u frames (at most %u): choose a smaller BUFFER on SYSTEM > AUDIO, or a larger block= in audio.conf", res->frames, S.frames, card_frames_max());
        fprintf(stderr, "audio: %s\n", err);
        g_size_refused = 1;
        BE->close();
        return -1;
    }
    S.clock_rate = 0;
    S.opened = *res;
    S.card_frames = 0;
    rate_watch_reset();
    fifos_primed = 0;
    atomic_store(&mic_ring.active, res->in_active && res->in_separate ? 1 : 0); /* (a duplex stream gives its input in the callback; a separate one arrives through vaud_push_mic) */
    verdandi_jack_null_external_clock(1);
    if (BE->start(err, errn) != 0) {
        BE->close();
        verdandi_jack_null_external_clock(0);
        atomic_store(&mic_ring.active, 0);
        return -1;
    }
    CUR = *cfg;
    CUR.rate = S.conf_rate ? S.conf_rate : cfg->rate; /* what was asked for, not the rate that was followed from the card: the AUDIO page writes this back to audio.conf */
    S.mode = VAUD_MODE_DEVICE;
    return 0;
}

/* activate, and when an ASIO driver opened but would not START (ASIOStart failed: another program took the card between the open and the start, a driver in a bad state): close it completely, say so in one line
 * and open the same hardware through WASAPI instead. never leaves the card half open: activate() closes the stream when the start fails */
static int activate_or_twin(const vaud_backend *be, vaud_opened *res, vaud_config *cfg, char *note, size_t noten, char *err, size_t errn) {
    if (activate(res, cfg, err, errn) == 0) {
        return 0;
    }
    if (strncmp(cfg->output, "asio:", 5) != 0) {
        return -1;
    }
    char twin[192], twin_in[192];
    wasapi_twin(be, cfg->output, 0, twin, sizeof twin);
    wasapi_twin(be, cfg->input, 1, twin_in, sizeof twin_in);
    fprintf(stderr, "audio: ASIO driver '%s' opened but would not start (%s): closed again; trying WASAPI%s%s\n", shown(cfg->output), err, twin[0] ? " on " : "", twin[0] ? shown(twin) : "");
    vaud_config c2 = *cfg;
    snprintf(c2.output, sizeof c2.output, "%s", twin);
    snprintf(c2.input, sizeof c2.input, "%s", twin_in);
    c2.out_first = 1;
    c2.buffer = 0;
    c2.exclusive = 0;
    vaud_error e = open_chain(be, &c2, 0, res, note, noten, err, errn);
    if (e == VAUD_OK && activate(res, &c2, err, errn) == 0) {
        note_add(note, noten, "ASIO driver '%.50s' would not start (another program has it?). Using WASAPI%s%.50s instead", shown(cfg->output), twin[0] ? " on " : "", twin[0] ? shown(twin) : "");
        *cfg = c2;
        return 0;
    }
    return -1;
}

static void log_device(const vaud_opened *res, const vaud_config *cfg) {
    int asio = strstr(res->host_api, "ASIO") != NULL;
    if (res->device_rate > 0) {
        fprintf(stderr, "audio: rates: the engine, softcut and tape run at %u Hz; the card itself runs at %.0f Hz (%s)%s\n", S.rate, res->device_rate,
                asio ? "read from the driver just before it was opened" : (res->exclusive ? "its Windows setting" : "its Windows setting: shared mode, Windows converts"),
                (unsigned)(res->device_rate + 0.5) == S.rate ? ", the same" : (asio || res->exclusive ? ": DIFFERENT, the pitch and speed of everything would be wrong" : ": Windows converts to the engine's rate"));
    } else {
        fprintf(stderr, "audio: rates: the engine, softcut and tape run at %u Hz; the card's own rate is not known (the measurement of the first seconds will say)\n", S.rate);
    }
    fprintf(stderr, "audio: device '%s' (%s%s), %u Hz, engine block %u frames (%.1f ms), card buffer %s, output latency %.1f ms\n", res->device_name, res->host_api, res->exclusive ? ", exclusive" : "", S.rate, S.frames,
            1000.0 * S.frames / S.rate, cfg->buffer ? "asked" : "auto", res->out_latency_ms);
    if (res->in_name[0]) {
        fprintf(stderr, "audio: input '%s'%s, input latency %.1f ms%s%s\n", res->in_name, res->in_active ? "" : " NOT running", res->in_latency_ms, res->in_note[0] ? ": " : "", res->in_note);
    }
}

void vaud_start(const vaud_backend *be, const vaud_config *cfg_in, const char *bridge_name, vaud_state *st_out) {
    vaud_config cfg = *cfg_in;
    memset(&S, 0, sizeof S);
    BE = be;
    sys_open = 0;
    atomic_store(&in_mode, VAUD_IN_OFF);
    ring_reset(&mic_ring);
    ring_reset(&sys_ring);
    atomic_store(&mic_ring.active, 0);
    atomic_store(&sys_ring.active, 0);
    measure_state = 0;
    S.measured_ms = -1;
    S.in_peak_db = -120;
    vaud_config_check(&cfg);
    S.rate = cfg.rate;
    S.conf_rate = cfg.rate;
    S.frames = cfg.period;
    WANT = cfg;
    want_set = 1;
    if (cfg.notes[0]) {
        fprintf(stderr, "audio: %s\n", cfg.notes);
    }
    if (be && be->describe) {
        char d[300];
        be->describe(d, sizeof d);
        const char *h = strstr(d, "host APIs:");
        snprintf(S.host_apis, sizeof S.host_apis, "%.110s", h ? h + 10 : d);
        char *br = strchr(S.host_apis, '['); /* "[no ASIO in this build]" is for the log, not for the page */
        if (br) {
            *br = 0;
        }
    }
    S.sys_available = 1;
    if (be) {
        vaud_device dv[96];
        int n = be->list(dv, 96), loops = 0;
        for (int i = 0; i < n; i++) {
            loops += dv[i].loopback ? 1 : 0;
        }
        if (n > 0 && loops == 0 && !be->has_direct_sys) {
            S.sys_available = 0;
            snprintf(S.sys_reason, sizeof S.sys_reason, "SYS (what Windows plays) is off: this PortAudio has no WASAPI loopback device");
            fprintf(stderr, "audio: %s. MIC and OFF work; the SYS choice is left out of the MIC button\n", S.sys_reason);
        }
    }
    fprintf(stderr, "audio: output chosen: %s%s%s%s, input: %s%s%s, rate asked for %u Hz (the card's own rate is followed when it is another: see the rates line), engine block %u, card buffer %s%s%s\n", cfg.output[0] ? "'" : "", cfg.output[0] ? cfg.output : "the Windows default device",
            cfg.output[0] ? "'" : "", cfg.out_first > 1 ? " (outputs from the channel shown below)" : "", cfg.input[0] ? "'" : "", cfg.input[0] ? cfg.input : "none", cfg.input[0] ? "'" : "", cfg.rate,
            cfg.period, cfg.buffer ? "" : "auto", cfg.exclusive ? ", exclusive" : "", cfg.force_null ? " (null audio forced)" : "");
    if (cfg.out_first > 1 || cfg.in_l != 1 || cfg.in_r != 2) {
        fprintf(stderr, "audio: channels: output pair starts at %d, input left %d right %d\n", cfg.out_first, cfg.in_l, cfg.in_r);
    }
    int use_card = !cfg.force_null && be != NULL;
    char err[256] = "";
    CUR = cfg;
    if (use_card) {
        vaud_opened res;
        vaud_error e = open_chain(be, &cfg, 1, &res, S.note, sizeof S.note, err, sizeof err);
        if (e == VAUD_OK) {
            S.rate = res.rate ? res.rate : cfg.rate;
            S.frames = cfg.period;
            verdandi_jack_null_configure(S.rate, S.frames);
            if (activate_or_twin(be, &res, &cfg, S.note, sizeof S.note, err, sizeof err) == 0) {
                log_device(&res, &cfg);
                if (res.in_note[0]) {
                    note_add(S.note, sizeof S.note, "%s%s", S.note[0] ? ". " : "", res.in_note);
                }
            } else {
                e = VAUD_FAILED;
            }
        }
        if (S.mode != VAUD_MODE_DEVICE && g_size_refused) {
            S.give_up = 1; /* a buffer the engine cannot follow: said, and not tried again and again */
            S.note[0] = 0;
            note_add(S.note, sizeof S.note, "no sound: %s", err);
            fprintf(stderr, "audio: %s\n", S.note);
            S.mode = VAUD_MODE_FALLBACK;
        } else if (S.mode != VAUD_MODE_DEVICE) {
            note_add(S.note, sizeof S.note, "no sound: audio device %s%.60s%s %s. null audio is used, tried again every 3 s", cfg.output[0] ? "'" : "(default)", shown(cfg.output), cfg.output[0] ? "'" : "", error_words(e));
            fprintf(stderr, "audio: %s (%s)\n", S.note, err);
            S.mode = VAUD_MODE_FALLBACK;
        }
    } else {
        S.mode = VAUD_MODE_NULL;
        fprintf(stderr, "audio: null audio (no sound device is opened)%s\n", cfg.force_null ? ", as chosen" : "");
    }
    if (S.mode != VAUD_MODE_DEVICE) {
        verdandi_jack_null_configure(S.rate, S.frames);
        verdandi_jack_null_external_clock(0);
        fprintf(stderr, "audio: null clock, %u Hz, %u frames per block\n", S.rate, S.frames);
    }
    fprintf(stderr, "audio: input is OFF at the start (nothing reaches norns until MIC or SYS is chosen)\n");
    if (bridge_name && *bridge_name) {
        bridge_up = verdandi_bridge_host_start(bridge_name, S.rate, S.frames) == 0;
    }
    if (use_card && !watch_running) {
        watch_running = 1;
        pthread_create(&watch_thread, NULL, watch_run, NULL);
    }
    if (st_out) {
        *st_out = S;
    }
}

const vaud_config *vaud_current_config(void) { return &CUR; }

static int apply_unlocked(const vaud_config *want, char *msg, size_t n);
static pthread_mutex_t apply_lock = PTHREAD_MUTEX_INITIALIZER;

int vaud_apply(const vaud_config *want, char *msg, size_t n) {
    pthread_mutex_lock(&apply_lock);
    int rc = apply_unlocked(want, msg, n);
    pthread_mutex_unlock(&apply_lock);
    return rc;
}

static int apply_unlocked(const vaud_config *want, char *msg, size_t n) {
    msg[0] = 0;
    if (!BE || S.mode == VAUD_MODE_NONE || S.mode == VAUD_MODE_NULL) {
        snprintf(msg, n, "audio is off (null audio was chosen)");
        return 1;
    }
    vaud_config cfg = *want, old = CUR;
    old.rate = S.rate; /* (CUR keeps the rate that was asked for; the engine runs at the one that was followed) */
    S.give_up = 0;
    cfg.rate = S.rate; /* the engine's rate and block stay: scsynth and crone run on */
    cfg.period = S.frames;
    cfg.force_null = 0;
    cfg.notes[0] = 0;
    vaud_config_check(&cfg);
    vaud_config chosen = cfg; /* what the user chose: the wanted device from now on, whatever replaces it when it is not there */
    vaud_input_set(0, 0); /* a new device: the input is OFF again (nothing reaches norns by surprise) */
    S.input = VAUD_IN_OFF;
    S.sys_note[0] = 0;
    atomic_store(&mic_ring.active, 0);
    if (S.mode == VAUD_MODE_DEVICE) {
        BE->close(); /* the callback thread is gone when this returns */
    }
    verdandi_jack_null_external_clock(0); /* the engine goes on, on its own clock, while the stream is reopened */
    S.mode = VAUD_MODE_FALLBACK;
    char note[480] = "", err[256] = "", why[256] = "";
    vaud_opened res;
    vaud_error e = open_chain(BE, &cfg, 0, &res, note, sizeof note, err, sizeof err);
    if (e == VAUD_OK && res.rate && res.rate != S.rate) {
        BE->close();
        snprintf(why, sizeof why, "'%.60s' runs at %u Hz and norns at %u Hz (set rate= in audio.conf and restart)", res.device_name, res.rate, S.rate);
        e = VAUD_BAD_RATE;
    } else if (e == VAUD_BAD_RATE && err[0] && !strncmp(cfg.output, "asio:", 5)) {
        snprintf(why, sizeof why, "%.200s", err);
    } else if (e != VAUD_OK) {
        snprintf(why, sizeof why, "'%.60s' %s", cfg.output[0] ? shown(cfg.output) : "the default device", error_words(e));
    }
    if (e == VAUD_OK && activate_or_twin(BE, &res, &cfg, note, sizeof note, err, sizeof err) == 0) {
        S.note[0] = 0;
        note_add(S.note, sizeof S.note, "%s", note);
        if (res.in_note[0]) {
            note_add(S.note, sizeof S.note, "%s%s", S.note[0] ? ". " : "", res.in_note);
        }
        log_device(&res, &cfg);
        WANT = chosen;
        want_set = 1;
        away_backoff = 12;
        told_away = 0;
        set_wanted_note();
        snprintf(msg, n, "%s", S.note);
        return 0;
    }
    fprintf(stderr, "audio: the new setting could not be used: %s (%s); back to the old one\n", why, err);
    note[0] = 0;
    vaud_error e2 = open_chain(BE, &old, 0, &res, note, sizeof note, err, sizeof err);
    if (e2 == VAUD_OK && res.rate && res.rate != S.rate) {
        BE->close();
        e2 = VAUD_BAD_RATE;
    }
    if (e2 == VAUD_OK && activate(&res, &old, err, sizeof err) == 0) {
        S.note[0] = 0;
        log_device(&res, &old);
        set_wanted_note();
        snprintf(msg, n, "%s: back to %.60s", why, res.device_name);
        return 1;
    }
    S.mode = VAUD_MODE_FALLBACK;
    snprintf(S.note, sizeof S.note, "no sound: %s, and the old device cannot be opened either. null audio is used, the chosen device is tried again every 3 s", why);
    fprintf(stderr, "audio: %s\n", S.note);
    snprintf(msg, n, "%s", S.note);
    return 2;
}

/* ---- the watchdog. (1) a card that stops calling back is reopened once after 2 s. (2) while there is NO sound (null audio, whatever the reason: the card was pulled, not listed yet, busy, its clock at another rate)
 * the chosen device is tried again every 3 s, for ever, quietly (one line when it fails the first time, none after, one when it works). (3) while the sound plays on ANOTHER device than the chosen one (the Windows
 * default took over), the chosen one is looked for every 3 s without touching the running stream; when it answers, the sound goes back to it. (4) a card that opens but stops calling back again and again is not
 * reopened in a loop: reopening does not cure that. M21 ---- */
static int same_device(const vaud_config *a, const vaud_config *b) { return !strcmp(a->output, b->output) && a->out_first == b->out_first; }
static void set_wanted_note(void) {
    S.wanted_note[0] = 0;
    if (want_set && S.mode == VAUD_MODE_DEVICE && !same_device(&WANT, &CUR)) {
        snprintf(S.wanted_note, sizeof S.wanted_note, "playing on %s%.60s%s; the chosen %s%.60s%s is not there, tried again every 3 s", CUR.output[0] ? "'" : "", CUR.output[0] ? shown(CUR.output) : "the Windows default device", CUR.output[0] ? "'" : "",
                 WANT.output[0] ? "'" : "", WANT.output[0] ? shown(WANT.output) : "default device", WANT.output[0] ? "'" : "");
    }
}

/* mode: 0 = the watchdog saw the card stop (close it, open the chosen device), 1 = there is no sound: try again, and do nothing when the sound runs by now */
static void recover(const char *why_stopped, int only_if_no_sound) {
    pthread_mutex_lock(&apply_lock);
    if (!BE || (S.mode != VAUD_MODE_DEVICE && S.mode != VAUD_MODE_FALLBACK) || (only_if_no_sound && S.mode != VAUD_MODE_FALLBACK) || S.give_up) {
        pthread_mutex_unlock(&apply_lock);
        return;
    }
    vaud_config cfg = want_set ? WANT : CUR;
    cfg.rate = S.rate;
    cfg.period = S.frames;
    if (S.mode == VAUD_MODE_FALLBACK && S.clock_rate != 0 && BE->card_clock) {
        /* the only reason for the retry is the card's rate: ask the ONE chosen device which rate it runs at now, nothing else (no restart of the host API, no other driver is looked at or loaded) */
        double clk = BE->card_clock(cfg.output);
        if (clk > 0 && rate_ok((unsigned)clk) && (unsigned)clk != S.rate) {
            S.clock_rate = (unsigned)clk;
            pthread_mutex_unlock(&apply_lock);
            return;
        }
    }
    int was_running = S.mode == VAUD_MODE_DEVICE;
    if (was_running) {
        BE->close();
    }
    verdandi_jack_null_external_clock(0);
    S.mode = VAUD_MODE_FALLBACK;
    if (BE->refresh && strncmp(cfg.output, "asio:", 5) != 0) {
        BE->refresh(); /* (an ASIO driver does not come and go with the devices of Windows: no restart of the host API, no scan of the other drivers) */
    }
    char note[480] = "", err[256] = "";
    vaud_opened res;
    vaud_error e = open_chain(BE, &cfg, 0, &res, note, sizeof note, err, sizeof err);
    if (e == VAUD_OK && res.rate && res.rate != S.rate) {
        BE->close();
        S.clock_rate = res.rate;
        e = VAUD_CLOCK;
    } else if (e == VAUD_BAD_RATE && res.rate && res.rate != S.rate && !strncmp(cfg.output, "asio:", 5)) {
        /* an ASIO card whose clock another program set to another rate: not changed by us; tried again every 3 s (and the page says why) */
        S.clock_rate = res.rate;
        e = VAUD_CLOCK;
    }
    if (e == VAUD_OK && activate_or_twin(BE, &res, &cfg, note, sizeof note, err, sizeof err) == 0) {
        S.note[0] = 0;
        note_add(S.note, sizeof S.note, "the sound card was reopened (%s)%s%s", why_stopped, note[0] ? ". " : "", note);
        fprintf(stderr, "audio: %s\n", S.note);
        log_device(&res, &cfg);
        set_wanted_note();
        told_away = 0;
    } else {
        static unsigned long long last_say;
        unsigned long long nowus = verdandi_bridge_now_us();
        S.mode = VAUD_MODE_FALLBACK;
        S.note[0] = 0;
        note_add(S.note, sizeof S.note, "no sound: audio device %s%.60s%s %s. null audio is used, the device is tried again every 3 s", cfg.output[0] ? "'" : "(default)", shown(cfg.output), cfg.output[0] ? "'" : "", error_words(e == VAUD_OK ? VAUD_FAILED : e));
        if (g_size_refused) {
            S.give_up = 1; /* reopening cannot cure a buffer that is too big for the engine: no retry loop until the user applies something else */
            snprintf(S.note + strlen(S.note), sizeof S.note - strlen(S.note), ". %.200s", err);
        }
        if (was_running || nowus - last_say > 60ULL * 1000000ULL || !last_say) { /* the first time, then once a minute: a card that stays away is not a stream of log lines */
            fprintf(stderr, "audio: %s (%s; %s)\n", S.note, why_stopped, err);
            last_say = nowus;
        }
    }
    pthread_mutex_unlock(&apply_lock);
}

/* the sound plays on a fallback device: has the chosen one come back? looked at without touching the stream; only when it answers is the stream closed and the chosen device opened. when that does not work the
 * fallback device is opened again (one short gap) and the next look is later (doubling up to a minute) so that a device that is listed but does not open cannot make a click every 3 s */
static void try_return(void) {
    pthread_mutex_lock(&apply_lock);
    if (!BE || S.mode != VAUD_MODE_DEVICE || !want_set || same_device(&WANT, &CUR) || S.give_up) {
        pthread_mutex_unlock(&apply_lock);
        return;
    }
    if (BE->present && BE->present(WANT.output) == 0) {
        pthread_mutex_unlock(&apply_lock);
        return;
    }
    vaud_config old = CUR, cfg = WANT;
    old.rate = S.rate;
    cfg.rate = S.rate;
    cfg.period = S.frames;
    char note[480] = "", err[256] = "";
    vaud_opened res;
    BE->close();
    verdandi_jack_null_external_clock(0);
    S.mode = VAUD_MODE_FALLBACK;
    if (BE->refresh && strncmp(cfg.output, "asio:", 5) != 0) {
        BE->refresh();
    }
    vaud_error e = open_chain(BE, &cfg, 0, &res, note, sizeof note, err, sizeof err);
    if (e == VAUD_OK && res.rate == S.rate && same_device(&cfg, &WANT) && activate_or_twin(BE, &res, &cfg, note, sizeof note, err, sizeof err) == 0 && same_device(&cfg, &WANT)) {
        S.note[0] = 0;
        note_add(S.note, sizeof S.note, "back on '%.60s': it answers again%s%s", cfg.output[0] ? shown(cfg.output) : "the default device", note[0] ? ". " : "", note);
        fprintf(stderr, "audio: the chosen device '%s' answers again: the sound is back on it\n", cfg.output[0] ? cfg.output : "(default)");
        log_device(&res, &cfg);
        away_backoff = 12;
        told_away = 0;
        set_wanted_note();
        pthread_mutex_unlock(&apply_lock);
        return;
    }
    if (e == VAUD_OK) {
        BE->close(); /* (it opened something else again: not the chosen device) */
    }
    if (S.mode == VAUD_MODE_DEVICE) {
        BE->close();
    }
    away_backoff = away_backoff < 240 ? away_backoff * 2 : 240;
    vaud_error e2 = open_chain(BE, &old, 0, &res, note, sizeof note, err, sizeof err);
    if (e2 == VAUD_OK && res.rate == S.rate && activate(&res, &old, err, sizeof err) == 0) {
        set_wanted_note();
    } else {
        S.mode = VAUD_MODE_FALLBACK;
        S.note[0] = 0;
        note_add(S.note, sizeof S.note, "no sound: neither the chosen device nor '%.60s' can be opened now. null audio is used, tried again every 3 s", old.output[0] ? shown(old.output) : "the default device");
        fprintf(stderr, "audio: %s (%s)\n", S.note, err);
    }
    pthread_mutex_unlock(&apply_lock);
}

static void *watch_run(void *arg) {
    (void)arg;
    unsigned long long last = 0;
    int still = 0, fallback_ticks = 0, away_ticks = 0, stalls = 0;
    time_t last_stall = 0;
    while (watch_running) {
        struct timespec ts = {0, 250 * 1000000L};
        nanosleep(&ts, NULL);
        drain_events();
        /* the plug-in's pump (companion) is driven by the host's blocks: a host that is stopped, paused or slow is no stalled card, and closing the pump ends the program (no watchdog for it) */
        if (S.mode == VAUD_MODE_DEVICE && !(BE && BE->name && strcmp(BE->name, "pump") == 0)) {
            unsigned long long now = atomic_load(&cb_count);
            if (now == last) {
                if (++still >= 8) { /* two seconds without a callback */
                    still = 0;
                    time_t t = time(NULL);
                    stalls = (t - last_stall < 40) ? stalls + 1 : 1; /* (stalls of one card that keep coming back within 40 s of each other) */
                    last_stall = t;
                    if (stalls > 3) {
                        /* the card opens and stops calling back again and again: reopening cannot cure it (a buffer it cannot run, a driver in a bad state): stop, and say so */
                        pthread_mutex_lock(&apply_lock);
                        if (S.mode == VAUD_MODE_DEVICE) {
                            BE->close();
                            verdandi_jack_null_external_clock(0);
                            S.mode = VAUD_MODE_FALLBACK;
                            S.give_up = 1;
                            S.note[0] = 0;
                            note_add(S.note, sizeof S.note, "no sound: the card opens but stops calling back again and again. Verdandi stopped reopening it (that does not help): choose another buffer or device on SYSTEM > AUDIO, or restart");
                            fprintf(stderr, "audio: %s\n", S.note);
                        }
                        pthread_mutex_unlock(&apply_lock);
                    } else {
                        fprintf(stderr, "audio: the card has not called back for 2 seconds: reopening it\n");
                        recover("it stopped answering", 0);
                    }
                    last = atomic_load(&cb_count);
                }
            } else {
                still = 0;
                last = now;
            }
            fallback_ticks = 0;
            if (want_set && !same_device(&WANT, &CUR)) { /* the sound plays on another device than the chosen one */
                if (++away_ticks >= away_backoff) {
                    away_ticks = 0;
                    if (!told_away) {
                        told_away = 1;
                        fprintf(stderr, "audio: %s\n", S.wanted_note[0] ? S.wanted_note : "the sound plays on another device than the chosen one");
                    }
                    try_return();
                    last = atomic_load(&cb_count);
                }
            } else {
                away_ticks = 0;
            }
        } else if (S.mode == VAUD_MODE_FALLBACK && !S.give_up) {
            still = 0;
            away_ticks = 0;
            if (++fallback_ticks >= 12) { /* every 3 s, for every reason: the card was pulled, is not listed yet, is busy, its clock is at another rate */
                fallback_ticks = 0;
                recover("the card answers again", 1);
                last = atomic_load(&cb_count);
            }
        } else {
            still = 0;
            fallback_ticks = 0;
            away_ticks = 0;
        }
    }
    return NULL;
}

int vaud_input_set(int mic_on, int sys_on) {
    if (sys_on && !S.sys_available) {
        snprintf(S.sys_note, sizeof S.sys_note, "%s", S.sys_reason);
        return 1;
    }
    if (sys_on && S.mode == VAUD_MODE_DEVICE && (S.opened.exclusive || strstr(S.opened.host_api, "ASIO"))) {
        /* exclusive and ASIO take the card away from Windows: there is no Windows sound on it to listen to */
        snprintf(S.sys_note, sizeof S.sys_note, "SYS only hears Windows sound in normal mode");
        return 1;
    }
    if (sys_on) {
        if (!sys_open) {
            char name[128] = "", err[200] = "";
            if (!BE || !BE->open_sys) {
                snprintf(S.sys_note, sizeof S.sys_note, "SYS (the system's sound) is not available here");
                return 1;
            }
            ring_reset(&sys_ring);
            atomic_store(&sys_ring.active, 1);
            if (BE->open_sys(S.rate, S.frames, name, sizeof name, err, sizeof err) != 0) {
                atomic_store(&sys_ring.active, 0);
                snprintf(S.sys_note, sizeof S.sys_note, "SYS: %.150s", err[0] ? err : "no loopback device (WASAPI loopback of the default output)");
                fprintf(stderr, "audio: %s\n", S.sys_note);
                return 1;
            }
            sys_open = 1;
            S.sys_note[0] = 0;
            fprintf(stderr, "audio: SYS: listening to what Windows plays ('%s', loopback)\n", name);
        }
        S.input = VAUD_IN_SYS;
        atomic_store(&in_mode, VAUD_IN_SYS);
        return 0;
    }
    if (sys_open && BE && BE->close_sys) {
        atomic_store(&sys_ring.active, 0);
        BE->close_sys();
        sys_open = 0;
    }
    if (mic_on) {
        if (S.mode != VAUD_MODE_DEVICE || !S.opened.in_active) {
            if (S.mode == VAUD_MODE_DEVICE && CUR.input[0]) {
                char why[100] = "";
                if (S.opened.in_note[0]) {
                    snprintf(why, sizeof why, " (%.80s)", S.opened.in_note);
                }
                snprintf(S.sys_note, sizeof S.sys_note, "MIC: '%.40s' did not open%s. Choose it again on SYSTEM > AUDIO > INPUT, or close the program that uses it", shown(CUR.input), why);
            } else if (S.mode != VAUD_MODE_DEVICE) {
                snprintf(S.sys_note, sizeof S.sys_note, "MIC: there is no sound card running (see SYSTEM > AUDIO)");
            } else {
                snprintf(S.sys_note, sizeof S.sys_note, "MIC needs an INPUT: choose one on SYSTEM > AUDIO");
            }
            return 1;
        }
        S.sys_note[0] = 0;
        S.input = VAUD_IN_MIC;
        atomic_store(&in_mode, VAUD_IN_MIC);
        return 0;
    }
    S.input = VAUD_IN_OFF;
    atomic_store(&in_mode, VAUD_IN_OFF);
    return 0;
}

void vaud_stop(void) {
    if (watch_running) {
        watch_running = 0;
        pthread_join(watch_thread, NULL);
    }
    if (BE && sys_open && BE->close_sys) {
        atomic_store(&sys_ring.active, 0);
        BE->close_sys();
        sys_open = 0;
    }
    if (BE && S.mode == VAUD_MODE_DEVICE) {
        BE->close();
    }
    if (bridge_up) {
        verdandi_bridge_host_stop();
        bridge_up = 0;
    }
    S.mode = VAUD_MODE_NONE;
}

const vaud_state *vaud_get_state(void) { return &S; }

void vaud_bridge_stats(unsigned long long *to_sc, unsigned long long *from_sc, unsigned long long *underruns, unsigned long long *drops, int *attached) {
    verdandi_bridge_host_stats(to_sc, from_sc, underruns, drops, attached);
}
