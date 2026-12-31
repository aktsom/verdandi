// midi_port.cc: see midi_port.h
#include "midi_port.h"

#include <math.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#define RING 8192
#define PEND 256
#define HELD 128
#define HELD_BYTES 64

struct vmidi_port {
    const vmidi_backend *be;
    void *in, *out;
    vmidi_hooks hooks;
    const volatile uint8_t *clock_enabled;

    pthread_mutex_t lock;
    pthread_cond_t cond;
    vmidi_probe_fn probe;
    void *probe_user;
    uint8_t ring[RING];
    size_t head, count;
    int closed;
    int refs;

    /* the song position pointer being collected */
    int spp_pos; /* 0 = none, 1 = waiting for the lsb, 2 = waiting for the msb */
    uint8_t spp_lsb;

    /* the interval of the clock ticks: Welford over the window */
    double last_tick_us;
    double last_tick_wall_us; /* when the last tick came in, on this computer's monotonic clock (a port that is fed by the plug-in's pump has no backend clock) */
    unsigned long long n, ticks;
    double mean, m2, mn, mx;
    unsigned long long dropped, bytes;

    /* P2i: messages that wait for their time (vmidi_port_push_in): a small FIFO, due times in wall_now_us(), never decreasing */
    struct { double due, queued, planned; uint8_t n, b[3]; } pend[PEND];
    size_t pend_head, pend_count;

    /* P2o: the gate (vmidi_port_set_gate): while it says "closed" what comes in is held for hold_us, then dropped; when it opens the held messages that are still fresh go to norns, in order */
    vmidi_gate_fn gate;
    void *gate_user;
    double gate_hold_us;
    struct { double t; uint8_t n, b[HELD_BYTES]; } held[HELD];
    size_t held_head, held_count;
    unsigned long long gate_dropped, gate_replayed;

    /* MIDI PORTS step 1 (the plug-in's companion; vmidi_port_set_flush): what a script has left ON on the output: the notes (16 channels x 128 bits), the sustain pedals that are down, the channels that were used. */
    int flush_on_close;
    uint8_t notes_on[16][16];
    uint16_t sustain_down, chan_used;
};

static void rx_core(vmidi_port *p, const uint8_t *d, size_t n, int timed, double seconds, double mono_us);
static double wall_now_us(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec * 1e6 + (double)ts.tv_nsec / 1e3;
}
/* (lock held) P2o: held messages: the ones that waited too long are dropped; when the gate is open the rest go into the ring, oldest first */
static void gate_step(vmidi_port *p, double now) {
    if (!p->gate) return;
    int open = -1;
    while (p->held_count > 0) {
        size_t h = p->held_head;
        if (now - p->held[h].t > p->gate_hold_us) {
            p->gate_dropped++;
        } else {
            if (open < 0) open = p->gate(p->gate_user) ? 1 : 0;
            if (!open) break;
            for (size_t i = 0; i < p->held[h].n; i++) {
                if (p->count >= RING) { p->dropped++; continue; }
                p->ring[(p->head + p->count) % RING] = p->held[h].b[i];
                p->count++;
                p->bytes++;
            }
            p->gate_replayed++;
        }
        p->held_head = (p->held_head + 1) % HELD;
        p->held_count--;
    }
}
static void rx(void *user, const uint8_t *d, size_t n) {
    vmidi_port *p = (vmidi_port *)user;
    vmidi_probe_fn probe = p->probe;
    if (probe && probe(p->probe_user, d, n, p->be && p->be->now_us ? p->be->now_us() : 0)) {
        return;
    }
    rx_core(p, d, n, 0, 0, 0);
}

void vmidi_port_feed_timed(vmidi_port *p, const uint8_t *d, size_t n, double seconds, double mono_us) {
    if (p) rx_core(p, d, n, 1, seconds, mono_us);
}

