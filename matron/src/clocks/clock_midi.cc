#include "clock_midi.h"
#include <clock.h>
#include <stdio.h>

static int clock_midi_counter;
static bool clock_midi_last_tick_time_set;
static double clock_midi_last_tick_time;
static clock_reference_t clock_midi_reference;

#define DURATION_BUFFER_LENGTH 24

static double duration_buf[DURATION_BUFFER_LENGTH] = {0};
static uint8_t beat_duration_buf_pos = 0;
static uint8_t beat_duration_buf_len = 0;

static double mean_scale;
static double mean_sum;

// ticks counted since clock_midi_last_tick_time was set: normally 1; more when several ticks arrive at the same
// instant (a burst: one JACK period, a USB packet) so that their interval can still be measured
static int ticks_since_time = 0;

// transport state. the beat counter is the number of clocks since the song start, minus one before the
// first tick of a run: the next tick counts it up to the position it belongs to.
static bool start_pending;    // start (0xfa) came: the first counted tick tells norns the transport started
static bool continue_pending; // continue (0xfb) came: the first counted tick tells norns it runs again, no reset
static bool spp_valid;        // a song position came and no start, continue or stop used it yet
static int spp_counter;       // the counter that position gives (position * 6 - 1)

// Verdandi Companion only (clock.cc switches it on when the plug-in's norns starts; everything else, macOS, Linux and the Windows standalone, never calls the setter and keeps the code below as it was):
// the first tick of every run (start, continue) is COUNTED, so that norns' beat is the host's beat and not one tick behind it, and the tempo is the true mean of the intervals measured so far
// (the plain code weighs the first intervals of the 24-place buffer by 1/len when they come in and shows 18 BPM in the second beat). phase-p2z.md, decision-p2z-clock.md, options A and B.
static bool count_first_tick = false;
static bool run_begin;           // start or continue came: the next tick is the first of a run
static bool skip_interval;       // a song position came (a jump while playing): the pause before the next tick is not a tick interval
static bool tempo_seen;          // an interval was measured (any run): the beat duration below is a measurement
static double known_bd = 0.5;    // the beat duration norns' clock knows (0.5 = 120 BPM until a real interval is measured)
static double raw_buf[DURATION_BUFFER_LENGTH];
static int raw_len, raw_pos;
static double raw_sum;

void clock_midi_set_count_first_tick(int on) {
    count_first_tick = on != 0;
}

static void raw_reset() {
    raw_len = 0;
    raw_pos = 0;
    raw_sum = 0;
}

void clock_midi_init() {
    run_begin = false;
    skip_interval = false;
    tempo_seen = false;
    known_bd = 0.5;
    raw_reset();
    clock_midi_counter = 0;
    start_pending = false;
    continue_pending = false;
    spp_valid = false;
    spp_counter = 0;
    clock_midi_last_tick_time_set = false;
    ticks_since_time = 0;
    mean_sum = 0;
    mean_scale = 1;
    // the smoothing buffer starts empty too (init used to leave it as it was: harmless when called once at
    // startup, but a second init, as the tests do, then started with a stale buffer)
    beat_duration_buf_pos = 0;
    beat_duration_buf_len = 0;
    for (int i = 0; i < DURATION_BUFFER_LENGTH; i++) {
        duration_buf[i] = 0;
    }
    clock_reference_init(&clock_midi_reference);
}

// the tick handler of the companion (count_first_tick): same time rules as below, but the first tick of a run is counted and starts the run, and the tempo is the plain mean of the last 24 intervals
static void clock_midi_handle_clock_counting(double current_time) {
    if (run_begin || skip_interval) {
        // first tick of a run: it is the host's beat (position of the run) itself. No interval is measured from the pause before it (that made a tempo of a few BPM after a quick stop and play).
        // The tempo buffer starts empty: the true tempo is measured from the next tick on, and until then the last known one is used.
        // The same for the first tick after a song position (a locate or loop jump while playing): counted, no interval, the buffer is kept (the tempo did not change).
        const bool begin = run_begin;
        run_begin = false;
        skip_interval = false;
        if (begin) raw_reset();
        clock_midi_last_tick_time_set = true;
        clock_midi_last_tick_time = current_time;
        ticks_since_time = 0;
        clock_midi_counter++;
        clock_update_source_reference(&clock_midi_reference, clock_midi_counter / 24.0, known_bd);
        if (begin) {
            if (start_pending) {
                start_pending = false;
                clock_start_from_source(CLOCK_SOURCE_MIDI);
            } else if (continue_pending) {
                continue_pending = false;
                clock_continue_from_source(CLOCK_SOURCE_MIDI);
            }
        }
        return;
    }

    if (clock_midi_last_tick_time_set == false) {
        // ticks with no start before them (a source that never sends one): the first one is only noted
        clock_midi_last_tick_time_set = true;
        clock_midi_last_tick_time = current_time;
        ticks_since_time = 0;
        return;
    }

    double dt = current_time - clock_midi_last_tick_time;
    ticks_since_time++;
    if (dt <= 1e-6 && dt >= -1e-6) {
        clock_midi_counter++; // a burst handled at one instant: counts, no interval
    } else {
        double beat_duration = dt * 24.0 / ticks_since_time;
        if (beat_duration > 4) {
            // the clock stood still for more than a beat: no interval, but the tick is the next one of the host's sequence
            clock_midi_counter++;
        } else {
            if (raw_len < DURATION_BUFFER_LENGTH) {
                raw_len++;
            } else {
                raw_sum -= raw_buf[raw_pos];
            }
            raw_buf[raw_pos] = beat_duration;
            raw_sum += beat_duration;
            raw_pos = (raw_pos + 1) % DURATION_BUFFER_LENGTH;
            known_bd = raw_sum / raw_len;
            tempo_seen = true;
            clock_midi_counter++;
        }
        clock_midi_last_tick_time = current_time;
        ticks_since_time = 0;
    }
    clock_update_source_reference(&clock_midi_reference, clock_midi_counter / 24.0, known_bd);
}

