// midi_out_test.cc (P2v): the plug-in's MIDI out without a host: where an event goes inside a block, which notes are on, and the ring in the shared memory (burst, wrap, full ring, order).
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unistd.h>
#include <vector>

#include "companion_ipc.h"
#include "midi_out.h"

using namespace companion;
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; std::printf("FAIL "); std::printf(__VA_ARGS__); std::printf("\n"); } } while (0)

int main() {
    // ---- where an event goes inside a block
    CHECK(midiOutOffset(1000, 0, 48000, 512) == 0, "no previous block: frame 0");
    CHECK(midiOutOffset(1000, 2000, 48000, 512) == 0, "older than the previous block: frame 0");
    CHECK(midiOutOffset(2000, 2000, 48000, 512) == 0, "at the start of the previous block: frame 0");
    CHECK(midiOutOffset(2000 + 1000, 2000, 48000, 512) == 48, "1 ms after the start of the previous block: frame 48 (got %d)", (int)midiOutOffset(3000, 2000, 48000, 512));
    CHECK(midiOutOffset(2000 + 5000, 2000, 48000, 512) == 240, "5 ms: frame 240");
    CHECK(midiOutOffset(2000 + 100000, 2000, 48000, 512) == 511, "much later than the block: the last frame (never past the block)");
    CHECK(midiOutOffset(2000 + 1000, 2000, 44100, 512) == 44, "44.1 kHz: 1 ms is 44 frames");
    CHECK(midiOutOffset(2000 + 1000, 2000, 48000, 1) == 0 && midiOutOffset(2000 + 1000, 2000, 48000, 0) == 0, "a block of one frame or none: 0");
    {   // the spacing of two events survives (as far as the block is long)
        const int32_t a = midiOutOffset(10000 + 2000, 10000, 48000, 512), b = midiOutOffset(10000 + 4000, 10000, 48000, 512);
        CHECK(b - a == 96, "events 2 ms apart are 96 frames apart (%d)", (int)(b - a));
    }
    // ---- the tracker
    MidiOutTracker t;
    CHECK(!t.any() && t.heldNotes() == 0, "empty at the start");
    t.sent(0x90, 60, 100); t.sent(0x91, 60, 100); t.sent(0x90, 64, 90);
    CHECK(t.any() && t.heldNotes() == 3, "three notes on (%u)", t.heldNotes());
    t.sent(0x80, 64, 0);
    CHECK(t.heldNotes() == 2, "note off ends one");
    t.sent(0x91, 60, 0);   // a note on with velocity 0 is a note off
    CHECK(t.heldNotes() == 1, "note on with velocity 0 ends one");
    t.sent(0xB0, 64, 127);
    CHECK(t.any(), "sustain down counts as hanging");
    t.sent(0xB1, 123, 0);  // all notes off, channel 1 (nothing held there now)
    t.sent(0x92, 70, 50);
    t.sent(0xB2, 123, 0);
    CHECK(t.heldNotes() == 1, "all notes off on channel 2 clears that channel only (%u)", t.heldNotes());
    std::vector<unsigned> got;
    unsigned n = t.release([&](uint8_t st, uint8_t d1, uint8_t d2) { got.push_back(st << 16 | d1 << 8 | d2); });
    CHECK(n == 2 && got.size() == 2, "two messages release everything (%u)", n);
    CHECK(got.size() == 2 && got[0] == (0x80u << 16 | 60u << 8) && got[1] == (0xB0u << 16 | 64u << 8), "note off 60 on channel 1, then sustain 0");
    CHECK(!t.any(), "nothing hangs afterwards");
    n = t.release([&](uint8_t, uint8_t, uint8_t) {});
    CHECK(n == 0, "released only once");
    t.sent(0x9F, 127, 1);
    t.sent(0xBF, 64, 63);   // below 64: the pedal is up
    CHECK(t.heldNotes() == 1, "channel 16, key 127");
    t.reset();
    CHECK(!t.any(), "reset");

    // ---- the ring in the shared memory
    cipc_t host, comp;
    char name[64];
    std::snprintf(name, sizeof name, "verdandi-midiout-test-%d", (int)getpid());
    CHECK(cipc_host_create(&host, name, 1, 1, 48000, 512, 0) == 0, "create the memory");
    CHECK(cipc_guest_open(&comp, name, 1000) == 0, "open the memory from the other side");
    cipc_midi_out buf[600];
    CHECK(cipc_plugin_pop_out(&host, buf, 600) == 0, "empty ring: nothing");
    for (unsigned i = 0; i < 5; i++) cipc_comp_push_out(&comp, 0x90, (uint8_t)(60 + i), 100, 1000 + i);
    CHECK(cipc_plugin_pop_out(&host, buf, 3) == 3 && buf[0].d1 == 60 && buf[2].d1 == 62 && buf[2].time_us == 1002, "the first three, in order, with their times");
    CHECK(cipc_plugin_pop_out(&host, buf, 600) == 2 && buf[0].d1 == 63 && buf[1].d1 == 64, "the rest");
    // a burst of 4000 (more than the ring of 1024 events the host's MIDI has, less than this one): nothing is lost, order kept, across the end of the ring
    unsigned sent = 0, seen = 0, bad = 0;
    for (unsigned round = 0; round < 3; round++) {
        for (unsigned i = 0; i < 4000; i++) if (cipc_comp_push_out(&comp, 0x90, (uint8_t)(i & 0x7f), 1, i) == 0) sent++;
        uint32_t k;
        unsigned expect = 0;
        while ((k = cipc_plugin_pop_out(&host, buf, 512)) > 0) {
            for (uint32_t j = 0; j < k; j++, expect++) if (buf[j].time_us != expect || buf[j].d1 != (expect & 0x7f)) bad++;
            seen += k;
        }
    }
    CHECK(sent == 12000 && seen == 12000 && bad == 0, "three bursts of 4000: sent %u, seen %u, out of order %u", sent, seen, bad);
    // a burst that does not fit: the ring takes what fits and counts the rest as dropped
    unsigned ok = 0;
    for (unsigned i = 0; i < CIPC_MIDI_OUT + 100; i++) if (cipc_comp_push_out(&comp, 0x90, 60, 1, i) == 0) ok++;
    CHECK(ok == CIPC_MIDI_OUT && cipc_load(&host.sh->comp_out_dropped) == 100, "a full ring takes %u and counts 100 as dropped (took %u, dropped %llu)", (unsigned)CIPC_MIDI_OUT, ok, (unsigned long long)cipc_load(&host.sh->comp_out_dropped));
    CHECK(cipc_load(&host.sh->comp_out_sent) == 5 + 12000 + CIPC_MIDI_OUT, "the sent counter");
    // data bytes are 7 bit
    cipc_plugin_pop_out(&host, buf, 600);
    while (cipc_plugin_pop_out(&host, buf, 600)) {}
    cipc_comp_push_out(&comp, 0xE0, 0xFF, 0x85, 1);
    CHECK(cipc_plugin_pop_out(&host, buf, 600) == 1 && buf[0].d1 == 0x7f && buf[0].d2 == 0x05, "data bytes are cut to 7 bits");
    // a memory of another protocol version is told apart from no memory
    cipc_t old;
    host.sh->version = CIPC_VERSION - 1;
    CHECK(cipc_guest_open(&old, name, 150) != 0 && old.why == CIPC_WHY_VERSION && old.found_version == CIPC_VERSION - 1, "a memory of another version: refused, and the reason is the version (why %d)", old.why);
    char msg[400];
    cipc_why_text(&old, msg, sizeof msg);
    CHECK(std::strstr(msg, "different builds") != nullptr, "the sentence says the builds differ: %s", msg);
    cipc_t none;
    CHECK(cipc_guest_open(&none, "verdandi-midiout-test-not-there", 100) != 0 && none.why == CIPC_WHY_NO_MEMORY, "no memory at all: the other reason");
    host.sh->version = CIPC_VERSION;
    cipc_close(&comp);
    cipc_close(&host);
    std::printf("midi_out_test: %s\n", fails ? "FAILED" : "all passed");
    return fails ? 1 : 0;
}