static void rx_core(vmidi_port *p, const uint8_t *d, size_t n, int timed, double seconds, double mono_us) {
    for (size_t i = 0; i < n; i++) {
        uint8_t b = d[i];
        if (b >= 0xf8) {
            if (b == 0xf8 || b == 0xfa || b == 0xfb || b == 0xfc) {
                if (p->clock_enabled == NULL || *p->clock_enabled) {
                    double t = timed ? mono_us : (p->be && p->be->now_us ? p->be->now_us() : 0);
                    if (b == 0xf8) {
                        pthread_mutex_lock(&p->lock);
                        if (p->last_tick_us > 0) {
                            double dt = t - p->last_tick_us;
                            if (dt < 2e6) {
                                p->n++;
                                double delta = dt - p->mean;
                                p->mean += delta / (double)p->n;
                                p->m2 += delta * (dt - p->mean);
                                if (p->n == 1 || dt < p->mn) p->mn = dt;
                                if (dt > p->mx) p->mx = dt;
                            }
                        }
                        p->last_tick_us = t;
                        p->last_tick_wall_us = wall_now_us();
                        p->ticks++;
                        pthread_mutex_unlock(&p->lock);
                    }
                    if (timed && p->hooks.clock_msg_at) {
                        p->hooks.clock_msg_at(b, seconds);
                    } else if (p->hooks.clock_msg) {
                        p->hooks.clock_msg(b);
                    }
                }
            }
        } else if (b >= 0x80) {
            p->spp_pos = (b == 0xf2) ? 1 : 0;
        } else if (p->spp_pos == 1) {
            p->spp_lsb = b;
            p->spp_pos = 2;
        } else if (p->spp_pos == 2) {
            p->spp_pos = 0;
            if (p->hooks.clock_spp && (p->clock_enabled == NULL || *p->clock_enabled)) {
                p->hooks.clock_spp((uint16_t)(p->spp_lsb | (b << 7)));
            }
        }
    }
    vmidi_port_push(p, d, n);
}

void vmidi_port_push(vmidi_port *p, const uint8_t *d, size_t n) {
    pthread_mutex_lock(&p->lock);
    if (p->gate) {
        gate_step(p, wall_now_us());
        if (p->held_count > 0 || !p->gate(p->gate_user)) { /* closed (or older messages still wait: the order stays) */
            if (n > 0 && n <= HELD_BYTES && p->held_count < HELD) {
                size_t at = (p->held_head + p->held_count) % HELD;
                p->held[at].t = wall_now_us();
                p->held[at].n = (uint8_t)n;
                memcpy(p->held[at].b, d, n);
                p->held_count++;
            } else {
                p->gate_dropped++;
            }
            pthread_cond_signal(&p->cond); /* the reader looks again in a moment (it waits in short slices while something is held) */
            pthread_mutex_unlock(&p->lock);
            return;
        }
    }
    for (size_t i = 0; i < n; i++) {
        if (p->count >= RING) {
            p->dropped++;
            continue;
        }
        p->ring[(p->head + p->count) % RING] = d[i];
        p->count++;
        p->bytes++;
    }
    pthread_cond_signal(&p->cond);
    pthread_mutex_unlock(&p->lock);
}

/* P2i: bytes that belong to a later moment (the plug-in's host controllers, spread the way the host's block timeline spreads them). They go into the ring when their time has come, by the reader. A message of
 * 1 to 3 bytes; anything else, no delay, or a full queue = at once (nothing is ever lost or reordered by this: the queue is a FIFO and the reader only takes from its head) */
static int port_trace(void) {
    static int t = -1;
    if (t < 0) {
        const char *e = getenv("VERDANDI_PUSH_TRACE");
        t = (e && e[0] && e[0] != '0') ? 1 : 0;
    }
    return t;
}
void vmidi_port_push_in(vmidi_port *p, const uint8_t *d, size_t n, double delay_us) {
    if (delay_us <= 0 || n == 0 || n > 3) {
        vmidi_port_push(p, d, n);
        return;
    }
    pthread_mutex_lock(&p->lock);
    if (p->pend_count >= PEND) {
        pthread_mutex_unlock(&p->lock);
        vmidi_port_push(p, d, n);
        return;
    }
    size_t at = (p->pend_head + p->pend_count) % PEND;
    p->pend[at].queued = wall_now_us();
    p->pend[at].planned = delay_us;
    p->pend[at].due = p->pend[at].queued + delay_us;
    p->pend[at].n = (uint8_t)n;
    memcpy(p->pend[at].b, d, n);
    p->pend_count++;
    pthread_cond_signal(&p->cond);
    pthread_mutex_unlock(&p->lock);
}

