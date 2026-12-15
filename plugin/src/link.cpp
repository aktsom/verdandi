#include "link.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <random>

#include "companion_config.h"
#include "version.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <unistd.h>
#endif

namespace companion {

namespace {
constexpr int kReadySeconds = 90;       // sclang compiles its class library and scsynth boots: it takes a while on a cold start
constexpr int kBeatStallSeconds = 6;    // the companion's heartbeat stops this long: it is stuck
constexpr int kMaxRestarts = 1;         // one automatic restart after a crash, then the window says why and waits

uint32_t pidNow() {
#ifdef _WIN32
    return (uint32_t)GetCurrentProcessId();
#else
    return (uint32_t)getpid();
#endif
}
} // namespace

void CompanionLink::log(const std::string &line) { logText(tag_, "companion: " + line); }

void CompanionLink::setState(LinkState s, const std::string &text) {
    info_->setLinkText(text.c_str());
    info_->linkState.store(s, std::memory_order_release);
    log(text);
}

namespace {
// how long a deactivated companion is kept (tests shorten it with VERDANDI_COMPANION_KEEP_SECONDS; the plug-in's own C runtime has its own copy of the environment: ask Windows)
int keepSeconds() {
    int v = 0;
#ifdef _WIN32
    char b[16];
    if (GetEnvironmentVariableA("VERDANDI_COMPANION_KEEP_SECONDS", b, sizeof b) > 0) v = std::atoi(b);
#else
    if (const char *e = std::getenv("VERDANDI_COMPANION_KEEP_SECONDS")) v = std::atoi(e);
#endif
    return v > 0 ? v : kKeepSeconds;
}
int64_t nowMs() { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count(); }
} // namespace

bool CompanionLink::start(uint32_t rate, uint32_t maxBlock) {
    if (th_.joinable()) {
        if (released_.load() && !loopDone_.load() && rate == rate_ && maxBlock == maxBlock_) {
            // the host deactivated and activates again (Ableton does that while it loads a set): the same Verdandi goes on, no new start
            log("the host activated the plug-in again: the companion that was kept is used again");
            epoch_.fetch_add(1, std::memory_order_acq_rel); // the audio thread begins again (empty FIFO, priming)
            active_.store(true, std::memory_order_release);
            forceReport_.store(true);
            released_.store(false, std::memory_order_release);
            return true;
        }
        stop();
    }
    loopDone_.store(false);
    released_.store(false);
    rate_ = rate;
    maxBlock_ = maxBlock;
    // the latency the plug-in tells the host: two host blocks, between 512 and 2048 frames
    uint32_t p = 2 * maxBlock;
    if (p < 512) p = 512;
    if (p > 2048) p = 2048;
    prime_ = p;
    info_->latencyFrames.store(prime_);
    info_->linkRestarts.store(0);
    restarts_ = 0;
    stopReq_.store(false);
    running_.store(false);
    char name[96];
    uint32_t inst = info_->instanceNo.load();
    std::snprintf(name, sizeof name, "VerdandiCompanion-%u-%u", pidNow(), inst);
    memName_ = name;
    if (cipc_host_create(&ipc_, name, inst, info_->instanceId.load(), rate, maxBlock, 0) != 0) {
        setState(kLinkFailed, "cannot make the shared memory for the companion");
        return false;
    }
    cipc_store(&ipc_.sh->plugin_pid, pidNow());
    active_.store(true, std::memory_order_release);
    setState(kLinkStarting, "starting Verdandi ...");
    th_ = std::thread([this] { loop(); });
    return true;
}

void CompanionLink::stop() {
    if (!active_.load() && !th_.joinable()) return;
    stopReq_.store(true);
    if (ipc_.sh) {
        cipc_store(&ipc_.sh->plug_stop, 1);
        cipc_signal(&ipc_);
    }
    if (th_.joinable()) th_.join();
    running_.store(false, std::memory_order_release);
    active_.store(false, std::memory_order_release);
    released_.store(false);
    loopDone_.store(false);
    if (proc_.valid()) {
        // the companion saw plug_stop and ends by itself: a short wait, then it is ended
        for (int i = 0; i < 30; i++) {
            int code = 0;
            if (!procAlive(proc_, &code)) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        int code = 0;
        if (procAlive(proc_, &code)) {
            log("it did not end by itself: ended by force");
            procKill(proc_);
        }
        procClose(proc_);
    }
    if (ipc_.sh) cipc_close(&ipc_);
    ipc_ = cipc_t{};
    info_->linkState.store(kLinkStopped);
    info_->setLinkText("Verdandi stopped");
}

void CompanionLink::release() {
    if (!th_.joinable() || loopDone_.load()) {
        stop();
        return;
    }
    active_.store(false, std::memory_order_release);
    running_.store(false, std::memory_order_release); // the audio thread outputs silence and sends no more blocks
    releasedAtMs_.store(nowMs());
    released_.store(true, std::memory_order_release);
    log("the host deactivated the plug-in: the companion is kept for " + std::to_string(keepSeconds()) + " s (used again if the host activates it again, ended after that)");
}

// ends the companion from the supervisor thread (nobody activated the plug-in again within the keep time)
void CompanionLink::teardownInLoop(const std::string &text) {
    if (ipc_.sh) {
        cipc_store(&ipc_.sh->plug_stop, 1);
        cipc_signal(&ipc_);
    }
    for (int i = 0; i < 50 && proc_.valid(); i++) {
        int code = 0;
        if (!procAlive(proc_, &code)) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    int code = 0;
    if (proc_.valid() && procAlive(proc_, &code)) {
        log("it did not end by itself: ended by force");
        procKill(proc_);
    }
    procClose(proc_);
    info_->linkState.store(kLinkStopped);
    info_->setLinkText(text.c_str());
    log(text);
}

bool CompanionLink::spawn(std::string &err) {
    std::string why;
    std::string dir = findRuntimeDir(why);
    if (dir.empty()) {
        err = why;
        return false;
    }
    exe_ = companionExe(dir);
    char ids[32], ino[16], rate[16], blk[16], pb[16], ppid[16];
    std::snprintf(ids, sizeof ids, "%08x", info_->instanceId.load());
    std::snprintf(ino, sizeof ino, "%u", info_->instanceNo.load());
    std::snprintf(rate, sizeof rate, "%u", rate_);
    std::snprintf(blk, sizeof blk, "%u", maxBlock_);
    std::snprintf(pb, sizeof pb, "%u", 20000u + 16u * (info_->instanceNo.load() % 1000u));
    std::snprintf(ppid, sizeof ppid, "%u", pidNow());
    std::vector<std::string> args = {"--companion", memName_, "--instance", ino, "--id", ids, "--rate", rate, "--max-block", blk, "--port-base", pb, "--plugin-pid", ppid};
    // clean the rings (the audio thread does not send while running() is false)
    cipc_shared *s = ipc_.sh;
    cipc_store(&s->comp_state, CIPC_ST_NONE);
    cipc_store(&s->desc_r, cipc_load(&s->desc_w));
    cipc_store(&s->midi_r, cipc_load(&s->midi_w));
    s->comp_text[0] = 0;
    if (!launchProgram(exe_, args, proc_, err)) return false;
    log("started " + exe_ + " (instance " + ino + ", ports from " + pb + ")");
    return true;
}

void CompanionLink::publishStats() {
    cipc_shared *s = ipc_.sh;
    if (!s) return;
    info_->linkUnderruns.store(cipc_load(&s->plug_underruns), std::memory_order_relaxed);
    info_->linkDropped.store(cipc_load(&s->plug_dropped_blocks), std::memory_order_relaxed);
    info_->linkCompBlocks.store(cipc_load(&s->comp_blocks), std::memory_order_relaxed);
    info_->linkCompMidi.store(cipc_load(&s->comp_midi_in), std::memory_order_relaxed);
    info_->linkMidiLost.store(cipc_load(&s->comp_midi_dropped), std::memory_order_relaxed);
    info_->engineFrames.store((uint32_t)cipc_load(&s->comp_engine_frames), std::memory_order_relaxed);
    info_->compTempo.store(s->obs_tempo, std::memory_order_relaxed);
    info_->compPpq.store(s->obs_ppq, std::memory_order_relaxed);
    info_->compFlags.store(cipc_load(&s->obs_flags), std::memory_order_relaxed);
    info_->compLastMidi.store(cipc_load(&s->obs_last_midi), std::memory_order_relaxed);
    info_->compJumps.store(cipc_load(&s->obs_jumps), std::memory_order_relaxed);
    info_->linkCompPid.store(cipc_load(&s->comp_pid), std::memory_order_relaxed);
}

void CompanionLink::loop() {
    using clock = std::chrono::steady_clock;
    struct Done { // every way out of this thread says so (start() looks at it)
        std::atomic<bool> &f;
        ~Done() { f.store(true, std::memory_order_release); }
    } done{loopDone_};
    std::string err;
    clock::time_point t0 = clock::now();
    if (!spawn(err)) {
        setState(kLinkFailed, "Verdandi did not start: " + err);
        return;
    }
    uint64_t lastBeat = 0;
    clock::time_point lastBeatAt = clock::now();
    int32_t shown = -1;          // the LinkState the window shows now (the one the engine state asks for)
    std::string shownEngine;     // the engine's last words that were shown
    double normsUpAt = 0;        // seconds until the companion's pump was ready
    while (!stopReq_.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (stopReq_.load()) break;
        cipc_shared *s = ipc_.sh;
        cipc_add(&s->plug_heartbeat, 1); // "the DAW is alive": the companion ends by itself when this stops
        publishStats();
        double secs = std::chrono::duration<double>(clock::now() - t0).count();
        if (released_.load(std::memory_order_acquire)) {
            // deactivated: kept for a while, then ended
            if (nowMs() - releasedAtMs_.load() > (int64_t)keepSeconds() * 1000) {
                teardownInLoop("Verdandi stopped (the host did not activate the plug-in again within " + std::to_string(keepSeconds()) + " s)");
                return;
            }
        }
        int32_t st = info_->linkState.load();
        if (st == kLinkStarting || st == kLinkEngineStarting) info_->linkSeconds.store((uint32_t)secs);

        int code = 0;
        if (!procAlive(proc_, &code)) {
            running_.store(false, std::memory_order_release);
            std::string last = s->comp_text;
            std::string why = "the companion program ended (exit code " + std::to_string(code) + ")" + (last.empty() ? "" : ": " + last);
            procClose(proc_);
            if (released_.load()) { // nobody uses it right now: it is started again when the host activates the plug-in
                setState(kLinkStopped, "Verdandi ended while the plug-in was deactivated: " + why);
                return;
            }
            if (restarts_ < kMaxRestarts && !stopReq_.load()) {
                restarts_++;
                info_->linkRestarts.store(restarts_);
                log(why + "; starting it once more");
                std::this_thread::sleep_for(std::chrono::milliseconds(100)); // a block that is being queued right now ends
                cipc_store(&s->desc_r, cipc_load(&s->desc_w));
                cipc_store(&s->midi_r, cipc_load(&s->midi_w));
                setState(kLinkStarting, "Verdandi stopped unexpectedly, starting it again ...");
                shown = kLinkStarting;
                shownEngine.clear();
                t0 = clock::now();
                if (!spawn(err)) {
                    setState(kLinkFailed, "Verdandi did not start again: " + err);
                    return;
                }
                lastBeat = 0;
                lastBeatAt = clock::now();
                continue;
            }
            setState(kLinkFailed, "Verdandi stopped: " + why + ". Output is silent. Deactivate and activate the plug-in (or turn it off and on) to try again.");
            return;
        }

        uint64_t cs = cipc_load(&s->comp_state);
        if (cs == CIPC_ST_FAILED) {
            running_.store(false, std::memory_order_release);
            std::string last = s->comp_text;
            setState(kLinkFailed, "Verdandi cannot run: " + (last.empty() ? std::string("(no reason given)") : last));
            procKill(proc_);
            procClose(proc_);
            return;
        }
        bool padReady = (cs == CIPC_ST_READY || cs == CIPC_ST_RUNNING);
        if (padReady && !running_.load() && !released_.load()) {
            epoch_.fetch_add(1, std::memory_order_acq_rel);
            running_.store(true, std::memory_order_release);
            if (normsUpAt == 0 || shown == kLinkStarting) normsUpAt = secs;
            lastBeat = cipc_load(&s->comp_heartbeat);
            lastBeatAt = clock::now();
            forceReport_.store(true);
        }
        if (!running_.load() && !released_.load() && secs > kReadySeconds) {
            std::string last = s->comp_text;
            setState(kLinkFailed, "Verdandi did not become ready within " + std::to_string(kReadySeconds) + " s" + (last.empty() ? "" : " (last words: " + last + ")"));
            procKill(proc_);
            procClose(proc_);
            return;
        }
        if (running_.load()) {
            // what the window says depends on the sound engine too: "running" only when SuperCollider answered
            uint64_t en = cipc_load(&s->comp_engine);
            std::string etext = s->engine_text;
            int32_t want = en == CIPC_EN_UP ? kLinkRunning : en == CIPC_EN_FAILED ? kLinkEngineFailed : kLinkEngineStarting;
            if (want != shown || forceReport_.exchange(false) || (want != kLinkRunning && etext != shownEngine)) {
                shown = want;
                shownEngine = etext;
                char b[200];
                if (want == kLinkRunning) {
                    std::snprintf(b, sizeof b, "Verdandi is running (norns ready after %.1f s, sound engine up after %.1f s)", normsUpAt, (double)cipc_load(&s->comp_engine_ms) / 1000.0);
                    info_->linkSeconds.store((uint32_t)((double)cipc_load(&s->comp_engine_ms) / 1000.0 + 0.5));
                    setState(kLinkRunning, b);
                } else if (want == kLinkEngineFailed) {
                    setState(kLinkEngineFailed, "norns is up, but the sound engine failed: " + (etext.empty() ? std::string("(no reason given; see sclang.log)") : etext) + "  No sound. Logs: %USERPROFILE%\\Verdandi\\companion\\instance-" + std::to_string(info_->instanceNo.load()) + "\\logs");
                } else {
                    std::snprintf(b, sizeof b, "norns is up (after %.1f s), the sound engine is starting ...", normsUpAt);
                    setState(kLinkEngineStarting, std::string(b) + (etext.empty() ? "" : "  " + etext));
                }
            }
            uint64_t hb = cipc_load(&s->comp_heartbeat);
            if (hb != lastBeat) {
                lastBeat = hb;
                lastBeatAt = clock::now();
            } else if (std::chrono::duration<double>(clock::now() - lastBeatAt).count() > kBeatStallSeconds) {
                running_.store(false, std::memory_order_release);
                setState(kLinkFailed, "Verdandi stopped answering (stuck for " + std::to_string(kBeatStallSeconds) + " s). Output is silent.");
                procKill(proc_);
                procClose(proc_);
                return;
            }
        }
    }
}

} // namespace companion
