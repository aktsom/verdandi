// P2o: the "active instance" for the Push (PushActive): who may read the Push's own MIDI port. Pure logic with a virtual clock.
//   g++ -std=c++17 -O1 -Wall -Wextra -Iplugin/src plugin/tests/push_active_test.cc -o /tmp/push_active_test && /tmp/push_active_test
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>
#include "push_active.h"
using namespace companion;
static int fails = 0;
#define CHECK(c, m) do { if (!(c)) { fails++; printf("FAIL: %s (line %d)\n", m, __LINE__); } } while (0)

struct Rig {
    PushActive p;
    std::map<uint32_t, int> pass; // last value written to each instance's flag (1 = may read, 0 = held)
    std::map<uint32_t, int> writes;
    int64_t t = 1000000;          // virtual µs
    int64_t blockUs = 3000;
    int handovers = 0;
    int64_t lastLatency = -1;
    explicit Rig(int n, int readers = -1) {
        for (int i = 1; i <= n; i++) {
            uint32_t no = (uint32_t)i;
            p.attach(no, [this, no](bool v) { pass[no] = v ? 1 : 0; writes[no]++; });
            p.setReader(no, readers < 0 || i <= readers);
        }
        p.setHandoverHook([this](uint32_t, uint32_t, const PushClaimInfo &, int64_t lat) { handovers++; lastLatency = lat; });
    }
    // a host block passes (µs): every instance polls once per block
    void run(int64_t us) {
        for (int64_t e = t + us; t < e; t += blockUs) p.poll(t);
    }
    void claim(uint32_t no, uint8_t kind, uint16_t d1, uint16_t d2 = 16383) { p.claim(no, pushClaimKey(kind, 0, d1, d2), PushClaimInfo{kind, d1}, t, blockUs); }
};

