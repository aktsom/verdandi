/* vcomp_clockgen.c: see vcomp_clockgen.h */
#include "vcomp_clockgen.h"

#include <math.h>
#include <string.h>

#define F_PLAYING 1u
#define F_JUMP 4u
#define F_POS 16u

void vcg_init(vcg_t *g) {
    memset(g, 0, sizeof *g);
    g->tempo = 120.0;
}

static int put(vcg_event *out, int max, int n, uint8_t kind, uint16_t spp, uint32_t frame) {
    if (n >= max) return n;
    out[n].kind = kind;
    out[n].spp = spp;
    out[n].frame = frame;
    return n + 1;
}

int vcg_block(vcg_t *g, double tempo, double ppq, uint32_t flags, uint32_t frames, uint32_t rate, vcg_event *out, int max) {
    int n = 0;
    if (tempo > 1.0 && tempo < 999.0 && isfinite(tempo)) g->tempo = tempo;
    if (!(ppq == ppq) || !isfinite(ppq)) ppq = 0;
    if (rate == 0) rate = 48000;
    // a count-in (the host plays from before bar 1: the position is negative) sends nothing until the position gets to 0: then it is a start from the beginning
    const int playing = (flags & F_PLAYING) != 0 && ppq > -1.0 / 48.0;
    const double qn_per_frame = g->tempo / 60.0 / (double)rate;

    if (!playing) {
        if (g->playing) {
            n = put(out, max, n, VCG_STOP, 0, 0);
            g->stops++;
        }
        g->playing = 0;
        g->have_next = 0;
        g->expect_ppq = ppq;
        return n;
    }

    int resync = 0, started = 0;
    if (!g->playing) {
        started = 1;
        resync = 1;
    } else if ((flags & F_JUMP) || fabs(ppq - g->expect_ppq) > 0.05) {
        // the host moved (a locate, a loop) or this block does not follow the last one (blocks were lost): the position is the host's
        resync = 1;
        g->resyncs++;
    }

    if (resync) {
        if (started && fabs(ppq) < 1.0 / 48.0) {
            // from the very beginning: START, the first tick is tick 0 (norns counts from there)
            g->next_tick = 0;
            g->have_next = 1;
            n = put(out, max, n, VCG_START, 0, 0);
            g->starts++;
        } else {
            // from anywhere else: the song position (in sixteenth notes, rounded up to the next one: the ticks start when the host gets there) and, at a start, CONTINUE
            int64_t sixteenth = (int64_t)ceil(ppq * 4.0 - 1e-6);
            if (sixteenth < 0) sixteenth = 0;
            if (sixteenth > 16383) sixteenth %= 16384; // the position pointer has 14 bits: past 1024 bars it wraps, as it does in a hardware sequencer
            g->next_tick = (int64_t)ceil(ppq * 4.0 - 1e-6) * 6; // the tick count continues from the unwrapped position
            g->have_next = 1;
            n = put(out, max, n, VCG_SPP, (uint16_t)sixteenth, 0);
            g->spps++;
            if (started) {
                n = put(out, max, n, VCG_CONTINUE, 0, 0);
                g->continues++;
            }
        }
    }
    g->playing = 1;

    // the ticks whose position is inside this block
    const double end = ppq + (double)frames * qn_per_frame;
    int64_t k = g->next_tick;
    for (;;) {
        double tp = (double)k / 24.0;
        if (tp >= end - 1e-9) break;
        double fr = (tp - ppq) / qn_per_frame;
        if (fr < 0) fr = 0; // a tick that is a few frames behind (rounding) goes out at the start of the block
        if (n >= max) break; // the rest comes with the next block
        n = put(out, max, n, VCG_TICK, 0, (uint32_t)(fr + 0.5) >= frames ? frames - 1 : (uint32_t)(fr + 0.5));
        g->ticks++;
        k++;
    }
    g->next_tick = k;
    g->expect_ppq = end;
    return n;
}
