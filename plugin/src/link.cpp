#include "link.h"
#include "push_active.h"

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
constexpr int kMaxHoldMinutes = 180;       // an offline render holds the companion for this long at most
constexpr int kMaxRestarts = 1;         // one automatic restart after a crash, then the window says why and waits

std::string hex8(uint32_t v) {
    char b[16];
    std::snprintf(b, sizeof b, "%08x", v);
    return b;
}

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
        // the same companion goes on when the host activates again with the same rate (a block size that is not larger than the shared memory takes is fine: the latency stays what it was told)
        if (released_.load() && !loopDone_.load() && rate == rate_ && maxBlock <= CIPC_MAX_BLOCK) {
            // the host deactivated and activates again (Ableton does that while it loads a set, and around a freeze or an export): the same Verdandi goes on, no new start
            log(offlineHold_.load() ? "the host is back to real-time: the companion that was held through the offline render is used again"
                                    : "the host activated the plug-in again: the companion that was kept is used again");
            offlineHold_.store(false);
            epoch_.fetch_add(1, std::memory_order_acq_rel); // the audio thread begins again (empty FIFO, priming)
            active_.store(true, std::memory_order_release);
            forceReport_.store(true);
            released_.store(false, std::memory_order_release);
            return true;
        }
        if (released_.load() && !loopDone_.load() && rate != rate_)
            log("the host activated the plug-in with another sample rate (" + std::to_string(rate) + " Hz instead of " + std::to_string(rate_) + " Hz): Verdandi begins again with the new rate (its state is lost)");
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
    exit42At_.clear();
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
    cipc_store(&ipc_.sh->plug_voice_cap, kVoiceOutputs ? 1 : 0); // version 11: only the SINGLE plug-in has voice outputs (the companion reads this before its Lua loads)
    cipc_store(&ipc_.sh->plug_voice_mask, 0);
    cipc_store(&ipc_.sh->plug_lmap_cap, kLiveMap ? 1 : 0);       // version 13: only the SINGLE plug-in has LIVE MAP (the companion reads this before its Lua loads)
    // P2o: this instance's flag "may read the Push's port" is written by the plug-in's active-instance logic (push_active.h) from now on; the current value is written at once
    pushSeen_ = pushActive().lastSeq();
    attachedNo_ = inst;
    diagSeen_ = pushActive().lastDiagSeq();
    pushActive().attach(inst, [this](bool v) {
        if (ipc_.sh) cipc_store(&ipc_.sh->plug_push_pass, v ? 1 : 0);
        info_->pushPass.store(v, std::memory_order_relaxed);
    });
    active_.store(true, std::memory_order_release);
    setState(kLinkStarting, "starting Verdandi ...");
    th_ = std::thread([this] { loop(); });
    return true;
}

#ifdef _WIN32
// (diagnosis only) which programs are meant when a companion is ended by force: its process id and the plug-in host's (the process of this plug-in)
static std::string forceEndIds(unsigned pid) { return " (companion pid " + std::to_string(pid) + ", host pid " + std::to_string((unsigned)GetCurrentProcessId()) + ")"; }
#else
static std::string forceEndIds(unsigned) { return std::string(); }
#endif

void CompanionLink::stop() {
    if (!active_.load() && !th_.joinable()) return;
    stopReq_.store(true);
    if (ipc_.sh) {
        cipc_store(&ipc_.sh->plug_stop, 1);
        cipc_signal(&ipc_);
    }
    if (th_.joinable()) th_.join();
    {   // P2o: before the shared memory goes: nothing writes into it any more
        uint32_t no = attachedNo_ ? attachedNo_ : info_->instanceNo.load();
        attachedNo_ = 0;
        pushActive().detach(no);
        pushActive().setReader(no, false);
        info_->pushReader.store(false, std::memory_order_relaxed);
    }
    info_->setDevText(""); // P2b: no companion, no real devices (the choice stays: it is what the project keeps)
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
            log("it did not end by itself: ended by force" + forceEndIds((unsigned)proc_.pid));
            procKill(proc_);
        }
        procClose(proc_);
    }
    if (ipc_.sh) cipc_close(&ipc_);
    ipc_ = cipc_t{};
    info_->linkState.store(kLinkStopped);
    info_->setLinkText("Verdandi stopped");
}

