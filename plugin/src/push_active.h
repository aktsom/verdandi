// P2o: which instance of the plug-in is the "active instance" for the Push? Pure logic, no host calls, no clock of its own (the caller gives the time): tested in plugin/tests/push_active_test.cc.
//
// The rule in one line: the Push controls the Verdandi track that is armed (or on Monitor In) and that the owner touched the Push for.
//  * Every instance whose DEVICE is a Push port reads that port directly (smooth values). Only the ACTIVE instance lets the Push's messages through; the others hold them for a moment and then drop them (the gate is in the
//    companion's MIDI port, midi_port.cc). An instance with DEVICE on "Verdandi host" or on another port is never gated: the companion says "I read a Push port" (reader) only when it has one open.
//  * Live's route only decides WHICH instance is active: a "claim" is a note on/off or a controller that Live handed to an instance (the host feed). Live hands the Push's messages only to the tracks that are routed
//    from the Push's port and armed (Monitor Auto) or on Monitor In. A claim is "the owner touched the Push for this track".
//  * Before the first claim nobody is active and nobody is gated (as in P2m). A single instance can never be held back: it is the active one or nobody is. Gating starts with the first claim that was confirmed
//    from an instance that reads the Push port, and ends again (everybody reads) when the active instance goes away or stops reading the Push port.
//  * A claim of an instance that is not the active one takes effect after a short confirm time (20 ms, or twice the host block when that is longer, at most 120 ms): the instances that are routed the same
//    message (several armed tracks) claim it within one host cycle, and the lowest instance number of those wins (the active one stays if it is among them and is the lowest). So several armed tracks give one
//    stable active instance and no flapping; the confirm time is the price. A claim of the active instance itself costs nothing (two atomics).
//  * Nothing armed: no claims, the last active instance keeps the Push.
#pragma once
#include <algorithm>
#include <atomic>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <string>
#include <vector>

namespace companion {

// what the claiming message was (for the log line and the window)
struct PushClaimInfo {
    uint8_t kind = 0;  // 1 note on, 2 note off, 3 controller
    uint16_t d1 = 0;   // note or controller number
};

inline uint64_t pushClaimKey(uint8_t kind, uint8_t ch, uint16_t d1, uint16_t d2) { return (uint64_t)kind | ((uint64_t)ch << 8) | ((uint64_t)d1 << 16) | ((uint64_t)d2 << 32); }

class PushActive {
  public:
    static constexpr int64_t kConfirmMinUs = 20000, kConfirmMaxUs = 120000, kGroupUs = 50000;
    static constexpr int64_t kBusyUs = 150000, kHoldOffUs = 300000;
    static constexpr int64_t kCoArmedUs = 2000000, kCoArmedConfirmUs = 60000; // P2q: two instances that were seen getting the same message (both armed) within the last 2 s: a higher one waits 60 ms before it may take the Push from the lower one // P2p: "still receiving claims", and the hold-off after a handover (see claim())
    using Sink = std::function<void(bool pass)>;
    // called (under the lock, keep it short) for every handover: the new active instance (0 = nobody: gating ended), the one before, what claimed, microseconds from the first claim to the flags
    using HandoverFn = std::function<void(uint32_t newNo, uint32_t oldNo, const PushClaimInfo &info, int64_t latencyUs)>;

    void setHandoverHook(HandoverFn f) { std::lock_guard<std::mutex> g(m_); hook_ = std::move(f); }

    // an instance has a companion (shared memory): the sink writes "may read the Push" into it. The current value is written at once.
    void attach(uint32_t no, Sink sink) {
        std::lock_guard<std::mutex> g(m_);
        Member &m = members_[no];
        m.sink = std::move(sink);
        m.last = -1;
        applyOne(no, m);
    }
    // before that memory goes: after this call the sink is never used again
    void detach(uint32_t no) {
        std::lock_guard<std::mutex> g(m_);
        auto it = members_.find(no);
        if (it == members_.end()) return;
        it->second.sink = nullptr;
    }
    // the instance is gone for good
    void remove(uint32_t no) {
        std::lock_guard<std::mutex> g(m_);
        members_.erase(no);
        if (pendingActive_) { pend_.members.erase(no); if (pend_.members.empty()) clearPending(); }
        if (active_ == no) setActive(0, PushClaimInfo(), 0, 0);
        else applyAll();
    }
    // the companion of this instance has / has no Push port open for reading (what DEVICE says, seen from the port)
    void setReader(uint32_t no, bool reader) {
        std::lock_guard<std::mutex> g(m_);
        Member &m = members_[no];
        if (m.reader == reader) return;
        m.reader = reader;
        if (!reader && active_ == no) setActive(0, PushClaimInfo(), 0, 0);
        else applyAll();
    }
    bool reader(uint32_t no) const { std::lock_guard<std::mutex> g(m_); auto it = members_.find(no); return it != members_.end() && it->second.reader; }

