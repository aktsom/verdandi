// p2z_clock_count_test (phase P2z, options A and B): the first tick of every run is COUNTED and the tempo is the plain mean, in the plug-in's norns only (clock_midi_set_count_first_tick).
// The REAL clock_midi.cc and vcomp_clockgen.c run on Linux with a fake clock. Cases: play from stopped (the first run after the start, and later runs), stop and play again after 2 s / 0.10 s / 0.05 s / at once,
// continue, stop, a locate and a loop jump while playing, a tempo change while playing, and the same start with the setting OFF (the code of every other build: still one tick behind, still the tempo dip).
#include <clock.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "clocks/clock_midi.h"
extern "C" {
#include "platform/windows/audio/vcomp_clockgen.h"
}

static double fake_now;
static int n_start, n_continue, n_stop;
extern "C" {
void clock_reference_init(clock_reference_t *r) { pthread_mutex_init(&r->lock, NULL); r->beat = 0; r->beat_duration = 0.5; r->last_beat_time = fake_now; }
double clock_get_system_time() { return fake_now; }
double clock_get_reference_beat(clock_reference_t *r) { return r->beat + (fake_now - r->last_beat_time) / r->beat_duration; }
double clock_get_reference_tempo(clock_reference_t *r) { return 60.0 / r->beat_duration; }
void clock_update_source_reference(clock_reference_t *r, double beat, double bd) { r->beat = beat; r->beat_duration = bd; r->last_beat_time = fake_now; }
void clock_start_from_source(clock_source_t) { n_start++; }
void clock_continue_from_source(clock_source_t) { n_continue++; }
void clock_stop_from_source(clock_source_t) { n_stop++; }
}

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const double RATE = 48000.0;
static const int N = 128;
static const double BLK = N / RATE;

struct Obs { double lag_ticks; double tempo; int ticks; };
struct Host {
    vcg_t g;
    double W;       // wall time of the next block
    double ppq;     // host position at the start of the next block
    double tempo;
    int ticks_run;  // ticks of the current run so far
    double min_tempo_after2, max_tempo_after2; // over ticks >= 2 of a run (a tempo is measured from the second tick)
    double max_lag, min_lag;                   // norns' beat behind (+) or ahead (-) of the host, in ticks, after the first tick of a run
    int lag_from = 1;                          // lag is taken from this tick of a run on
    double first_tick_lag;                     // the lag right after the first tick of the last run
    bool first_seen;
    void init(double t, double w) {
        vcg_init(&g); W = w; ppq = 0; tempo = t; ticks_run = 0;
        reset_stats();
    }
    void reset_stats() { min_tempo_after2 = 1e9; max_tempo_after2 = 0; max_lag = -1e9; min_lag = 1e9; first_seen = false; first_tick_lag = 0; }
    // one block; `playing` 0/1, `jump` sets the host's jump flag
    void block(bool playing, bool jump = false) {
        fake_now = W + 0.0004;
        vcg_event ev[64];
        const unsigned flags = (playing ? 1u : 0u) | (jump ? 4u : 0u) | 16u;
        int ne = vcg_block(&g, tempo, ppq, flags, N, (uint32_t)RATE, ev, 64);
        for (int e = 0; e < ne; e++) {
            const double st = W + ev[e].frame / RATE;
            switch (ev[e].kind) {
            case VCG_START: clock_midi_handle_message_at(0xfa, st); ticks_run = 0; break;
            case VCG_CONTINUE: clock_midi_handle_message_at(0xfb, st); ticks_run = 0; break;
            case VCG_STOP: clock_midi_handle_message_at(0xfc, fake_now); break;
            case VCG_SPP: clock_midi_handle_song_position(ev[e].spp); break;
            case VCG_TICK: {
                clock_midi_handle_message_at(0xf8, st);
                ticks_run++;
                fake_now = st; // the lag of this tick, right after it
                break;
            }
            }
        }
        fake_now = W + BLK;
        if (playing) {
            const double host_end = ppq + BLK * tempo / 60.0;
            if (ticks_run >= lag_from) {
                const double lag = (host_end - clock_midi_get_beat()) * 24.0;
                if (!first_seen) { first_seen = true; first_tick_lag = lag; }
                if (lag > max_lag) max_lag = lag;
                if (lag < min_lag) min_lag = lag;
            }
            if (ticks_run >= 2) {
                const double tp = clock_midi_get_tempo();
                if (tp < min_tempo_after2) min_tempo_after2 = tp;
                if (tp > max_tempo_after2) max_tempo_after2 = tp;
            }
        }
        if (playing) ppq += BLK * tempo / 60.0;
        W += BLK;
    }
    void play_for(double seconds) { for (int i = 0, n = (int)(seconds / BLK); i < n; i++) block(true); }
    void stop_for(double seconds) { for (int i = 0, n = (int)(seconds / BLK + 0.5); i < n; i++) block(false); }
};