void CompanionLink::offlineHold(uint32_t rate, uint32_t maxBlock) {
    if (!th_.joinable() || loopDone_.load()) {
        log("the host renders offline (" + std::to_string(rate) + " Hz, blocks up to " + std::to_string(maxBlock) + "): no companion is running, none is started for it");
        return;
    }
    // the companion that is there is held: no timeout while the render runs (a freeze or an export can take many minutes), and it is told nothing, so it stays as it is
    offlineHold_.store(true);
    holdSinceMs_.store(nowMs());
    active_.store(false, std::memory_order_release);
    running_.store(false, std::memory_order_release);
    released_.store(true, std::memory_order_release);
    releasedAtMs_.store(nowMs());
    log("the host renders offline (" + std::to_string(rate) + " Hz, blocks up to " + std::to_string(maxBlock) + "): the companion is held as it is until the host is back to real-time (not longer than " + std::to_string(kMaxHoldMinutes) + " minutes)");
}

void CompanionLink::release() {
    if (offlineHold_.load()) { // the offline setup ends (the host deactivates): the usual keep time counts from here
        offlineHold_.store(false);
        releasedAtMs_.store(nowMs());
        log("the offline setup ended: the companion is kept for " + std::to_string(keepSeconds()) + " s (used again when the host goes back to real-time)");
        return;
    }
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
        log("it did not end by itself: ended by force" + forceEndIds((unsigned)proc_.pid));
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
    {   // P2b: what the project says about this instance's real grids and arcs (an empty record "v1": none), written before the companion starts; it is also what the companion gets after a restart
        info_->setDevText("");
        std::string rec = info_->getDevRecord();
        if (rec.empty()) rec = "v1";
        std::snprintf(s->want_dev, CIPC_DEVTEXT, "%s", rec.c_str());
        cipc_store(&s->want_dev_set, 1);
        s->have_dev[0] = 0;
        s->comp_dev_text[0] = 0;
        cipc_store(&s->have_dev_seq, 0);
        cipc_store(&s->comp_dev_text_seq, 0);
    }
    {   // P2c: the project's snapshot of this instance's settings (the companion writes back what is missing in its folder), and room for the one the companion makes
        std::string snap = info_->getSnapshot();
        if (snap.size() >= CIPC_SNAP) snap.clear(); // (cannot happen: the companion keeps it smaller; a text cut in the middle would be worse than none)
        std::snprintf(s->want_snap, CIPC_SNAP, "%s", snap.c_str());
        cipc_store(&s->want_snap_set, 1);
        s->have_snap[0] = 0;
        cipc_store(&s->have_snap_seq, 0);
        snapSeq_ = 0;
        char sb[200];
        std::snprintf(sb, sizeof sb, "settings snapshot handed to the companion: %u bytes (id %08x)", (unsigned)snap.size(), info_->instanceId.load());
        log(sb);
        std::string one = info_->getDevRecord();
        if (one.empty()) one = "v1";
        for (auto &c : one) if (c == '\n') c = ';';
        log("the project's record of real grids and arcs, handed to the companion: " + one);
    }
    if (kLiveMap) {   // version 13: the project's LIVE MAP map (an empty text is a map: nothing mapped), handed over before the companion starts; norns tells its map back whenever it changes
        std::string lm = info_->getLmap();
        if (lm.size() >= CIPC_LMAP) lm.clear();
        std::snprintf(s->want_lmap, CIPC_LMAP, "%s", lm.c_str());
        cipc_store(&s->want_lmap_set, 1);
        s->have_lmap[0] = 0;
        cipc_store(&s->have_lmap_seq, 0);
        lmapSeq_ = 0;
        lmTouchSeen_ = cipc_load(&s->lm_touch_seq);
        panicTouchSeen_ = cipc_load(&s->comp_panic_seq);   // (what was fired before this start is not touched again)
        info_->lmTouchSeq.store(0);
        info_->lmReady.store(false);   // (norns starts again: the values of the host are held back until it says it has loaded)
        info_->lmInDirty[0].store(0); info_->lmInDirty[1].store(0);
        info_->lmTouchAck.store(0);
        if (!lm.empty()) {
            char lb[160];
            std::snprintf(lb, sizeof lb, "LIVE MAP: the project's map handed to the companion: %u bytes", (unsigned)lm.size());
            log(lb);
        }
    }
    spawnedAtMs_ = nowMs();
    info_->dirty.companionStarted(spawnedAtMs_); // P2m: the first snapshots of a new companion only set the baseline
    if (!launchProgram(exe_, args, proc_, err)) return false;
    log("started " + exe_ + " (instance " + ino + ", ports from " + pb + ")");
    return true;
}

