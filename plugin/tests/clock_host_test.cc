// clock_host_test (plugin stage P1): the host clock source's decisions, on Linux, with a fake clock and fake transport events (matron/src/clocks/clock_host.cc is the real code).
#include <clock.h>
#include <math.h>
#include <stdio.h>

#include "clocks/clock_host.h"

static double fake_now;
static int starts, continues, stops, resched;
extern "C" {
void clock_reference_init(clock_reference_t *r) { pthread_mutex_init(&r->lock, NULL); r->beat = 0; r->beat_duration = 0.5; r->last_beat_time = fake_now; }
double clock_get_reference_beat(clock_reference_t *r) { return r->beat + (fake_now - r->last_beat_time) / r->beat_duration; }
double clock_get_reference_tempo(clock_reference_t *r) { return 60.0 / r->beat_duration; }
void clock_update_source_reference(clock_reference_t *r, double beat, double bd) { r->beat = beat; r->beat_duration = bd; r->last_beat_time = fake_now; }
void clock_start_from_source(clock_source_t) { starts++; }
void clock_continue_from_source(clock_source_t) { continues++; }
void clock_stop_from_source(clock_source_t) { stops++; }
void clock_reschedule_sync_events_from_source(clock_source_t) { resched++; }
}

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main() {
    clock_host_init();
    // stopped at 120 BPM: nothing starts
    clock_host_feed(120.0, 0.0, 0);
    CHECK(starts == 0 && stops == 0, "no events while stopped");
    CHECK(fabs(clock_host_get_tempo() - 120.0) < 1e-9, "tempo 120");
    // play from 0: a start
    fake_now = 1.0;
    clock_host_feed(120.0, 0.0, 1);
    CHECK(starts == 1 && continues == 0, "start from beat 0 (%d %d)", starts, continues);
    // a 512-frame block is 10.667 ms: the extrapolation follows the host without re-setting
    uint64_t r0, r1;
    clock_host_counters(&r0, 0, 0, 0);
    double ppq = 0;
    for (int i = 0; i < 400; i++) {
        fake_now += 512.0 / 48000.0 + ((i % 3) - 1) * 0.0005; // the pump's timing wobbles by half a millisecond
        ppq += 512.0 / 48000.0 * 2.0;
        clock_host_feed(120.0, ppq, 1);
    }
    clock_host_counters(&r1, 0, 0, 0);
    CHECK(r1 - r0 < 5, "no re-sets while the host and the clock agree (%llu)", (unsigned long long)(r1 - r0));
    // tempo change keeps the beat
    double before = clock_host_get_beat();
    clock_host_feed(90.0, ppq + 0.0, 1);
    CHECK(fabs(clock_host_get_tempo() - 90.0) < 1e-9, "tempo follows: %g", clock_host_get_tempo());
    CHECK(fabs(clock_host_get_beat() - ppq) < 1e-6 && ppq >= before - 1e-6, "beat after tempo change %g", clock_host_get_beat());
    // a jump (locate): the beat is the host's, sync events asked again, no stop
    int rs = resched;
    clock_host_feed(90.0, 100.0, 1 | 4);
    CHECK(fabs(clock_host_get_beat() - 100.0) < 1e-9 && resched == rs + 1 && stops == 0, "jump to 100: beat %g", clock_host_get_beat());
    // drift beyond the limit is corrected
    fake_now += 0.01;
    clock_host_feed(90.0, 100.0 + 0.01 * 1.5 + 0.2, 1);
    CHECK(fabs(clock_host_get_beat() - (100.0 + 0.2 + 0.015)) < 1e-6, "drift corrected: %g", clock_host_get_beat());
    // stop: one stop event, the clock runs on
    clock_host_feed(90.0, 100.3, 0);
    CHECK(stops == 1, "stop sent once");
    double b1 = clock_host_get_beat();
    fake_now += 1.0;
    CHECK(clock_host_get_beat() > b1 + 1.4, "the clock runs on while stopped (%g -> %g)", b1, clock_host_get_beat());
    clock_host_feed(90.0, 100.3, 0);
    CHECK(stops == 1, "no second stop");
    // play again from somewhere else: continue
    clock_host_feed(90.0, 33.0, 1);
    CHECK(continues == 1 && fabs(clock_host_get_beat() - 33.0) < 1e-9, "continue from 33 (%d, %g)", continues, clock_host_get_beat());
    // unknown tempo (0) keeps the last one
    clock_host_feed(0.0, 33.1, 1);
    CHECK(fabs(clock_host_get_tempo() - 90.0) < 1e-9, "unknown tempo keeps 90");
    printf(fails ? "clock_host_test: %d FAILED\n" : "clock_host_test: all passed\n", fails);
    return fails ? 1 : 0;
}