static void setup(bool counting) {
    fake_now = 100.0;
    clock_midi_set_count_first_tick(counting);
    clock_midi_init();
    n_start = n_continue = n_stop = 0;
}

int main() {
    // ---- 1. play from stopped, the very first run after the start
    {
        setup(true);
        Host h; h.init(70, 100.0);
        // the very first Play after the start knows no tempo: for the one tick interval until the second tick norns moves its beat at the old 120 (ahead of the host by up to 0.7 tick at 70 BPM, once); from tick 2 on it is exact
        h.lag_from = 2;
        printf("tempo before any tick: %.1f BPM (nothing is known: the 120 of a norns that has not been told)\n", clock_midi_get_tempo());
        CHECK(fabs(clock_midi_get_tempo() - 120.0) < 0.01, "tempo before any tick is 120");
        h.play_for(3.0);
        printf("1. first Play: first tick lag %.2f ticks (max %.2f, min %.2f), tempo from tick 2: %.2f to %.2f BPM, starts %d\n", h.first_tick_lag, h.max_lag, h.min_lag, h.min_tempo_after2, h.max_tempo_after2, n_start);
        CHECK(n_start == 1 && n_continue == 0, "one start, no continue");
        CHECK(h.max_lag < 0.3 && h.min_lag > -0.3, "first Play: norns' beat equals the host's beat within a third of a tick");
        CHECK(h.min_tempo_after2 > 69.9 && h.max_tempo_after2 < 70.1, "first Play: the tempo is right from the second tick (%.2f to %.2f)", h.min_tempo_after2, h.max_tempo_after2);
        // ---- 4. stop: no tick, the beat keeps running at the last tempo, a stop is told once
        h.stop_for(0.5);
        CHECK(n_stop == 1, "one stop");
        CHECK(fabs(clock_midi_get_tempo() - 70.0) < 0.1, "after a stop the clock free-runs at the last tempo (%.2f)", clock_midi_get_tempo());
        // ---- 2. play again after 2 s, 0.10 s, 0.05 s and at once
        const double gaps[4] = {2.0, 0.10, 0.05, 0.0};
        for (int k = 0; k < 4; k++) {
            Host g2 = h;                       // the state after the first run, a copy of the host
            g2.lag_from = 1;
            g2.ppq = 0; vcg_init(&g2.g); g2.tempo = 70;
            g2.stop_for(gaps[k] > 0 ? gaps[k] : 0);
            g2.reset_stats();
            const int s0 = n_start;
            g2.play_for(3.0);
            printf("2. stop, then Play after %.2f s: first tick lag %.2f ticks (max %.2f, min %.2f), tempo %.2f to %.2f BPM (from tick 2), starts +%d\n", gaps[k], g2.first_tick_lag, g2.max_lag, g2.min_lag, g2.min_tempo_after2, g2.max_tempo_after2, n_start - s0);
            CHECK(n_start == s0 + 1, "play after %.2f s: one start", gaps[k]);
            CHECK(g2.max_lag < 0.3 && g2.min_lag > -0.3, "play after %.2f s: beat equals the host's (lag %.2f .. %.2f ticks)", gaps[k], g2.min_lag, g2.max_lag);
            CHECK(g2.min_tempo_after2 > 69.9 && g2.max_tempo_after2 < 70.1, "play after %.2f s: no tempo dip (%.2f to %.2f)", gaps[k], g2.min_tempo_after2, g2.max_tempo_after2);
            g2.stop_for(0.1);
        }
    }
    // ---- 3. continue: a Play from the middle of the song (the host's position is 4.0 quarter notes)
    {
        setup(true);
        Host h; h.init(70, 100.0);
        h.play_for(2.0);
        h.stop_for(1.0);
        h.ppq = 4.0; vcg_init(&h.g); h.tempo = 70; h.reset_stats();
        const int s0 = n_start, c0 = n_continue;
        h.play_for(3.0);
        printf("3. continue from 4.0 quarter notes: lag %.2f .. %.2f ticks, tempo %.2f to %.2f, starts +%d, continues +%d\n", h.min_lag, h.max_lag, h.min_tempo_after2, h.max_tempo_after2, n_start - s0, n_continue - c0);
        CHECK(n_start == s0 && n_continue == c0 + 1, "continue: told as a continue, not as a start");
        CHECK(h.max_lag < 0.3 && h.min_lag > -0.3, "continue: norns' beat is the host's beat (4.0 and on)");
        CHECK(h.min_tempo_after2 > 69.9 && h.max_tempo_after2 < 70.1, "continue: no tempo dip");
    }
    // ---- 5. a locate and a loop jump while playing
    {
        setup(true);
        Host h; h.init(70, 100.0);
        h.play_for(3.0);
        h.reset_stats();
        // a loop jump back to 1.0 (the host's jump flag), then a locate forward to 20.5
        h.ppq = 1.0; h.block(true, true);
        h.play_for(2.0);
        h.ppq = 20.5; h.block(true, true);
        h.play_for(2.0);
        printf("5. loop jump and locate while playing: lag %.2f .. %.2f ticks, tempo %.2f to %.2f, starts %d\n", h.min_lag, h.max_lag, h.min_tempo_after2, h.max_tempo_after2, n_start);
        CHECK(n_start == 1 && n_continue == 0, "a jump during play is not a new start");
        CHECK(h.max_lag < 0.6 && h.min_lag > -0.6, "jumps: norns' beat follows the host (lag %.2f .. %.2f ticks; the first tick after a jump waits for the next sixteenth)", h.min_lag, h.max_lag);
        CHECK(h.min_tempo_after2 > 69.5 && h.max_tempo_after2 < 70.5, "jumps: the pause before the next tick is no tempo (%.2f to %.2f)", h.min_tempo_after2, h.max_tempo_after2);
    }
    // ---- 6. tempo changes while playing: 70 -> 140 -> 100
    {
        setup(true);
        Host h; h.init(70, 100.0);
        h.play_for(3.0);
        h.tempo = 140; h.reset_stats();
        h.play_for(0.9);                  // a little under two beats: the 24-tick mean has moved most of the way
        double mid = clock_midi_get_tempo();
        h.play_for(2.0);
        double after = clock_midi_get_tempo();
        printf("6. tempo 70 -> 140: %.1f BPM after 0.9 s, %.1f after 2.9 s (lag %.2f .. %.2f ticks)\n", mid, after, h.min_lag, h.max_lag);
        CHECK(mid > 100 && mid < 140.5, "tempo follows the host's change (%.1f after 0.9 s)", mid);
        CHECK(fabs(after - 140.0) < 0.5, "tempo is the new one a beat after the change (%.2f)", after);
        h.tempo = 100; h.play_for(2.0);
        CHECK(fabs(clock_midi_get_tempo() - 100.0) < 0.5, "tempo follows a second change (%.2f)", clock_midi_get_tempo());
        CHECK(h.max_lag < 1.0 && h.min_lag > -1.0, "tempo changes: the beat stays with the host's (lag %.2f .. %.2f ticks)", h.min_lag, h.max_lag);
    }
    // ---- 7. the setting OFF: every other build. One tick behind, and the tempo dip of the second beat.
    {
        setup(false);
        Host h; h.init(70, 100.0);
        h.play_for(3.0);
        printf("7. setting OFF (macOS, Linux, standalone): first tick lag %.2f ticks (max %.2f), tempo from tick 2: %.1f to %.1f BPM, starts %d\n", h.first_tick_lag, h.max_lag, h.min_tempo_after2, h.max_tempo_after2, n_start);
        CHECK(h.max_lag > 0.8, "OFF: the beat is about one tick behind the host (%.2f) as it always was", h.max_lag);
        CHECK(h.min_tempo_after2 < 60, "OFF: the early tempo dip is still there (min %.1f): the old code is unchanged", h.min_tempo_after2);
        CHECK(n_start == 1, "OFF: one start");
    }
    if (fails) { printf("\n%d failed\n", fails); return 1; }
    printf("clock count test: expectations hold\n");
    return 0;
}
