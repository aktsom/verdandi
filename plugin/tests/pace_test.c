/*
 * pace_test.c (P2i): the timing of the host's controller messages. Norns' time-based encoder acceleration reads the clock when a message reaches Lua; the host hands the MIDI of a block over together, and
 * calls the plug-in in bursts. The pump gives every controller (0xB0) a delay so that it is handed to norns at its place in the host's block timeline (frames of all blocks so far + its sample offset).
 * This test includes the pump's source to reach its (static) pacing functions and feeds them synthetic host times: no threads, no clock, deterministic.
 * build: gcc -std=gnu11 -O1 -Wall -Iplugin/tests -Iplugin/ipc -Imatron/src/platform/windows/audio plugin/tests/pace_test.c matron/src/platform/windows/audio/vcomp_clockgen.c matron/src/platform/windows/companion/comp_devices.c -lpthread -lm -lrt
 */
#define _GNU_SOURCE 1
#include <math.h>
#include "../../matron/src/platform/windows/audio/audio_backend_pump.c"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)

#define RATE 48000u
#define BLK 128u
#define BLK_US (BLK * 1e6 / RATE) /* 2666.67 */

/* one controller event per block at `off`; blocks called at arr[i] (microseconds); returns the handover times (arrival + delay) in due[], delays in dl[] */
static void run(const double *arr, int n, unsigned off, double fixed, double *due, double *dl, vcomp_pace *P) {
    memset(P, 0, sizeof *P);
    for (int i = 0; i < n; i++) {
        pace_block(P, (uint64_t)arr[i], BLK, RATE);
        double d = pace_event(P, off, RATE, fixed, arr[i]);
        dl[i] = d;
        due[i] = arr[i] + d;
        P->cum += BLK;
    }
}

int main(void) {
    enum { N = 40 };
    double arr[N], due[N], dl[N];
    vcomp_pace P;
    double t0 = 1e9;

    /* 1. a host that calls in real time: the handover times are 2667 us apart, like the timeline; the delay is the fixed one */
    for (int i = 0; i < N; i++) arr[i] = t0 + i * BLK_US;
    run(arr, N, 10, 3000, due, dl, &P);
    for (int i = 1; i < N; i++) CHECK(fabs((due[i] - due[i - 1]) - BLK_US) < 12.0, "steady host: gap %d is %.1f us (want %.1f)", i, due[i] - due[i - 1], BLK_US);
    CHECK(fabs(dl[N - 1] - (3000 + 10 * 1e6 / RATE)) < 12.0, "steady host: the delay is the fixed 3000 us plus the 10 frames of the offset (%.1f)", dl[N - 1]);

    /* 2. a host that calls in bursts (four blocks nearly at once, then a pause): without pacing the gaps are tiny and huge, with it they are even */
    int under5_before = 0, under5_after = 0;
    for (int i = 0; i < N; i++) arr[i] = t0 + (i / 4) * 4 * BLK_US + (i % 4) * 150.0;
    run(arr, N, 10, 3000, due, dl, &P);
    for (int i = 1; i < N; i++) {
        if (arr[i] - arr[i - 1] < 5000) under5_before++;
        if (due[i] - due[i - 1] < 5000) under5_after++;
        CHECK(fabs((due[i] - due[i - 1]) - BLK_US) < 12.0, "bursty host: gap %d is %.1f us (want %.1f)", i, due[i] - due[i - 1], BLK_US);
        CHECK(dl[i] >= 3000 - 1.0, "bursty host: block %d is never handed over earlier than the fixed delay (%.1f)", i, dl[i]);
    }
    printf("bursty host: gaps under 5 ms before %d, after %d (of %d); steady spacing is %.0f us\n", under5_before, under5_after, N - 1, BLK_US);
    CHECK(under5_before > 0, "the test's bursts really are bursts");

    /* 3. two controllers in one block, 60 frames apart: 1250 us apart on the way out (the real spacing inside the block) */
    memset(&P, 0, sizeof P);
    pace_block(&P, (uint64_t)t0, BLK, RATE);
    double d1 = pace_event(&P, 10, RATE, 3000, t0), d2 = pace_event(&P, 70, RATE, 3000, t0);
    CHECK(fabs((d2 - d1) - 60 * 1e6 / RATE) < 1.0, "inside one block: %.1f us apart (want %.1f)", d2 - d1, 60 * 1e6 / RATE);

    /* 4. a stall: one block comes 100 ms late; the next events keep their spacing and nothing goes back in time */
    for (int i = 0; i < N; i++) arr[i] = t0 + i * BLK_US + (i >= 20 ? 100000.0 : 0);
    run(arr, N, 10, 3000, due, dl, &P);
    for (int i = 1; i < N; i++) CHECK(due[i] >= due[i - 1], "stall: the handover times never go back (%d)", i);
    for (int i = 22; i < N; i++) CHECK(fabs((due[i] - due[i - 1]) - BLK_US) < 12.0, "after a stall: gap %d is %.1f us", i, due[i] - due[i - 1]);

    /* 5. the delay is never more than 30 ms, and a host that runs far ahead of real time (blocks come faster than the timeline) does not build up more */
    for (int i = 0; i < N; i++) arr[i] = t0 + i * 100.0;
    run(arr, N, 10, 3000, due, dl, &P);
    for (int i = 0; i < N; i++) CHECK(dl[i] <= 30000.0 + 1e-6 && dl[i] >= 0, "fast host: delay %d is %.1f us", i, dl[i]);

    /* 6. pacing off (the P2h behaviour): no delay at all */
    for (int i = 0; i < N; i++) arr[i] = t0 + (i / 4) * 4 * BLK_US + (i % 4) * 150.0;
    run(arr, N, 10, 0, due, dl, &P);
    for (int i = 0; i < N; i++) CHECK(dl[i] == 0, "off: delay %d is 0", i);

    /* 7. the setting: default 3000, 0 off, and a value above 20000 is cut */
    pace_fixed_us = -1; unsetenv("VERDANDI_HOST_CC_PACE_US");
    CHECK(pace_setting() == 3000, "default is 3000 (%g)", pace_setting());
    pace_fixed_us = -1; setenv("VERDANDI_HOST_CC_PACE_US", "0", 1);
    CHECK(pace_setting() == 0, "0 switches it off (%g)", pace_setting());
    pace_fixed_us = -1; setenv("VERDANDI_HOST_CC_PACE_US", "999999", 1);
    CHECK(pace_setting() == 20000, "a big value is cut to 20000 (%g)", pace_setting());

    /* 8. the numbers of the log line: gaps of one controller number before and after */
    memset(&PM, 0, sizeof PM);
    for (int i = 0; i < 5; i++) pm_gap(16, 1000.0 + i * 100.0, 1000.0 + 3000 + i * 2667.0);
    CHECK(PM.gaps == 4 && PM.gaps_before_lt5 == 4 && PM.gaps_after_lt5 == 4, "gaps counted: %u, under 5 ms before %u after %u", PM.gaps, PM.gaps_before_lt5, PM.gaps_after_lt5);
    CHECK(fabs(PM.min_before_us - 100) < 1e-6 && fabs(PM.min_after_us - 2667) < 1e-6, "smallest gaps %.0f / %.0f", PM.min_before_us, PM.min_after_us);
    pm_gap(17, 50000.0, 53000.0);
    CHECK(PM.gaps == 4, "another controller number is another knob (%u)", PM.gaps);

    printf(fails ? "pace_test: %d of %d FAILED\n" : "pace_test: all %d checks passed\n", fails ? fails : checks, checks);
    return fails ? 1 : 0;
}
