// P2k: a real MIDI port read directly (the plug-in's companion now opens the ports a mapping names, as the standalone does): single controller messages 200 ms apart (a slow Push nudge: always the same value 1)
// each reach norns' reader by themselves and at once, none is merged or lost, and a burst keeps its order. The same value five times in a row is five messages (nothing here drops a repeat).
//   g++ -std=c++17 -O1 -Wall -Wextra -pthread plugin/tests/midi_direct_port_test.cc matron/src/platform/windows/midi/midi_port.cc -o /tmp/mdpt
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <atomic>
#include <vector>
#include "../../matron/src/platform/windows/midi/midi_port.h"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
static vmidi_rx_fn g_rx; static void *g_user;
static void *open_in(int, vmidi_rx_fn rx, void *user, char *, size_t, int *busy) { *busy = 0; g_rx = rx; g_user = user; return (void *)1; }
static void close_h(void *) {}
static double now_us(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e6 + ts.tv_nsec / 1e3; }
static vmidi_backend BE = {"fake", nullptr, open_in, close_h, nullptr, nullptr, nullptr, now_us};
struct Got { double t; uint8_t b[3]; };
static std::vector<Got> got; static pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
static void *reader(void *p) {
    vmidi_port *port = (vmidi_port *)p;
    uint8_t buf[64], acc[3];
    int have = 0;
    long n;
    while ((n = vmidi_port_read(port, buf, sizeof buf)) > 0) {
        for (long i = 0; i < n; i++) { // the ring is a byte stream: put the messages (3 bytes each here) together
            acc[have++] = buf[i];
            if (have == 3) { Got g; g.t = now_us(); memcpy(g.b, acc, 3); pthread_mutex_lock(&mx); got.push_back(g); pthread_mutex_unlock(&mx); have = 0; }
        }
    }
    return nullptr;
}
static void sleep_ms(int ms) { struct timespec w = {ms / 1000, (ms % 1000) * 1000000L}; nanosleep(&w, nullptr); }
int main() {
    char note[100];
    vmidi_port *p = vmidi_port_open(&BE, 0, -1, nullptr, nullptr, note, sizeof note);
    CHECK(p != nullptr, "the port opens");
    vmidi_port_ref(p);
    pthread_t th; pthread_create(&th, nullptr, reader, p);
    double sent[5];
    for (int i = 0; i < 5; i++) {
        uint8_t m[3] = {0xB0, 15, 1}; // CC 15, relative +1: the same message every time
        sent[i] = now_us();
        g_rx(g_user, m, 3);
        sleep_ms(200);
    }
    pthread_mutex_lock(&mx);
    CHECK(got.size() == 5, "five single messages 200 ms apart arrive as five (got %zu)", got.size());
    for (size_t i = 0; i < got.size() && i < 5; i++) CHECK(got[i].b[0] == 0xB0 && got[i].b[1] == 15 && got[i].b[2] == 1 && got[i].t - sent[i] < 20000, "message %zu arrives by itself and within 20 ms (%.0f us)", i, got[i].t - sent[i]);
    got.clear();
    pthread_mutex_unlock(&mx);
    for (int i = 0; i < 40; i++) { uint8_t m[3] = {0xB0, 15, (uint8_t)(i % 2 ? 127 : 1)}; g_rx(g_user, m, 3); }
    sleep_ms(100);
    pthread_mutex_lock(&mx);
    CHECK(got.size() == 40, "a burst of 40 arrives as 40 (got %zu)", got.size());
    bool order = got.size() == 40;
    for (size_t i = 0; order && i < got.size(); i++) order = got[i].b[2] == (i % 2 ? 127 : 1);
    CHECK(order, "in order");
    pthread_mutex_unlock(&mx);
    vmidi_port_close(p);
    pthread_join(th, nullptr);
    vmidi_port_unref(p);
    vmidi_port_unref(p);
    if (!fails) printf("midi_direct_port: all passed\n");
    return fails != 0;
}
