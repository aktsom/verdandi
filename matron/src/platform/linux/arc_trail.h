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
#define ARC_TRAIL_HIST 32       // samples kept for the MOUSE release (as in M58). the touch path (M65) keeps no history: it has a flywheel (arc_trail_fly_turn)
#define ARC_TRAIL_MOUSE_HIST 32

// ---- M65: the touch path (a controller's encoder, e.g. a Push 2): a flywheel and a smooth follower. docs/port/phase-m65.md. WHERE TO TUNE BY FEEL, each one: which way to move it for which feel ----
#define ARC_TRAIL_FLY_TIME 0.04    // seconds: the memory of the flywheel speed. the turns feed it, the speed at the last turn is the ticks of about the last ARC_TRAIL_FLY_TIME seconds. SMALLER: the coast follows the very last turns (more nervous, a slowing hand gives a weak trail). LARGER: a steadier speed that lags a hand that speeds up or slows down
#define ARC_TRAIL_COAST_GAP 0.02   // seconds without a turn after which the wheel is "let go" and coasts. SMALLER: the coast begins sooner (no pause), but a gap between two turns of a slow hand (a Push 2 sends one every 2 to 15 ms) may start it by mistake. LARGER: a longer pause before the coast (the ring's follower covers about 25 ms of it)
#define ARC_TRAIL_COAST_MIN 300.0  // ticks per second: under this speed at the last turn there is no coast, so a slow turn sends no extra ticks (300 is about a third of a turn a second). LOWER: a slow turn also coasts. HIGHER: only a real flick coasts
#define ARC_TRAIL_FOLLOW_TIME 0.020 // seconds: how far the drawn ring is behind the turns while it turns steadily (the delay between a turn and the ring following it), and about how long it takes to brake when the scripts stop. SMALLER: more immediate but the stairs of the turns show more. LARGER: smoother, but lags more (keep it under 0.03 s)
#define ARC_TRAIL_COAST_TURNS 3    // turns since the wheel was last still that a coast needs: one click, even a big one, is not a flick (a single 15-tick turn is 375 ticks/s by the arithmetic of the flywheel). LOWER: a lone turn can start a coast (and a grab by one turn the other way starts the wheel the other way). HIGHER: only a longer turn coasts
#define ARC_TRAIL_FRAME_MS 8       // milliseconds: the clock of the drawn ring (the window is drawn on each tick while the ring is in motion, at most as fast as a draw is done: the display's own rate). not a feel setting
#define ARC_TRAIL_SETTLE_TICKS 0.02 // ticks: the drawn ring is "there" when it is this close to the script position and almost still: it then lands on the script position exactly

// M62: the time constant of a number (seconds: the speed falls to 1/e in tau) is NOT here: the scale (1 = 0.035 s, spread evenly in feel up to 63 = ARC_TRAIL_TAU_MAX in core/midimap_settings.lua) is
// in ONE place, M.TRAIL_TAU_MIN and M.TRAIL_TAU_MAX there, and the Lua hands the tau of the chosen number over (sdl_bridge_arc_trail_config) with the number. a flick of ARC_TRAIL_REF_SPEED stops after about
// tau * 6.2 (0.035 s: 0.22 s)

typedef struct {
    double v;        // ticks per second now (signed)
    double clock;    // seconds not yet run
    int active;
    double t[ARC_TRAIL_HIST], k[ARC_TRAIL_HIST]; // the last samples of the drag: time (s), ticks
    int n, head;
    // M65: the flywheel of the touch path: the ticks of the turns, decayed with ARC_TRAIL_FLY_TIME (acc / FLY_TIME is the speed at the last turn). fly_on: turns noted and the wheel not yet "let go"
    double fly_acc, fly_t;
    int fly_on, fly_n; // fly_n: turns since the wheel was last still
    int touch;           // the running coast is a touch-path coast (the drawn ring follows it smoothly); 0: the mouse's trail (the drawn ring follows at once, as in M58)
    int dbg_turns;       // turns noted since the wheel was last still (for the log)
    double dbg_gap;      // (mouse release, for the log) seconds from the last turn to the release (-1: no turn)
    int dbg_why;         // ARC_TRAIL_WHY_*
    double dbg_v;        // the speed the coast started at, ticks per second
} arc_trail_t;

#define ARC_TRAIL_WHY_STARTED 0
#define ARC_TRAIL_WHY_OFF 1       // ARC TRAIL is OFF (or the number is out of range)
#define ARC_TRAIL_WHY_NOTURNS 2   // no turn was noted
#define ARC_TRAIL_WHY_LATE 3      // (M63, mouse: the last turn was longer ago than the window)
#define ARC_TRAIL_WHY_FEW 5       // (touch path) fewer than ARC_TRAIL_COAST_TURNS turns: a click, not a flick
#define ARC_TRAIL_WHY_SLOW 4      // the speed is under the minimum (ARC_TRAIL_STOP for the mouse, ARC_TRAIL_COAST_MIN for the touch path)

static inline void arc_trail_init(arc_trail_t *tr) {
    tr->v = 0;
    tr->clock = 0;
    tr->active = 0;
    tr->n = tr->head = 0;
    tr->dbg_turns = 0;
    tr->dbg_gap = -1;
    tr->dbg_v = 0;
    tr->dbg_why = ARC_TRAIL_WHY_NOTURNS;
    tr->fly_acc = tr->fly_t = 0;
    tr->fly_on = 0;
    tr->fly_n = 0;
    tr->touch = 0;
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
    tr->touch = 0;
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
        if (tr->v != 0) {
            double v1 = tr->v * f;
            out += 0.5 * (tr->v + v1) * ARC_TRAIL_DT;
            tr->v = v1;
            if (!free_run && fabs(tr->v) < ARC_TRAIL_STOP) {
                tr->v = 0;
            }
        }
        if (tr->v == 0) {
            tr->active = 0;
        }
    }
    return out;
}

