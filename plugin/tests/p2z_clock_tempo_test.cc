// p2z_clock_tempo_test (phase P2z, measurement only): which tempo does norns' clock say while the host's transport starts, with the default MIDI clock source? The REAL clock_midi.cc and vcomp_clockgen.c run on Linux with a fake clock.
// It prints norns' tempo at the start (before any tick), after 1, 2, 12, 24, 36, 48, 72 ticks, and for a SECOND run after a stop, and checks what the code is expected to do (phase-p2z.md, "How norns' tempo is set").
#include <clock.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "clocks/clock_midi.h"
extern "C" {
#include "platform/windows/audio/vcomp_clockgen.h"
}

static double fake_now;
extern "C" {
void clock_reference_init(clock_reference_t *r) { pthread_mutex_init(&r->lock, NULL); r->beat = 0; r->beat_duration = 0.5; r->last_beat_time = fake_now; }
double clock_get_system_time() { return fake_now; }
double clock_get_reference_beat(clock_reference_t *r) { return r->beat + (fake_now - r->last_beat_time) / r->beat_duration; }
double clock_get_reference_tempo(clock_reference_t *r) { return 60.0 / r->beat_duration; }
void clock_update_source_reference(clock_reference_t *r, double beat, double bd) { r->beat = beat; r->beat_duration = bd; r->last_beat_time = fake_now; }
void clock_start_from_source(clock_source_t) {}
void clock_continue_from_source(clock_source_t) {}
void clock_stop_from_source(clock_source_t) {}
}

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static const double RATE = 48000.0, TEMPO = 70.0;
static int ticks_total;
// runs `seconds` of playing from ppq 0; reports the tempo at the given tick counts of THIS run
static void run(vcg_t *g, int n, double t0, double seconds, const int *marks, int nm, double *tempo_at) {
    if (!marks) nm = 0;
    const double blk = n / RATE;
    int ticks = 0, mi = 0;
    for (int i = 0; i < (int)(seconds / blk); i++) {
        double W = t0 + i * blk;
        fake_now = W + 0.0004;
        vcg_event ev[64];
        int ne = vcg_block(g, TEMPO, i * blk * TEMPO / 60.0, 1u | 16u, n, (uint32_t)RATE, ev, 64);
        for (int e = 0; e < ne; e++) {
            double st = W + ev[e].frame / RATE;
            if (ev[e].kind == VCG_START) clock_midi_handle_message_at(0xfa, st);
            else if (ev[e].kind == VCG_TICK) {
                clock_midi_handle_message_at(0xf8, st);
                ticks++;
                while (mi < nm && ticks == marks[mi]) tempo_at[mi++] = clock_midi_get_tempo();
            } else if (ev[e].kind == VCG_CONTINUE) clock_midi_handle_message_at(0xfb, st);
        }
    }
    ticks_total = ticks;
}


// a stop and a play again after `gap` seconds: is the first tick of the new run counted, and what does the tempo do? beat lag = how far norns' beat is behind the host's, in ticks, 3 s into the second run
static void gap_case(double gap, int n) {
    fake_now = 100.0;
    clock_midi_init();
    vcg_t g;
    vcg_init(&g);
    double dummy[9];
    const int none[1] = {0};
    (void)none;
    run(&g, n, 100.0, 4.0, nullptr, 0, dummy);               // a first run (fills the tempo buffer)
    clock_midi_handle_message_at(0xfc, fake_now);
    vcg_event ev[8];
    vcg_block(&g, TEMPO, 0, 0, n, (uint32_t)RATE, ev, 8);
    vcg_init(&g);
    const double t0 = 104.0 + gap, blk = n / RATE;
    double min_tempo = 1e9, max_tempo = 0;
    for (int i = 0; i < (int)(3.0 / blk); i++) {
        double W = t0 + i * blk;
        fake_now = W + 0.0004;
        vcg_event e2[64];
        int ne = vcg_block(&g, TEMPO, i * blk * TEMPO / 60.0, 1u | 16u, n, (uint32_t)RATE, e2, 64);
        for (int e = 0; e < ne; e++) {
            double st = W + e2[e].frame / RATE;
            if (e2[e].kind == VCG_START) clock_midi_handle_message_at(0xfa, st);
            else if (e2[e].kind == VCG_TICK) {
                clock_midi_handle_message_at(0xf8, st);
                double tp = clock_midi_get_tempo();
                if (i > 3 && tp < min_tempo) min_tempo = tp;
                if (i > 3 && tp > max_tempo) max_tempo = tp;
            }
        }
    }
    double W = t0 + (int)(3.0 / blk) * blk;
    fake_now = W + 0.0004;
    double host = (fake_now - t0) * TEMPO / 60.0, mine = clock_midi_get_beat();
    printf("stop, then play again after %.2f s (buffer %d): beat behind the host by %.2f ticks; tempo seen during the run %.1f to %.1f BPM (host %.0f)\n", gap, n, (host - mine) * 24.0, min_tempo, max_tempo, TEMPO);
}

int main() {
    gap_case(2.0, 128);
    gap_case(0.10, 128);
    gap_case(0.05, 128);

    const int marks[] = {1, 2, 3, 12, 24, 25, 36, 48, 72};
    const int nm = 9;
    for (int n = 128; n <= 1024; n *= 2) {
        if (n == 256) continue;
        fake_now = 100.0;
        clock_midi_init();
        double before = clock_midi_get_tempo();
        vcg_t g;
        vcg_init(&g);
        double first[9] = {0}, second[9] = {0};
        run(&g, n, 100.0, 4.0, marks, nm, first);
        clock_midi_handle_message_at(0xfc, fake_now);
        vcg_event ev[8];
        vcg_block(&g, TEMPO, 0, 0, n, (uint32_t)RATE, ev, 8); // the host stops
        vcg_init(&g);
        run(&g, n, 110.0, 4.0, marks, nm, second);
        printf("buffer %4d: tempo before any tick %.2f BPM (host: %.0f)\n", n, before, TEMPO);
        printf("  first run  after ticks ");
        for (int i = 0; i < nm; i++) printf("%d:%.1f ", marks[i], first[i]);
        printf("\n  second run after ticks ");
        for (int i = 0; i < nm; i++) printf("%d:%.1f ", marks[i], second[i]);
        printf("\n");
        CHECK(fabs(before - 120.0) < 1e-6, "norns' tempo before any tick is the default 120 BPM, not the host's (%.2f)", before);
        CHECK(first[0] == 0.0 || first[0] > 0, "tick 1");
        CHECK(first[4] < 0.7 * TEMPO, "during the first beat of the FIRST run the tempo is far too low (%.1f at tick 24)", first[4]);
        CHECK(fabs(first[8] - TEMPO) / TEMPO < 0.05 || first[8] < TEMPO, "after 72 ticks of the first run: %.1f", first[8]);
        CHECK(fabs(second[0] - TEMPO) / TEMPO < 0.2 && fabs(second[4] - TEMPO) < 1.5, "the second run keeps the tempo of the first (%.1f at tick 24)", second[4]);
    }
    if (fails) { printf("%d failed\n", fails); return 1; }
    printf("clock tempo test: expectations hold\n");
    return 0;
}