// P2c: Live's device switch (off, on) calls setProcessing, not setActive: a companion that ended or failed is started again from there too
bool CompanionLink::revive() {
    if (!th_.joinable()) return false;
    if (!loopDone_.load(std::memory_order_acquire) || released_.load()) return false; // it runs, or it is kept for a deactivated plug-in (setActive handles that)
    uint32_t r = rate_, m = maxBlock_;
    log("the host switched the plug-in on again and the companion is not running: starting it again");
    stop();
    return start(r, m);
}

bool CompanionLink::restartForState(std::function<void()> between) {
    if (!th_.joinable()) return false;
    uint32_t r = rate_, m = maxBlock_;
    log("the host gave the project's state after the companion had started: starting the companion again with the state of the project");
    stop();
    if (between) between();
    return start(r, m);
}

void CompanionLink::publishStats() {
    cipc_shared *s = ipc_.sh;
    if (!s) return;
    {   // P2h: the button of the plug-in's window: every press is one count in the shared memory (the companion flips its norns window at each count)
        uint64_t want = info_->showRequests.load(std::memory_order_relaxed);
        if (want != showSent_) {
            cipc_store(&s->plug_show_seq, cipc_load(&s->plug_show_seq) + (want - showSent_));
            showSent_ = want;
        }
        info_->normsWinHidden.store(cipc_load(&s->comp_win_hidden) != 0, std::memory_order_relaxed);
    }
    {   // version 15: the host parameter "MIDI panic": every press is one count in the shared memory (the companion silences every MIDI output at each count)
        uint64_t want = info_->panicRequests.load(std::memory_order_relaxed);
        if (want != panicSent_) {
            cipc_store(&s->plug_panic_seq, cipc_load(&s->plug_panic_seq) + (want - panicSent_));
            log("MIDI panic: the host parameter 'MIDI panic' was pressed (" + std::to_string(want - panicSent_) + " time(s)): asked norns to silence every MIDI output");
            panicSent_ = want;
        }
    }
    info_->linkUnderruns.store(cipc_load(&s->plug_underruns), std::memory_order_relaxed);
    info_->linkDropped.store(cipc_load(&s->plug_dropped_blocks), std::memory_order_relaxed);
    info_->linkCompBlocks.store(cipc_load(&s->comp_blocks), std::memory_order_relaxed);
    info_->linkCompMidi.store(cipc_load(&s->comp_midi_in), std::memory_order_relaxed);
    info_->linkMidiLost.store(cipc_load(&s->comp_midi_dropped), std::memory_order_relaxed);
    info_->engineFrames.store((uint32_t)cipc_load(&s->comp_engine_frames), std::memory_order_relaxed);
    info_->sidechainLive.store((uint32_t)cipc_load(&s->comp_in_live), std::memory_order_relaxed);
    info_->voiceOut.store((uint32_t)cipc_load(&s->comp_voice_out), std::memory_order_relaxed);
    info_->voiceMode.store((uint32_t)cipc_load(&s->comp_voice_mode), std::memory_order_relaxed);
    info_->compTempo.store(s->obs_tempo, std::memory_order_relaxed);
    info_->compPpq.store(s->obs_ppq, std::memory_order_relaxed);
    info_->compFlags.store(cipc_load(&s->obs_flags), std::memory_order_relaxed);
    info_->compLastMidi.store(cipc_load(&s->obs_last_midi), std::memory_order_relaxed);
    info_->compJumps.store(cipc_load(&s->obs_jumps), std::memory_order_relaxed);
    info_->linkCompPid.store(cipc_load(&s->comp_pid), std::memory_order_relaxed);
    info_->outCompSent.store(cipc_load(&s->comp_out_sent), std::memory_order_relaxed);
    info_->outCompDropped.store(cipc_load(&s->comp_out_dropped), std::memory_order_relaxed);
    info_->outCompOff.store(cipc_load(&s->comp_out_off), std::memory_order_relaxed);
    info_->outCompFlushes.store(cipc_load(&s->comp_out_flushes), std::memory_order_relaxed);
    info_->compDelivered.store(cipc_load(&s->comp_midi_delivered), std::memory_order_relaxed);
    info_->compNoDev.store(cipc_load(&s->comp_midi_nodev), std::memory_order_relaxed);
    info_->compTicks.store(cipc_load(&s->comp_clock_ticks), std::memory_order_relaxed);
    info_->compStarts.store(cipc_load(&s->comp_clock_starts), std::memory_order_relaxed);
    info_->compStops.store(cipc_load(&s->comp_clock_stops), std::memory_order_relaxed);
    info_->compSpps.store(cipc_load(&s->comp_clock_spps), std::memory_order_relaxed);
    info_->compClockNoDev.store(cipc_load(&s->comp_clock_nodev), std::memory_order_relaxed);
    info_->devVGrid.store(cipc_load(&s->comp_dev_vgrid), std::memory_order_relaxed);
    info_->devVArc.store(cipc_load(&s->comp_dev_varc), std::memory_order_relaxed);
    info_->devReal.store(cipc_load(&s->comp_dev_real), std::memory_order_relaxed);
    info_->devGridIn.store(cipc_load(&s->comp_dev_grid_in), std::memory_order_relaxed);
    info_->devGridLeds.store(cipc_load(&s->comp_dev_grid_leds), std::memory_order_relaxed);
    info_->devArcIn.store(cipc_load(&s->comp_dev_arc_in), std::memory_order_relaxed);
    info_->devArcLeds.store(cipc_load(&s->comp_dev_arc_leds), std::memory_order_relaxed);
    {   // P2o: does this instance read a Push port (the companion says), what its gates did, and the handovers of the active instance (one line each in the log of the instance that became the active one)
        uint32_t no = info_->instanceNo.load();
        bool reader = cipc_load(&s->comp_push_reader) > 0;
        info_->pushReader.store(reader, std::memory_order_relaxed);
        pushActive().setReader(no, reader);
        info_->pushDropped.store(cipc_load(&s->comp_push_dropped), std::memory_order_relaxed);
        info_->pushReplayed.store(cipc_load(&s->comp_push_replayed), std::memory_order_relaxed);
        for (const auto &h : pushActive().handoversSince(pushSeen_)) {
            pushSeen_ = h.seq;
            if (h.no != no) continue;
            char b[200];
            const char *what = h.info.kind == 1 || h.info.kind == 2 ? (h.info.d1 <= 12 ? "touch note" : "note") : "controller";
            char was[40] = "nobody was active before";
            if (h.old) std::snprintf(was, sizeof was, "was instance %u", h.old);
            char extra[120] = "";
            if (h.oldLastClaimAgeUs >= 0) std::snprintf(extra, sizeof extra, "; instance %u had claimed nothing in that time, its claim before was %.0f ms earlier", h.old, h.oldLastClaimAgeUs / 1000.0);
            else if (h.coArmed) std::snprintf(extra, sizeof extra, "; both were armed a moment ago: waited longer");
            std::snprintf(b, sizeof b, "Push active instance: %u (%s %u)   [%s; %.1f ms from the first message to the switch%s]", no, what, (unsigned)h.info.d1, was, h.latencyUs / 1000.0, extra);
            info_->pushLastKind.store(h.info.kind, std::memory_order_relaxed);
            info_->pushLastD1.store(h.info.d1, std::memory_order_relaxed);
            info_->pushLastLatencyUs.store(h.latencyUs, std::memory_order_relaxed);
            info_->pushLastAtMs.store(nowMs(), std::memory_order_relaxed);
            info_->pushHandovers.fetch_add(1, std::memory_order_relaxed);
            log(b);
        }
        for (const auto &d : pushActive().diagSince(diagSeen_)) { // P2q: debug lines about the claims around a handover
            diagSeen_ = d.seq;
            if (d.no == no) log(d.text);
        }
    }
}

