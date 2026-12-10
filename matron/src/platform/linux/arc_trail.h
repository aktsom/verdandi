/*
 * arc_trail.h: the trailing wheel of the virtual arc window (setting ARC TRAIL in MIDI MAP; docs/port/phase-m58.md), as plain functions: the window (sdl_bridge.cc) feeds it the ticks of a drag and asks it for the
 * ticks of the trail; linux/tests/arc_trail_test.c checks the numbers. the same on Linux and Windows; the Mac build does not use it.
 *
 * a wheel that is let go while it moves keeps turning at the speed it had, and the speed fades like a flywheel with friction: v(t) = v0 * exp(-t / tau). the speed at the release is the ticks of the last
 * ARC_TRAIL_WINDOW seconds divided by that time (a hand that stopped before it let go leaves nothing). the trail runs on a FIXED clock, ARC_TRAIL_DT (200 Hz), whatever the frame rate: arc_trail_advance takes the
 * real time that has passed and runs whole fixed steps. the whole ticks are cut by the window's own accumulator (arc_input_take), so the fractions are carried and the trail ends on a whole tick.
 *
 * WHERE TO TUNE BY FEEL: the scale in core/midimap_settings.lua (M62). step 0 is OFF (no trail: exactly the behaviour before M58). a trail from a typical flick (ARC_TRAIL_REF_SPEED) lasts about tau * ln(REF / ARC_TRAIL_STOP).
 * ASSUMPTIONS (not measurements): a real arc has 1024 ticks a turn and a very smooth shaft; a brisk hand spins it 2 to 3 turns a second (2000 to 3000 ticks/s), a hard flick 5 to 6 (the cap).
 */

#pragma once

#include <math.h>

#define ARC_TRAIL_STEPS 65      // M62: 0 is OFF, 1 to 63 a trail (the time constant comes with the number, see arc_trail_advance), 64 NO FRICTION
#define ARC_TRAIL_FREE 64       // M62: no friction: the wheel keeps its speed until something stops it (arc_trail_stop). no minimum-speed cut-off
#define ARC_TRAIL_DT 0.005      // seconds: the fixed clock, 200 Hz
#define ARC_TRAIL_WINDOW 0.07   // seconds of the drag that decide the release speed (50 to 80 ms)
#define ARC_TRAIL_STOP 6.0      // ticks per second: below this the wheel has stopped
#define ARC_TRAIL_CAP 6000.0    // ticks per second: the fastest a release can start (about 6 turns a second)
#define ARC_TRAIL_REF_SPEED 3000.0 // ticks per second: a typical flick (about 3 turns a second), for the lengths below
#define ARC_TRAIL_HIST 32
#define ARC_TRAIL_TOUCH_GRACE 0.20 // M63: seconds. a controller's touch sensor says "finger lifted" LATER than the encoder stops (the knob has no mass: it is still the moment the hand left it). a touch that ends within this time of the LAST TURN counts as let go while it moved, and the speed is the speed of the 70 ms up to that last turn. later than this the hand had stopped first: no trail (as a mouse that is held still)

// M62: the time constant of a number (seconds: the speed falls to 1/e in tau) is NOT here: the scale (1 = 0.035 s, spread evenly in feel up to 63 = ARC_TRAIL_TAU_MAX in core/midimap_settings.lua) is
// in ONE place, M.TRAIL_TAU_MIN and M.TRAIL_TAU_MAX there, and the Lua hands the tau of the chosen number over (sdl_bridge_arc_trail_config) with the number. a flick of ARC_TRAIL_REF_SPEED stops after about
// tau * 6.2 (0.035 s: 0.22 s)

typedef struct {
    double v;        // ticks per second now (signed)
    double clock;    // seconds not yet run
    int active;
    double t[ARC_TRAIL_HIST], k[ARC_TRAIL_HIST]; // the last samples of the drag: time (s), ticks
    int n, head;
    // M63: what the last release saw, for the log line (arc_trail_why)
    int dbg_turns;       // turns noted since the touch began (or the drag)
    double dbg_gap;      // seconds from the last turn to the release (-1: no turn)
    double dbg_v;        // the release speed before the cut-offs, ticks per second
    int dbg_why;         // ARC_TRAIL_WHY_*
} arc_trail_t;

#define ARC_TRAIL_WHY_STARTED 0
#define ARC_TRAIL_WHY_OFF 1       // ARC TRAIL is OFF (or the number is out of range)
#define ARC_TRAIL_WHY_NOTURNS 2   // no turn was noted since the touch began
#define ARC_TRAIL_WHY_LATE 3      // the last turn was longer ago than the grace (touch) or the window (mouse): the hand had stopped
#define ARC_TRAIL_WHY_SLOW 4      // the speed is under ARC_TRAIL_STOP

static inline void arc_trail_init(arc_trail_t *tr) {
    tr->v = 0;
    tr->clock = 0;
    tr->active = 0;
    tr->n = tr->head = 0;
    tr->dbg_turns = 0;
    tr->dbg_gap = -1;
    tr->dbg_v = 0;
    tr->dbg_why = ARC_TRAIL_WHY_NOTURNS;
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
    tr->dbg_turns++;
}

