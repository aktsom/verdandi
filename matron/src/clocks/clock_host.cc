#include "clock_host.h"
#include <clock.h>
#include <math.h>

#define F_PLAYING 1u
#define F_JUMP 4u

static clock_reference_t ref;
static bool inited, was_playing, have_pos;
static double last_tempo = 120.0;
static uint64_t n_resets, n_starts, n_continues, n_stops;

// a gap smaller than this between where the host says the beat is and where our extrapolation has it is left alone: the pump's timing jitters by a few ms, re-setting the reference
// every block would make every sync event wobble
static const double DRIFT_SECONDS = 0.004;

void clock_host_init(void) {
    clock_reference_init(&ref);
    inited = true;
    was_playing = false;
    have_pos = false;
    last_tempo = 120.0;
    n_resets = n_starts = n_continues = n_stops = 0;
}

static void set_ref(double beat, double tempo) {
    clock_update_source_reference(&ref, beat, 60.0 / tempo);
    n_resets++;
}

void clock_host_feed(double tempo, double ppq, uint32_t flags) {
    if (!inited) return;
    bool playing = (flags & F_PLAYING) != 0;
    bool jump = (flags & F_JUMP) != 0;
    bool tempo_known = tempo > 1.0 && tempo < 999.0 && std::isfinite(tempo);
    if (tempo_known && fabs(tempo - last_tempo) > 1e-6) {
        // a tempo change keeps the beat where it is now and runs at the new speed from here
        double now = have_pos ? clock_get_reference_beat(&ref) : ppq;
        if (playing) now = ppq;
        last_tempo = tempo;
        set_ref(now, last_tempo);
    }
    if (playing) {
        if (!was_playing) {
            // the transport started: the beat is the host's. from beat 0 it is a start (sync events from zero), from anywhere else a continue
            set_ref(ppq, last_tempo);
            have_pos = true;
            if (fabs(ppq) < 1e-6) {
                clock_start_from_source(CLOCK_SOURCE_HOST);
                n_starts++;
            } else {
                clock_continue_from_source(CLOCK_SOURCE_HOST);
                n_continues++;
            }
            clock_reschedule_sync_events_from_source(CLOCK_SOURCE_HOST);
        } else if (jump) {
            set_ref(ppq, last_tempo); // a locate or a loop: the beat is where the host says, the sync events are asked again
            clock_reschedule_sync_events_from_source(CLOCK_SOURCE_HOST);
        } else if (have_pos) {
            double mine = clock_get_reference_beat(&ref);
            if (fabs(mine - ppq) * (60.0 / last_tempo) > DRIFT_SECONDS) set_ref(ppq, last_tempo);
        }
    } else if (was_playing) {
        n_stops++;
        clock_stop_from_source(CLOCK_SOURCE_HOST); // the clock itself runs on at the tempo, as the other sources do
    } else if (!have_pos) {
        set_ref(ppq, last_tempo);
        have_pos = true;
    }
    was_playing = playing;
}

double clock_host_get_beat(void) { return clock_get_reference_beat(&ref); }
double clock_host_get_tempo(void) { return clock_get_reference_tempo(&ref); }

void clock_host_counters(uint64_t *r, uint64_t *s, uint64_t *c, uint64_t *t) {
    if (r) *r = n_resets;
    if (s) *s = n_starts;
    if (c) *c = n_continues;
    if (t) *t = n_stops;
}