/* (lock held) moves the messages whose time has come into the ring; returns the wait in microseconds until the next one, or -1 if none waits */
static double release_due_pend(vmidi_port *p, double now);
static double release_due(vmidi_port *p) {
    double now = wall_now_us();
    gate_step(p, now);
    double w = release_due_pend(p, now);
    if (p->held_count > 0 && (w < 0 || w > 2000.0)) w = 2000.0; /* P2o: held messages: look again in 2 ms (the gate may open) */
    return w;
}
static double release_due_pend(vmidi_port *p, double now) {
    while (p->pend_count > 0) {
        double due = p->pend[p->pend_head].due;
        if (due > now) return due - now;
        if (port_trace()) {
            fprintf(stderr, "companion: push-trace: delivered to norns: %02x %u %u after %.0f us (planned %.0f us)%s\n", p->pend[p->pend_head].b[0], p->pend[p->pend_head].n > 1 ? p->pend[p->pend_head].b[1] : 0,
                    p->pend[p->pend_head].n > 2 ? p->pend[p->pend_head].b[2] : 0, now - p->pend[p->pend_head].queued, p->pend[p->pend_head].planned, p->count + p->pend[p->pend_head].n > RING ? "; RING FULL: DROPPED" : "");
        }
        for (size_t i = 0; i < p->pend[p->pend_head].n; i++) {
            if (p->count >= RING) {
                p->dropped++;
                continue;
            }
            p->ring[(p->head + p->count) % RING] = p->pend[p->pend_head].b[i];
            p->count++;
            p->bytes++;
        }
        p->pend_head = (p->pend_head + 1) % PEND;
        p->pend_count--;
    }
    return -1;
}

/* what the backend said at the last failed open of this thread: "input: ..." / "output: ..." with the system's own words and code (for the log of the plug-in; the page gets the shorter note) */
static __thread char LAST_OPEN_ERR[260];
const char *vmidi_port_last_open_error(void) { return LAST_OPEN_ERR; }

vmidi_port *vmidi_port_open(const vmidi_backend *be, int in_index, int out_index, const vmidi_hooks *hooks, const volatile uint8_t *clock_enabled, char *note, size_t noten) {
    vmidi_port *p = (vmidi_port *)calloc(1, sizeof *p);
    if (!p) return NULL;
    p->be = be;
    p->refs = 1;
    if (hooks) p->hooks = *hooks;
    p->clock_enabled = clock_enabled;
    pthread_mutex_init(&p->lock, NULL);
    pthread_cond_init(&p->cond, NULL);
    if (note && noten) note[0] = 0;
    LAST_OPEN_ERR[0] = 0;
    char err[160] = "";
    int busy = 0;
    if (in_index >= 0) {
        p->in = be->open_in(in_index, rx, p, err, sizeof err, &busy);
        if (!p->in) snprintf(LAST_OPEN_ERR, sizeof LAST_OPEN_ERR, "input: %s%s", busy ? "[busy] " : "", err[0] ? err : "no reason given");
        if (!p->in && note) {
            snprintf(note, noten, "%s", busy ? "held by another program (its input)" : (err[0] ? err : "the input did not open"));
        }
    }
    err[0] = 0;
    busy = 0;
    if (out_index >= 0) {
        p->out = be->open_out(out_index, err, sizeof err, &busy);
        if (!p->out) {
            size_t l = strlen(LAST_OPEN_ERR);
            snprintf(LAST_OPEN_ERR + l, sizeof LAST_OPEN_ERR - l, "%soutput: %s%s", l ? "; " : "", busy ? "[busy] " : "", err[0] ? err : "no reason given");
        }
        if (!p->out && note && !note[0]) {
            snprintf(note, noten, "%s", busy ? "held by another program (its output)" : (err[0] ? err : "the output did not open"));
        }
    }
    if (!p->in && !p->out) {
        pthread_mutex_destroy(&p->lock);
        pthread_cond_destroy(&p->cond);
        free(p);
        return NULL;
    }
    return p;
}

vmidi_port *vmidi_port_new_push(const vmidi_hooks *hooks, const volatile uint8_t *clock_enabled) {
    vmidi_port *p = (vmidi_port *)calloc(1, sizeof *p);
    if (!p) return NULL;
    p->refs = 1;
    if (hooks) p->hooks = *hooks;
    p->clock_enabled = clock_enabled;
    p->in = (void *)1; /* marks an input */
    pthread_mutex_init(&p->lock, NULL);
    pthread_cond_init(&p->cond, NULL);
    return p;
}

int vmidi_port_has_input(const vmidi_port *p) { return p && p->in != NULL; }
int vmidi_port_has_output(const vmidi_port *p) { return p && p->out != NULL; }

/* the reader thread of norns can be cancelled (device.cc dev_delete cancels the thread of a device that is removed, then joins it): cancelling is only allowed while the lock is not held, so the lock is never left taken.
 * the wait is in slices of 100 ms for that reason: a cancel waits for the end of a slice */
