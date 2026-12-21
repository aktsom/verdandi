// P2o: three instances read the same Push port (each opens it). Only the ACTIVE instance (push_active.h) gets what the Push sends; the others hold it for a moment and drop it. Real ports (midi_port.cc) with a fake backend and the
// real PushActive on the real clock; the flag each port's gate reads is what the plug-in's sink writes (in the product: the shared memory). What is checked: slow single messages 200 ms apart and bursts reach the active
// instance exactly once and in order, the others never; a handover moves them; a message in the very moment of the handover (a pad) is given to the new active instance once; a stale one is not replayed; a single instance
// with no claim reads everything.
//   g++ -std=c++17 -O1 -Wall -Wextra -pthread -Iplugin/src plugin/tests/midi_push_gate_test.cc matron/src/platform/windows/midi/midi_port.cc -o /tmp/mpg
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <time.h>
#include <array>
#include <atomic>
#include <vector>
#include "../../matron/src/platform/windows/midi/midi_port.h"
#include "push_active.h"

using namespace companion;
static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)
static vmidi_rx_fn g_rx[4]; static void *g_user[4];
static void *open_in(int idx, vmidi_rx_fn rx, void *user, char *, size_t, int *busy) { *busy = 0; g_rx[idx] = rx; g_user[idx] = user; return (void *)1; }
static void close_h(void *) {}
static double now_us(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec * 1e6 + ts.tv_nsec / 1e3; }
static vmidi_backend BE = {"fake", nullptr, open_in, close_h, nullptr, nullptr, nullptr, now_us};
static void sleep_ms(int ms) { struct timespec w = {ms / 1000, (ms % 1000) * 1000000L}; nanosleep(&w, nullptr); }
struct Inst {
    uint32_t no = 0;
    vmidi_port *port = nullptr;
    pthread_t th;
    std::atomic<int> pass{1}; // the flag in the shared memory
    pthread_mutex_t mx = PTHREAD_MUTEX_INITIALIZER;
    std::vector<std::array<uint8_t, 3>> got;
};
static Inst I[3];
static PushActive PA;
static int gate_fn(void *u) { return ((Inst *)u)->pass.load(); }
static void *reader(void *p) {
    Inst *in = (Inst *)p;
    uint8_t buf[64], acc[3];
    int have = 0;
    long n;
    while ((n = vmidi_port_read(in->port, buf, sizeof buf)) > 0)
        for (long i = 0; i < n; i++) {
            acc[have++] = buf[i];
            if (have == 3) { pthread_mutex_lock(&in->mx); in->got.push_back({acc[0], acc[1], acc[2]}); pthread_mutex_unlock(&in->mx); have = 0; }
        }
    return nullptr;
}
// the host: a block every 3 ms polls the claims (like the instances' process())
static std::atomic<bool> hostRun{true};
static void *host(void *) { while (hostRun) { PA.poll((int64_t)now_us()); sleep_ms(3); } return nullptr; }
static void send_all(uint8_t a, uint8_t b, uint8_t c) { uint8_t m[3] = {a, b, c}; for (int i = 0; i < 3; i++) g_rx[i](g_user[i], m, 3); } // every instance reads the same Push
static size_t count(int i) { pthread_mutex_lock(&I[i].mx); size_t n = I[i].got.size(); pthread_mutex_unlock(&I[i].mx); return n; }
static void clear_all() { for (auto &x : I) { pthread_mutex_lock(&x.mx); x.got.clear(); pthread_mutex_unlock(&x.mx); } }
static void claim(uint32_t no, uint8_t kind, uint16_t d1) { PA.claim(no, pushClaimKey(kind, 0, d1, 16383), PushClaimInfo{kind, d1}, (int64_t)now_us(), 3000); }
int main() {
    for (int i = 0; i < 3; i++) {
        I[i].no = (uint32_t)i + 1;
        char note[100];
        I[i].port = vmidi_port_open(&BE, i, -1, nullptr, nullptr, note, sizeof note);
        CHECK(I[i].port != nullptr, "port %d opens", i);
        vmidi_port_ref(I[i].port);
        vmidi_port_set_gate(I[i].port, gate_fn, &I[i], 80000.0);
        pthread_create(&I[i].th, nullptr, reader, &I[i]);
        Inst *in = &I[i];
        PA.attach(in->no, [in](bool v) { in->pass.store(v ? 1 : 0); });
        PA.setReader(in->no, true);
    }
    pthread_t ht; pthread_create(&ht, nullptr, host, nullptr);
    // 1. no claim yet: everybody reads (P2m)
    send_all(0xB0, 15, 1); sleep_ms(30);
    CHECK(count(0) == 1 && count(1) == 1 && count(2) == 1, "no claim yet: every instance reads (%zu %zu %zu)", count(0), count(1), count(2));
    clear_all();
    // 2. instance 1 is touched: after the confirm time only 1 gets the Push
    claim(1, 1, 0);
    sleep_ms(60);
    CHECK(PA.active() == 1, "1 is active");
    for (int i = 0; i < 10; i++) { send_all(0xB0, 15, 1); sleep_ms(200); } // a slow turn: always the same value
    CHECK(count(0) == 10 && count(1) == 0 && count(2) == 0, "slow turns (10 x 200 ms apart, the same value) reach only the active instance, each once (%zu %zu %zu)", count(0), count(1), count(2));
    clear_all();
    for (int i = 0; i < 200; i++) send_all(0xB0, 15, (uint8_t)(i % 2 ? 127 : 1));
    sleep_ms(150);
    bool order = count(0) == 200;
    pthread_mutex_lock(&I[0].mx);
    for (size_t i = 0; order && i < I[0].got.size(); i++) order = I[0].got[i][2] == (i % 2 ? 127 : 1);
    pthread_mutex_unlock(&I[0].mx);
    CHECK(count(0) == 200 && order && count(1) == 0 && count(2) == 0, "a burst of 200 reaches the active instance once, in order, the others never (%zu %zu %zu)", count(0), count(1), count(2));
    clear_all();
    // 3. handover with a pad in the very first moment: the pad is sent to every port, the claim (the host's copy) comes 10 ms later
    sleep_ms(100);
    send_all(0x90, 40, 100); // the pad (note on): 1 is still the active one, so it gets it now (the one stray message)
    sleep_ms(10);
    claim(2, 1, 40);
    sleep_ms(70);
    CHECK(PA.active() == 2, "2 is active after the claim");
    CHECK(count(0) == 1, "the old active instance got the pad once (before the handover)");
    CHECK(count(1) == 1, "the new active instance got the pad once (held, then given when it became the active one) (%zu)", count(1));
    CHECK(count(2) == 0, "the third instance never");
    clear_all();
    send_all(0xB0, 71, 1); sleep_ms(30);
    CHECK(count(0) == 0 && count(1) == 1 && count(2) == 0, "after the handover only 2 gets the turns");
    clear_all();
    // 4. a stale message is not replayed: sent 300 ms before the handover
    send_all(0xB0, 72, 1);
    sleep_ms(300);
    claim(3, 1, 2);
    sleep_ms(70);
    CHECK(PA.active() == 3, "3 is active");
    CHECK(count(2) == 0, "a message older than the hold time is not replayed to the new active instance (%zu)", count(2));
    clear_all();
    // 5. the clock bytes are not gated (a Push sends none, but a port that does keeps its clock)
    uint8_t clk = 0xF8;
    g_rx[0](g_user[0], &clk, 1);
    sleep_ms(30);
    CHECK(count(0) == 0, "(a lone clock byte is not a 3-byte message: nothing counted)");
    unsigned long long dr = 0, rp = 0;
    vmidi_port_gate_counts(I[0].port, &dr, &rp);
    CHECK(dr > 0, "the first instance's port counts what it dropped (%llu)", dr);
    // 6. the active instance leaves: everybody reads again
    PA.remove(3);
    send_all(0xB0, 15, 1); sleep_ms(30);
    CHECK(count(0) == 1 && count(1) == 1, "no active instance: the others read (%zu %zu)", count(0), count(1));
    hostRun = false;
    pthread_join(ht, nullptr);
    for (auto &x : I) { vmidi_port_close(x.port); pthread_join(x.th, nullptr); vmidi_port_unref(x.port); vmidi_port_unref(x.port); }
    if (!fails) printf("midi_push_gate: all passed\n");
    return fails != 0;
}