    // the host handed message `key` to instance `no` at time nowUs (any steady clock, microseconds); blockUs = the host block in microseconds. Audio thread.
    // P2p: the rules, in this order (A = the active instance):
    //   * A's own claims decide nothing, they only keep A "busy" (it still receives claims, so it is armed or on Monitor In).
    //   * A higher-numbered instance cannot take the Push from A by CONTROLLER messages while A is busy (a claim of A within the last 150 ms) or within the hold-off (300 ms) after the last handover.
    //     (Two armed tracks get the same encoder stream; the one with the higher number only looks like a newcomer when its block runs first.)
    //   * A note (the touch note, a pad) of a higher instance is a tie when A got the same note a moment ago (A stays); otherwise it waits the confirm time and takes over unless A claims during that time.
    //   * A lower-numbered instance may take the Push at any time (also in the hold-off): it waits the same confirm time (so that all instances that claim in that time are decided together: one handover, not one per instance). The lowest number always ends up with it.
    //   * Whoever claims during a confirm time belongs to the group; the lowest number of the group wins. A decision is one handover (one log line), never one per message.
    void claim(uint32_t no, uint64_t key, const PushClaimInfo &info, int64_t nowUs, int64_t blockUs) {
        if (activeA_.load(std::memory_order_acquire) == no && !pendingA_.load(std::memory_order_acquire)) { // the active instance's own claim: nothing to decide, only remembered
            lastInfoA_.store((uint32_t)info.kind << 16 | info.d1, std::memory_order_relaxed);
            lastKeyA_.store(key, std::memory_order_relaxed);
            lastUsA_.store(nowUs, std::memory_order_release);
            return;
        }
        std::lock_guard<std::mutex> g(m_);
        auto mi = members_.find(no);
        if (mi == members_.end() || !mi->second.reader) return; // an instance that does not read the Push port takes no part
        resolveDue(nowUs);
        if (active_ == no) { // the active instance claims while a decision waits: it takes part in the tie
            lastInfoA_.store((uint32_t)info.kind << 16 | info.d1, std::memory_order_relaxed);
            lastKeyA_.store(key, std::memory_order_relaxed);
            lastUsA_.store(nowUs, std::memory_order_release);
            if (pendingActive_) pend_.members.insert(no);
            return;
        }
        const bool ctl = info.kind == 3;
        if (lateWatchNo_ == no && lateWatchNew_ != 0 && nowUs - lateWatchAtUs_ <= 2000000) { // P2q: the instance that just lost the Push claims: when, and what (for the log)
            char b[220];
            std::snprintf(b, sizeof b, "debug: this instance's claim (%s %u) came %.1f ms after instance %u's first message and %.1f ms after instance %u got the Push", info.kind == 3 ? "controller" : info.kind == 1 ? "note on" : "note off", (unsigned)info.d1, (nowUs - lateWatchFirstUs_) / 1000.0, lateWatchNew_, (nowUs - lateWatchAtUs_) / 1000.0, lateWatchNew_);
            addDiag(no, b);
            lateWatchNo_ = 0;
        }
        if (!pendingActive_ && active_ != 0) {
            const bool sameMsg = lastKeyA_.load(std::memory_order_relaxed) == key && nowUs - lastUsA_.load(std::memory_order_acquire) <= kGroupUs;
            if (no > active_) {
                // a higher instance never takes the Push from one that still receives claims (a claim within the last 150 ms: a note as well as a controller), nor in the hold-off by controller messages
                if (nowUs - lastUsA_.load(std::memory_order_acquire) <= kBusyUs || (ctl && nowUs - activeSinceUs_ <= kHoldOffUs)) { if (sameMsg) markCoArmed(active_, no, nowUs); return; }
                if (sameMsg) { markCoArmed(active_, no, nowUs); return; } // the same message was just handed to the lower active instance: a tie, the active one stays
            } else if (sameMsg) {
                markCoArmed(no, active_, nowUs); // a lower instance gets the very message the higher active one just got: both are armed (the lower one takes over below, after the confirm time)
            }
            // the same message as one that was handed to an instance that took over a moment ago, and this one is lower: it was a tie that came late
            if (lastGroupKey_ == key && lastGroupUs_ != 0 && nowUs - lastGroupUs_ <= kGroupUs) {
                if (no < active_) { markCoArmed(no, active_, nowUs); setActive(no, info, nowUs, nowUs - lastGroupUs_); }
                return;
            }
        }
        if (pendingActive_) { pend_.members.insert(no); return; } // a decision waits: this one is in the group (the lowest of the group wins)
        pendingActive_ = true;
        pendingA_.store(true, std::memory_order_release);
        pend_.key = key;
        pend_.info = info;
        pend_.firstUs = nowUs;
        int64_t c = (std::min)(kConfirmMaxUs, (std::max)(kConfirmMinUs, 2 * blockUs));
        pend_.coArmed = active_ != 0 && no > active_ && isCoArmed(active_, no, nowUs);
        if (pend_.coArmed) c = (std::max)(c, kCoArmedConfirmUs); // seen getting the same messages as the lower active instance: wait for its claim a bit longer
        pend_.deadlineUs = nowUs + c;
        pend_.members.clear();
        pend_.members.insert(no);
    }