// something went wrong in the audio path (a host block found the FIFO short, a block could not be queued): one line a second at most, with what the supervisor can tell about why
void CompanionLink::logTrouble(double secs) {
    cipc_shared *s = ipc_.sh;
    if (!s) return;
    int64_t now = nowMs();
    uint64_t hb = cipc_load(&s->comp_heartbeat);
    if (hb != hbSeen_) {
        hbSeen_ = hb;
        hbAtMs_ = now;
    }
    uint64_t u = cipc_load(&s->plug_underruns), d = cipc_load(&s->plug_dropped_blocks);
    if ((u <= lastUnder_ && d <= lastDrop_) || now - lastTroubleMs_ < 1000) return;
    int64_t hbAge = hbAtMs_ ? now - hbAtMs_ : -1;
    uint64_t backlog = cipc_load(&s->desc_w) - cipc_load(&s->desc_r);
    uint64_t cs = cipc_load(&s->comp_state), ce = cipc_load(&s->comp_engine);
    const char *why;
    if (released_.load()) why = "the plug-in was deactivated or held for an offline render at that moment";
    else if (hbAge > 300) why = "the companion program did not run for that long (it was starved of CPU or held up, for example by a virus scanner such as Windows Defender looking at new files, or by a very busy computer)";
    else if (ce == CIPC_EN_STARTING) why = "the companion was busy starting the sound engine";
    else if (backlog >= CIPC_DESC / 2) why = "the companion fell behind: its queue of host blocks was nearly full";
    else if (d > lastDrop_) why = "the companion did not take blocks fast enough for a moment";
    else why = "the companion was a little late with a block of sound (the buffer was empty for one block)";
    char b[640];
    std::snprintf(b, sizeof b, "TROUBLE at +%.1f s: underruns +%llu (total %llu), dropped blocks +%llu (total %llu). companion state %llu, engine state %llu, last sign of life %lld ms ago, blocks waiting %llu, FIFO %u frames, companion blocks %llu, restarts %d. Probably: %s.",
                  secs, (unsigned long long)(u - lastUnder_), (unsigned long long)u, (unsigned long long)(d - lastDrop_), (unsigned long long)d, (unsigned long long)cs, (unsigned long long)ce, (long long)hbAge,
                  (unsigned long long)backlog, cipc_plugin_fifo_level(&ipc_), (unsigned long long)cipc_load(&s->comp_blocks), restarts_, why);
    log(b);
    lastUnder_ = u;
    lastDrop_ = d;
    lastTroubleMs_ = now;
}