long vmidi_port_read(vmidi_port *p, uint8_t *buf, size_t max) {
    int old;
    pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &old);
    pthread_mutex_lock(&p->lock);
    double wait_us;
    while ((wait_us = release_due(p)), p->count == 0 && !p->closed) {
        struct timespec ts;
        clock_gettime(CLOCK_REALTIME, &ts);
        long wait_ns = 100 * 1000000L;
        if (wait_us >= 0 && wait_us * 1000.0 < (double)wait_ns) wait_ns = (long)(wait_us * 1000.0) + 1000L;
        ts.tv_nsec += wait_ns;
        while (ts.tv_nsec >= 1000000000L) { ts.tv_sec++; ts.tv_nsec -= 1000000000L; }
        pthread_cond_timedwait(&p->cond, &p->lock, &ts);
        if (p->count == 0 && !p->closed && p->pend_count == 0) {
            pthread_mutex_unlock(&p->lock);
            pthread_setcancelstate(old, NULL);
            pthread_testcancel();
            pthread_setcancelstate(PTHREAD_CANCEL_DISABLE, &old);
            pthread_mutex_lock(&p->lock);
        }
    }
    size_t n = 0;
    while (n < max && p->count > 0) {
        buf[n++] = p->ring[p->head];
        p->head = (p->head + 1) % RING;
        p->count--;
    }
    int closed = p->closed && n == 0;
    pthread_mutex_unlock(&p->lock);
    pthread_setcancelstate(old, NULL);
    return closed ? 0 : (long)n;
}

/* the output side keeps count of the notes that are on (only for a port that asked for it): channel messages, with running status; a system exclusive and the real-time bytes pass */
static void track_out(vmidi_port *p, const uint8_t *d, size_t n) {
    pthread_mutex_lock(&p->lock);
    uint8_t status = 0;
    int need = 0, have = 0;
    uint8_t a = 0;
    int in_sysex = 0;
    for (size_t i = 0; i < n; i++) {
        uint8_t b = d[i];
        if (b >= 0xf8) continue;
        if (in_sysex) { if (b < 0x80) continue; in_sysex = 0; if (b == 0xf7) continue; }
        if (b == 0xf0) { in_sysex = 1; status = 0; continue; }
        if (b >= 0xf0) { status = 0; continue; }
        if (b >= 0x80) {
            status = b;
            have = 0;
            need = ((b & 0xf0) == 0xc0 || (b & 0xf0) == 0xd0) ? 1 : 2;
            continue;
        }
        if (!status) continue;
        if (have == 0 && need == 1) {
            have = 0; /* program change / channel pressure: nothing to track beyond the channel being used */
            p->chan_used |= (uint16_t)(1u << (status & 15));
            continue;
        }
        if (have == 0) { a = b; have = 1; continue; }
        have = 0;
        int ch = status & 15;
        uint8_t kind = status & 0xf0;
        p->chan_used |= (uint16_t)(1u << ch);
        if (kind == 0x90 && b > 0) p->notes_on[ch][a >> 3] |= (uint8_t)(1u << (a & 7));
        else if (kind == 0x80 || kind == 0x90) p->notes_on[ch][a >> 3] &= (uint8_t)~(1u << (a & 7));
        else if (kind == 0xb0 && a == 64) { if (b >= 64) p->sustain_down |= (uint16_t)(1u << ch); else p->sustain_down &= (uint16_t)~(1u << ch); }
        else if (kind == 0xb0 && (a == 123 || a == 120)) memset(p->notes_on[ch], 0, 16);
    }
    pthread_mutex_unlock(&p->lock);
}

long vmidi_port_send(vmidi_port *p, const uint8_t *data, size_t n) {
    if (!p->be || !p->out || n == 0) return -1;
    if (p->flush_on_close) track_out(p, data, n);
    return p->be->send(p->out, data, n);
}

void vmidi_port_set_flush(vmidi_port *p, int on) {
    if (!p) return;
    pthread_mutex_lock(&p->lock);
    p->flush_on_close = on ? 1 : 0;
    pthread_mutex_unlock(&p->lock);
}

/* lets go of what hangs: a note-off for every note that is on, pedal up (CC 64 = 0) where it was down, all notes off (CC 123) on every channel that was used since the last flush. Nothing is sent for a port with nothing
 * to let go. returns the number of messages written */
