#pragma once
/*
 * hello_pace: the pace of the start-up animation (matron/src/hello.cc) on the Linux desktop (M52, docs/port/phase-m52.md). pure: no clock, no sleep, no drawing; linux/tests/hello_pace_test.c.
 *
 * the animation is a number of ticks (a light lives 64 to 128 of them). it used to run one tick per 5 ms sleep plus the time the main thread needed to show the frame, so its speed was whatever
 * showing a frame cost: slow motion on a machine where that is slow. now a tick is due every HELLO_PERIOD_NS of real time (60 a second); the frame is shown once for the ticks that are due (the
 * ones before the last only move the lights), at most HELLO_MAX_CATCHUP at a time; a longer stall is not made up for (the lights do not jump). the animation then takes the same time on every machine, and a
 * machine that cannot show 60 frames a second shows fewer of them instead of playing slower.
 */
#ifdef __cplusplus
extern "C" {
#endif

#define HELLO_TICKS_PER_S 60
#define HELLO_PERIOD_NS (1000000000LL / HELLO_TICKS_PER_S)
#define HELLO_MAX_CATCHUP 3

typedef struct {
    long long next_ns; /* when the next tick is due */
    int started;
} hello_pace;

static inline void hello_pace_init(hello_pace *p) {
    p->next_ns = 0;
    p->started = 0;
}

/* how many ticks are due at now_ns (0 to HELLO_MAX_CATCHUP), and the pace moves on. the first call has one due. when more than HELLO_MAX_CATCHUP are due the rest is dropped: the next tick is a period from now */
static inline int hello_pace_due(hello_pace *p, long long now_ns) {
    if (!p->started) {
        p->started = 1;
        p->next_ns = now_ns;
    }
    if (now_ns < p->next_ns) {
        return 0;
    }
    long long n = (now_ns - p->next_ns) / HELLO_PERIOD_NS + 1;
    if (n > HELLO_MAX_CATCHUP) {
        p->next_ns = now_ns + HELLO_PERIOD_NS;
        return HELLO_MAX_CATCHUP;
    }
    p->next_ns += n * HELLO_PERIOD_NS;
    return (int)n;
}

/* nanoseconds until a tick is due (0 when one is) */
static inline long long hello_pace_wait_ns(const hello_pace *p, long long now_ns) {
    if (!p->started || now_ns >= p->next_ns) {
        return 0;
    }
    return p->next_ns - now_ns;
}

#ifdef __cplusplus
}
#endif