// every 10 s, when something came: what the host's MIDI and transport did (the same numbers as the window), so that a script that does not react can be traced hop by hop
void CompanionLink::logMidiSummary(double secs) {
    int64_t now = nowMs();
    if (now - lastSummaryMs_ < 10000) return;
    lastSummaryMs_ = now;
    uint64_t v[8] = {info_->midiNoteOn.load(), info_->midiNoteOff.load(), info_->midiPressure.load(), info_->midiCtrlSeen.load(), info_->compDelivered.load(), info_->compNoDev.load(), info_->compTicks.load(),
                     info_->compStarts.load() + info_->compStops.load() + info_->compSpps.load()};
    bool any = false;
    for (int i = 0; i < 8; i++) any = any || v[i] != sumMidi_[i];
    if (!any) return;
    char b[520];
    std::snprintf(b, sizeof b, "MIDI/clock in the last 10 s (+%.0f s): from the host: note on %llu, note off %llu, pressure %llu (merged %llu, bad %llu, overflow %llu), controllers %llu; into norns: delivered %llu, no device %llu; clock to norns: ticks %llu, start/stop/position %llu (clock lost: no device %llu)",
                  secs, (unsigned long long)(v[0] - sumMidi_[0]), (unsigned long long)(v[1] - sumMidi_[1]), (unsigned long long)(v[2] - sumMidi_[2]), (unsigned long long)info_->midiPressureMerged.load(),
                  (unsigned long long)info_->midiBad.load(), (unsigned long long)info_->midiOverflow.load(), (unsigned long long)(v[3] - sumMidi_[3]), (unsigned long long)(v[4] - sumMidi_[4]),
                  (unsigned long long)v[5], (unsigned long long)(v[6] - sumMidi_[6]), (unsigned long long)(v[7] - sumMidi_[7]), (unsigned long long)info_->compClockNoDev.load());
    log(b);
    for (int i = 0; i < 8; i++) sumMidi_[i] = v[i];
}

