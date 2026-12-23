// P2p: the number of an instance ("Verdandi plug-in 2", "Instance 2", the tag [#2] in the log, the lowest-number-wins rule of the Push). Pure logic, no host calls: tested in plugin/tests/instance_numbers_test.cc.
//
// Before P2p the number was a counter of the process that only went up (every plug-in object the host made counted, also the ones it threw away), so the same three plug-ins were 2, 3, 4 and, after save and reopen, 8, 9, 10.
// Now: a new instance takes the LOWEST FREE number among the instances that exist in this process (this host session); a number that was freed (instance deleted) is used again; a fresh project begins at 1, 2, 3.
// The number is saved in the project's state of the instance and comes back unchanged. When the state is loaded:
//   * the saved number is free, or is only held provisionally by an instance whose own state has not come yet (the host made all plug-ins first and loads their states one after the other): the instance takes it,
//     and the provisional holder gets the lowest free number (it will take its own saved number when its state comes);
//   * the saved number is held by an instance that is settled (state loaded, saved, or its companion started: a duplicated or pasted instance has the number of the original): the instance gets the lowest free number;
//   * no saved number (a project of an older build): the instance keeps the lowest free number it got when it was made (the order the host loads the instances in), and the next save writes it.
// An instance that is settled keeps its number when a second state arrives that says another number (it is not renumbered under a running companion for nothing).
#pragma once
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>

namespace companion {

class InstanceNumbers {
  public:
    using Id = uint64_t;
    using Apply = std::function<void(uint32_t)>; // told the new number of an instance that was renumbered by someone else's state (only ever an instance that is not settled)

    // a new instance (the lowest free number). `apply` is called when another instance's state takes this one's number away. pinnedNo != 0: the number is forced (CI: a second host program) and never changes.
    Id add(Apply apply, uint32_t &noOut, uint32_t pinnedNo = 0) {
        std::lock_guard<std::mutex> g(m_);
        Id id = ++next_;
        Entry e;
        e.apply = std::move(apply);
        e.pinned = pinnedNo != 0;
        e.no = pinnedNo ? pinnedNo : lowestFree(0);
        e.settled = e.pinned;
        items_[id] = std::move(e);
        noOut = items_[id].no;
        return id;
    }
    // the instance is gone: its number is free again
    void release(Id id) {
        std::lock_guard<std::mutex> g(m_);
        items_.erase(id);
    }
    // the number is in use for good (the project holds it, or the companion runs with it): nobody takes it away any more
    void settle(Id id) {
        std::lock_guard<std::mutex> g(m_);
        auto it = items_.find(id);
        if (it != items_.end()) it->second.settled = true;
    }
    uint32_t number(Id id) const {
        std::lock_guard<std::mutex> g(m_);
        auto it = items_.find(id);
        return it == items_.end() ? 0 : it->second.no;
    }
    // the instance's state came with `saved` (0 = the state has no number): returns the number it has now (the caller applies it to itself; the others that had to move were told through `apply`)
    uint32_t restore(Id id, uint32_t saved) {
        std::lock_guard<std::mutex> g(m_);
        auto it = items_.find(id);
        if (it == items_.end()) return 0;
        Entry &me = it->second;
        if (me.pinned) { me.settled = true; return me.no; }
        const bool wasSettled = me.settled;
        me.settled = true;
        if (saved == 0 || saved == me.no) return me.no;
        if (wasSettled) return me.no; // a second state for an instance that already runs: it keeps its number
        Id other = 0;
        for (auto &kv : items_) if (kv.first != id && kv.second.no == saved) { other = kv.first; break; }
        if (other == 0) { me.no = saved; return me.no; }
        Entry &o = items_[other];
        if (!o.settled && !o.pinned) { // only provisional: it gets another number, this instance takes its saved one
            me.no = 0; // (its own number is free while the other one looks for the lowest)
            uint32_t on = lowestFree(saved);
            o.no = on;
            me.no = saved;
            if (o.apply) o.apply(on);
            return me.no;
        }
        // held by a settled instance (a duplicate or a paste): the lowest free number
        uint32_t keep = me.no;
        me.no = 0;
        uint32_t n = lowestFree(0);
        me.no = n < keep ? n : keep; // never a higher number than the one it has
        return me.no;
    }

  private:
    struct Entry {
        uint32_t no = 0;
        bool settled = false, pinned = false;
        Apply apply;
    };
    // the lowest number >= 1 that no instance has (and is not `avoid`)
    uint32_t lowestFree(uint32_t avoid) const {
        for (uint32_t n = 1;; n++) {
            if (n == avoid) continue;
            bool used = false;
            for (auto &kv : items_) if (kv.second.no == n) { used = true; break; }
            if (!used) return n;
        }
    }
    mutable std::mutex m_;
    std::map<Id, Entry> items_;
    Id next_ = 0;
};

inline InstanceNumbers &instanceNumbers() {
    static InstanceNumbers n;
    return n;
}

} // namespace companion
