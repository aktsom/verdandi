/* linux/tests/hello_pace_test.c (M52): the pace of the start-up animation on the Linux desktop (matron/src/platform/linux/hello_pace.h). a simulated clock, no sleeping: a loop that waits until a tick is due,
 * runs the ticks that are due and "shows" the frame (a cost in milliseconds), as hello.cc does. what must hold: the animation advances by real time (60 ticks a second) whatever showing a frame costs;
 * at most HELLO_MAX_CATCHUP ticks at once; a stall is not made up for; nothing is due before its time.
 * compiled with -DOLD_LOOP it runs the loop of before M52 instead (one tick per 5 ms sleep plus the cost of showing the frame): its speed follows the cost, and the speed checks fail (docs/port/phase-m52-without.txt). */
#include <stdio.h>
#include <stdlib.h>
#include "../../matron/src/platform/linux/hello_pace.h"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { printf("FAIL " __VA_ARGS__); printf("\n"); fails++; } } while (0)

/* runs the loop for `seconds` of simulated time; present_ms is what showing a frame costs. returns the ticks run; frames shown and the largest batch in the out arguments */
static long run(double seconds, double present_ms, int *frames, int *max_batch) {
    long long now = 1000000000LL, end = now + (long long)(seconds * 1e9), cost = (long long)(present_ms * 1e6);
    long ticks = 0;
    int fr = 0, mb = 0;
#ifdef OLD_LOOP
    while (now < end) {
        ticks++;
        fr++;
        mb = 1;
        now += cost;        /* the frame is shown, the thread waits for it */
        now += 5000000LL;   /* usleep(tick_us) */
    }
#else
    hello_pace p;
    hello_pace_init(&p);
    while (now < end) {
        int due = hello_pace_due(&p, now);
        if (due == 0) {
            now += hello_pace_wait_ns(&p, now);
            continue;
        }
        if (due > mb) mb = due;
        ticks += due;
        fr++;
        now += cost;
    }
#endif
    *frames = fr;
    *max_batch = mb;
    return ticks;
}

int main(void) {
    int fr, mb;
    /* a machine that shows a frame in 1 ms, in 8 ms, in 14 ms (inside one 16.7 ms period), in 25 ms and in 40 ms (it cannot show 60 a second) */
    const double costs[] = {1, 8, 14, 25, 40};
    for (int i = 0; i < 5; i++) {
        long t = run(10.0, costs[i], &fr, &mb);
        double per_s = t / 10.0;
        printf("  present %5.1f ms: %6.1f ticks/s, %5.1f frames/s, largest batch %d\n", costs[i], per_s, fr / 10.0, mb);
        CHECK(per_s > 57.0 && per_s < 63.0, "present %.0f ms: %.1f ticks/s, expected about 60 (the animation must not follow what showing a frame costs)", costs[i], per_s);
        CHECK(mb <= HELLO_MAX_CATCHUP, "present %.0f ms: a batch of %d ticks (the most is %d)", costs[i], mb, HELLO_MAX_CATCHUP);
    }
    {
        /* a stall (the machine was busy for 2 s): the lights do not jump, one batch of the most, then the pace goes on */
        hello_pace p;
        hello_pace_init(&p);
        long long now = 5000000000LL;
        CHECK(hello_pace_due(&p, now) == 1, "the first call must have one tick due");
        CHECK(hello_pace_due(&p, now) == 0, "no second tick at the same time");
        now += 2000000000LL;
        int d = hello_pace_due(&p, now);
        CHECK(d == HELLO_MAX_CATCHUP, "after a 2 s stall %d ticks were due, expected the most (%d)", d, HELLO_MAX_CATCHUP);
        CHECK(hello_pace_due(&p, now) == 0, "after a stall the missed ticks must be dropped, not paid back");
        CHECK(hello_pace_wait_ns(&p, now) == HELLO_PERIOD_NS, "after a stall the next tick is a period away");
        now += HELLO_PERIOD_NS;
        CHECK(hello_pace_due(&p, now) == 1, "one period after the stall one tick is due");
    }
    {
        /* nothing is due before its time */
        hello_pace p;
        hello_pace_init(&p);
        long long now = 1000;
        hello_pace_due(&p, now);
        CHECK(hello_pace_due(&p, now + HELLO_PERIOD_NS - 1) == 0, "a tick was due one nanosecond early");
        CHECK(hello_pace_wait_ns(&p, now + 10) == HELLO_PERIOD_NS - 10, "wait time is wrong");
        CHECK(hello_pace_due(&p, now + HELLO_PERIOD_NS) == 1, "a tick was not due on time");
    }
    printf(fails ? "hello_pace_test: %d failed\n" : "hello_pace_test: all passed\n", fails);
    return fails != 0;
}