// P2c: the companion makes a snapshot of this instance's settings (script, params, mods, system settings, grid slots) whenever they change; the project keeps the newest one
void CompanionLink::publishSnapshot() {
    cipc_shared *s = ipc_.sh;
    if (!s) return;
    uint64_t q = cipc_load(&s->have_snap_seq);
    if (q == snapSeq_ || (q & 1u)) return;
    std::vector<char> b(CIPC_SNAP);
    if (!cipc_text_get(&s->have_snap_seq, s->have_snap, CIPC_SNAP, b.data(), b.size())) return;
    snapSeq_ = q;
    std::string t = b.data();
    if (t.empty() || t == info_->getSnapshot()) return;
    info_->setSnapshot(t);
    log("settings snapshot of this instance, as the project will keep it: " + std::to_string(t.size()) + " bytes");
    if (info_->dirty.onSnapshot(t, nowMs())) { // P2m: a setting that the project keeps really changed: the host is told (once, until it has saved)
        log("a saved setting of this instance changed: the host is told that the project needs saving");
        info_->raiseDirty();
    }
}

// version 13 (LIVE MAP): norns' map text (kept in the project), the touch requests from norns (given to the controller, which runs them on the host's main thread), and the answers back
void CompanionLink::publishLiveMap() {
    if (!kLiveMap) return;
    cipc_shared *s = ipc_.sh;
    if (!s) return;
    uint64_t q = cipc_load(&s->have_lmap_seq);
    if (q != lmapSeq_ && !(q & 1u)) {
        std::vector<char> b(CIPC_LMAP);
        if (cipc_text_get(&s->have_lmap_seq, s->have_lmap, CIPC_LMAP, b.data(), b.size())) {
            lmapSeq_ = q;
            const std::string t = b.data();
            LmapMap m;
            if (lmapParse(t, m)) { // (a text that is not a map is not kept)
                if (info_->setLmap(t)) {
                    log("LIVE MAP: norns' map changed: " + std::to_string(m.mapped()) + " mapped, " + std::to_string(m.retired()) + " retired, " + std::to_string(m.touchedCount()) + " touched; the project needs saving");
                    info_->raiseDirty();
                }
            } else log("LIVE MAP: norns sent a text that is not a map (ignored)");
        }
    }
    // values. Live -> norns: what the audio thread / the controller noted goes into the ring (this thread is its only writer). norns -> Live: the ring is emptied here and the values wait for the controller's timer.
    for (int w = 0; w < 2; w++) {
        uint64_t m = info_->lmInDirty[w].exchange(0, std::memory_order_acq_rel);
        for (int b = 0; b < 64 && m; b++) {
            if (!((m >> b) & 1ull)) continue;
            m &= ~(1ull << b);
            const int sl = w * 64 + b;
            if (cipc_lm_push_in(&ipc_, (uint32_t)sl, info_->lmValue[sl].load(std::memory_order_relaxed)) == 0) info_->lmFwd.fetch_add(1);
            else info_->lmFwdDropped.fetch_add(1);
        }
    }
    {
        cipc_lm_ev ev[128];
        uint32_t got;
        while ((got = cipc_lm_pop_out(&ipc_, ev, 128)) > 0) {
            for (uint32_t i = 0; i < got; i++) {
                if (ev[i].slot == (uint32_t)kLmapSlots) { // the mark "norns has loaded": from now on a value from Live is the owner's
                    if (!info_->lmReady.exchange(true)) log("LIVE MAP: norns has loaded the project and given its values to Live: values from Live are taken from now on");
                    continue;
                }
                if (ev[i].slot >= (uint32_t)kLmapSlots) continue;
                float v = ev[i].value;
                if (!(v >= 0.f)) v = 0.f;
                if (v > 1.f) v = 1.f;
                const int sl = (int)ev[i].slot;
                info_->lmValue[sl].store(v, std::memory_order_relaxed);   // (norns' value is the one Live is told; an echo of it is "no change")
                info_->lmOutVal[sl].store(v, std::memory_order_relaxed);
                info_->lmOutDirty[sl >> 6].fetch_or(1ull << (sl & 63), std::memory_order_release);
                info_->lmToLive.fetch_add(1);
            }
        }
    }
    info_->lmPolls.store(cipc_load(&s->lm_polls));
    const uint64_t tq = cipc_load(&s->lm_touch_seq);
    if (tq != lmTouchSeen_) { // a request: the mask first, then the count (norns writes them in that order)
        info_->lmTouchReq[0].store(cipc_load(&s->lm_touch_mask[0]));
        info_->lmTouchReq[1].store(cipc_load(&s->lm_touch_mask[1]));
        info_->lmTouchSeq.store(tq);
        lmTouchSeen_ = tq;
        log("LIVE MAP: norns asks for touches (request " + std::to_string((unsigned long long)tq) + ")");
    }
    if (kLiveMap) {   // version 16: norns fired the panic itself: the host parameter is touched (the controller does it)
        const uint64_t pq = cipc_load(&s->comp_panic_seq);
        if (pq != panicTouchSeen_) {
            panicTouchSeen_ = pq;
            info_->panicTouchSeq.fetch_add(1);
            log("MIDI panic: norns fired it (count " + std::to_string((unsigned long long)pq) + "): the host parameter 'MIDI panic' is touched so that Live lists it in Configure");
        }
    }
    cipc_store(&s->plug_lm_asked, info_->lmAsked.load());
    cipc_store(&s->plug_lm_ok, info_->lmOk.load());
    cipc_store(&s->plug_lm_echo, info_->lmEchoN.load());
    cipc_store(&s->plug_lm_blocked, info_->lmBlocked.load());
    cipc_store(&s->plug_lm_ack, info_->lmTouchAck.load()); // (the ack last: the numbers of the pass are in place when norns sees it)
}

