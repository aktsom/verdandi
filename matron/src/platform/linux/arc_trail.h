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

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define ARC_TRAIL_STEPS 65      // M62: 0 is OFF, 1 to 63 a trail (the time constant comes with the number, see arc_trail_advance), 64 NO FRICTION
#define ARC_TRAIL_FREE 64       // M62: no friction: the wheel keeps its speed until something stops it (arc_trail_stop). no minimum-speed cut-off
#define ARC_TRAIL_DT 0.005      // seconds: the fixed clock, 200 Hz
#define ARC_TRAIL_WINDOW 0.07   // seconds of the drag that decide the release speed (50 to 80 ms)
#define ARC_TRAIL_STOP 6.0      // ticks per second: below this the wheel has stopped
#define ARC_TRAIL_CAP 6000.0    // ticks per second: the fastest a release can start (about 6 turns a second)
#define ARC_TRAIL_REF_SPEED 3000.0 // ticks per second: a typical flick (about 3 turns a second), for the lengths below
#define ARC_TRAIL_HIST 128      // M64: samples kept (a Push 2 sends a turn every few ms: the touch release looks 0.22 s back). the MOUSE release still looks at its last ARC_TRAIL_MOUSE_HIST samples only: its path is as in M58
#define ARC_TRAIL_MOUSE_HIST 32
#define ARC_TRAIL_TOUCH_STRETCH 0.15 // M64: seconds. the touch release takes the STRONGEST of the 70 ms speeds whose window ends up to this long before the last turn (one small final tick must not give no trail; the owner measured 14, 943, 5529 and 7143 ticks/s for flicks that felt alike)
#define ARC_TRAIL_TOUCH_CAP 4000.0    // M64: ticks per second: the fastest a TOUCH release starts at (a very hard flick gives this, not a wild speed). about 4 turns a second, under ARC_TRAIL_CAP of the mouse
#define ARC_TRAIL_CATCHUP_TIME 0.04   // M64: seconds over which the distance the ring did not move while the touch note was on its way (the catch-up) is delivered, smoothly (half a sine: no jump at either end)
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
    // M64: the catch-up of a touch release (the ticks of the gap between the last turn and the touch note, delivered over ARC_TRAIL_CATCHUP_TIME) and what the log tells about it
    double catch_total, catch_el;
    double dbg_raw;      // the strongest 70 ms speed found (before the cap), ticks per second
    double dbg_end;      // seconds before the last turn at which the chosen 70 ms window ended
    double dbg_catch;    // the catch-up, ticks
    double dbg_vstart;   // the speed the trail starts at (after the gap's decay), ticks per second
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
    tr->catch_total = tr->catch_el = 0;
    tr->dbg_raw = tr->dbg_end = tr->dbg_catch = tr->dbg_vstart = 0;
}

// the wheel is held again (a press, a new drag) or must stop for any other reason: no trail, no history
static inline void arc_trail_stop(arc_trail_t *tr) {
    arc_trail_init(tr);
}

// the ticks of one motion of a drag, at time `now` (seconds)
static inline void arc_trail_sample(arc_trail_t *tr, double now, double ticks) {
    tr->active = 0; // a drag takes over from a trail
    tr->v = 0;
    tr->catch_total = 0;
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
    for (int i = 0; i < tr->n && i < ARC_TRAIL_MOUSE_HIST; i++) {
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
        tr->catch_total = 0;
        return 0;
    }
    int free_run = step == ARC_TRAIL_FREE;
    if (!free_run && !(tau > 0)) {
        tr->active = 0;
        tr->v = 0;
        tr->catch_total = 0;
        return 0;
    }
    double f = free_run ? 1.0 : exp(-ARC_TRAIL_DT / tau), out = 0;
    tr->clock += elapsed;
    while (tr->clock >= ARC_TRAIL_DT && tr->active) {
        tr->clock -= ARC_TRAIL_DT;
        if (tr->v != 0) {
            double v1 = tr->v * f;
            out += 0.5 * (tr->v + v1) * ARC_TRAIL_DT;
            tr->v = v1;
            if (!free_run && fabs(tr->v) < ARC_TRAIL_STOP) {
                tr->v = 0;
            }
        }
        if (tr->catch_total != 0) {
            // M64: the catch-up is delivered with the shape of half a sine (0.5 * (1 - cos(pi s))): smooth at both ends, the whole distance in ARC_TRAIL_CATCHUP_TIME
            double s0 = tr->catch_el / ARC_TRAIL_CATCHUP_TIME;
            tr->catch_el += ARC_TRAIL_DT;
            double s1 = tr->catch_el / ARC_TRAIL_CATCHUP_TIME;
            if (s1 > 1.0) {
                s1 = 1.0;
            }
            out += tr->catch_total * (0.5 * (1 - cos(M_PI * s1)) - 0.5 * (1 - cos(M_PI * s0)));
            if (s1 >= 1.0) {
                tr->catch_total = 0;
            }
        }
        if (tr->v == 0 && tr->catch_total == 0) {
            tr->active = 0;
        }
    }
    return out;
}

