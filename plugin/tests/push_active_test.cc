// P2o: the "active instance" for the Push (PushActive): who may read the Push's own MIDI port. Pure logic with a virtual clock.
//   g++ -std=c++17 -O1 -Wall -Wextra -Iplugin/src plugin/tests/push_active_test.cc -o /tmp/push_active_test && /tmp/push_active_test
#include <cstdio>
#include <map>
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
        s.claim(2, 1, 5);
        s.run(60000);
        CHECK(s.p.active() == 2, "1 disarmed, 2 touched alone: 2 active");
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
    printf(fails ? "push_active: FAILED\n" : "push_active: all passed\n");
    return fails != 0;
}
