// the plug-in's side of the link to norns-companion (stage P1): shared memory, the supervisor thread that starts and watches the program.
// What the audio thread may use: running(), epoch(), ipc(), prime(). Everything else runs on the host's main thread or on the supervisor thread.
#pragma once
#include <functional>
#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "../ipc/companion_ipc.h"
#include "launch.h"
#include "log.h"
#include "shared_info.h"

namespace companion {

class CompanionLink {
  public:
    CompanionLink(SharedInfo *info, InstanceTag *tag) : info_(info), tag_(tag) {}
    ~CompanionLink() { stop(); }

    // host main thread, at setActive(true): makes the shared memory and starts the supervisor thread. false (and the reason in the window) when it cannot even try
    bool start(uint32_t rate, uint32_t maxBlock);
    // host main thread, at terminate / destructor, or when the companion cannot be kept: ends the companion now and frees the memory
    void stop();
    // host main thread, at setActive(false): the audio thread goes silent at once; the companion is kept for kKeepSeconds and used again when the host activates with the same rate and block size
    void release();
    // host main thread, at setActive(true) when the host's process mode is OFFLINE (a freeze or an export): the plug-in sends nothing to the companion then, so a companion that is kept is simply held,
    // however long the render takes, and no companion is started for it. The next real-time start finds it again.
    void offlineHold(uint32_t rate, uint32_t maxBlock);
    // host main thread, at setProcessing(true): a companion that ended or failed (it is not kept for a deactivated plug-in) is started again; false when there was nothing to do
    bool revive();
    // host main thread, when the host gives the state AFTER the companion was started and it is not what the companion started with: the companion begins again with the right state
    // P2p: `between` (if given) runs after the old companion is stopped and before the new one starts (the number of the instance may change there)
    bool restartForState(std::function<void()> between = nullptr);
    bool started() const { return th_.joinable() && active_.load(std::memory_order_acquire); }

    bool running() const { return running_.load(std::memory_order_acquire); }
    uint32_t epoch() const { return epoch_.load(std::memory_order_acquire); }
    cipc_t *ipc() { return &ipc_; }
    uint32_t prime() const { return prime_; }
    bool active() const { return active_.load(std::memory_order_acquire); }
    bool kept() const { return released_.load(std::memory_order_acquire); }

  private:
    void loop();
    void setState(LinkState s, const std::string &text);
    void log(const std::string &line);
    bool spawn(std::string &err);
    void publishStats();
    uint32_t attachedNo_ = 0; // P2p: the number this instance had in the active-instance logic since start() (the number can change while the companion is stopped)
    uint64_t diagSeen_ = 0; // P2q: the debug lines about claims already logged
    uint64_t pushSeen_ = 0; // P2o: the handovers of the active instance already looked at (supervisor thread)
    uint64_t showSent_ = 0; // P2h: the presses of the show/hide button already handed to the companion (the supervisor thread only)
    uint64_t panicSent_ = 0; // version 15: the presses of the MIDI panic parameter already handed to the companion (the supervisor thread only)
    void logTrouble(double secs);
    void logMidiSummary(double secs);
    void logDevices(double secs);
    void publishSnapshot(); // P2c: the snapshot of the settings, from the companion
    void publishLiveMap();  // version 13: LIVE MAP (map text, touch requests, answers)
    uint64_t lmapSeq_ = 0, lmTouchSeen_ = 0, panicTouchSeen_ = 0;
    void publishDevices(); // P2b: the choice (project record) and the window lines about real grids and arcs, from the companion

    SharedInfo *info_;
    InstanceTag *tag_;
    cipc_t ipc_{};
    std::thread th_;
    void teardownInLoop(const std::string &text);
    std::atomic<bool> stopReq_{false}, running_{false}, active_{false}, released_{false}, loopDone_{false}, forceReport_{false};
    std::atomic<int64_t> releasedAtMs_{0}, holdSinceMs_{0};
    std::atomic<bool> offlineHold_{false};
    std::atomic<uint32_t> epoch_{0};
    uint32_t prime_ = 512, rate_ = 48000, maxBlock_ = 512;
    std::string memName_, exe_;
    Proc proc_;
    int restarts_ = 0;
    // what the supervisor remembers to say why something happened (fix round 3)
    uint64_t lastUnder_ = 0, lastDrop_ = 0, hbSeen_ = 0, sumMidi_[8] = {0};
    int64_t lastTroubleMs_ = 0, hbAtMs_ = 0, lastSummaryMs_ = 0, lastDevMs_ = 0;
    uint64_t snapSeq_ = 0;
    int64_t spawnedAtMs_ = 0;
    std::vector<int64_t> exit42At_; // P2c: when norns asked for a restart (exit code 42), to stop a loop
    uint64_t devRecSeq_ = 0, devTextSeq_ = 0; // P2b: the sequence numbers of the last device texts taken
    uint64_t devSeen_[7] = {0}; // P2a: the device numbers of the last log line
};

} // namespace companion
