/*
 * arc_trail.h: the trailing wheel of the virtual arc window (setting ARC TRAIL in MIDI MAP; docs/port/phase-m58.md), as plain functions: the window (sdl_bridge.cc) feeds it the ticks of a drag and asks it for the
 * ticks of the trail; linux/tests/arc_trail_test.c checks the numbers. the same on Linux and Windows; the Mac build does not use it.
 *
 * a wheel that is let go while it moves keeps turning at the speed it had, and the speed fades like a flywheel with friction: v(t) = v0 * exp(-t / tau). the speed at the release is the ticks of the last
 * ARC_TRAIL_WINDOW seconds divided by that time (a hand that stopped before it let go leaves nothing). the trail runs on a FIXED clock, ARC_TRAIL_DT (200 Hz), whatever the frame rate: arc_trail_advance takes the
 * real time that has passed and runs whole fixed steps. the whole ticks are cut by the window's own accumulator (arc_input_take), so the fractions are carried and the trail ends on a whole tick.
 *
 * WHERE TO TUNE BY FEEL: ARC_TRAIL_TAU below. step 0 is OFF (no trail: exactly the behaviour before M58). a trail from a typical flick (ARC_TRAIL_REF_SPEED) lasts about tau * ln(REF / ARC_TRAIL_STOP).
 * ASSUMPTIONS (not measurements): a real arc has 1024 ticks a turn and a very smooth shaft; a brisk hand spins it 2 to 3 turns a second (2000 to 3000 ticks/s), a hard flick 5 to 6 (the cap).
 */

#pragma once

#include <math.h>

#define ARC_TRAIL_STEPS 5       // OFF, SHORT, MEDIUM, LONG, LONGEST
#define ARC_TRAIL_DT 0.005      // seconds: the fixed clock, 200 Hz
#define ARC_TRAIL_WINDOW 0.07   // seconds of the drag that decide the release speed (50 to 80 ms)
#define ARC_TRAIL_STOP 6.0      // ticks per second: below this the wheel has stopped
#define ARC_TRAIL_CAP 6000.0    // ticks per second: the fastest a release can start (about 6 turns a second)
#define ARC_TRAIL_REF_SPEED 3000.0 // ticks per second: a typical flick (about 3 turns a second), for the lengths below
#define ARC_TRAIL_HIST 32

// the time constant of each step, seconds (the speed falls to 1/e in tau). a flick of ARC_TRAIL_REF_SPEED stops after about tau * 6.2: SHORT 0.22 s, MEDIUM 0.56 s, LONG 1.2 s, LONGEST 2.5 s
static const double ARC_TRAIL_TAU[ARC_TRAIL_STEPS] = {0.0, 0.035, 0.09, 0.20, 0.40};

typedef struct {
    double v;        // ticks per second now (signed)
    double clock;    // seconds not yet run
    int active;
    double t[ARC_TRAIL_HIST], k[ARC_TRAIL_HIST]; // the last samples of the drag: time (s), ticks
    int n, head;
} arc_trail_t;

static inline void arc_trail_init(arc_trail_t *tr) {
    tr->v = 0;
    tr->clock = 0;
    tr->active = 0;
    tr->n = tr->head = 0;
}

// the wheel is held again (a press, a new drag) or must stop for any other reason: no trail, no history
static inline void arc_trail_stop(arc_trail_t *tr) {
    arc_trail_init(tr);
}

// the ticks of one motion of a drag, at time `now` (seconds)
static inline void arc_trail_sample(arc_trail_t *tr, double now, double ticks) {
    tr->active = 0; // a drag takes over from a trail
    tr->v = 0;
    tr->t[tr->head] = now;
    tr->k[tr->head] = ticks;
    tr->head = (tr->head + 1) % ARC_TRAIL_HIST;
    if (tr->n < ARC_TRAIL_HIST) {
        tr->n++;
    }
}

// the button is let go at `now`: starts the trail at the speed of the last ARC_TRAIL_WINDOW seconds. returns 1 if a trail runs (step 0 and a speed under the stop speed give none)
static inline int arc_trail_release(arc_trail_t *tr, double now, int step) {
    double sum = 0;
    for (int i = 0; i < tr->n; i++) {
        int j = (tr->head - 1 - i + 2 * ARC_TRAIL_HIST) % ARC_TRAIL_HIST;
        if (now - tr->t[j] > ARC_TRAIL_WINDOW) {
            break;
        }
        sum += tr->k[j];
    }
    tr->n = tr->head = 0;
    double v = sum / ARC_TRAIL_WINDOW;
    if (step <= 0 || step >= ARC_TRAIL_STEPS || fabs(v) < ARC_TRAIL_STOP) {
        tr->active = 0;
        tr->v = 0;
        return 0;
    }
    if (v > ARC_TRAIL_CAP) {
        v = ARC_TRAIL_CAP;
    } else if (v < -ARC_TRAIL_CAP) {
        v = -ARC_TRAIL_CAP;
    }
    tr->v = v;
    tr->clock = 0;
    tr->active = 1;
    return 1;
}

// `elapsed` real seconds have passed: runs the whole fixed steps (the rest waits for the next call) and returns the ticks (fractional) of the trail over them. the speed falls by exp(-DT / tau) each step; the
// ticks of a step are the average speed over it, so a trail covers v0 * tau at the end (and never more). ends (active 0) when the speed is under ARC_TRAIL_STOP
static inline double arc_trail_advance(arc_trail_t *tr, double elapsed, int step) {
    if (!tr->active || step <= 0 || step >= ARC_TRAIL_STEPS) {
        tr->active = 0;
        tr->v = 0;
        return 0;
    }
    double tau = ARC_TRAIL_TAU[step], f = exp(-ARC_TRAIL_DT / tau), out = 0;
    tr->clock += elapsed;
    while (tr->clock >= ARC_TRAIL_DT && tr->active) {
        tr->clock -= ARC_TRAIL_DT;
        double v1 = tr->v * f;
        out += 0.5 * (tr->v + v1) * ARC_TRAIL_DT;
        tr->v = v1;
        if (fabs(tr->v) < ARC_TRAIL_STOP) {
            tr->v = 0;
            tr->active = 0;
        }
    }
    return out;
}

// M60: the touch signal of a controller's encoder (a Push 2's touch notes) is the hand on the wheel: down = 1 the touch begins (a running trail stops at once, no history), down = 0 it ends and is the release of
// arc_trail_release (the speed of the last ARC_TRAIL_WINDOW seconds of turns that were sampled). returns 1 if a trail runs. a new turn is arc_trail_sample, which also ends a trail
static inline int arc_trail_touch(arc_trail_t *tr, double now, int step, int down) {
    if (down) {
        arc_trail_stop(tr);
        return 0;
    }
    return arc_trail_release(tr, now, step);
}