// P2b: the companion's two texts about real grids and arcs: the choice (the record the project keeps) and the window's lines. Each change is one line in the log.
void CompanionLink::publishDevices() {
    cipc_shared *s = ipc_.sh;
    if (!s) return;
    uint64_t rq = cipc_load(&s->have_dev_seq);
    if (rq != devRecSeq_ && !(rq & 1u)) {
        char b[CIPC_DEVTEXT];
        if (cipc_text_get(&s->have_dev_seq, s->have_dev, CIPC_DEVTEXT, b, sizeof b)) {
            devRecSeq_ = rq;
            std::string t = b;
            if (!t.empty()) { // (every time the companion tells its choice, also when it is what the project had: it shows that the two agree)
                bool same = t == info_->getDevRecord();
                info_->setDevRecord(t);
                std::string one = t;
                for (auto &c : one) if (c == '\n') c = ';';
                log("real grids and arcs of this instance, as the project will keep them: " + one + (same ? "  (the same as the project had)" : ""));
            }
        }
    }
    uint64_t tq = cipc_load(&s->comp_dev_text_seq);
    if (tq != devTextSeq_ && !(tq & 1u)) {
        char b[CIPC_DEVTEXT];
        if (cipc_text_get(&s->comp_dev_text_seq, s->comp_dev_text, CIPC_DEVTEXT, b, sizeof b)) {
            devTextSeq_ = tq;
            std::string t = b;
            if (t != info_->getDevText()) {
                info_->setDevText(t);
                std::string one = t;
                while (!one.empty() && one.back() == '\n') one.pop_back();
                for (auto &c : one) if (c == '\n') c = '|';
                log("real devices: " + one);
            }
        }
    }
}