// M60: the touch signal of a controller's encoder (a Push 2's touch notes) is the hand on the wheel: down = 1 the touch begins (a running trail stops at once, no history), down = 0 it ends and is the release.
// M63: the release is measured at the LAST TURN, not at the moment the touch note arrives: the sensor reports the lifted finger a little after the knob has stopped (the owner measured 79 to 167 ms), so a 70 ms window that
// ended at the note found no turns in it (speed 0, no trail). a touch that ends within ARC_TRAIL_TOUCH_GRACE of the last turn is a release at that last turn; a later one is a hand that had stopped.
// M64: (A) the speed is the STRONGEST of the 70 ms speeds whose window ends up to ARC_TRAIL_TOUCH_STRETCH before the last turn, in the direction of the last motion, capped at ARC_TRAIL_TOUCH_CAP: an easy flick trails
// reliably whatever its last tick was, a very hard one gives no wild speed. (B) the trail starts as if it had begun at the last turn: the ring did not move during the gap, so the distance it would have gone (v * the
// decay of the gap) is the CATCH-UP, delivered over ARC_TRAIL_CATCHUP_TIME (half a sine) by arc_trail_advance, and the trail goes on from the speed decayed by the gap. no gap, no catch-up. at ARC_TRAIL_FREE
// the speed does not decay: the catch-up is v * gap. a new turn is arc_trail_sample, which also ends a trail. `tau` is the time constant of the number (seconds). returns 1 if a trail runs
static inline int arc_trail_touch(arc_trail_t *tr, double now, int step, double tau, int down) {
    if (down) {
        arc_trail_stop(tr);
        return 0;
    }
    int had = tr->n;
    tr->dbg_raw = tr->dbg_end = tr->dbg_catch = tr->dbg_vstart = 0;
    tr->dbg_v = 0;
    tr->active = 0;
    tr->v = 0;
    tr->catch_total = tr->catch_el = 0;
    if (step <= 0 || step >= ARC_TRAIL_STEPS || (step != ARC_TRAIL_FREE && !(tau > 0))) {
        tr->dbg_gap = had > 0 ? now - tr->t[(tr->head - 1 + ARC_TRAIL_HIST) % ARC_TRAIL_HIST] : -1;
        tr->n = tr->head = 0;
        tr->dbg_why = ARC_TRAIL_WHY_OFF;
        return 0;
    }
    if (had == 0) {
        tr->dbg_gap = -1;
        tr->dbg_why = ARC_TRAIL_WHY_NOTURNS;
        return 0;
    }
    double last = tr->t[(tr->head - 1 + ARC_TRAIL_HIST) % ARC_TRAIL_HIST];
    double gap = now - last;
    tr->dbg_gap = gap;
    // the direction of the last motion: the window that ends at the last turn, or the newest turn that moved
    double dir = 0;
    for (int i = 0; i < had && dir == 0; i++) {
        int j = (tr->head - 1 - i + 2 * ARC_TRAIL_HIST) % ARC_TRAIL_HIST;
        if (last - tr->t[j] > ARC_TRAIL_WINDOW && i > 0) {
            break;
        }
        dir += tr->k[j];
    }
    if (dir == 0) {
        for (int i = 0; i < had && dir == 0; i++) {
            dir = tr->k[(tr->head - 1 - i + 2 * ARC_TRAIL_HIST) % ARC_TRAIL_HIST];
        }
    }
    double best = 0, best_end = 0;
    for (int i = 0; i < had; i++) {
        int e = (tr->head - 1 - i + 2 * ARC_TRAIL_HIST) % ARC_TRAIL_HIST;
        if (last - tr->t[e] > ARC_TRAIL_TOUCH_STRETCH) {
            break;
        }
        double sum = 0;
        for (int m = i; m < had; m++) {
            int j = (tr->head - 1 - m + 2 * ARC_TRAIL_HIST) % ARC_TRAIL_HIST;
            if (tr->t[e] - tr->t[j] > ARC_TRAIL_WINDOW) {
                break;
            }
            sum += tr->k[j];
        }
        double v = sum / ARC_TRAIL_WINDOW;
        if (v * dir > 0 && fabs(v) > fabs(best)) {
            best = v;
            best_end = last - tr->t[e];
        }
    }
    tr->n = tr->head = 0;
    tr->dbg_raw = best;
    tr->dbg_end = best_end;
    if (gap > ARC_TRAIL_TOUCH_GRACE) {
        tr->dbg_why = ARC_TRAIL_WHY_LATE;
        return 0;
    }
    double v0 = best;
    if (v0 > ARC_TRAIL_TOUCH_CAP) {
        v0 = ARC_TRAIL_TOUCH_CAP;
    } else if (v0 < -ARC_TRAIL_TOUCH_CAP) {
        v0 = -ARC_TRAIL_TOUCH_CAP;
    }
    tr->dbg_v = v0;
    if (fabs(v0) < ARC_TRAIL_STOP) {
        tr->dbg_why = ARC_TRAIL_WHY_SLOW;
        return 0;
    }
    double vs, catchup;
    if (step == ARC_TRAIL_FREE) {
        vs = v0;
        catchup = v0 * gap;
    } else {
        double f = exp(-gap / tau);
        vs = v0 * f;
        catchup = v0 * tau * (1.0 - f);
        if (fabs(vs) < ARC_TRAIL_STOP) {
            vs = 0;
        }
    }
    tr->v = vs;
    tr->clock = 0;
    tr->catch_total = catchup;
    tr->catch_el = 0;
    tr->dbg_catch = catchup;
    tr->dbg_vstart = vs;
    tr->active = (vs != 0 || catchup != 0) ? 1 : 0;
    tr->dbg_why = tr->active ? ARC_TRAIL_WHY_STARTED : ARC_TRAIL_WHY_SLOW;
    return tr->active;
}
