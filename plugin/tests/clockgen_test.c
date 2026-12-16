/*
 * clockgen_test.c (plugin stage P1, fix round 3): the host clock made into MIDI clock (matron/src/platform/windows/audio/vcomp_clockgen.c, the real code), on Linux with a simulated host:
 * 24 ticks per quarter note on the exact position, start / continue / stop / song position, tempo changes, jumps, blocks of every size, no drift over hours.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "vcomp_clockgen.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef struct { uint8_t kind; uint16_t spp; double t; double ppq; } rec;
static rec R[1 << 20];
static int nr;

/* a host: plays at `tempo`, blocks of `frames`; run() feeds blocks and records every event with its absolute position in quarter notes */
typedef struct { vcg_t g; double ppq, tempo, time; int playing; unsigned rate; } host;
static void host_init(host *h, double tempo) { vcg_init(&h->g); h->ppq = 0; h->tempo = tempo; h->time = 0; h->playing = 0; h->rate = 48000; }
static void run(host *h, unsigned frames, unsigned flags_extra) {
    vcg_event ev[512];
    unsigned flags = (h->playing ? 1u : 0u) | 16u | flags_extra;
    int n = vcg_block(&h->g, h->tempo, h->ppq, flags, frames, h->rate, ev, 512);
    double qpf = h->tempo / 60.0 / h->rate;
    for (int i = 0; i < n; i++) {
        CHECK(ev[i].frame < frames, "event frame %u inside block %u", ev[i].frame, frames);
        if (nr < (1 << 20)) {
            R[nr].kind = ev[i].kind;
            R[nr].spp = ev[i].spp;
            R[nr].ppq = h->ppq + ev[i].frame * qpf;
            R[nr].t = h->time + (double)ev[i].frame / h->rate;
            nr++;
        }
    }
    if (h->playing) h->ppq += frames * qpf;
    h->time += (double)frames / h->rate;
}
static int count(uint8_t kind, int from) { int c = 0; for (int i = from; i < nr; i++) c += R[i].kind == kind; return c; }