// P2a: this instance's grids and arcs: a line when a virtual one opens or closes, and (at most every 10 s, when something moved) how many keys / turns went in and LED frames came out
void CompanionLink::logDevices(double secs) {
    uint64_t v[7] = {info_->devVGrid.load(), info_->devVArc.load(), info_->devReal.load(), info_->devGridIn.load(), info_->devGridLeds.load(), info_->devArcIn.load(), info_->devArcLeds.load()};
    char b[400];
    if (v[0] != devSeen_[0] || v[1] != devSeen_[1] || v[2] != devSeen_[2]) {
        std::snprintf(b, sizeof b, "grids/arcs of this instance (+%.0f s): virtual grid %s, virtual arc %s, real devices %llu", secs, v[0] ? (std::to_string(v[0]) + " keys").c_str() : "closed",
                      v[1] ? (std::to_string(v[1]) + " rings").c_str() : "closed", (unsigned long long)v[2]);
        log(b);
        devSeen_[0] = v[0];
        devSeen_[1] = v[1];
        devSeen_[2] = v[2];
    }
    int64_t now = nowMs();
    if (now - lastDevMs_ < 10000) return;
    if (v[3] == devSeen_[3] && v[4] == devSeen_[4] && v[5] == devSeen_[5] && v[6] == devSeen_[6]) return;
    lastDevMs_ = now;
    std::snprintf(b, sizeof b, "grids/arcs in the last 10 s (+%.0f s): grid keys into norns %llu, grid LED frames out %llu; arc turns and pushes into norns %llu, arc LED frames out %llu", secs,
                  (unsigned long long)(v[3] - devSeen_[3]), (unsigned long long)(v[4] - devSeen_[4]), (unsigned long long)(v[5] - devSeen_[5]), (unsigned long long)(v[6] - devSeen_[6]));
    log(b);
    for (int i = 3; i < 7; i++) devSeen_[i] = v[i];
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
        publishDevices();
        publishSnapshot();
        publishLiveMap();
        double secs = std::chrono::duration<double>(clock::now() - t0).count();
        logTrouble(secs);
        logMidiSummary(secs);
        logDevices(secs);
        if (released_.load(std::memory_order_acquire)) {
            // deactivated: kept for a while, then ended
            bool held = offlineHold_.load() && nowMs() - holdSinceMs_.load() < (int64_t)kMaxHoldMinutes * 60000;
            if (!held && nowMs() - releasedAtMs_.load() > (int64_t)keepSeconds() * 1000) {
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
            std::string why = "the companion program ended (exit code " + std::to_string(code) + ") at +" + std::to_string((int)secs) + " s, state " + std::to_string((unsigned long long)cipc_load(&s->comp_state)) + ", engine " + std::to_string((unsigned long long)cipc_load(&s->comp_engine)) + ", " + std::to_string((unsigned long long)cipc_load(&s->comp_blocks)) + " blocks done, last sign of life " + std::to_string((long long)(hbAtMs_ ? nowMs() - hbAtMs_ : -1)) + " ms before" + (last.empty() ? "" : ": " + last);
            procClose(proc_);
            if (released_.load()) { // nobody uses it right now: it is started again when the host activates the plug-in
                setState(kLinkStopped, "Verdandi ended while the plug-in was deactivated: " + why);
                return;
            }
            // P2c: exit code 42 is norns' own "restart me" (SYSTEM > RESTART; the standalone's launcher starts it again every time). It is not a crash and is never counted as one.
            // A run that stayed up a minute clears the count of crashes. A loop of restarts (more than 10 in 30 s) is stopped.
            if (code == CIPC_EXIT_VERSION) { // P2v: norns-companion.exe found another version of the protocol in the shared memory: starting it again would not help
                setState(kLinkFailed, "Verdandi cannot run: the plug-in and norns-companion.exe come from different builds (the protocol versions differ). Install the plug-in and the program from the same zip, and restart the host. Output is silent.");
                return;
            }
            const bool asked = (code == 42);
            int64_t tnow = nowMs();
            if (!asked && spawnedAtMs_ && tnow - spawnedAtMs_ > 60000) restarts_ = 0;
            bool loopy = false;
            if (asked) {
                exit42At_.push_back(tnow);
                while (!exit42At_.empty() && tnow - exit42At_.front() > 30000) exit42At_.erase(exit42At_.begin());
                loopy = exit42At_.size() > 10;
            }
            if (((asked && !loopy) || (!asked && restarts_ < kMaxRestarts)) && !stopReq_.load()) {
                if (!asked) restarts_++;
                info_->linkRestarts.fetch_add(1);
                log(why + (asked ? "; norns asked for a restart (SYSTEM > RESTART): starting it again" : "; starting it once more"));
                std::this_thread::sleep_for(std::chrono::milliseconds(100)); // a block that is being queued right now ends
                cipc_store(&s->desc_r, cipc_load(&s->desc_w));
                cipc_store(&s->midi_r, cipc_load(&s->midi_w));
                setState(kLinkStarting, asked ? "norns is restarting ..." : "Verdandi stopped unexpectedly, starting it again ...");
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
            setState(kLinkFailed, "Verdandi stopped: " + why + (loopy ? " (norns asked for a restart more than 10 times in 30 s: not started again)" : "") + ". Output is silent. Turn the device off and on, or deactivate and activate the plug-in, to try again.");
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
                    setState(kLinkEngineFailed, "norns is up, but the sound engine failed: " + (etext.empty() ? std::string("(no reason given; see sclang.log)") : etext) + "  No sound. Logs: %USERPROFILE%\\Verdandi\\companion\\instances\\norns NN\\logs (the newest one; the instance id is " + hex8(info_->instanceId.load()) + ")");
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
