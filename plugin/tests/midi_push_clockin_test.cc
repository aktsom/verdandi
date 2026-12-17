// plug-in fix round P2a-fix: the CLOCK page of the plug-in said "midi: no clock coming in" while the host's clock ran, because the port of the device "Verdandi host" (fed by the pump, no backend, no clock of
// its own) never gave a tick age. This test feeds ticks the way the pump does (vmidi_port_feed_timed) and asks what the page asks (vmidi_port_tick_age_us): a recent tick gives a small age, no tick gives -1, an
// old tick gives a big age, and a tick that arrives while the clock input is switched off (clock source internal) does not count. build: g++ -pthread plugin/tests/midi_push_clockin_test.cc matron/src/platform/windows/midi/midi_port.cc
#include <stdint.h>
#include <stdio.h>
#include <time.h>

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
    printf("midi_push_clockin_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