// one tick (0xf8) at current_time: the time the tick happened if the source knows it (JACK MIDI: the frame time of
// the event), else the time it was handled
static void clock_midi_handle_clock(double current_time) {
    double beat_duration;

    if (count_first_tick) {
        clock_midi_handle_clock_counting(current_time);
        return;
    }

    if (clock_midi_last_tick_time_set == false) {
        clock_midi_last_tick_time_set = true;
        clock_midi_last_tick_time = current_time;
        ticks_since_time = 0;
    } else {
        double dt = current_time - clock_midi_last_tick_time;
        ticks_since_time++;

        if (dt <= 1e-6 && dt >= -1e-6) {
            // ticks with the same time (a burst handled at one instant): they count, the interval is measured
            // when time has moved (an interval of 0 would make the tempo infinite)
            clock_midi_counter++;
        } else {
            beat_duration = dt * 24.0 / ticks_since_time;

            if (beat_duration > 4) { // assume clock stopped
                clock_midi_last_tick_time = current_time;
                ticks_since_time = 0;
                return;
            }
            if (beat_duration_buf_len < DURATION_BUFFER_LENGTH) {
                beat_duration_buf_len++;
                mean_scale = 1.0 / beat_duration_buf_len;
            }

            double a = beat_duration * mean_scale;
            mean_sum = mean_sum + a;
            mean_sum = mean_sum - duration_buf[beat_duration_buf_pos];
            duration_buf[beat_duration_buf_pos] = a;

            beat_duration_buf_pos = (beat_duration_buf_pos + 1) % DURATION_BUFFER_LENGTH;

            clock_midi_counter++;
            clock_midi_last_tick_time = current_time;
            ticks_since_time = 0;
        }

        // a tempo is known once a real interval was measured
        if (beat_duration_buf_len > 0) {
            double reference_beat = clock_midi_counter / 24.0;
            clock_update_source_reference(&clock_midi_reference, reference_beat, mean_sum);
        }

        if (start_pending) {
            start_pending = false;
            clock_start_from_source(CLOCK_SOURCE_MIDI);
        } else if (continue_pending) {
            continue_pending = false;
            clock_continue_from_source(CLOCK_SOURCE_MIDI);
        }
    }
}

static void clock_midi_handle_start() {
    // a song position that came before begins the run there (once); otherwise the song start
    clock_midi_counter = spp_valid ? spp_counter : -1;
    spp_valid = false;
    continue_pending = false;
    start_pending = true;
    run_begin = true;
}

static void clock_midi_handle_continue() {
    // resume where it is (after a song position, there): the counter is not touched
    spp_valid = false;
    if (!start_pending) {
        continue_pending = true;
        run_begin = true;
    }
}

static void clock_midi_handle_stop() {
    // a position sent before the stop is not meant for the next start
    spp_valid = false;
    start_pending = false;
    continue_pending = false;
    run_begin = false;
    clock_stop_from_source(CLOCK_SOURCE_MIDI);
}

void clock_midi_handle_song_position(uint16_t midi_beats) {
    midi_beats &= 0x3fff; // 14 bits
    // the next tick is the one at this position
    spp_counter = (int)midi_beats * 6 - 1;
    spp_valid = true;
    clock_midi_counter = spp_counter;
    // with a tempo known the beat moves at once; without one the next ticks set it
    if (count_first_tick) {
        skip_interval = true;
        if (tempo_seen) clock_update_source_reference(&clock_midi_reference, (spp_counter + 1) / 24.0, known_bd);
    } else if (beat_duration_buf_len > 0) {
        clock_update_source_reference(&clock_midi_reference, (spp_counter + 1) / 24.0, mean_sum);
    }
}

void clock_midi_handle_message(uint8_t message) {
    clock_midi_handle_message_at(message, clock_get_system_time());
}

void clock_midi_handle_message_at(uint8_t message, double time) {
    switch (message) {
    case 0xfa:
        clock_midi_handle_start();
        break;
    case 0xf8:
        clock_midi_handle_clock(time);
        break;
    case 0xfb:
        clock_midi_handle_continue();
        break;
    case 0xfc:
        clock_midi_handle_stop();
        break;
    }
}

double clock_midi_get_beat() {
    return clock_get_reference_beat(&clock_midi_reference);
}

double clock_midi_get_tempo() {
    return clock_get_reference_tempo(&clock_midi_reference);
}
