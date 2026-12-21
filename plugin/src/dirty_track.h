// P2m: when does the plug-in tell the host "my state changed, the project needs saving"? Only when the settings snapshot of this instance (the part the project keeps, without the places of the windows)
// differs from what the host last saved or loaded, and not while the companion is still starting (the snapshots of the first seconds settle: the project's params are applied, files are rewritten in their
// own order): those only move the baseline. A raised cross is not raised again until the host has saved (getState) or loaded (setState). Pure logic, no host calls: tested in plugin/tests/dirty_track_test.cc.
#pragma once
#include <cstdint>
#include <mutex>
#include <string>

#include "snap_text.h"

namespace companion {

class DirtyTracker {
  public:
    static constexpr int64_t kSettleMs = 30000; // after the companion started
    // the companion was (re)started at this time: its first snapshots only set the baseline
    void companionStarted(int64_t nowMs) { std::lock_guard<std::mutex> g(m_); settleUntil_ = nowMs + kSettleMs; }
    // the host saved (getState) or loaded (setState) this snapshot: it is what the project holds
    void baseline(const std::string &snap) { std::lock_guard<std::mutex> g(m_); base_ = dirtyView(snap); raised_ = false; }
    // a snapshot came from the companion: true = tell the host now (once)
    bool onSnapshot(const std::string &snap, int64_t nowMs) {
        std::lock_guard<std::mutex> g(m_);
        std::string v = dirtyView(snap);
        if (nowMs < settleUntil_) { base_ = v; return false; }
        if (raised_ || v == base_) return false;
        raised_ = true;
        return true;
    }
    bool raised() const { std::lock_guard<std::mutex> g(m_); return raised_; }

  private:
    mutable std::mutex m_;
    std::string base_;
    bool raised_ = false;
    int64_t settleUntil_ = 0;
};

} // namespace companion