// the release at time `ref` (seconds): the speed of the turns of the ARC_TRAIL_WINDOW seconds up to `ref`. `now` is the real time of the release (only the log says how long ago the last turn was). returns 1 if a trail runs
static inline int arc_trail_release_at(arc_trail_t *tr, double now, double ref, int step) {
    double sum = 0;
    double last = tr->n > 0 ? tr->t[(tr->head - 1 + ARC_TRAIL_HIST) % ARC_TRAIL_HIST] : 0;
    tr->dbg_gap = tr->n > 0 ? now - last : -1;
    for (int i = 0; i < tr->n; i++) {
        int j = (tr->head - 1 - i + 2 * ARC_TRAIL_HIST) % ARC_TRAIL_HIST;
        if (ref - tr->t[j] > ARC_TRAIL_WINDOW) {
            break;
        }
        sum += tr->k[j];
    }
    int had = tr->n;
    tr->n = tr->head = 0;
    double v = sum / ARC_TRAIL_WINDOW;
    tr->dbg_v = v;
    tr->active = 0;
    tr->v = 0;
    if (step <= 0 || step >= ARC_TRAIL_STEPS) {
        tr->dbg_why = ARC_TRAIL_WHY_OFF;
        return 0;
    }
    if (had == 0) {
        tr->dbg_why = ARC_TRAIL_WHY_NOTURNS;
        return 0;
    }
    // (also at ARC_TRAIL_FREE a hand that is too slow at the release leaves nothing: the wheel is not "moving")
    if (fabs(v) < ARC_TRAIL_STOP) {
        tr->dbg_why = sum == 0 ? ARC_TRAIL_WHY_LATE : ARC_TRAIL_WHY_SLOW;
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
    tr->dbg_why = ARC_TRAIL_WHY_STARTED;
    return 1;
}

// the button is let go at `now`: starts the trail at the speed of the last ARC_TRAIL_WINDOW seconds. returns 1 if a trail runs (step 0 and a speed under the stop speed give none)
static inline int arc_trail_release(arc_trail_t *tr, double now, int step) {
    return arc_trail_release_at(tr, now, now, step);
}

// `elapsed` real seconds have passed: runs the whole fixed steps (the rest waits for the next call) and returns the ticks (fractional) of the trail over them. `tau` is the time constant of the number (seconds,
// see above); the speed falls by exp(-DT / tau) each step; the ticks of a step are the average speed over it, so a trail covers v0 * tau at the end (and never more). ends (active 0) when the speed is under
// ARC_TRAIL_STOP. at ARC_TRAIL_FREE (M62) the speed does not fall and the trail never ends by itself: only arc_trail_stop, arc_trail_sample (a new turn) or arc_trail_touch (a new touch) end it
static inline double arc_trail_advance(arc_trail_t *tr, double elapsed, int step, double tau) {
    if (!tr->active || step <= 0 || step >= ARC_TRAIL_STEPS) {
        tr->active = 0;
        tr->v = 0;
        return 0;
    }
    int free_run = step == ARC_TRAIL_FREE;
    if (!free_run && !(tau > 0)) {
        tr->active = 0;
        tr->v = 0;
        return 0;
    }
    double f = free_run ? 1.0 : exp(-ARC_TRAIL_DT / tau), out = 0;
    tr->clock += elapsed;
    while (tr->clock >= ARC_TRAIL_DT && tr->active) {
        tr->clock -= ARC_TRAIL_DT;
        double v1 = tr->v * f;
        out += 0.5 * (tr->v + v1) * ARC_TRAIL_DT;
        tr->v = v1;
        if (!free_run && fabs(tr->v) < ARC_TRAIL_STOP) {
            tr->v = 0;
            tr->active = 0;
        }
    }
    return out;
}

// M60: the touch signal of a controller's encoder (a Push 2's touch notes) is the hand on the wheel: down = 1 the touch begins (a running trail stops at once, no history), down = 0 it ends and is the release.
// M63: the release is measured at the LAST TURN, not at the moment the touch note arrives: the sensor reports the lifted finger a little after the knob has stopped, so a 70 ms window that ends at the note
// found no turns in it (speed 0, no trail, whatever the number). a touch that ends within ARC_TRAIL_TOUCH_GRACE of the last turn is a release at that last turn; a later one is a hand that had stopped. a new turn is arc_trail_sample, which also ends a trail. returns 1 if a trail runs
static inline int arc_trail_touch(arc_trail_t *tr, double now, int step, int down) {
    if (down) {
        arc_trail_stop(tr);
        return 0;
    }
    double last = tr->n > 0 ? tr->t[(tr->head - 1 + ARC_TRAIL_HIST) % ARC_TRAIL_HIST] : now;
    double ref = (now - last <= ARC_TRAIL_TOUCH_GRACE) ? last : now;
    return arc_trail_release_at(tr, now, ref, step);
}
