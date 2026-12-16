/*
 * vcomp_clockgen.h (plugin stage P1, fix round 3): the host's tempo and transport made into MIDI clock, as a hardware sequencer sends it: 24 timing clocks per quarter note at the exact
 * position of the host's beat grid, start, continue, stop, and a song position when the host jumps. Pure C, no system calls: the pump (audio_backend_pump.c) feeds it one host block at a time
 * and passes what comes out to the "Verdandi host" MIDI device, where it takes the same way a USB device's clock takes (clock_midi.cc). Tested on Linux (plugin/tests/clockgen_test.c).
 *
 * Every tick is derived from the host's own position (ppq) of the block: nothing is added up from block to block, so there is no drift however long the host plays, and a tempo change, a locate
 * or a loop is followed at once. Ticks are sent only while the host plays, as a DAW does (a hardware norns with source "midi" waits for a stopped DAW too).
 */
#ifndef VERDANDI_COMPANION_CLOCKGEN_H
#define VERDANDI_COMPANION_CLOCKGEN_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { VCG_TICK = 1, VCG_START = 2, VCG_CONTINUE = 3, VCG_STOP = 4, VCG_SPP = 5 };

typedef struct {
    uint8_t kind;   /* VCG_* */
    uint16_t spp;   /* VCG_SPP: the song position in MIDI beats (sixteenth notes, 14 bit) */
    uint32_t frame; /* the frame of the block the event belongs to (events are in time order; start / continue / song position come before the tick of the same frame) */
} vcg_event;

typedef struct {
    int playing;      /* the host was playing in the last block */
    int have_next;    /* next_tick is valid */
    int64_t next_tick;/* the tick that comes next: its position is next_tick / 24 quarter notes */
    double expect_ppq;/* where the host should be at the start of the next block if nothing jumped */
    double tempo;     /* the last tempo given (BPM) */
    uint64_t ticks, starts, continues, stops, spps, resyncs; /* counters, for the log and the tests */
} vcg_t;

void vcg_init(vcg_t *g);

/* one host block: its tempo (0 = none given, the last one is used), the quarter-note position of its first frame, the host's flags (VCOMP_F_*: 1 playing, 4 jump, 16 position valid), its size and the rate.
 * writes up to `max` events to out (time order); returns how many. ticks that do not fit are not lost: they are written by the next call (the position is derived again). */
int vcg_block(vcg_t *g, double tempo, double ppq, uint32_t flags, uint32_t frames, uint32_t rate, vcg_event *out, int max);

#ifdef __cplusplus
}
#endif
#endif