int vmidi_port_flush(vmidi_port *p) {
    if (!p || !p->be || !p->out) return 0;
    uint8_t msg[3 * (16 * 128 + 32)];
    size_t m = 0;
    pthread_mutex_lock(&p->lock);
    for (int ch = 0; ch < 16; ch++) {
        int any = 0;
        for (int note = 0; note < 128; note++) {
            if (p->notes_on[ch][note >> 3] & (1u << (note & 7))) {
                msg[m++] = (uint8_t)(0x80 | ch);
                msg[m++] = (uint8_t)note;
                msg[m++] = 0;
                any = 1;
            }
        }
        if (p->sustain_down & (1u << ch)) {
            msg[m++] = (uint8_t)(0xb0 | ch); msg[m++] = 64; msg[m++] = 0;
            any = 1;
        }
        if (any) {
            msg[m++] = (uint8_t)(0xb0 | ch); msg[m++] = 123; msg[m++] = 0;
        }
    }
    memset(p->notes_on, 0, sizeof p->notes_on);
    p->sustain_down = 0;
    p->chan_used = 0;
    pthread_mutex_unlock(&p->lock);
    for (size_t i = 0; i + 3 <= m; i += 3) p->be->send(p->out, msg + i, 3);
    return (int)(m / 3);
}

void vmidi_port_close(vmidi_port *p) {
    if (!p) return;
    if (p->flush_on_close && p->out) vmidi_port_flush(p); /* MIDI PORTS step 1: what hangs is let go before the port goes */
    if (p->be && p->in) p->be->close_in(p->in); /* after this the backend calls rx no more */
    if (p->be && p->out) p->be->close_out(p->out);
    pthread_mutex_lock(&p->lock);
    p->closed = 1;
    pthread_cond_broadcast(&p->cond);
    pthread_mutex_unlock(&p->lock);
}

void vmidi_port_ref(vmidi_port *p) {
    pthread_mutex_lock(&p->lock);
    p->refs++;
    pthread_mutex_unlock(&p->lock);
}

void vmidi_port_unref(vmidi_port *p) {
    pthread_mutex_lock(&p->lock);
    int left = --p->refs;
    pthread_mutex_unlock(&p->lock);
    if (left == 0) {
        pthread_mutex_destroy(&p->lock);
        pthread_cond_destroy(&p->cond);
        free(p);
    }
}

void vmidi_port_stats(vmidi_port *p, vmidi_stats *o) {
    pthread_mutex_lock(&p->lock);
    memset(o, 0, sizeof *o);
    o->ticks = p->ticks;
    o->mean_us = p->mean;
    o->min_us = p->mn;
    o->max_us = p->mx;
    o->jitter_us = p->n > 1 ? sqrt(p->m2 / (double)(p->n - 1)) : 0;
    o->dropped = p->dropped;
    o->bytes = p->bytes;
    p->n = 0; p->mean = p->m2 = 0; p->mn = p->mx = 0;
    pthread_mutex_unlock(&p->lock);
}

void vmidi_port_set_probe(vmidi_port *p, vmidi_probe_fn fn, void *user) {
    p->probe_user = user;
    p->probe = fn;
}

double vmidi_port_now_us(vmidi_port *p) {
    return p->be && p->be->now_us ? p->be->now_us() : 0;
}

double vmidi_port_tick_age_us(vmidi_port *p) {
    pthread_mutex_lock(&p->lock);
    double last = p->last_tick_us;
    double wall = p->last_tick_wall_us;
    pthread_mutex_unlock(&p->lock);
    if (last <= 0) return -1;
    if (p->be && p->be->now_us) return p->be->now_us() - last;
    /* a port without a backend (the plug-in companion's device "Verdandi host", fed by the pump) has no clock of its own: the age is measured on the monotonic clock. Until this was added the answer was always "no
     * tick" for such a port, and the CLOCK page of the plug-in said "midi: no clock coming in" while the clock was running */
    if (wall <= 0) return -1;
    return wall_now_us() - wall;
}

/* P2o */
void vmidi_port_set_gate(vmidi_port *p, vmidi_gate_fn fn, void *user, double hold_us) {
    if (!p) return;
    pthread_mutex_lock(&p->lock);
    p->gate = fn;
    p->gate_user = user;
    p->gate_hold_us = hold_us;
    pthread_mutex_unlock(&p->lock);
}
void vmidi_port_gate_counts(vmidi_port *p, unsigned long long *dropped, unsigned long long *replayed) {
    pthread_mutex_lock(&p->lock);
    if (dropped) *dropped = p->gate_dropped;
    if (replayed) *replayed = p->gate_replayed;
    pthread_mutex_unlock(&p->lock);
}
