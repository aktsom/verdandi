// linux/tests/look_latest_test.cc: matron/src/platform/common/look_latest.h (M55). a burst of look calls (a held key or a fast turn on LOOK) is ONE event in the queue, the event takes the newest values, and the next
// call after it queues the next one. no movement is lost: the last call is what is drawn.
#include <atomic>
#include <stdio.h>
#include <thread>
#include <vector>
#include "../../matron/src/platform/common/look_latest.h"
int main() {
    int fails = 0;
    look_latest l;
    int queued = 0;
    for (int i = 1; i <= 1000; i++) {
        if (l.set(1.0, i % 256, 200, 100, 1.0)) {
            queued++;
        }
    }
    if (queued != 1) { printf("FAIL 1000 calls queued %d events, expected 1\n", queued); fails++; }
    double v[5];
    l.take(v);
    if (v[1] != 1000 % 256 || v[2] != 200 || v[3] != 100) { printf("FAIL the event did not get the newest values (r=%g)\n", v[1]); fails++; }
    if (!l.set(0.5, 9, 9, 9, 0.7)) { printf("FAIL the first call after the event did not queue the next one\n"); fails++; }
    if (l.set(0.5, 10, 9, 9, 0.7)) { printf("FAIL a second call queued again\n"); fails++; }
    l.take(v);
    if (v[1] != 10 || v[0] != 0.5 || v[4] != 0.7) { printf("FAIL the second event lost the newest values\n"); fails++; }
    // the queueing failed: the next call tries again
    look_latest f;
    if (!f.set(1, 1, 1, 1, 1)) { printf("FAIL first call\n"); fails++; }
    f.queue_failed();
    if (!f.set(1, 2, 2, 2, 1)) { printf("FAIL after a failed queueing the next call did not queue\n"); fails++; }
    // threads: the matron thread calls, the main thread takes; at the end the newest call is what the last take (or the pending one) has
    look_latest t;
    std::atomic<bool> stop{false};
    std::atomic<int> events{0}, calls{0};
    std::thread main_thread([&] {
        double out[5];
        while (!stop) {
            bool q;
            {
                std::lock_guard<std::mutex> lk(t.lock);
                q = t.queued;
            }
            if (q) {
                t.take(out);
                events++;
            }
        }
    });
    for (int i = 1; i <= 100000; i++) {
        if (t.set(1.0, i % 250, 0, 0, 1.0)) { /* an event is queued */ }
        calls++;
    }
    stop = true;
    main_thread.join();
    double last[5];
    t.take(last);
    if (last[1] != 100000 % 250) { printf("FAIL the newest call was lost (r=%g, wanted %d)\n", last[1], 100000 % 250); fails++; }
    if (events > calls) { printf("FAIL more events than calls\n"); fails++; }
    if (fails == 0) { printf("look_latest_test: all passed (%d events for %d calls)\n", events.load(), calls.load()); }
    return fails ? 1 : 0;
}
