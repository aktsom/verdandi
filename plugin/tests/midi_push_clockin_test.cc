// plug-in fix round P2a-fix: the CLOCK page of the plug-in said "midi: no clock coming in" while the host's clock ran, because the port of the device "Verdandi host" (fed by the pump, no backend, no clock of
// its own) never gave a tick age. This test feeds ticks the way the pump does (vmidi_port_feed_timed) and asks what the page asks (vmidi_port_tick_age_us): a recent tick gives a small age, no tick gives -1, an
// old tick gives a big age, and a tick that arrives while the clock input is switched off (clock source internal) does not count. build: g++ -pthread plugin/tests/midi_push_clockin_test.cc matron/src/platform/windows/midi/midi_port.cc
#include <stdint.h>
#include <stdio.h>
#include <time.h>
#include <string.h>

#include "../../matron/src/platform/windows/midi/midi_port.h"

static int fails, checks;
#define CHECK(c, ...) do { checks++; if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static void nap(int ms) { struct timespec ts = {0, (long)ms * 1000000L}; nanosleep(&ts, NULL); }
static void clock_msg(uint8_t) {}
static void clock_spp(uint16_t) {}
static void clock_msg_at(uint8_t, double) {}

int main() {
    vmidi_hooks hooks = {clock_msg, clock_spp, clock_msg_at};
    volatile uint8_t enabled = 1;
    vmidi_port *p = vmidi_port_new_push(&hooks, &enabled);
    CHECK(p != NULL, "a push port");
    CHECK(vmidi_port_tick_age_us(p) < 0, "no tick yet: age is -1 (%g)", vmidi_port_tick_age_us(p));
    const uint8_t tick = 0xf8;
    vmidi_port_feed_timed(p, &tick, 1, 10.0, 10e6);
    double a = vmidi_port_tick_age_us(p);
    CHECK(a >= 0 && a < 1.5e6, "a tick just came in: age is small and not -1 (%g)", a);
    nap(120);
    double b = vmidi_port_tick_age_us(p);
    CHECK(b >= 100e3 && b < 1.5e6, "after 120 ms the age is about 120000 us (%g)", b);
    vmidi_port_feed_timed(p, &tick, 1, 10.1, 10.1e6);
    double c = vmidi_port_tick_age_us(p);
    CHECK(c >= 0 && c < b, "the next tick makes the age small again (%g after %g)", c, b);
    // the clock input off (clock source internal / "midi clock in: none"): ticks are not counted, the age keeps growing
    enabled = 0;
    nap(60);
    vmidi_port_feed_timed(p, &tick, 1, 10.2, 10.2e6);
    double d = vmidi_port_tick_age_us(p);
    CHECK(d >= 60e3, "a tick while the clock input is off does not count (%g)", d);
    enabled = 1;
    vmidi_port_feed_timed(p, &tick, 1, 10.3, 10.3e6);
    double e = vmidi_port_tick_age_us(p);
    CHECK(e >= 0 && e < d, "switched on again, the next tick counts at once (%g after %g)", e, d);
    // P2i: vmidi_port_push_in: a message that waits for its time. It is not in the ring before, is there after, keeps its order among the delayed ones, and a message without delay goes in at once
    {
        vmidi_port *q = vmidi_port_new_push(&hooks, &enabled);
        const uint8_t a[3] = {0xb0, 16, 1}, b2[3] = {0xb0, 16, 2}, n1[3] = {0x90, 60, 100};
        struct timespec t0, t1;
        clock_gettime(CLOCK_MONOTONIC, &t0);
        vmidi_port_push_in(q, a, 3, 30000.0);  // 30 ms
        vmidi_port_push_in(q, b2, 3, 31000.0); // 31 ms
        vmidi_port_push_in(q, n1, 3, 0.0);     // at once
        uint8_t buf[16];
        long k = vmidi_port_read(q, buf, sizeof buf); // the note only (the controllers are not due)
        CHECK(k == 3 && buf[0] == 0x90, "a message with no delay is there at once (%ld bytes, first %02x)", k, k > 0 ? buf[0] : 0);
        k = vmidi_port_read(q, buf, sizeof buf); // waits for the first controller
        clock_gettime(CLOCK_MONOTONIC, &t1);
        double ms = (double)(t1.tv_sec - t0.tv_sec) * 1e3 + (double)(t1.tv_nsec - t0.tv_nsec) / 1e6;
        CHECK(k >= 3 && buf[0] == 0xb0 && buf[2] == 1, "the delayed controller comes (%ld bytes, %02x %d)", k, k > 0 ? buf[0] : 0, k > 2 ? buf[2] : -1);
        CHECK(ms >= 28.0 && ms < 500.0, "and not before its time (%.1f ms)", ms);
        if (k == 3) {
            k = vmidi_port_read(q, buf, sizeof buf);
            CHECK(k == 3 && buf[2] == 2, "the second one follows, in order (%ld, %d)", k, k > 2 ? buf[2] : -1);
        } else {
            CHECK(k == 6 && buf[5] == 2, "both released together, in order (%ld)", k);
        }
        // a message longer than three bytes, or a negative delay, is not delayed
        const uint8_t sx[4] = {0xf0, 1, 2, 0xf7};
        vmidi_port_push_in(q, sx, 4, 50000.0);
        k = vmidi_port_read(q, buf, sizeof buf);
        CHECK(k == 4, "a longer message is not delayed (%ld)", k);
        vmidi_port_push_in(q, a, 3, -5.0);
        k = vmidi_port_read(q, buf, sizeof buf);
        CHECK(k == 3, "a negative delay is no delay (%ld)", k);
        vmidi_port_close(q);
        vmidi_port_unref(q);
    }
    // P2j: lone messages (a slow turn) 200 ms apart are each released once, none is lost or held for the next one; and a burst comes out as many as went in, in order
    {
        vmidi_port *q = vmidi_port_new_push(&hooks, &enabled);
        uint8_t buf[64];
        int got = 0, late = 0;
        for (int i = 0; i < 5; i++) {
            const uint8_t m[3] = {0xb0, 71, (uint8_t)(i + 1)};
            struct timespec t0, t1;
            clock_gettime(CLOCK_MONOTONIC, &t0);
            vmidi_port_push_in(q, m, 3, 3000.0 + 200.0); // a lone controller with the pump's delay
            long k = vmidi_port_read(q, buf, sizeof buf);
            clock_gettime(CLOCK_MONOTONIC, &t1);
            double ms = (double)(t1.tv_sec - t0.tv_sec) * 1e3 + (double)(t1.tv_nsec - t0.tv_nsec) / 1e6;
            if (k == 3 && buf[0] == 0xb0 && buf[2] == (uint8_t)(i + 1)) got++;
            if (ms > 30.0) late++;
            nap(200);
        }
        CHECK(got == 5, "five lone controller messages 200 ms apart: all five come out, each with its own value (%d)", got);
        CHECK(late == 0, "none of them is held for a successor (%d held longer than 30 ms)", late);
        for (int i = 0; i < 40; i++) {
            const uint8_t m[3] = {0xb0, 71, (uint8_t)(1 + i % 100)};
            vmidi_port_push_in(q, m, 3, 3000.0 + i * 100.0);
        }
        int n = 0, ordered = 1;
        long total = 0;
        while (total < 120) {
            long k = vmidi_port_read(q, buf, sizeof buf);
            if (k <= 0) break;
            for (long j = 0; j + 2 < k; j += 3, n++) if (buf[j + 2] != (uint8_t)(1 + n % 100)) ordered = 0;
            total += k;
        }
        CHECK(n == 40 && ordered, "a burst of 40 with growing delays: 40 come out, in order (%d)", n);
        vmidi_port_close(q);
        vmidi_port_unref(q);
    }
    printf("midi_push_clockin_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
