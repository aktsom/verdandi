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
        arc_trail_release(&t2, 0.31, ARC_TRAIL_FREE);
        CHECK(t2.active, "64: a release starts it");
        arc_trail_advance(&t2, 5.0, ARC_TRAIL_FREE, 0);
        arc_trail_stop(&t2);
        CHECK(!t2.active, "64: a new touch (arc_trail_stop) stops it");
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

    // ---- M65: the touch path: a flywheel (arc_trail_fly_turn / arc_trail_fly_coast) and the follower of the drawn ring (arc_follow_step). the touch OFF does not exist any more: nothing here takes it ----
    // a Push 2 turn burst: a turn every 7 ms of `per` ticks
    #define BURST(tr, t0, n, per, dt) do { for (int i_ = 0; i_ < (n); i_++) arc_trail_fly_turn(&(tr), (t0) + i_ * (dt), (per)); } while (0)
    for (int si = 0; si < 5; si++) {
        int step = OLD[si];
        double tau = tau_of(step);
        arc_trail_t tr;
        // a flick of 2000 ticks/s (14 ticks every 7 ms) for 0.2 s: it coasts as soon as the turns stop, from about the speed it had
        arc_trail_init(&tr);
        BURST(tr, 0.0, 29, 14.0, 0.007);
        double last = 28 * 0.007;
        CHECK(arc_trail_fly_coast(&tr, last + 0.01, step, tau) == 0 && !tr.active, "step %d: 10 ms after the last turn the wheel is not let go yet", step);
        int r = arc_trail_fly_coast(&tr, last + ARC_TRAIL_COAST_GAP + 1e-6, step, tau);
        if (step == 0) {
            CHECK(r == 0 && !tr.active && tr.dbg_why == ARC_TRAIL_WHY_OFF, "OFF: no coast (why %d)", tr.dbg_why);
            continue;
        }
        CHECK(r == 1 && tr.active && tr.touch == 1 && fabs(tr.v - 2000) < 300, "step %d: after the turns stop for %.0f ms the coast starts at once at about the flywheel speed (%.0f)", step, ARC_TRAIL_COAST_GAP * 1000, tr.v);
        CHECK(fabs(tr.clock - ARC_TRAIL_COAST_GAP) < 1e-3, "the coast's clock holds the gap: it began at the last turn (%.4f)", tr.clock);
        // the touch off is not a thing: nothing in the API takes it. a coast runs by itself, fades, stops, never turns back
        double ticks = 0;
        int flipped = 0;
        for (int i = 0; i < 4000 && tr.active; i++) {
            double k = arc_trail_advance(&tr, 0.005, step, tau);
            ticks += k;
            if (k < 0) flipped = 1;
        }
        CHECK(!flipped && ticks > 0.9 * 2000 * tau * (1 - 0.15) && ticks < 2300 * tau + 80, "step %d: the coast goes about speed * tau and no further (%.0f ticks, tau %.2f)", step, ticks, tau);
        // a slow turn: 300 ticks/s is the minimum; 100 ticks/s gives none, and the log says so
        arc_trail_init(&tr);
        BURST(tr, 0.0, 29, 0.7, 0.007);
        CHECK(arc_trail_fly_coast(&tr, 0.3, step, tau) == 0 && !tr.active && tr.dbg_why == ARC_TRAIL_WHY_SLOW, "step %d: a slow turn (100 ticks/s) has no coast, so no extra ticks (%.0f)", step, tr.dbg_v);
        // a single tick, a lone turn: no coast
        arc_trail_init(&tr);
        arc_trail_fly_turn(&tr, 0.0, 1.0);
        CHECK(arc_trail_fly_coast(&tr, 0.1, step, tau) == 0 && !tr.active, "a lone tick has no coast");
        // a flick that gets slow before it stops (the hand aims): the speed at the last turn is what counts
        arc_trail_init(&tr);
        BURST(tr, 0.0, 20, 14.0, 0.007);
        for (int i = 0; i < 20; i++) arc_trail_fly_turn(&tr, 0.14 + i * 0.01, 0.4);
        CHECK(arc_trail_fly_coast(&tr, 0.34 + 0.03, step, tau) == 0, "a hand that slowed down to about 40 ticks/s before it stopped leaves no coast (%.0f)", tr.dbg_v);
    }
    // the coast begins from the speed of the turns also with the touch note off arriving whenever: there is no such note: 20 ms and 170 ms later are the same call. the speed at the last turn does not change with when the clock asks
    {
        arc_trail_t a, b;
        arc_trail_init(&a); arc_trail_init(&b);
        BURST(a, 0.0, 29, 14.0, 0.007);
        BURST(b, 0.0, 29, 14.0, 0.007);
        arc_trail_fly_coast(&a, 0.196 + 0.021, OLD[4], tau_of(OLD[4]));
        arc_trail_fly_coast(&b, 0.196 + 0.17, OLD[4], tau_of(OLD[4]));
        CHECK(fabs(a.v - b.v) < 1e-9, "the speed at the last turn does not depend on when the clock found out (%.0f, %.0f)", a.v, b.v);
    }
    // 64: no friction. the coast goes on until a turn or a touch ON (arc_trail_stop) ends it
    {
        arc_trail_t tr; arc_trail_init(&tr);
        BURST(tr, 0.0, 29, 14.0, 0.007);
        CHECK(arc_trail_fly_coast(&tr, 0.3, ARC_TRAIL_FREE, 0) == 1, "64: the coast starts");
        double v0 = tr.v;
        for (int i = 0; i < 12000; i++) arc_trail_advance(&tr, 0.005, ARC_TRAIL_FREE, 0);
        CHECK(tr.active && tr.v == v0, "64: a minute later it runs at its speed (%.1f of %.1f)", tr.v, v0);
        arc_trail_stop(&tr);
        CHECK(!tr.active && arc_trail_advance(&tr, 1.0, ARC_TRAIL_FREE, 0) == 0, "64: a touch on (arc_trail_stop) stops it at once");
    }
    // a turn while the coast runs ends it for the scripts. the same way: a push, the flywheel goes on from the coast's speed. the other way: a grab, it starts from rest (the wheel can be stopped and set to a point), and
    // 15 turns the other way then run it up the other way with steps of one turn's worth: the drawn ring does the smooth part (arc_follow_step, below)
    {
        int step = OLD[4];
        double tau = tau_of(step);
        arc_trail_t tr; arc_trail_init(&tr);
        BURST(tr, 0.0, 29, 14.0, 0.007);
        arc_trail_fly_coast(&tr, 0.3, step, tau);
        for (int i = 0; i < 20; i++) arc_trail_advance(&tr, 0.005, step, tau);
        double vc = tr.v;
        CHECK(arc_trail_fly_turn(&tr, 0.4, 1.0) == 1 && !tr.active && tr.v == 0, "a turn during a coast ends it at once (it reports that it did)");
        double sp = tr.fly_acc / ARC_TRAIL_FLY_TIME;
        CHECK(sp > 0 && fabs(sp - vc) < vc * 0.1, "the same way: a push, the speed goes on from the coast's speed (%.0f of %.0f)", sp, vc);
        // the other way: from rest
        arc_trail_init(&tr);
        BURST(tr, 0.0, 29, 14.0, 0.007);
        arc_trail_fly_coast(&tr, 0.3, step, tau);
        for (int i = 0; i < 20; i++) arc_trail_advance(&tr, 0.005, step, tau);
        CHECK(arc_trail_fly_turn(&tr, 0.4, -1.0) == 1 && !tr.active && tr.v == 0 && fabs(tr.fly_acc + 1.0) < 1e-9, "the other way: the coast is over for the scripts and the flywheel starts from rest (%.2f)", tr.fly_acc);
        // a slow turn against a fast wheel stops it and no coast follows (under the minimum speed): the wheel can be set to a point
        CHECK(arc_trail_fly_coast(&tr, 0.4 + 0.03, step, tau) == 0 && !tr.active && tr.dbg_why == ARC_TRAIL_WHY_SLOW, "a slow turn against a fast wheel stops it and leaves no coast (%.0f ticks/s)", tr.dbg_v);
        // a BIG single turn the other way (15 ticks = 375 ticks/s by the arithmetic) is a click, not a flick: it stops the wheel and starts nothing, at every number
        for (int k = 0; k < 2; k++) {
            int st = k ? ARC_TRAIL_FREE : step;
            arc_trail_init(&tr);
            BURST(tr, 0.0, 29, 14.0, 0.007);
            arc_trail_fly_coast(&tr, 0.3, st, tau_of(st));
            arc_trail_fly_turn(&tr, 0.4, -15.0);
            CHECK(arc_trail_fly_coast(&tr, 0.43, st, tau_of(st)) == 0 && !tr.active && tr.dbg_why == ARC_TRAIL_WHY_FEW, "step %d: one big click the other way stops the wheel and starts nothing (why %d, %.0f ticks/s)", st, tr.dbg_why, tr.dbg_v);
        }
        // a push (the same way) is still a flick: it goes on
        arc_trail_init(&tr);
        BURST(tr, 0.0, 29, 14.0, 0.007);
        arc_trail_fly_coast(&tr, 0.3, step, tau);
        arc_trail_fly_turn(&tr, 0.4, 15.0);
        CHECK(arc_trail_fly_coast(&tr, 0.43, step, tau) == 1, "a single turn the same way pushes the wheel on and it coasts again");
        // 15 turns of -14 after the grab: the speed grows one turn's worth at a time and ends the new way
        arc_trail_init(&tr);
        BURST(tr, 0.0, 29, 14.0, 0.007);
        arc_trail_fly_coast(&tr, 0.3, step, tau);
        arc_trail_fly_turn(&tr, 0.4, -14.0);
        double prev = tr.fly_acc / ARC_TRAIL_FLY_TIME, maxjump = 0, now = 0.4;
        for (int i = 0; i < 40; i++) {
            now += 0.007;
            arc_trail_fly_turn(&tr, now, -14.0);
            double v = tr.fly_acc / ARC_TRAIL_FLY_TIME;
            if (fabs(v - prev) > maxjump) maxjump = fabs(v - prev);
            prev = v;
        }
        CHECK(prev < -1000 && maxjump <= 14.0 / ARC_TRAIL_FLY_TIME + 5, "after the grab the new speed builds one turn's worth at a time (biggest step %.0f) and ends the new way (%.0f)", maxjump, prev);
        // a touch ON (the hand): the flywheel starts from rest
        arc_trail_stop(&tr);
        CHECK(!tr.active && !tr.fly_on && tr.fly_acc == 0, "a touch on starts the flywheel from rest");
        arc_trail_fly_turn(&tr, 1.0, -3.0);
        CHECK(tr.fly_acc < 0, "the first turn after the touch counts: %.1f", tr.fly_acc);
    }
    // the ticks the scripts get: the coast's ticks go through the window's accumulator, so the whole ticks add up to what the coast ran (fractions carried), also with a turn that ends a coast
    {
        int step = OLD[2];
        double tau = tau_of(step), acc = 0, run_total = 0;
        long sent = 0;
        arc_trail_t tr; arc_trail_init(&tr);
        for (int i = 0; i < 29; i++) { double k = 14.3; run_total += k; sent += arc_input_take(&acc, k); arc_trail_fly_turn(&tr, i * 0.007, k); }
        arc_trail_fly_coast(&tr, 0.3, step, tau);
        for (int i = 0; i < 2000 && tr.active; i++) { double k = arc_trail_advance(&tr, 0.005, step, tau); run_total += k; sent += arc_input_take(&acc, k); }
        CHECK(fabs(sent + acc - run_total) < 1e-6 && fabs(acc) < 1.0, "the whole ticks sent (%ld) and the fraction carried (%.3f) are all that ran (%.3f)", sent, acc, run_total);
    }

    // the drawn ring: a critically damped follower of the script position
    {
        // a script position that moves at a steady 3000 ticks/s (tick-wise, one whole tick at a time): the follower is ARC_TRAIL_FOLLOW_TIME behind it (the delay) and moves steadily
        arc_follow_t f = {0, 0};
        double pos = 0, t = 0;
        double dt = 1.0 / 144.0;
        for (; t < 1.0; t += dt) {
            pos = floor(3000.0 * t) / ARC_TICKS_PER_TURN;
            arc_follow_step(&f, pos, dt, ARC_TRAIL_FOLLOW_TIME);
        }
        double lag_ticks = (3000.0 * t - f.x * ARC_TICKS_PER_TURN);
        CHECK(fabs(lag_ticks / 3000.0 - ARC_TRAIL_FOLLOW_TIME) < 0.006, "the drawn ring is about ARC_TRAIL_FOLLOW_TIME behind a steady turn (%.1f ms)", lag_ticks / 3000.0 * 1000);
        CHECK(fabs(f.w * ARC_TICKS_PER_TURN - 3000) < 150, "and moves at the same speed (%.0f ticks/s)", f.w * ARC_TICKS_PER_TURN);
        // the script position stops (a grab): the drawn ring brakes, never goes past it, and lands on it; it is there within a few follow times
        double target = pos, over = 0;
        double t_done = -1;
        for (int i = 0; i < 400; i++) {
            arc_follow_step(&f, target, dt, ARC_TRAIL_FOLLOW_TIME);
            if (f.x > target) over = fmax(over, (f.x - target) * ARC_TICKS_PER_TURN);
            if (arc_follow_settled(&f, target, ARC_TICKS_PER_TURN) && t_done < 0) t_done = (i + 1) * dt;
        }
        CHECK(over < 1e-6, "braking: the drawn ring never goes past the script position (%.6f ticks)", over);
        CHECK(t_done > 0 && t_done < 0.5, "and it is there within half a second (%.0f ms)", t_done * 1000);
        // reversing: the script position turns back: the follower passes through zero speed without a jump in speed (the speed changes by a bounded amount per frame)
        arc_follow_t g = {0, 0};
        double p = 0, tt = 0, prevw = 0, maxdw = 0;
        for (int i = 0; i < 600; i++) {
            tt = i * dt;
            p = (tt < 0.5 ? 3000.0 * tt : 3000.0 * 0.5 - 3000.0 * (tt - 0.5)) / ARC_TICKS_PER_TURN;
            arc_follow_step(&g, p, dt, ARC_TRAIL_FOLLOW_TIME);
            double w = g.w * ARC_TICKS_PER_TURN;
            if (i > 3 && fabs(w - prevw) > maxdw) maxdw = fabs(w - prevw);
            prevw = w;
        }
        CHECK(maxdw < 3000.0 * dt * 2.0 / ARC_TRAIL_FOLLOW_TIME * 0.7 * 1.0 + 1, "reversing: the follower's speed has no jump (biggest change per frame %.0f ticks/s)", maxdw);
        // the same at any frame rate: 60, 200 and 1000 frames a second end at the same place
        double xs[3];
        double rates[3] = {60, 200, 1000};
        for (int k = 0; k < 3; k++) {
            arc_follow_t h = {0, 0.5};
            for (int i = 0; i < (int)lround(rates[k] * 0.1); i++) arc_follow_step(&h, 0.2, 1.0 / rates[k], ARC_TRAIL_FOLLOW_TIME);
            xs[k] = h.x;
        }
        CHECK(fabs(xs[0] - xs[1]) < 1e-9 && fabs(xs[1] - xs[2]) < 1e-9, "the follower gives the same place at any frame rate (%.9f %.9f %.9f)", xs[0], xs[1], xs[2]);
    }

    // the mouse path is as before: its release looks only at the last 32 samples
    {
        arc_trail_t tr; arc_trail_init(&tr);
        for (int i = 0; i < 100; i++) arc_trail_sample(&tr, 0.001 * i, 1.0);
        arc_trail_release(&tr, 0.1, OLD[4]);
        CHECK(fabs(tr.dbg_v - 32.0 / ARC_TRAIL_WINDOW) < 1.0 && tr.touch == 0, "mouse: the release sees the last 32 samples only, as in M58 (%.0f)", tr.dbg_v);
    }

    printf(fails == 0 ? "arc_trail_test: all passed\n" : "arc_trail_test: %d failed\n", fails);
    return fails != 0;
}
