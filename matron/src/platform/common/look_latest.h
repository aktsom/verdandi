/*
 * look_latest.h (M55): the newest look of the screen, one event at a time.
 *
 * a colour that is nudged on SYSTEM > LOOK arrives as a call per step (a held key 30 a second, a fast turn more). every call used to be an SDL event of its own, and each event made the whole picture again (the
 * table, the view, the window); the events queued up in front of the key events (the same queue), so the numbers went on stepping after the key was let go. now the calls only store the newest values, and
 * ONE event is in the queue at a time: the screen is drawn for the newest look, and no movement is lost (the values are the state, not the steps). header only, no SDL: linux/tests/look_latest_test.cc.
 */
#ifndef LOOK_LATEST_H
#define LOOK_LATEST_H

#include <mutex>

struct look_latest {
    std::mutex lock;
    double v[5] = {0, 0, 0, 0, 0};
    bool queued = false;

    // any thread: store the newest values. true: an event has to be queued (none is on its way); false: the event that is on its way takes these values
    bool set(double brightness, int r, int g, int b, double gamma) {
        std::lock_guard<std::mutex> lk(lock);
        v[0] = brightness;
        v[1] = r;
        v[2] = g;
        v[3] = b;
        v[4] = gamma;
        if (queued) {
            return false;
        }
        queued = true;
        return true;
    }

    // the queueing failed: the next call queues again
    void queue_failed() {
        std::lock_guard<std::mutex> lk(lock);
        queued = false;
    }

    // the main thread, when the event is handled: the newest values; a call from now on queues the next event
    void take(double out[5]) {
        std::lock_guard<std::mutex> lk(lock);
        for (int i = 0; i < 5; i++) {
            out[i] = v[i];
        }
        queued = false;
    }
};

#endif