int main(void) {
    host h;
    // 1. stopped: nothing at all
    host_init(&h, 107.0);
    for (int i = 0; i < 100; i++) run(&h, 512, 0);
    CHECK(nr == 0, "a stopped host sends nothing (%d)", nr);

    // 2. start from 0: START first, then ticks on the grid, 24 per quarter note, for 16 bars
    h.playing = 1;
    int first = nr;
    unsigned sizes[] = {512, 480, 64, 1024, 333, 2048, 128, 7};
    unsigned si = 0;
    while (h.ppq < 64.0) run(&h, sizes[si++ % 8], 0);
    CHECK(R[first].kind == VCG_START, "the first event is START (%d)", R[first].kind);
    CHECK(count(VCG_START, first) == 1 && count(VCG_CONTINUE, first) == 0, "one start, no continue");
    int ticks = count(VCG_TICK, first);
    int expect = (int)floor(h.ppq * 24.0 - 1e-9) + 1; /* ticks 0 .. last one before the end */
    CHECK(ticks == expect, "%d ticks for %.4f quarter notes (expected %d)", ticks, h.ppq, expect);
    double worst = 0;
    int k = 0;
    for (int i = first; i < nr; i++) {
        if (R[i].kind != VCG_TICK) continue;
        double want = k / 24.0;
        worst = fmax(worst, fabs(R[i].ppq - want));
        k++;
    }
    /* a frame at 107 bpm is 107/60/48000 quarter notes: the rounding of a tick to a whole frame is at most half of it */
    CHECK(worst < 107.0 / 60.0 / 48000.0, "every tick on its grid position (worst %.3e quarter notes)", worst);

    // 3. a tempo change while playing: the ticks follow the beat grid at the new speed
    h.tempo = 140.0;
    int t0 = nr;
    double ppq0 = h.ppq;
    while (h.ppq < ppq0 + 8.0) run(&h, 512, 0);
    int dt = count(VCG_TICK, t0);
    CHECK(abs(dt - 8 * 24) <= 1, "8 quarter notes at the new tempo: %d ticks", dt);
    double dtime = 0; int cnt = 0;
    for (int i = t0 + 1; i < nr; i++) if (R[i].kind == VCG_TICK && R[i - 1].kind == VCG_TICK) { dtime += R[i].t - R[i - 1].t; cnt++; }
    CHECK(fabs(60.0 / (24.0 * (dtime / cnt)) - 140.0) < 0.1, "measured tempo %.3f", 60.0 / (24.0 * (dtime / cnt)));

    // 4. stop: STOP at once, then nothing; start again from where it was: SPP + CONTINUE
    h.playing = 0;
    int s0 = nr;
    for (int i = 0; i < 20; i++) run(&h, 512, 0);
    CHECK(count(VCG_STOP, s0) == 1 && R[s0].kind == VCG_STOP && nr == s0 + 1, "stop: one STOP and nothing after (%d events)", nr - s0);
    h.playing = 1;
    s0 = nr;
    run(&h, 512, 0);
    CHECK(R[s0].kind == VCG_SPP && R[s0 + 1].kind == VCG_CONTINUE, "restart in the middle: SPP then CONTINUE (%d %d)", R[s0].kind, R[s0 + 1].kind);
    long wantspp = (long)ceil(R[s0].ppq * 4 - 1e-6);
    CHECK(R[s0].spp == wantspp, "song position %u = sixteenth %ld", R[s0].spp, wantspp);
    while (count(VCG_TICK, s0) == 0) run(&h, 512, 0);
    int ft = s0 + 2;
    while (R[ft].kind != VCG_TICK) ft++;
    CHECK(fabs(R[ft].ppq - wantspp / 4.0) < 1e-3, "the first tick comes when the host is at the song position (%.5f vs %.5f)", R[ft].ppq, wantspp / 4.0);

    // 5. a jump (loop): the host plays on from 8.0: SPP 32, ticks continue from tick 192
    h.ppq = 8.0;
    s0 = nr;
    run(&h, 512, 4);
    CHECK(R[s0].kind == VCG_SPP && R[s0].spp == 32 && count(VCG_STOP, s0) == 0, "loop jump: SPP 32, no stop (%d, %u)", R[s0].kind, R[s0].spp);
    CHECK(R[s0 + 1].kind == VCG_TICK && fabs(R[s0 + 1].ppq - 8.0) < 1e-3, "the tick after the jump is at 8.0 (%.5f)", R[s0 + 1].ppq);

    // 6. a jump that is not flagged (blocks lost): found by the position
    h.ppq += 3.0;
    s0 = nr;
    run(&h, 512, 0);
    CHECK(count(VCG_SPP, s0) == 1, "an unflagged jump gives a song position");

    // 7. a start at beat 0 again after a stop: START (not CONTINUE)
    h.playing = 0; run(&h, 512, 0); h.ppq = 0; h.playing = 1;
    s0 = nr;
    run(&h, 512, 0);
    CHECK(R[s0].kind == VCG_START && R[s0 + 1].kind == VCG_TICK && fabs(R[s0 + 1].ppq) < 1e-6, "start from bar 1: START then tick 0 at 0");

    // 8. no drift: two hours at 107.13 bpm in blocks of 441: the last tick is exactly where the grid says
    host_init(&h, 107.13);
    nr = 0;
    h.playing = 1;
    while (h.time < 7200.0) run(&h, 441, 0);
    int total = count(VCG_TICK, 0);
    CHECK(total == (int)floor(h.ppq * 24.0 - 1e-9) + 1, "two hours: %d ticks for %.3f quarter notes", total, h.ppq);
    int last = nr - 1;
    while (last > 0 && R[last].kind != VCG_TICK) last--;
    CHECK(fabs(R[last].ppq - (total - 1) / 24.0) < 107.13 / 60.0 / 48000.0, "the last tick is on its grid position (%.6f vs %.6f)", R[last].ppq, (total - 1) / 24.0);

    // 9. a count-in (negative position): nothing until the position reaches 0, then a start
    host_init(&h, 120.0);
    nr = 0;
    h.playing = 1;
    h.ppq = -2.0;
    while (h.ppq < -0.1) run(&h, 512, 0);
    CHECK(nr == 0, "count-in: nothing sent before the position is 0 (%d)", nr);
    while (h.ppq < 1.0) run(&h, 512, 0);
    CHECK(R[0].kind == VCG_START, "after the count-in: START");

    printf("%d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
