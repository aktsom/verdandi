// the plug-in's side of the link to norns-companion (stage P1): shared memory, the supervisor thread that starts and watches the program.
// What the audio thread may use: running(), epoch(), ipc(), prime(). Everything else runs on the host's main thread or on the supervisor thread.
#pragma once
#include <atomic>
#include <string>
#include <thread>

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

    SharedInfo *info_;
    InstanceTag *tag_;
    cipc_t ipc_{};
    std::thread th_;
    void teardownInLoop(const std::string &text);
    std::atomic<bool> stopReq_{false}, running_{false}, active_{false}, released_{false}, loopDone_{false}, forceReport_{false};
    std::atomic<int64_t> releasedAtMs_{0};
    std::atomic<uint32_t> epoch_{0};
    uint32_t prime_ = 512, rate_ = 48000, maxBlock_ = 512;
    std::string memName_, exe_;
    Proc proc_;
    int restarts_ = 0;
};

} // namespace companion