    // every block of every instance (cheap when nothing waits): a waiting claim whose confirm time is over is decided
    void poll(int64_t nowUs) {
        if (!pendingA_.load(std::memory_order_acquire)) return;
        std::lock_guard<std::mutex> g(m_);
        resolveDue(nowUs);
    }

    // the handovers after number `seq` (oldest first), for the logs of the instances (supervisor threads)
    struct Handover { uint64_t seq = 0; uint32_t no = 0, old = 0; PushClaimInfo info; int64_t latencyUs = 0, atUs = 0; int64_t oldLastClaimAgeUs = -1; PushClaimInfo oldLastInfo; bool coArmed = false; };
    // P2q: debug lines for the log of instance `no` (what the claims of the instances looked like around a handover)
    struct Diag { uint64_t seq = 0; uint32_t no = 0; std::string text; };
    std::vector<Diag> diagSince(uint64_t seq) const {
        std::lock_guard<std::mutex> g(m_);
        std::vector<Diag> r;
        for (auto &d : diag_) if (d.seq > seq) r.push_back(d);
        return r;
    }
    uint64_t lastDiagSeq() const { std::lock_guard<std::mutex> g(m_); return diagSeq_; }
    std::vector<Handover> handoversSince(uint64_t seq) const {
        std::lock_guard<std::mutex> g(m_);
        std::vector<Handover> r;
        for (auto &h : log_) if (h.seq > seq) r.push_back(h);
        return r;
    }
    uint64_t lastSeq() const { std::lock_guard<std::mutex> g(m_); return seq_; }
    // 0 = nobody is active (nobody is gated)
    uint32_t active() const { return activeA_.load(std::memory_order_acquire); }
    // may this instance read the Push's port now?
    bool passes(uint32_t no) const {
        uint32_t a = active();
        return a == 0 || a == no;
    }
    bool pending() const { return pendingA_.load(std::memory_order_acquire); }

