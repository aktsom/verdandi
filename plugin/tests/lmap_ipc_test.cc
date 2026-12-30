// lmap_ipc_test.cc (version 13, LIVE MAP): the shared memory of the plug-in and norns-companion: the protocol number moved on, the two value rings (order, wrap, full ring counted, nothing lost
// across the end of the ring), the map text both ways, and the touch fields. No host, no norns.
// build: g++ -std=c++17 -Wall -Wextra -Iplugin/ipc plugin/tests/lmap_ipc_test.cc -o lmap_ipc_test -lrt
#include <cstdio>
#include <cstring>
#include <string>
#include <unistd.h>
#include <vector>
#include "companion_ipc.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; std::printf("FAIL "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

int main() {
    CHECK(CIPC_VERSION >= 13, "the protocol number moved on with LIVE MAP (%u)", (unsigned)CIPC_VERSION);
    CHECK(CIPC_LM_SLOTS == 128 && CIPC_LM_RING == 1024u, "128 slots, ring of 1024");
    cipc_t host, comp;
    char name[64];
    std::snprintf(name, sizeof name, "verdandi-lmap-test-%d", (int)getpid());
    CHECK(cipc_host_create(&host, name, 1, 1, 48000, 512, 0) == 0, "create the memory");
    CHECK(cipc_guest_open(&comp, name, 1000) == 0, "open it from the other side");
    cipc_shared *h = host.sh, *c = comp.sh;
    // a memory of another version is still refused (an older companion with a newer plug-in, or the other way round)
    {
        cipc_t old;
        host.sh->version = CIPC_VERSION - 1;
        CHECK(cipc_guest_open(&old, name, 150) != 0 && old.why == CIPC_WHY_VERSION && old.found_version == CIPC_VERSION - 1, "another version: refused, the reason is the version");
        host.sh->version = CIPC_VERSION;
    }
    // fields are shared
    cipc_store(&h->plug_lmap_cap, 1);
    CHECK(cipc_load(&c->plug_lmap_cap) == 1, "the plug-in's capability flag reaches the companion");
    // Live -> norns ring
    cipc_lm_ev buf[1100];
    CHECK(cipc_lm_pop_in(&comp, buf, 10) == 0, "empty ring: nothing");
    for (uint32_t i = 0; i < 5; i++) CHECK(cipc_lm_push_in(&host, i, i * 0.25f) == 0, "push");
    CHECK(cipc_lm_pop_in(&comp, buf, 3) == 3 && buf[0].slot == 0 && buf[2].slot == 2 && buf[2].value == 0.5f, "the first three in order");
    CHECK(cipc_lm_pop_in(&comp, buf, 100) == 2 && buf[0].slot == 3 && buf[1].slot == 4 && buf[1].value == 1.0f, "the rest");
    // wrap: many rounds, nothing lost, order kept
    unsigned bad = 0, seen = 0, expect = 0;
    for (unsigned round = 0; round < 7; round++) {
        for (unsigned i = 0; i < 700; i++) { unsigned v = round * 700 + i; if (cipc_lm_push_in(&host, v & 127, (float)(v % 1000))) bad++; }
        uint32_t k;
        while ((k = cipc_lm_pop_in(&comp, buf, 256)) > 0)
            for (uint32_t j = 0; j < k; j++, expect++, seen++) if (buf[j].slot != (expect & 127) || buf[j].value != (float)(expect % 1000)) bad++;
    }
    CHECK(bad == 0 && seen == 4900, "7 rounds across the end of the ring: all 4900 in order (bad %u, seen %u)", bad, seen);
    // full ring: the newest are dropped and counted, what is in the ring is kept
    unsigned okc = 0;
    for (unsigned i = 0; i < 1500; i++) if (cipc_lm_push_in(&host, i & 127, 1.f) == 0) okc++;
    CHECK(okc == 1024 && cipc_load(&c->lm_in_dropped) == 1500 - 1024, "a full ring takes 1024 and counts the rest (%u, %llu)", okc, (unsigned long long)cipc_load(&c->lm_in_dropped));
    CHECK(cipc_lm_pop_in(&comp, buf, 1100) == 1024, "all 1024 can be taken");
    CHECK(cipc_lm_push_in(&host, 1, 1.f) == 0, "and the ring takes values again");
    cipc_lm_pop_in(&comp, buf, 10);
    // norns -> Live ring
    CHECK(cipc_lm_pop_out(&host, buf, 10) == 0, "empty");
    for (uint32_t i = 0; i < 300; i++) cipc_lm_push_out(&comp, i % 128, i / 300.f);
    CHECK(cipc_lm_pop_out(&host, buf, 256) == 256 && buf[255].slot == 255 % 128, "256 at a time");
    CHECK(cipc_lm_pop_out(&host, buf, 256) == 44 && buf[43].slot == 299 % 128, "the rest");
    okc = 0;
    for (unsigned i = 0; i < 1100; i++) if (cipc_lm_push_out(&comp, 0, 0.f) == 0) okc++;
    CHECK(okc == 1024 && cipc_load(&h->lm_out_dropped) == 76, "norns -> Live full ring counted (%u, %llu)", okc, (unsigned long long)cipc_load(&h->lm_out_dropped));
    // the map text, both ways, the biggest size
    std::string big = "LM1\n";
    while (big.size() < CIPC_LMAP - 100) big += "s\t1\tM\tsys\tid\tname\t-\n";
    std::snprintf(h->want_lmap, CIPC_LMAP, "%s", big.c_str());
    cipc_store(&h->want_lmap_set, 1);
    CHECK(cipc_load(&c->want_lmap_set) == 1 && std::string(c->want_lmap) == big, "the project's map reaches the companion whole (%zu bytes)", big.size());
    cipc_text_put(&c->have_lmap_seq, c->have_lmap, CIPC_LMAP, big.c_str());
    std::vector<char> back(CIPC_LMAP);
    CHECK(cipc_text_get(&h->have_lmap_seq, h->have_lmap, CIPC_LMAP, back.data(), back.size()) && std::string(back.data()) == big, "and is read back whole");
    CHECK((cipc_load(&h->have_lmap_seq) & 1u) == 0, "the text's sequence number is even when the text is whole");
    // touches
    cipc_store(&c->lm_touch_mask[0], 0x8000000000000001ull);
    cipc_store(&c->lm_touch_mask[1], 0x3ull);
    uint64_t q = cipc_add(&c->lm_touch_seq, 1);
    CHECK(q == 1 && cipc_load(&h->lm_touch_seq) == 1 && cipc_load(&h->lm_touch_mask[0]) == 0x8000000000000001ull && cipc_load(&h->lm_touch_mask[1]) == 3, "a touch request reaches the plug-in");
    cipc_store(&h->plug_lm_asked, 5); cipc_store(&h->plug_lm_ok, 4); cipc_store(&h->plug_lm_echo, 3); cipc_store(&h->plug_lm_blocked, 0); cipc_store(&h->plug_lm_ack, 1);
    CHECK(cipc_load(&c->plug_lm_ack) == 1 && cipc_load(&c->plug_lm_asked) == 5 && cipc_load(&c->plug_lm_ok) == 4 && cipc_load(&c->plug_lm_echo) == 3, "the answer reaches the companion");
    std::printf(fails ? "lmap_ipc_test: %d FAILED\n" : "lmap_ipc_test: all passed\n", fails);
    cipc_close(&comp);
    cipc_close(&host);
    return fails ? 1 : 0;
}
