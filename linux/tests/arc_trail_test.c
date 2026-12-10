/*
 * arc_trail_test.c (M58, docs/port/phase-m58.md): the trailing wheel of the virtual arc (matron/src/platform/linux/arc_trail.h), time-stepped: the release speed comes from the last 70 ms of the drag, the trail decays
 * smoothly, never overshoots (the distance is at most v0 * tau and the speed never changes sign), ends, runs on the fixed clock whatever the frame rate, is longer for a faster flick and for a higher step, stops
 * at once when the wheel is pressed (M60: and the touch of a controller's encoder is the release and the hold), each wheel is independent, OFF is nothing, and the whole ticks that go out (the window's accumulator) add up exactly.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#include "arc_input.h"
#include "arc_trail.h"

// M62: the scale is in core/midimap_settings.lua (the window is handed the time constant of the chosen number); the old five steps are the numbers OLD[0..4] (OFF, 1, 13, 23, 31: the time constants of M58, see arc_gain_test.lua)
static const int OLD[5] = {0, 1, 13, 23, 31};
static double tau_of(int n) {
    if (n < 1 || n >= ARC_TRAIL_FREE) return 0;
    return 0.035 * pow(5.0 / 0.035, (n - 1) / 62.0);
}

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL " __VA_ARGS__); printf("\n"); } } while (0)

// a drag at `speed` ticks/s for `dur` seconds, motion events every `dt` s, then the release; returns the trail run in frames of `frame` seconds: total ticks, duration, whether the sign ever flipped
static void run(double speed, double dur, double dt, int step, double frame, double *total, double *seconds, int *flipped, double *peak_v) {
    arc_trail_t tr;
    arc_trail_init(&tr);
    double t = 0;
    for (; t < dur; t += dt) {
        arc_trail_sample(&tr, t, speed * dt);
    }
    int started = arc_trail_release(&tr, t, step);
    *total = 0; *seconds = 0; *flipped = 0;
    *peak_v = tr.v;
    if (!started) {
        return;
    }
    double sign = speed > 0 ? 1 : -1;
    for (int i = 0; i < 100000 && tr.active; i++) {
        double k = arc_trail_advance(&tr, frame, step, tau_of(step));
        *total += k;
        *seconds += frame;
        if (k * sign < 0) {
            *flipped = 1;
        }
    }
}

int main(void) {
    double total, secs, pv;
    int flipped;

    // release speed: the last 70 ms of the drag (a steady 2000 ticks/s)
    run(2000, 0.5, 0.01, OLD[2], 0.005, &total, &secs, &flipped, &pv);
    CHECK(fabs(pv - 2000) < 60, "the release speed is the speed of the last 70 ms: %.1f", pv);
    // a drag that sped up at the end: only the last 70 ms count
    {
        arc_trail_t tr; arc_trail_init(&tr);
        for (double t = 0; t < 0.3; t += 0.01) arc_trail_sample(&tr, t, 5.0);          // 500 ticks/s slow part
        for (double t = 0.3; t < 0.4; t += 0.01) arc_trail_sample(&tr, t, 30.0);       // 3000 ticks/s at the end
        arc_trail_release(&tr, 0.4, OLD[2]);
        CHECK(tr.v > 2000, "a drag that speeds up leaves the speed of its end: %.0f", tr.v);
    }
    // a hand that stopped before it let go leaves nothing
    {
        arc_trail_t tr; arc_trail_init(&tr);
        for (double t = 0; t < 0.3; t += 0.01) arc_trail_sample(&tr, t, 20.0);
        CHECK(arc_trail_release(&tr, 0.6, OLD[2]) == 0 && !tr.active, "a pause of 300 ms before the release: no trail");
    }
    // the cap
    run(50000, 0.2, 0.005, OLD[2], 0.005, &total, &secs, &flipped, &pv);
    CHECK(fabs(pv) <= ARC_TRAIL_CAP + 1e-9, "the release speed is capped: %.0f", pv);

    // the lengths of the steps: a 3000 ticks/s flick (the reference) stops after about the documented time, longer for each step, and never overshoots
    double want[5] = {0, 0.22, 0.56, 1.2, 2.5}, prev = 0;
    for (int step = 1; step <= 4; step++) {
        run(3000, 0.3, 0.005, OLD[step], 0.005, &total, &secs, &flipped, &pv);
        CHECK(secs > want[step] * 0.8 && secs < want[step] * 1.25, "step %d: the trail of a flick lasts %.2f s (about %.2f)", step, secs, want[step]);
        CHECK(secs > prev, "step %d is longer than the one below", step);
        CHECK(!flipped, "step %d: the trail never turns back", step);
        CHECK(total > 0 && total <= pv * tau_of(OLD[step]) * 1.0001, "step %d: the trail covers %.1f ticks, at most v0 * tau = %.1f (no overshoot)", step, total, pv * tau_of(OLD[step]));
        CHECK(total > (pv - ARC_TRAIL_STOP) * tau_of(OLD[step]) * 0.99, "step %d: and nearly all of it: %.1f of %.1f", step, total, pv * tau_of(OLD[step]));
        prev = secs;
    }
    // the ends of the range, as asked: the lowest step about 0.2 s, the highest 2 to 3 s
    run(3000, 0.3, 0.005, OLD[1], 0.005, &total, &secs, &flipped, &pv);
    CHECK(secs > 0.15 && secs < 0.3, "the lowest step trails about 0.2 s: %.2f", secs);
    run(3000, 0.3, 0.005, OLD[4], 0.005, &total, &secs, &flipped, &pv);
    CHECK(secs > 2.0 && secs < 3.0, "the highest step trails 2 to 3 s: %.2f", secs);
    // a gentle turn trails shorter than a fast flick and covers less
    double t_fast, s_fast, t_slow, s_slow;
    run(3000, 0.3, 0.005, OLD[3], 0.005, &t_fast, &s_fast, &flipped, &pv);
    run(300, 0.3, 0.005, OLD[3], 0.005, &t_slow, &s_slow, &flipped, &pv);
    CHECK(s_slow < s_fast && t_slow < t_fast, "a gentle release trails shorter (%.2f s, %.0f ticks) than a flick (%.2f s, %.0f ticks)", s_slow, t_slow, s_fast, t_fast);
    // a counter-clockwise flick is the mirror
    double t_neg;
    run(-3000, 0.3, 0.005, OLD[3], 0.005, &t_neg, &secs, &flipped, &pv);
    CHECK(fabs(t_neg + t_fast) < 1e-6 && !flipped, "the other direction is the mirror: %.2f vs %.2f", t_neg, t_fast);

    // the fixed clock: the same trail whatever the frame rate (200 Hz fixed steps; 1 ms, 16.7 ms and 40 ms frames)
    double ref;
    run(3000, 0.3, 0.005, OLD[3], 0.005, &ref, &secs, &flipped, &pv);
    double frames[3] = {0.001, 1.0 / 60, 0.04};
    for (int i = 0; i < 3; i++) {
        run(3000, 0.3, 0.005, OLD[3], frames[i], &total, &secs, &flipped, &pv);
        CHECK(fabs(total - ref) < ref * 0.01, "frame %.1f ms: the same distance %.1f vs %.1f", frames[i] * 1000, total, ref);
    }

    // M62: the numbers. 1 trails shortly (0.035 s), 63 for tens of seconds, 64 has no friction and never ends by itself
    run(3000, 0.3, 0.005, 1, 0.005, &total, &secs, &flipped, &pv);
    CHECK(secs > 0.15 && secs < 0.3, "number 1: a flick trails about 0.2 s: %.2f", secs);
    run(6000, 0.3, 0.005, 63, 0.005, &total, &secs, &flipped, &pv);
    CHECK(secs > 20 && secs < 60 && !flipped, "number 63: a hard flick trails tens of seconds: %.1f", secs);
    {
        double last = 0;
        for (int n = 2; n <= 63; n++) {
            run(3000, 0.3, 0.005, n, 0.02, &total, &secs, &flipped, &pv);
            CHECK(secs >= last, "number %d trails at least as long as the one below (%.2f s after %.2f)", n, secs, last);
            last = secs;
        }
    }
    {
        // 64: no friction. the speed stays exactly the speed of the release, the trail never ends: 10 minutes of it, at a coarse and at a fine frame rate; no minimum-speed cut-off even for a slow wheel
        arc_trail_t tr; arc_trail_init(&tr);
        for (double t = 0; t < 0.3; t += 0.005) arc_trail_sample(&tr, t, 1500 * 0.005);
        CHECK(arc_trail_release(&tr, 0.3, ARC_TRAIL_FREE) == 1 && tr.active, "64: the trail starts");
        double v0 = tr.v, ticks = 0;
        for (int i = 0; i < 36000; i++) ticks += arc_trail_advance(&tr, 1.0 / 60, ARC_TRAIL_FREE, tau_of(ARC_TRAIL_FREE)); // 10 minutes
        CHECK(tr.active && tr.v == v0, "64: after 10 minutes the wheel still runs at its speed (%.2f of %.2f)", tr.v, v0);
        CHECK(fabs(ticks - v0 * 600) < v0 * 600 * 0.01, "64: and it covered speed * time (%.0f of %.0f)", ticks, v0 * 600);
        // a slow wheel: the slowest that starts at all (just over the stop speed) never fades below it at 64
        arc_trail_t sl; arc_trail_init(&sl);
        for (double t = 0; t < 0.3; t += 0.005) arc_trail_sample(&sl, t, 8 * 0.005);
        CHECK(arc_trail_release(&sl, 0.3, ARC_TRAIL_FREE) == 1, "64: a slow release (8 ticks/s) starts a trail");
        for (int i = 0; i < 6000; i++) arc_trail_advance(&sl, 0.01, ARC_TRAIL_FREE, 0);
        CHECK(sl.active && fabs(sl.v - 8) < 0.5, "64: and the slow wheel does not stop (no minimum-speed cut-off): %.2f", sl.v);
        // what ends it: a press (stop), a new touch, a new turn, the setting changed to OFF or to a number with friction (which then fades it)
        arc_trail_stop(&tr);
        CHECK(!tr.active && arc_trail_advance(&tr, 1.0, ARC_TRAIL_FREE, 0) == 0, "64: a press stops it at once");
        arc_trail_t t2; arc_trail_init(&t2);
        for (double t = 0; t < 0.3; t += 0.01) arc_trail_sample(&t2, t, 20.0);
        arc_trail_touch(&t2, 0.31, ARC_TRAIL_FREE, tau_of(ARC_TRAIL_FREE), 0);
        CHECK(t2.active, "64: a touch end starts it");
        arc_trail_advance(&t2, 5.0, ARC_TRAIL_FREE, 0);
        CHECK(arc_trail_touch(&t2, 6.0, ARC_TRAIL_FREE, tau_of(ARC_TRAIL_FREE), 1) == 0 && !t2.active, "64: a new touch stops it");
        arc_trail_init(&t2);
        for (double t = 0; t < 0.3; t += 0.01) arc_trail_sample(&t2, t, 20.0);
        arc_trail_release(&t2, 0.31, ARC_TRAIL_FREE);
        arc_trail_sample(&t2, 9.0, 1.0);
        CHECK(!t2.active, "64: a new turn stops it");
        arc_trail_init(&t2);
        for (double t = 0; t < 0.3; t += 0.01) arc_trail_sample(&t2, t, 20.0);
        arc_trail_release(&t2, 0.31, ARC_TRAIL_FREE);
        CHECK(arc_trail_advance(&t2, 1.0, 0, 0) == 0 && !t2.active, "64: the setting turned to OFF ends it");
        arc_trail_init(&t2);
        for (double t = 0; t < 0.3; t += 0.01) arc_trail_sample(&t2, t, 20.0);
        arc_trail_release(&t2, 0.31, ARC_TRAIL_FREE);
        for (int i = 0; i < 100000 && t2.active; i++) arc_trail_advance(&t2, 0.01, 1, tau_of(1));
        CHECK(!t2.active, "64: switched to number 1 while it runs, it fades out");
    }

    // OFF: no trail
    run(3000, 0.3, 0.005, OLD[0], 0.005, &total, &secs, &flipped, &pv);
    CHECK(total == 0 && secs == 0, "OFF: nothing");
    // too slow a release: none
    run(3, 0.3, 0.005, OLD[3], 0.005, &total, &secs, &flipped, &pv);
    CHECK(total == 0, "a crawl under the stop speed starts no trail");

    // the ticks that reach the script: the window's accumulator carries the fractions, whole ticks, and the sum is exact to a tick at the end
    {
        arc_trail_t tr; arc_trail_init(&tr);
        for (double t = 0; t < 0.3; t += 0.005) arc_trail_sample(&tr, t, 1500 * 0.005);
        arc_trail_release(&tr, 0.3, OLD[3]);
        double acc = 0, exact = 0; long sent = 0; int bad = 0;
        while (tr.active) {
            double k = arc_trail_advance(&tr, 1.0 / 60, OLD[3], tau_of(OLD[3]));
            exact += k;
            int w = arc_input_take(&acc, k);
            sent += w;
            if (w < 0) bad = 1;
        }
        CHECK(!bad && fabs(sent - exact) < 1.0, "whole ticks add up: sent %ld of %.2f", sent, exact);
        CHECK(sent > 250, "a flick of 1500 ticks/s at LONG covers %ld ticks", sent);
    }

    // stop-on-press: a press stops the wheel at once and nothing more comes out; another wheel is not touched
    {
        arc_trail_t a, b; arc_trail_init(&a); arc_trail_init(&b);
        for (double t = 0; t < 0.3; t += 0.005) { arc_trail_sample(&a, t, 10); arc_trail_sample(&b, t, -10); }
        arc_trail_release(&a, 0.3, OLD[4]); arc_trail_release(&b, 0.3, OLD[4]);
        double got_a = 0, got_b = 0;
        for (int i = 0; i < 40; i++) { got_a += arc_trail_advance(&a, 0.005, OLD[4], tau_of(OLD[4])); got_b += arc_trail_advance(&b, 0.005, OLD[4], tau_of(OLD[4])); }
        arc_trail_stop(&a);
        double after_a = arc_trail_advance(&a, 1.0, OLD[4], tau_of(OLD[4])), after_b = arc_trail_advance(&b, 0.5, OLD[4], tau_of(OLD[4]));
        CHECK(got_a > 0 && got_b < 0, "both trail, in their own directions");
        CHECK(after_a == 0 && !a.active, "a press stops its wheel at once: nothing more comes out");
        CHECK(after_b < 0 && b.active, "the other wheel goes on (%.1f)", after_b);
        // a new drag takes over from a trail
        arc_trail_sample(&b, 0.5, 3);
        CHECK(!b.active && arc_trail_advance(&b, 0.5, OLD[4], tau_of(OLD[4])) == 0, "a new drag takes over from the trail");
    }
    // a changed step while a trail runs: OFF ends it
    {
        arc_trail_t a; arc_trail_init(&a);
        for (double t = 0; t < 0.3; t += 0.005) arc_trail_sample(&a, t, 10);
        arc_trail_release(&a, 0.3, OLD[4]);
        CHECK(arc_trail_advance(&a, 0.1, OLD[0], tau_of(OLD[0])) == 0 && !a.active, "setting the trail to OFF ends a running trail");
    }

    // M60: the touch signal of a controller's encoder is the hand on the wheel (arc_trail_touch). the turns are sampled as they come in; the end of the touch is the release
    {
        arc_trail_t tr;
        double ticks = 0;
        arc_trail_init(&tr);
        for (double t = 0; t < 0.3; t += 0.01) arc_trail_sample(&tr, t, 20.0); // a turn of 2000 ticks/s, the touch is on
        CHECK(arc_trail_touch(&tr, 0.31, OLD[4], tau_of(OLD[4]), 0) == 1 && tr.active, "touch end: the trail starts at the speed of the last turns (%.0f)", tr.v);
        CHECK(fabs(tr.v - 2000) < 350, "and it starts at about the speed of the turn (the last sample was 10 ms before the touch ended) (%.0f)", tr.v);
        for (int i = 0; i < 40; i++) ticks += arc_trail_advance(&tr, 0.005, OLD[4], tau_of(OLD[4]));
        CHECK(ticks > 100 && tr.active, "it runs on by itself (%.0f ticks in 0.2 s)", ticks);
        CHECK(arc_trail_touch(&tr, 0.6, OLD[4], tau_of(OLD[4]), 1) == 0 && !tr.active && tr.v == 0, "a new touch stops the trail at once");
        CHECK(arc_trail_advance(&tr, 0.1, OLD[4], tau_of(OLD[4])) == 0, "and nothing more comes out");
        arc_trail_init(&tr);
        for (double t = 0; t < 0.3; t += 0.01) arc_trail_sample(&tr, t, 20.0);
        arc_trail_touch(&tr, 0.31, OLD[4], tau_of(OLD[4]), 0);
        CHECK(tr.active, "the trail runs again");
        arc_trail_sample(&tr, 0.35, 3.0);
        CHECK(!tr.active && arc_trail_advance(&tr, 0.1, OLD[4], tau_of(OLD[4])) == 0, "a new turn stops the trail at once");
        arc_trail_init(&tr);
        for (double t = 0; t < 0.3; t += 0.01) arc_trail_sample(&tr, t, 20.0);
        CHECK(arc_trail_touch(&tr, 0.31, OLD[0], tau_of(OLD[0]), 0) == 0 && !tr.active, "OFF: the end of a touch gives no trail");
        arc_trail_init(&tr);
        for (double t = 0; t < 0.3; t += 0.01) arc_trail_sample(&tr, t, 20.0);
        CHECK(arc_trail_touch(&tr, 0.7, OLD[4], tau_of(OLD[4]), 0) == 0, "a touch let go after the turn had stopped for 400 ms: no trail");
        arc_trail_init(&tr);
        CHECK(arc_trail_touch(&tr, 0.1, OLD[4], tau_of(OLD[4]), 1) == 0 && arc_trail_touch(&tr, 0.2, OLD[4], tau_of(OLD[4]), 0) == 0, "a touch without a turn: no trail");
        arc_trail_t a, b;
        arc_trail_init(&a); arc_trail_init(&b);
        for (double t = 0; t < 0.3; t += 0.01) { arc_trail_sample(&a, t, 20.0); arc_trail_sample(&b, t, -10.0); }
        arc_trail_touch(&a, 0.31, OLD[4], tau_of(OLD[4]), 0);
        arc_trail_touch(&b, 0.31, OLD[4], tau_of(OLD[4]), 1);
        CHECK(a.active && !b.active && a.v > 0, "touch of one encoder starts or stops only its own trail");
    }

    // M63: a controller's touch sensor says "finger lifted" later than the knob stops. the touch that ends 20 to 200 ms after the LAST TURN is a release at that last turn (the speed of the 70 ms up to it); the mouse is not changed
    {
        arc_trail_t tr;
        double gaps[] = {0.0, 0.02, 0.05, 0.08, 0.12, 0.18, 0.19};
        for (int g = 0; g < 7; g++) {
            for (int step = 1; step <= ARC_TRAIL_FREE; step += 63) {   // number 1 and number 64
                arc_trail_init(&tr);
                arc_trail_touch(&tr, 0.0, step, tau_of(step), 1);
                double t = 0.1;
                for (; t < 0.4; t += 0.007) arc_trail_sample(&tr, t, 14.0);  // 2000 ticks/s
                double last = t - 0.007;
                int r = arc_trail_touch(&tr, last + gaps[g], step, tau_of(step), 0);
                CHECK(r == 1 && tr.active && fabs(tr.dbg_v - 2000) < 300 && fabs(tr.v - tr.dbg_v * (step == ARC_TRAIL_FREE ? 1.0 : exp(-gaps[g] / tau_of(step)))) < 1.0, "number %d, the touch ends %.0f ms after the last turn: the trail starts at the speed of the last turns, decayed by the gap (%.0f from %.0f, started %d)", step, gaps[g] * 1000, tr.v, tr.dbg_v, r);
                CHECK(tr.dbg_why == ARC_TRAIL_WHY_STARTED && tr.dbg_turns > 30 && fabs(tr.dbg_gap - gaps[g]) < 1e-6, "and the log says so (why %d, turns %d, gap %.3f)", tr.dbg_why, tr.dbg_turns, tr.dbg_gap);
            }
        }
        arc_trail_init(&tr);
        for (double t = 0.1; t < 0.4; t += 0.007) arc_trail_sample(&tr, t, 14.0);
        CHECK(arc_trail_touch(&tr, 0.4 + 0.3, ARC_TRAIL_FREE, tau_of(ARC_TRAIL_FREE), 0) == 0 && tr.dbg_why == ARC_TRAIL_WHY_LATE, "300 ms after the last turn the hand had stopped: no trail, and the log says too long ago (%d)", tr.dbg_why);
        arc_trail_init(&tr);
        for (double t = 0.1; t < 0.4; t += 0.007) arc_trail_sample(&tr, t, 14.0);
        CHECK(arc_trail_release(&tr, 0.4 + 0.1, ARC_TRAIL_FREE) == 0, "the mouse is as before: a release 100 ms after the last motion has nothing in its 70 ms window: no trail");
        arc_trail_init(&tr);
        CHECK(arc_trail_touch(&tr, 0.5, ARC_TRAIL_FREE, tau_of(ARC_TRAIL_FREE), 0) == 0 && tr.dbg_why == ARC_TRAIL_WHY_NOTURNS, "no turn at all: the log says so (%d)", tr.dbg_why);
        arc_trail_init(&tr);
        for (double t = 0.1; t < 0.4; t += 0.007) arc_trail_sample(&tr, t, 14.0);
        CHECK(arc_trail_touch(&tr, 0.4, 0, tau_of(0), 0) == 0 && tr.dbg_why == ARC_TRAIL_WHY_OFF, "OFF: the log says so (%d)", tr.dbg_why);
        arc_trail_init(&tr);
        for (double t = 0.1; t < 0.4; t += 0.05) arc_trail_sample(&tr, t, 0.05);   // 1 tick/s
        CHECK(arc_trail_touch(&tr, 0.45, ARC_TRAIL_FREE, tau_of(ARC_TRAIL_FREE), 0) == 0 && tr.dbg_why == ARC_TRAIL_WHY_SLOW, "a hand that is too slow: the log says too slow (%d)", tr.dbg_why);
    }

    // M64: the touch release takes the strongest recent speed (A) and the catch-up of the gap is delivered smoothly, the trail going on from the decayed speed (B)
    {
        const int step = 31;
        const double tau = tau_of(step), v = 2000.0;
        double gaps2[] = {0.08, 0.10, 0.128, 0.16, 0.19};
        for (int g = 0; g < 5; g++) {
            arc_trail_t tr;
            arc_trail_init(&tr);
            arc_trail_touch(&tr, 0.0, step, tau, 1);
            double t = 0.1;
            for (; t < 0.4; t += 0.007) arc_trail_sample(&tr, t, v * 0.007);
            double last = t - 0.007, now = last + gaps2[g];
            int r = arc_trail_touch(&tr, now, step, tau, 0);
            double want_catch = v * tau * (1.0 - exp(-gaps2[g] / tau));
            CHECK(r == 1 && fabs(tr.dbg_catch - want_catch) < 0.03 * want_catch, "gap %.0f ms: the catch-up is the distance the ring would have gone (%.1f, wanted %.1f)", gaps2[g] * 1000, tr.dbg_catch, want_catch);
            // run it on the fixed clock: the whole run is v * tau long from the last turn (less what the stop speed cuts off)
            double total = 0, first40 = 0, maxstep = 0, t_run = 0;
            double smooth_cap = fabs(tr.catch_total) * M_PI / (2.0 * ARC_TRAIL_CATCHUP_TIME) * ARC_TRAIL_DT + fabs(tr.v) * ARC_TRAIL_DT * 1.01;
            for (int i = 0; i < 100000 && tr.active; i++) {
                double k = arc_trail_advance(&tr, ARC_TRAIL_DT, step, tau);
                total += k;
                t_run += ARC_TRAIL_DT;
                if (t_run <= ARC_TRAIL_CATCHUP_TIME + 1e-9) first40 += k;
                if (fabs(k) > maxstep) maxstep = fabs(k);
            }
            double expect = v * tau - ARC_TRAIL_STOP * tau;
            CHECK(fabs(total - expect) < 0.03 * expect, "gap %.0f ms: catch-up and trail together go as far as a trail begun at the last turn (%.1f, wanted %.1f)", gaps2[g] * 1000, total, expect);
            CHECK(maxstep <= smooth_cap * 1.02, "gap %.0f ms: the catch-up has no jump (biggest 5 ms step %.2f, the smooth bound %.2f)", gaps2[g] * 1000, maxstep, smooth_cap);
            CHECK(first40 >= want_catch, "gap %.0f ms: the catch-up is in within about 40 ms (%.1f ticks in the first 40 ms, catch-up %.1f)", gaps2[g] * 1000, first40, want_catch);
        }
        // number 64: no decay: the catch-up is v * gap, and the trail goes on at v
        {
            arc_trail_t tr; arc_trail_init(&tr);
            for (double t = 0.1; t < 0.4; t += 0.007) arc_trail_sample(&tr, t, v * 0.007);
            double now = 0.4 - 0.007 + 0.12;
            CHECK(arc_trail_touch(&tr, now, ARC_TRAIL_FREE, 0, 0) == 1 && fabs(tr.dbg_catch - v * 0.12) < 0.03 * v * 0.12 && fabs(tr.v - tr.dbg_v) < 1e-9, "64: the catch-up is speed * gap (%.1f) and the trail starts at the full speed (%.0f)", tr.dbg_catch, tr.v);
            double after = 0;
            for (int i = 0; i < 4000; i++) after += arc_trail_advance(&tr, ARC_TRAIL_DT, ARC_TRAIL_FREE, 0);
            CHECK(tr.active && after > v * 19.0, "64: it goes on and on (%.0f ticks in 20 s)", after);
        }
        // a weak last turn: a flick whose last tick is tiny (the owner's 14 ticks/s) still trails, from the strong part just before it
        {
            arc_trail_t tr; arc_trail_init(&tr);
            double t = 0.1;
            for (; t < 0.34; t += 0.007) arc_trail_sample(&tr, t, v * 0.007);
            arc_trail_sample(&tr, t + 0.045, 0.2);   // the one small final tick, 45 ms after the flick
            double last = t + 0.045;
            int r = arc_trail_touch(&tr, last + 0.1, step, tau, 0);
            CHECK(r == 1 && tr.dbg_raw > 1500 && tr.dbg_end > 0.03, "a weak last tick still trails from the strong turns before it (raw %.0f, window ended %.0f ms before the last turn)", tr.dbg_raw, tr.dbg_end * 1000);
        }
        // a very hard flick is capped; a hard flick and an easy one start alike enough
        {
            arc_trail_t tr; arc_trail_init(&tr);
            for (double t = 0.1; t < 0.3; t += 0.004) arc_trail_sample(&tr, t, 9000.0 * 0.004);
            arc_trail_touch(&tr, 0.3 + 0.1, step, tau, 0);
            CHECK(fabs(tr.dbg_raw) > 8000 && fabs(tr.dbg_v - ARC_TRAIL_TOUCH_CAP) < 1e-6, "a very hard flick (raw %.0f) starts at the cap %.0f, used %.0f", tr.dbg_raw, ARC_TRAIL_TOUCH_CAP, tr.dbg_v);
        }
        // the direction is the last motion's: a turn back at the end is not trailed the old way round
        {
            arc_trail_t tr; arc_trail_init(&tr);
            double t = 0.1;
            for (; t < 0.3; t += 0.007) arc_trail_sample(&tr, t, 2000.0 * 0.007);
            for (; t < 0.4; t += 0.007) arc_trail_sample(&tr, t, -1000.0 * 0.007);
            arc_trail_touch(&tr, t - 0.007 + 0.05, step, tau, 0);
            CHECK(tr.dbg_v < 0, "the trail goes the way the hand went last (%.0f)", tr.dbg_v);
        }
        // stops: a new turn, a new touch and a press end it, the catch-up with it
        {
            arc_trail_t tr; arc_trail_init(&tr);
            for (double t = 0.1; t < 0.4; t += 0.007) arc_trail_sample(&tr, t, v * 0.007);
            arc_trail_touch(&tr, 0.4 + 0.1, step, tau, 0);
            double k = arc_trail_advance(&tr, 0.01, step, tau);
            CHECK(k > 0 && tr.active, "it runs (%.1f)", k);
            arc_trail_sample(&tr, 0.52, 3.0);
            CHECK(!tr.active && tr.catch_total == 0 && arc_trail_advance(&tr, 0.1, step, tau) == 0, "a new turn stops the trail and its catch-up at once");
            arc_trail_init(&tr);
            for (double t = 0.1; t < 0.4; t += 0.007) arc_trail_sample(&tr, t, v * 0.007);
            arc_trail_touch(&tr, 0.4 + 0.1, step, tau, 0);
            arc_trail_touch(&tr, 0.51, step, tau, 1);
            CHECK(!tr.active && tr.catch_total == 0 && arc_trail_advance(&tr, 0.1, step, tau) == 0, "a new touch stops it at once");
            arc_trail_init(&tr);
            for (double t = 0.1; t < 0.4; t += 0.007) arc_trail_sample(&tr, t, v * 0.007);
            arc_trail_touch(&tr, 0.4 + 0.1, step, tau, 0);
            arc_trail_stop(&tr);
            CHECK(!tr.active && arc_trail_advance(&tr, 0.1, step, tau) == 0, "a press stops it at once");
        }
        // a finger that is held and still starts nothing: a touch on, no turn, a touch off
        {
            arc_trail_t tr; arc_trail_init(&tr);
            arc_trail_touch(&tr, 0.0, step, tau, 1);
            CHECK(arc_trail_touch(&tr, 1.0, step, tau, 0) == 0 && !tr.active, "held and still: no trail");
        }
        // the mouse path is as before: its release looks only at the last 32 samples
        {
            arc_trail_t tr; arc_trail_init(&tr);
            for (int i = 0; i < 100; i++) arc_trail_sample(&tr, 0.001 * i, 1.0);
            arc_trail_release(&tr, 0.1, step);
            CHECK(fabs(tr.dbg_v - 32.0 / ARC_TRAIL_WINDOW) < 1.0, "mouse: the release sees the last 32 samples only, as in M58 (%.0f)", tr.dbg_v);
        }
    }

    printf(fails == 0 ? "arc_trail_test: all passed\n" : "arc_trail_test: %d failed\n", fails);
    return fails != 0;
}