  private:
    struct Member {
        Sink sink;
        bool reader = false;
        int last = -1;
    };
    struct Pending {
        uint64_t key = 0;
        PushClaimInfo info;
        int64_t firstUs = 0, deadlineUs = 0;
        std::set<uint32_t> members;
        bool coArmed = false;
    };
    static uint64_t pairKey(uint32_t lo, uint32_t hi) { return (uint64_t)lo << 32 | hi; }
    void markCoArmed(uint32_t lo, uint32_t hi, int64_t nowUs) { if (lo && hi && lo != hi) coArmed_[pairKey((std::min)(lo, hi), (std::max)(lo, hi))] = nowUs; }
    bool isCoArmed(uint32_t a, uint32_t b, int64_t nowUs) const {
        auto it = coArmed_.find(pairKey((std::min)(a, b), (std::max)(a, b)));
        return it != coArmed_.end() && nowUs - it->second <= kCoArmedUs;
    }
    void addDiag(uint32_t no, const std::string &text) {
        Diag d;
        d.seq = ++diagSeq_;
        d.no = no;
        d.text = text;
        diag_.push_back(d);
        if (diag_.size() > 32) diag_.pop_front();
    }
    void clearPending() { pendingActive_ = false; pendingA_.store(false, std::memory_order_release); pend_ = Pending(); }
    void applyOne(uint32_t no, Member &m) {
        int want = (active_ == 0 || active_ == no || !m.reader) ? 1 : 0;
        if (m.sink && want != m.last) {
            m.sink(want != 0);
            m.last = want;
        }
    }
    void applyAll() {
        for (auto &kv : members_) applyOne(kv.first, kv.second);
    }
    void setActive(uint32_t no, const PushClaimInfo &info, int64_t nowUs, int64_t latencyUs) {
        uint32_t old = active_;
        if (old == no) return;
        active_ = no;
        activeSinceUs_ = nowUs;
        lastUsA_.store(nowUs, std::memory_order_release);
        activeA_.store(no, std::memory_order_release);
        applyAll();
        Handover h;
        h.no = no; h.old = old; h.info = info; h.latencyUs = latencyUs; h.atUs = nowUs;
        h.oldLastClaimAgeUs = extra_.oldLastClaimAgeUs; h.oldLastInfo = extra_.oldLastInfo; h.coArmed = extra_.coArmed;
        extra_ = Handover();
        h.seq = ++seq_;
        log_.push_back(h);
        if (log_.size() > 16) log_.pop_front();
        if (hook_) hook_(no, old, info, latencyUs);
    }
    void resolveDue(int64_t nowUs) {
        if (pendingActive_ && nowUs >= pend_.deadlineUs) resolveNow(nowUs);
    }
    void resolveNow(int64_t nowUs) {
        if (!pendingActive_) return;
        uint32_t winner = *pend_.members.begin(); // the lowest number
        PushClaimInfo info = pend_.info;
        int64_t first = pend_.firstUs;
        uint64_t key = pend_.key;
        const uint32_t old = active_;
        // (the old active instance also claimed if it got the very same message just before the first claim of the group)
        const bool oldClaimed = old != 0 && (pend_.members.count(old) != 0 || (lastKeyA_.load(std::memory_order_relaxed) == pend_.key && pend_.firstUs - lastUsA_.load(std::memory_order_acquire) <= kGroupUs && lastUsA_.load(std::memory_order_acquire) <= pend_.firstUs));
        std::set<uint32_t> group = pend_.members;
        const bool co = pend_.coArmed;
        // what the old active instance's claims looked like (for the log): its last claim before this one, and what it was
        const int64_t oldLast = lastUsA_.load(std::memory_order_acquire);
        const uint32_t oi = lastInfoA_.load(std::memory_order_relaxed);
        clearPending();
        lastGroupKey_ = key;
        lastGroupUs_ = first;
        lastKeyA_.store(key, std::memory_order_relaxed);
        lastUsA_.store(first, std::memory_order_release);
        for (uint32_t a : group) for (uint32_t b : group) if (a < b) markCoArmed(a, b, nowUs); // they got the same message together: both armed
        if (winner != old) {
            extra_.oldLastClaimAgeUs = old && !oldClaimed ? first - oldLast : -1;
            extra_.oldLastInfo.kind = (uint8_t)(oi >> 16);
            extra_.oldLastInfo.d1 = (uint16_t)(oi & 0xffff);
            extra_.coArmed = co;
            if (old && !oldClaimed) {
                if (winner > old) { // a higher instance took the Push from a lower one that did not claim in the confirm time: watch for its claim (the debug line says when it comes)
                    lateWatchNo_ = old; lateWatchNew_ = winner; lateWatchAtUs_ = nowUs; lateWatchFirstUs_ = first;
                    char b[240];
                    std::snprintf(b, sizeof b, "debug: instance %u took the Push from instance %u: instance %u had claimed nothing in the %.1f ms after instance %u's first message (its last claim before was %.0f ms earlier)", winner, old, old, (nowUs - first) / 1000.0, winner, (first - oldLast) / 1000.0);
                    addDiag(winner, b);
                }
                coArmed_.erase(pairKey((std::min)(old, winner), (std::max)(old, winner))); // taken without a tie: the two are not both armed (any more)
            }
            setActive(winner, info, nowUs, nowUs - first);
        }
    }

    mutable std::mutex m_;
    std::map<uint32_t, Member> members_;
    uint32_t active_ = 0;
    std::atomic<uint32_t> activeA_{0};
    std::atomic<bool> pendingA_{false};
    bool pendingActive_ = false;
    Pending pend_;
    std::atomic<uint64_t> lastKeyA_{0};
    std::atomic<int64_t> lastUsA_{0};
    uint64_t lastGroupKey_ = 0;
    int64_t lastGroupUs_ = 0;
    int64_t activeSinceUs_ = 0;
    std::map<uint64_t, int64_t> coArmed_;
    std::atomic<uint32_t> lastInfoA_{0};
    uint32_t lateWatchNo_ = 0, lateWatchNew_ = 0;
    int64_t lateWatchAtUs_ = 0, lateWatchFirstUs_ = 0;
    Handover extra_;
    std::deque<Diag> diag_;
    uint64_t diagSeq_ = 0;
    HandoverFn hook_;
    std::deque<Handover> log_;
    uint64_t seq_ = 0;
};

// one per process: all instances of the plug-in in one host share it
inline PushActive &pushActive() {
    static PushActive p;
    return p;
}

} // namespace companion
