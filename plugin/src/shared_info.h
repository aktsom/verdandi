// what the audio thread of one plug-in instance tells the window (all lock free, plain atomics: the audio thread never waits)
#pragma once
#include <functional>
#include "dirty_track.h"
#include <atomic>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <string>
#include "companion_config.h"
#include "lmap.h"

namespace companion {

// one MIDI event as the window shows it, packed in 64 bits: type(8) channel(8) data1(16) data2(16) sampleOffset(16)
enum MidiKind : uint8_t { kNoteOn = 1, kNoteOff = 2, kController = 3, kPolyPressure = 4 };
inline uint64_t packMidi(uint8_t kind, uint8_t ch, uint16_t d1, uint16_t d2, uint16_t off) {
    return (uint64_t)kind | ((uint64_t)ch << 8) | ((uint64_t)d1 << 16) | ((uint64_t)d2 << 32) | ((uint64_t)off << 48);
}

// kLinkRunning: norns is up AND its sound engine answered. kLinkEngineStarting / kLinkEngineFailed: norns (the program, the audio pump) is up, SuperCollider is not (yet)
enum LinkState : int32_t { kLinkOff = 0, kLinkStarting = 1, kLinkRunning = 2, kLinkFailed = 3, kLinkStopped = 4, kLinkEngineStarting = 5, kLinkEngineFailed = 6 };

struct InstanceTag;

struct SharedInfo {
    static constexpr int kMidiKeep = 12;
    std::atomic<uint32_t> instanceNo{0}; // P2p: the lowest free number among the instances of this process, saved in the project's state (instance_numbers.h)
    std::atomic<uint32_t> instanceId{0}; // random, saved in the state: the same after the set is reopened
    std::atomic<double> sampleRate{0};
    std::atomic<int32_t> maxBlock{0}, lastBlock{0}, minSeen{0}, maxSeen{0};
    std::atomic<int32_t> processMode{-1}; // 0 realtime, 1 prefetch, 2 offline
    std::atomic<bool> active{false}, offlineSeen{false};
    std::atomic<double> speed{0};         // audio time per wall clock time over the last seconds: 1.0 = real time, above about 2 = faster than real time (offline)
    std::atomic<uint32_t> ctxFlags{0};
    std::atomic<double> tempo{0}, ppq{0}, barPos{0};
    std::atomic<int64_t> projSamples{0};
    std::atomic<int32_t> tsNum{0}, tsDen{0};
    std::atomic<uint64_t> blocks{0};
    std::atomic<uint32_t> busActiveMask{0}; // bit n: output bus n is switched on by the host (set from the host's main thread)
    std::atomic<int32_t> testValue{0};
    std::atomic<double> gainDb{kDefaultGainDb};
    std::atomic<bool> tonesOn{true};
    std::atomic<uint32_t> saveCount{0};
    // P2m: the plug-in tells the host that the project needs saving (dirty_track.h): the tracker decides, the hook (set by the processor) sends the message to the controller, which calls the host
    DirtyTracker dirty;
    std::atomic<uint32_t> dirtyRaised{0}, dirtySetDirtyOk{0}, dirtyParamEdits{0};
    const InstanceTag *logTag = nullptr;
    std::mutex hookMx;
    std::function<void()> dirtyHook;
    void raiseDirty() { std::function<void()> h; { std::lock_guard<std::mutex> g(hookMx); h = dirtyHook; } dirtyRaised.fetch_add(1); if (h) h(); }
    // ---- version 13, LIVE MAP (the SINGLE plug-in only; nothing below is used by the other plug-ins). The map text is what the project keeps (state chunk "VLMP"); lmapGen counts its changes (the controller, on the host's
    // main thread, gives the host parameters their names when it sees a new count). The slot values are the last ones known (from Live or from norns): they are saved in the project, and they are what a touch gives back to Live.
    std::atomic<uint32_t> lmapGen{0};
    std::atomic<float> lmValue[kLmapSlots];
    std::atomic<uint64_t> lmTouching[2]{{0}, {0}};  // slots whose touch is running (and a moment after it): the audio thread drops what the host sends back for them (it is the touch's own movement, not the user's)
    std::atomic<uint64_t> lmEcho[2]{{0}, {0}};      // slots the host sent a value back for while they were being touched (bit n of word n / 64): "Live took the edit"
    std::atomic<uint64_t> lmTouchSeq{0}, lmTouchReq[2]{{0}, {0}}, lmTouchAck{0}; // the request from norns (copied by the supervisor from the shared memory), and the controller's answer
    std::atomic<uint64_t> lmAsked{0}, lmOk{0}, lmEchoN{0}, lmBlocked{0};        // the last pass: slots asked for, slots the host answered OK for, slots whose edit came back, 1 = refused (Live is recording / no handler)
    // values (version 14). Live -> norns: the audio thread (and the controller, when the host tells it) note a changed slot value here; the supervisor thread puts them into the ring to norns, the only writer of that ring.
    // norns -> Live: the supervisor thread takes the values out of the ring and leaves them here; the controller's timer (the host's main thread) gives them to the host with beginEdit / performEdit / endEdit (the way a plug-in's own knob does).
    std::atomic<uint64_t> lmInDirty[2]{{0}, {0}}, lmOutDirty[2]{{0}, {0}};
    std::atomic<float> lmOutVal[kLmapSlots];
    std::atomic<bool> lmReady{false};   // norns has loaded the project and given its values to Live: a value Live sends before that is the host restoring its own copy, not the owner's move
    std::atomic<uint64_t> lmFromLive{0}, lmToLive{0}, lmToLiveDone{0}, lmIgnTouch{0}, lmIgnSame{0}, lmIgnGate{0}, lmFwd{0}, lmFwdDropped{0}, lmPolls{0}; // counters for the window and the log
    // a slot value the host gave (the audio thread: the input parameter changes; the main thread: setParamNormalized). true = it is a change the owner made (it goes to norns)
    bool lmFromHost(int slot, double v) {
        if (slot < 0 || slot >= kLmapSlots) return false;
        if (v < 0.0) v = 0.0;
        if (v > 1.0) v = 1.0;
        const uint64_t bit = 1ull << (slot & 63);
        if (lmTouching[slot >> 6].load(std::memory_order_relaxed) & bit) { // the touch's own movement
            lmEcho[slot >> 6].fetch_or(bit, std::memory_order_relaxed);
            lmIgnTouch.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        if (!lmReady.load(std::memory_order_acquire)) { lmIgnGate.fetch_add(1, std::memory_order_relaxed); return false; }
        const float old = lmValue[slot].load(std::memory_order_relaxed);
        if (std::fabs((double)old - v) < 1e-5) { lmIgnSame.fetch_add(1, std::memory_order_relaxed); return false; } // the echo of a value norns gave, or no change
        lmValue[slot].store((float)v, std::memory_order_relaxed);
        lmInDirty[slot >> 6].fetch_or(bit, std::memory_order_release);
        lmFromLive.fetch_add(1, std::memory_order_relaxed);
        return true;
    }
    std::atomic<uint32_t> lmTestState{0};            // the 128-slot test (window button): 0 off, 1 running, 2 finished
    std::atomic<uint64_t> lmTestAsked{0}, lmTestOk{0}, lmTestEcho{0};
    std::atomic<uint32_t> lmTitlesApplied{0};        // how often the controller gave the host parameters new titles (the window shows it)
    std::string lmapText;                            // the map as the project keeps it (guarded by devMx)
    std::string getLmap() const { std::lock_guard<std::mutex> g(devMx); return lmapText; }
    // returns true when the (canonical) map changed
    bool setLmap(const std::string &t) {
        std::lock_guard<std::mutex> g(devMx);
        const bool changed = lmapCanon(t) != lmapCanon(lmapText);
        lmapText = t;
        lmapGen.fetch_add(1);
        return changed;
    }
    std::atomic<uint64_t> midi[kMidiKeep];
    std::atomic<uint32_t> midiCount{0};
    std::atomic<uint32_t> midiCtrlReset{0}; // P2j: controller parameters put back to 0 after they were read (output parameter changes)
    std::atomic<uint32_t> midiCtrlSeen{0}; // number of controller messages
    // ---- the companion (P1): written by the supervisor thread and the audio thread, read by the window
    std::atomic<int32_t> linkState{0};        // LinkState
    std::atomic<uint32_t> linkTextSeq{0};     // odd while linkText is being written
    char linkText[400] = {0};                 // why / what, in plain words
    std::atomic<uint32_t> latencyFrames{0};   // what the plug-in tells the host (the FIFO prime)
    std::atomic<uint32_t> voiceOut{0};        // version 11 (SINGLE): bit v = voice v+1 is out of the main mix now (from the companion)
    std::atomic<uint32_t> voiceMode{0};       // 0 main mix, 1 separate, 2 main + out (norns' setting "voice outputs")
    std::atomic<uint32_t> sidechainLive{0};   // S3: 1 while the last block carried Sidechain input (from the companion)
    std::atomic<uint32_t> engineFrames{0};    // what the engine adds (from the companion)
    std::atomic<uint64_t> midiPreDropped{0}; // MIDI that came while Verdandi was not running (starting, offline)
    std::atomic<uint64_t> linkUnderruns{0}, linkDropped{0}, linkCompBlocks{0}, linkCompMidi{0}, linkMidiLost{0}, linkRestarts{0};
    std::atomic<uint32_t> linkSeconds{0};     // seconds since the start (while starting) or the time it took
    std::atomic<uint64_t> linkCompPid{0};
    // P2h: the button "Show or hide the norns window" (window thread counts, the supervisor copies the count to the shared memory) and what the companion says about its window
    std::atomic<uint64_t> showRequests{0};
    std::atomic<uint64_t> panicTouchSeq{0};  // version 16: norns fired the panic itself: the controller touches the host parameter (copied from the shared memory by the link thread)
    std::atomic<bool> panicTouching{false};  // true while that touch runs: the audio thread does not count the movement as a press
    std::atomic<uint64_t> panicRequests{0}; // version 15: presses of the host parameter "MIDI panic" (counted by the audio thread, handed to the companion by the link thread)
    std::atomic<bool> normsWinHidden{false};
    std::atomic<double> compTempo{0}, compPpq{0};
    std::atomic<uint64_t> compFlags{0}, compLastMidi{0}, compJumps{0};
    // fix round 3: the host's MIDI by kind (what came), what the companion made of it, and the clock made from the host's transport
    std::atomic<uint64_t> midiNoteOn{0}, midiNoteOff{0}, midiPressure{0}, midiPressureMerged{0}, midiBad{0}, midiOverflow{0};
    std::atomic<uint64_t> devVGrid{0}, devVArc{0}, devReal{0}, devGridIn{0}, devGridLeds{0}, devArcIn{0}, devArcLeds{0}; // P2a: this instance's grids and arcs (0 = closed)
    // P2b: real grids and arcs. devRecord = this instance's choice in the words of norns' slots ("v1", "grid1=monome 128 m1000123", ...): restored from the project, updated by the companion, saved in the project.
    // devText = what the window shows about real devices. Not touched by the audio thread (a mutex is fine).
    mutable std::mutex devMx;
    std::string devRecord;       // "" = the project had none and the companion has told none yet
    std::string devText;
    std::string snapshot;        // P2c: the newest snapshot of this instance's settings (from the companion, or the project's at load)
    std::string getDevRecord() const { std::lock_guard<std::mutex> g(devMx); return devRecord; }
    void setDevRecord(const std::string &t) { std::lock_guard<std::mutex> g(devMx); devRecord = t; }
    std::string getDevText() const { std::lock_guard<std::mutex> g(devMx); return devText; }
    void setDevText(const std::string &t) { std::lock_guard<std::mutex> g(devMx); devText = t; }
    std::string getSnapshot() const { std::lock_guard<std::mutex> g(devMx); return snapshot; }
    void setSnapshot(const std::string &t) { std::lock_guard<std::mutex> g(devMx); snapshot = t; }
    // P2o: the "active instance" for the Push (push_active.h): may this instance read the Push's own port now (what the plug-in wrote into the shared memory), does it have a Push port open (the companion says), what its gates did,
    // and the last time this instance became the active one (what claimed, how long the handover took)
    std::atomic<bool> pushPass{true}, pushReader{false};
    std::atomic<uint64_t> pushDropped{0}, pushReplayed{0};
    std::atomic<uint32_t> pushLastKind{0}, pushLastD1{0}, pushHandovers{0};
    std::atomic<int64_t> pushLastAtMs{0}, pushLastLatencyUs{0};
    std::atomic<uint64_t> midiDropStarting{0}, midiDropOffline{0}; // P2a: what "MIDI dropped" is made of
    std::atomic<uint64_t> compDelivered{0}, compNoDev{0}, compTicks{0}, compStarts{0}, compStops{0}, compSpps{0}, compClockNoDev{0};
    // P2v: MIDI out of the plug-in (the device "Verdandi host" of norns): what left through the event output bus, by kind, and what did not. The companion's side (sent, dropped in its ring, ignored because the device is off) is copied from the shared memory
    std::atomic<uint64_t> outNotes{0}, outBend{0}, outCC{0}, outOther{0}; // notes (on and off), pitch bend, controllers, the rest (pressure, program change)
    std::atomic<uint64_t> outHostRefused{0}, outNoList{0}, outOffline{0};  // the host's event list refused an event / the host gave no output list / events that came during an offline pass
    std::atomic<uint64_t> outReleased{0};                                  // note offs and sustain releases the plug-in made itself (the host deactivated it, the companion restarted)
    std::atomic<uint64_t> outCompSent{0}, outCompDropped{0}, outCompOff{0}, outCompFlushes{0}; // from the companion
    std::atomic<bool> outFlush{false};                                     // set by the main thread when the host deactivates or ends the plug-in: the next block lets hanging notes go (the host gives a plug-in no way to send events outside process())
    std::atomic<bool> offlineSilence{false};  // the host renders offline: the plug-in outputs silence and says so
    std::atomic<bool> tonesWanted{false};     // the fallback switch
    SharedInfo() {
        for (auto &m : midi) m.store(0);
        for (auto &v : lmValue) v.store(0.f);
        for (auto &v : lmOutVal) v.store(0.f);
    }
    void setLinkText(const char *t) {
        uint32_t q = linkTextSeq.load(std::memory_order_relaxed);
        linkTextSeq.store(q + 1, std::memory_order_release);
        size_t i = 0;
        for (; t[i] && i < sizeof linkText - 1; i++) linkText[i] = t[i];
        linkText[i] = 0;
        linkTextSeq.store(q + 2, std::memory_order_release);
    }
    void getLinkText(char *out, size_t n) const { // a few tries are enough: the writer is quick
        for (int k = 0; k < 20; k++) {
            uint32_t a = linkTextSeq.load(std::memory_order_acquire);
            if (a & 1) continue;
            size_t i = 0;
            for (; i + 1 < n && linkText[i]; i++) out[i] = linkText[i];
            out[i] = 0;
            if (linkTextSeq.load(std::memory_order_acquire) == a) return;
        }
    }
    void pushMidi(uint64_t packed) {
        uint32_t n = midiCount.load(std::memory_order_relaxed);
        midi[n % kMidiKeep].store(packed, std::memory_order_relaxed);
        midiCount.store(n + 1, std::memory_order_release);
    }
};

} // namespace companion

// the window (controller) finds the audio side (processor) of its instance through this table: the processor tells the controller a token in a
// message (IConnectionPoint). It works when both live in one process (Ableton: yes); in another case the window says so and shows nothing.
#include <map>
#include <memory>
#include <mutex>
namespace companion {
inline std::mutex &registryMutex() {
    static std::mutex m;
    return m;
}
inline std::map<int64_t, std::weak_ptr<SharedInfo>> &registryMap() {
    static std::map<int64_t, std::weak_ptr<SharedInfo>> m;
    return m;
}
inline int64_t registryAdd(const std::shared_ptr<SharedInfo> &p) {
    static int64_t next = 1;
    std::lock_guard<std::mutex> lk(registryMutex());
    int64_t t = next++;
    registryMap()[t] = p;
    return t;
}
// P2c: is this instance id already used by another live instance of this process? (a duplicated track copies the id; each instance has its own settings folder, named by the id)
inline bool registryIdTaken(uint32_t id, const SharedInfo *except) {
    std::lock_guard<std::mutex> lk(registryMutex());
    for (auto &kv : registryMap()) {
        auto p = kv.second.lock();
        if (p && p.get() != except && p->instanceId.load() == id) return true;
    }
    return false;
}
inline std::shared_ptr<SharedInfo> registryFind(int64_t t) {
    std::lock_guard<std::mutex> lk(registryMutex());
    auto it = registryMap().find(t);
    return it == registryMap().end() ? nullptr : it->second.lock();
}
inline void registryRemove(int64_t t) {
    std::lock_guard<std::mutex> lk(registryMutex());
    registryMap().erase(t);
}
} // namespace companion