// M65: the touch path. there is NO touch-off logic: a controller's touch-off note comes 80 to 170 ms after the knob stopped (M63), too late to be useful, so it is ignored. the wheel is "let go" when the turns stop:
// every turn feeds the flywheel (fly_acc = the ticks of the last ARC_TRAIL_FLY_TIME seconds, so the speed is fly_acc / FLY_TIME); when no turn has come for ARC_TRAIL_COAST_GAP seconds, arc_trail_fly_coast starts the coast
// at once from that speed, if it is at least ARC_TRAIL_COAST_MIN, with the friction of the ARC TRAIL number (the clock starts at the last turn, so the gap's distance is part of the coast: no pause, no catch-up).
// a turn while a coast runs ends the coast: the same way, the new speed starts from the coast's speed (a push); the other way, from rest (a grab: precise, the wheel can be stopped and set to a point). a touch note ON (arc_trail_stop) ends everything. returns 1 if a coast was stopped
static inline int arc_trail_fly_turn(arc_trail_t *tr, double now, double ticks) {
    int was = tr->active;
    if (was) {
        // the same way: a push on the wheel, the speed goes on from the coast's. the other way: the hand takes the wheel, it stops for the scripts at once (the drawn ring brakes smoothly, see arc_follow_step) and the new motion starts from rest
        int push = tr->v * ticks >= 0;
        tr->fly_acc = push ? tr->v * ARC_TRAIL_FLY_TIME : 0;
        tr->fly_n = push ? ARC_TRAIL_COAST_TURNS : 0; // a push goes on as a flick; a grab starts from rest
        tr->active = 0;
        tr->v = 0;
        tr->clock = 0;
    } else if (tr->fly_on) {
        tr->fly_acc *= exp(-(now - tr->fly_t) / ARC_TRAIL_FLY_TIME);
    } else {
        tr->fly_acc = 0;
    }
    tr->fly_acc += ticks;
    tr->fly_n++;
    tr->fly_t = now;
    tr->fly_on = 1;
    tr->dbg_turns++;
    return was;
}

// the clock asks: the wheel has had no turn for ARC_TRAIL_COAST_GAP seconds: it is let go. returns 1 if a coast starts (tr->dbg_v is its speed); 0 if there is none (dbg_why says why). `tau`: the time constant of the number (seconds)
static inline int arc_trail_fly_coast(arc_trail_t *tr, double now, int step, double tau) {
    if (!tr->fly_on || tr->active) {
        return 0;
    }
    double gap = now - tr->fly_t;
    if (gap < ARC_TRAIL_COAST_GAP) {
        return 0;
    }
    double v = tr->fly_acc / ARC_TRAIL_FLY_TIME; // the speed at the last turn
    int turns = tr->fly_n;
    tr->fly_on = 0;
    tr->fly_n = 0;
    tr->fly_acc = 0;
    tr->dbg_v = v;
    tr->dbg_turns = 0;
    if (step <= 0 || step >= ARC_TRAIL_STEPS || (step != ARC_TRAIL_FREE && !(tau > 0))) {
        tr->dbg_why = ARC_TRAIL_WHY_OFF;
        return 0;
    }
    if (fabs(v) < ARC_TRAIL_COAST_MIN) {
        tr->dbg_why = ARC_TRAIL_WHY_SLOW;
        return 0;
    }
    if (turns < ARC_TRAIL_COAST_TURNS) {
        tr->dbg_why = ARC_TRAIL_WHY_FEW;
        return 0;
    }
    if (v > ARC_TRAIL_CAP) {
        v = ARC_TRAIL_CAP;
    } else if (v < -ARC_TRAIL_CAP) {
        v = -ARC_TRAIL_CAP;
    }
    tr->v = v;
    tr->touch = 1;
    tr->clock = gap > 0.05 ? 0.05 : gap; // the coast began at the last turn: the steps of the gap run at once
    tr->active = 1;
    tr->dbg_why = ARC_TRAIL_WHY_STARTED;
    return 1;
}

// ---- M65: the drawn ring of the arc window. a critically damped follower of the script position (both in turns): no overshoot, no wobble, the same at any frame rate (the exact solution over dt). `lag` is the
// delay behind a steadily moving target (ARC_TRAIL_FOLLOW_TIME). the script position is never changed by it: the drawn ring always converges on it and lands on it
typedef struct {
    double x; // the drawn angle, turns (sub-tick)
    double w; // its speed, turns per second
} arc_follow_t;

static inline void arc_follow_step(arc_follow_t *f, double target, double dt, double lag) {
    double om = 2.0 / lag;
    double e = f->x - target;
    double c = f->w + om * e;
    double ex = exp(-om * dt);
    f->x = target + (e + c * dt) * ex;
    f->w = (f->w - om * c * dt) * ex;
}

// is the drawn ring there (under ARC_TRAIL_SETTLE_TICKS from the target and almost still)? ticks_per_turn: ARC_TICKS_PER_TURN
static inline int arc_follow_settled(const arc_follow_t *f, double target, double ticks_per_turn) {
    return fabs(f->x - target) * ticks_per_turn < ARC_TRAIL_SETTLE_TICKS && fabs(f->w) * ticks_per_turn < 1.0;
}