int main() {
    // 1. no claim yet: nobody is gated, with one or three instances
    {
        Rig r(3);
        r.run(500000);
        CHECK(r.p.active() == 0 && r.p.passes(1) && r.p.passes(2) && r.p.passes(3), "no claim: everybody reads (as in P2m)");
        CHECK(r.pass[1] == 1 && r.pass[2] == 1 && r.pass[3] == 1, "no claim: every flag says pass");
    }
    // 2. one instance: a claim makes it the active one, it is never held back; its own claims cost nothing
    {
        Rig r(1);
        r.claim(1, 1, 3);
        r.run(60000);
        CHECK(r.p.active() == 1 && r.p.passes(1) && r.pass[1] == 1, "one instance: active and passing");
        int w = r.writes[1];
        for (int i = 0; i < 100; i++) { r.claim(1, 3, 71, (uint16_t)(i + 1)); r.run(3000); }
        CHECK(r.writes[1] == w && r.handovers == 1, "its own claims write nothing and hand over nothing");
    }
    // 3. handover by a touch note: 1 is active, the owner arms track 2 and touches an encoder
    {
        Rig r(3);
        r.claim(1, 1, 0);
        r.run(60000);
        CHECK(r.p.active() == 1 && r.pass[1] == 1 && r.pass[2] == 0 && r.pass[3] == 0, "1 is active: 2 and 3 are held");
        r.run(500000);
        int64_t t0 = r.t;
        r.claim(2, 1, 3); // touch note 3, only instance 2 gets it
        r.run(5000);
        CHECK(r.p.active() == 1, "before the confirm time the old instance still has the Push");
        r.run(30000);
        CHECK(r.p.active() == 2 && r.pass[1] == 0 && r.pass[2] == 1 && r.pass[3] == 0, "after the confirm time 2 is active, 1 and 3 are held");
        CHECK(r.lastLatency >= 20000 && r.lastLatency <= 26000, "the handover takes the confirm time (20 ms) plus at most one block");
        printf("push_active: handover from the first claim to the flags: %lld us (virtual clock, %lld us blocks); the host adds its own delay of the MIDI to the plug-in\n", (long long)r.lastLatency, (long long)r.blockUs);
        (void)t0;
    }
    // 4. a repeated value that Live drops: the touch note claimed, the turn messages (controllers) are dropped by Live and claim nothing; the owner keeps what he got
    {
        Rig r(2);
        r.claim(1, 1, 0);
        r.run(60000);
        r.run(300000); // (P2q: a higher instance cannot take the Push from one that claimed in the last 150 ms: the owner switches tracks more slowly than that)
        r.claim(2, 1, 4);
        r.run(40000);
        CHECK(r.p.active() == 2, "touch note: 2 active");
        r.run(5000000); // a long slow turn: no claim at all
        CHECK(r.p.active() == 2 && r.pass[2] == 1 && r.pass[1] == 0, "silence never takes the Push away");
        r.claim(2, 3, 71, 1);
        r.run(20000);
        CHECK(r.p.active() == 2 && r.handovers == 2, "its own controller claims change nothing");
    }
    // 5. two armed tracks: both get every message of the Push. 2 is processed first each time (the worst order). One stable active instance, the lowest, and no flapping
    {
        Rig r(2);
        for (int i = 0; i < 40; i++) {
            uint8_t kind = (i % 2) ? 2 : 1;
            r.claim(2, kind, (uint16_t)(i % 8)); // 2 first
            r.run(3000);
            r.claim(1, kind, (uint16_t)(i % 8)); // then 1, one block later
            r.run(60000);
        }
        CHECK(r.p.active() == 1 && r.handovers == 1, "two armed: one stable active instance, the lowest, one handover only");
        // the same with 1 processed first
        Rig q(2);
        for (int i = 0; i < 40; i++) {
            q.claim(1, 1, (uint16_t)(i % 8));
            q.run(3000);
            q.claim(2, 1, (uint16_t)(i % 8));
            q.run(60000);
        }
        CHECK(q.p.active() == 1 && q.handovers == 1, "two armed, the lower one first: the same");
        // 2 is active, then 1 is armed too: 1 (lower) takes it, and keeps it
        Rig s(2);
        s.claim(2, 1, 0);
        s.run(60000);
        CHECK(s.p.active() == 2, "only 2 armed: 2 active");
        for (int i = 0; i < 10; i++) { s.claim(2, 3, 71, (uint16_t)(1 + i)); s.run(1000); s.claim(1, 3, 71, (uint16_t)(1 + i)); s.run(60000); }
        CHECK(s.p.active() == 1 && s.handovers == 2, "1 armed as well: the lowest wins once, no flapping");
        // 1 is disarmed, 2 stays armed and touched: 2 alone claims and takes it
        s.run(3000000); // (more than the 2 s that two armed instances are remembered for)
        s.claim(2, 1, 5);
        s.run(30000);
        CHECK(s.p.active() == 2 && s.lastLatency <= 26000, "1 disarmed, 2 touched alone, 3 s after both were armed: 2 active after the normal confirm time");
        // right after both were armed (within 2 s) the higher instance waits 60 ms for a claim of the lower one
        Rig u(2);
        for (int i = 0; i < 4; i++) { u.claim(2, 1, (uint16_t)i); u.run(1000); u.claim(1, 1, (uint16_t)i); u.run(100000); }
        CHECK(u.p.active() == 1, "two armed: 1 active");
        u.run(500000);
        u.claim(2, 1, 9); // 1 is disarmed now, 2 touched alone
        u.run(30000);
        CHECK(u.p.active() == 1, "within 2 s of two armed tracks the higher one still waits (60 ms) ...");
        u.run(60000);
        CHECK(u.p.active() == 2 && u.lastLatency >= 60000 && u.lastLatency <= 66000, "... and then takes the Push (about 60 ms)");
    }
    // 5b. the tie arrives late (the lower one after the confirm time): it takes over at once, and the message is not claimed twice
    {
        Rig r(2);
        r.claim(2, 1, 2);
        r.run(30000);
        CHECK(r.p.active() == 2, "2 confirmed alone");
        r.claim(1, 1, 2); // the same message, 35 ms later
        CHECK(r.p.active() == 1, "a late claim of the same message by a lower instance takes over at once");
    }
    // 6. nothing armed: no claims; the last active instance keeps the Push for ever
    {
        Rig r(3);
        r.claim(3, 1, 1);
        r.run(60000);
        r.run(600000000);
        CHECK(r.p.active() == 3 && r.pass[3] == 1 && r.pass[1] == 0, "nothing armed: the last active instance keeps the Push");
    }
    // 7. Monitor Off (the track gets nothing, so it claims nothing) and an instance whose DEVICE is not a Push port (not a reader): their claims never count, they are never gated
    {
        Rig r(3, 2); // 1 and 2 read a Push port, 3 reads "Verdandi host"
        r.claim(1, 1, 0);
        r.run(60000);
        r.claim(3, 1, 0);
        r.run(60000);
        CHECK(r.p.active() == 1, "a claim of an instance that does not read the Push port is ignored");
        CHECK(r.pass[3] == 1, "an instance that does not read the Push port is never held");
        r.run(100000);
        CHECK(r.p.active() == 1 && r.handovers == 1, "Monitor Off (no claim): nothing changes");
    }
    // 8. the active instance goes away / stops reading the Push: everybody reads again, no instance is cut off
    {
        Rig r(3);
        r.claim(2, 1, 1);
        r.run(60000);
        CHECK(r.p.active() == 2 && r.pass[1] == 0, "2 active");
        r.p.setReader(2, false); // DEVICE changed to Verdandi host
        CHECK(r.p.active() == 0 && r.pass[1] == 1 && r.pass[3] == 1, "the active instance stops reading the Push: the others read again");
        r.p.setReader(2, true);
        r.claim(2, 1, 1);
        r.run(60000);
        CHECK(r.p.active() == 2, "active again");
        r.p.remove(2);
        CHECK(r.p.active() == 0 && r.pass[1] == 1 && r.pass[3] == 1, "the active instance is deleted: the others read again");
    }
    // 9. a new instance (a second one made) while 1 is active: it is held until it is touched; the single-instance rule still holds when the other goes
    {
        Rig r(1);
        r.claim(1, 1, 0);
        r.run(60000);
        r.p.attach(2, [&r](bool v) { r.pass[2] = v ? 1 : 0; });
        r.p.setReader(2, true);
        CHECK(r.pass[2] == 0 && r.pass[1] == 1, "a new instance starts held while another is active");
        r.p.remove(1);
        CHECK(r.pass[2] == 1, "and reads when the active one is gone");
    }
    // 10. handovers are logged for the instances' supervisors
    {
        Rig r(2);
        uint64_t s0 = r.p.lastSeq();
        r.claim(2, 1, 6);
        r.run(60000);
        auto h = r.p.handoversSince(s0);
        CHECK(h.size() == 1 && h[0].no == 2 && h[0].info.kind == 1 && h[0].info.d1 == 6, "the handover is kept for the log: instance 2, note 6");
    }
    // 11. P2p: two armed tracks get the same FAST controller stream (encoder turns, 1 to 4 messages per block, values that differ, the order of the two instances changes from block to block).
    //     The active instance must change at most once and the lower number must end up with it. The owner's log showed more than ten handovers in about 50 ms.
    {
        for (int startActive = 0; startActive <= 3; startActive++) { // nobody / 2 / 3 active before the turn
            for (int order = 0; order < 3; order++) {                   // 0: 2 first, 1: 3 first, 2: alternating
                Rig r(3);
                if (startActive) { r.claim((uint32_t)startActive, 1, 3); r.run(60000); }
                int before = r.handovers;
                uint32_t a = 0;
                int changes = 0;
                for (int blk = 0; blk < 120; blk++) {
                    int n = 1 + blk % 4;
                    bool twoFirst = order == 0 || (order == 2 && blk % 2 == 0);
                    for (int pass = 0; pass < 2; pass++) {
                        uint32_t no = (pass == 0) == twoFirst ? 2 : 3;
                        for (int m = 0; m < n; m++) r.claim(no, 3, (uint16_t)(71 + m % 2), (uint16_t)(1 + (blk * 7 + m * 3) % 40));
                        r.run(1000);
                    }
                    r.run(r.blockUs);
                    if (r.p.active() != a) { a = r.p.active(); changes++; }
                }
                char m[160];
                std::snprintf(m, sizeof m, "fast turn, start %d, order %d: the lowest armed instance (2) ends with the Push", startActive, order);
                CHECK(r.p.active() == 2, m);
                std::snprintf(m, sizeof m, "fast turn, start %d, order %d: at most one handover (%d seen)", startActive, order, r.handovers - before);
                CHECK(r.handovers - before <= 1, m);
                std::snprintf(m, sizeof m, "fast turn, start %d, order %d: the active instance changed at most %d times from what the test saw", startActive, order, 2);
                CHECK(changes <= 2, m);
            }
        }
    }
    // 12. P2p: the hold-off and "still receiving claims": 3 is active and keeps receiving claims; a higher instance cannot take it by controller messages, a note can only tie (the lowest wins), and a lower one may win
    {
        Rig r(4);
        r.claim(2, 1, 3);
        r.run(60000);
        CHECK(r.p.active() == 2, "2 active");
        int h0 = r.handovers;
        for (int i = 0; i < 60; i++) { r.claim(2, 3, 71, (uint16_t)(1 + i)); r.run(2000); r.claim(4, 3, 71, (uint16_t)(1 + i)); r.run(8000); } // 4 claims after 2 each time
        CHECK(r.p.active() == 2 && r.handovers == h0, "a higher instance's controller messages never take the Push from an instance that still receives claims");
        // 2 stops getting claims (disarmed); 4 keeps claiming by controller: after the busy time it takes the Push
        for (int i = 0; i < 40; i++) { r.claim(4, 3, 71, (uint16_t)(100 + i)); r.run(20000); }
        CHECK(r.p.active() == 4 && r.handovers == h0 + 1, "when the active one gets no claims any more, a controller claim of another instance takes over (once)");
    }
    // 13. P2p: a handover by a touch note is not slower than before (one confirm time), also right after turning on the old instance
    {
        Rig r(3);
        r.claim(3, 1, 0);
        r.run(60000);
        for (int i = 0; i < 20; i++) { r.claim(3, 3, 71, (uint16_t)(1 + i)); r.run(5000); }
        r.run(160000); // the owner arms track 2 (and disarms 3) and reaches for the encoder
        int h0 = r.handovers;
        r.claim(2, 1, 3);
        r.run(30000);
        CHECK(r.p.active() == 2 && r.handovers == h0 + 1, "a touch note takes over from a quiet instance");
        CHECK(r.lastLatency >= 20000 && r.lastLatency <= 26000, "and takes the confirm time (20 ms) plus at most one block");
    }
    // 14. P2p: many random fast turns (block length 1 to 11 ms, any order, bursts, repeated values, 2 or 3 armed tracks, any start): never more than one handover, the lowest armed instance ends with the Push
    {
        uint32_t seed = 12345;
        auto rnd = [&seed](uint32_t n) { seed = seed * 1664525u + 1013904223u; return (seed >> 8) % n; };
        int bad = 0, worst = 0;
        for (int run = 0; run < 400; run++) {
            int armed = 2 + (int)rnd(2);                 // instances 2..(armed+1) are armed
            Rig r(armed + 1);
            r.blockUs = 1000 + (int64_t)rnd(10000);
            int startActive = (int)rnd((uint32_t)armed + 2); // 0 nobody, 1 (never armed) .. armed+1
            if (startActive) { r.claim((uint32_t)startActive, 1, 3); r.run(60000); }
            int before = r.handovers;
            const int64_t tStart = r.t;
            std::vector<std::string> trace;
            r.p.setHandoverHook([&](uint32_t n, uint32_t o, const PushClaimInfo &, int64_t lat) { r.handovers++; char b[80]; std::snprintf(b, sizeof b, "[+%lld ms %u<-%u lat %lld]", (long long)((r.t - tStart) / 1000), n, o, (long long)lat); trace.push_back(b); });
            for (int blk = 0; blk < 200 + (int)(800000 / r.blockUs); blk++) { // each block of the host: every armed instance is processed once, at its own moment inside the block
                int n = 1 + (int)rnd(4);
                int64_t base = r.t;
                int64_t off[4] = {0, 0, 0, 0};
                for (int k = 0; k < armed; k++) off[k] = (int64_t)rnd((uint32_t)r.blockUs);
                for (int done = 0; done < armed; done++) { // in the order of the moments
                    int best = -1;
                    for (int k = 0; k < armed; k++) if (off[k] >= 0 && (best < 0 || off[k] < off[best])) best = k;
                    r.t = base + off[best];
                    r.p.poll(r.t);
                    uint32_t no = 2 + (uint32_t)best;
                    for (int m = 0; m < n; m++) r.claim(no, 3, (uint16_t)(71 + m % 3), (uint16_t)(1 + (blk + m) % 5)); // values repeat
                    off[best] = -1;
                }
                r.t = base + r.blockUs;
                r.p.poll(r.t);
            }
            r.run(200000);
            int h = r.handovers - before;
            if (h > worst) worst = h;
            if (h > 1 || r.p.active() != 2) { if (bad < 3) { printf("  run %d: armed %d, block %lld us, start %d: %d handover(s), final %u ", run, armed, (long long)r.blockUs, startActive, h, r.p.active()); for (auto &s : trace) printf("%s ", s.c_str()); printf("\n"); } bad++; }
        }
        CHECK(bad == 0, "400 random fast turns: at most one handover and the lowest armed instance (2) ends with the Push");
        printf("push_active: 400 random fast turns, worst case %d handover(s)\n", worst);
    }
    // 15. P2q: ONE touch note reaches two armed instances (1 and 2) at different moments (offsets 0, 5, 10, 20 and 30 ms, both orders, the lower or the higher number active before): the lower number ends with the Push.
    //     Handovers: at most one while the two claims are less than the confirm time (20 ms) apart. At 20 ms and more the higher instance's claim can be decided before the lower one's arrives (a take and a take-back,
    //     2 handovers); the lower one's late claim of the same message mends it at once, and the next touch of the same pair costs nothing (co-armed memory: the higher one waits 60 ms).
    {
        int offs[] = {0, 5, 10, 20, 30};
        for (int activeBefore = 1; activeBefore <= 2; activeBefore++) {
            for (int lowFirst = 0; lowFirst <= 1; lowFirst++) {
                for (int o : offs) {
                    Rig r(2);
                    r.blockUs = 1000;
                    r.claim((uint32_t)activeBefore, 1, 3);
                    r.run(500000);
                    int h0 = r.handovers;
                    auto touch = [&](int d1) {
                        uint32_t first = lowFirst ? 1 : 2, second = lowFirst ? 2 : 1;
                        r.claim(first, 1, (uint16_t)d1);
                        r.run((int64_t)o * 1000);
                        r.claim(second, 1, (uint16_t)d1);
                        r.run(300000);
                    };
                    touch(0);
                    char m[200];
                    int h = r.handovers - h0;
                    std::snprintf(m, sizeof m, "touch note offset %d ms, %s first, instance %d active before: the lower instance (1) ends with the Push", o, lowFirst ? "the lower" : "the higher", activeBefore);
                    CHECK(r.p.active() == 1 && r.pass[1] == 1 && r.pass[2] == 0, m);
                    int most = (o < 20 || lowFirst || activeBefore == 2) ? 1 : 2;
                    std::snprintf(m, sizeof m, "touch note offset %d ms, %s first, instance %d active before: at most %d handover(s) (%d seen)", o, lowFirst ? "the lower" : "the higher", activeBefore, most, h);
                    CHECK(h <= most, m);
                    int h1 = r.handovers;
                    touch(1); // the same pair again: nothing at all may change hands
                    std::snprintf(m, sizeof m, "touch note offset %d ms, %s first: the same touch again changes nothing (co-armed)", o, lowFirst ? "the lower" : "the higher");
                    if (!(r.p.active() == 1 && r.handovers == h1)) printf("  detail: active before %d, active now %u, handovers extra %d\n", activeBefore, r.p.active(), r.handovers - h1);
                    CHECK(r.p.active() == 1 && r.handovers == h1, m);
                }
            }
        }
    }
    // 16. P2q regression: with the lower instance disarmed (it receives nothing) a touch note of the higher instance takes the Push after the confirm time, as before (about 21 ms)
    {
        Rig r(2);
        r.claim(1, 1, 3);
        r.run(500000);
        r.claim(2, 1, 0); // touch note 0, only instance 2 gets it
        r.run(40000);
        CHECK(r.p.active() == 2 && r.pass[2] == 1 && r.pass[1] == 0, "lower instance disarmed: the touch note of instance 2 takes the Push");
        CHECK(r.lastLatency >= 20000 && r.lastLatency <= 26000, "and it takes the confirm time (20 ms) plus at most one block");
        // instance 1 comes back (armed, touched): the lower number takes it from the higher at once (after its own confirm time)
        r.run(500000);
        r.claim(1, 1, 5);
        r.run(40000);
        CHECK(r.p.active() == 1, "a lower instance may take the Push from a higher one at any time");
    }
    // 17. P2q: the debug lines for the log say what happened (the claims of the instance that lost the Push)
    {
        Rig r(2);
        r.claim(1, 1, 3);
        r.run(500000);
        uint64_t d0 = r.p.lastDiagSeq();
        r.claim(2, 1, 0);
        r.run(40000);
        r.run(8000);
        r.claim(1, 1, 0); // instance 1 claims the same note late
        auto d = r.p.diagSince(d0);
        bool took = false, late = false;
        for (auto &x : d) { if (x.no == 2 && x.text.find("had claimed nothing") != std::string::npos) took = true; if (x.no == 1 && x.text.find("came") != std::string::npos) late = true; }
        CHECK(took, "a debug line says that instance 1 claimed nothing before instance 2 took the Push");
        CHECK(late, "a debug line says when instance 1's late claim came");
    }
    printf(fails ? "push_active: FAILED\n" : "push_active: all passed\n");
    return fails != 0;
}
