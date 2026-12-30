#ifndef _USE_MATH_DEFINES
#define _USE_MATH_DEFINES
#endif
#include <cstdlib>
#include <algorithm>
#include <cstring>
#include <vector>
#include <cmath>
#include "processor.h"
#include "snap_text.h"
#include "push_active.h"
#include "instance_numbers.h"
#include <chrono>

#include <cmath>
#include <cstdio>

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivsthostapplication.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/vst/vstspeaker.h"

#include "ids.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

#if defined(_WIN32)
extern "C" __declspec(dllimport) unsigned long __stdcall GetEnvironmentVariableA(const char *name, char *buf, unsigned long size); // (no windows.h here: the SDK's headers and its macros stay as they are)
#endif
namespace companion {
namespace {

std::atomic<uint32_t> gInstanceCounter{0};

constexpr uint32_t kStateMagic = 0x31544356; // "VCT1"
constexpr int32 kStateVersion = 2;       // 2 (P1): version 1 plus chunk records (tag, length, bytes); version 1 still loads
constexpr uint32_t kChunkScript = 0x53445256; // "VRDS": Verdandi's own state (script path, params, psets): empty in P1, the place for it later
constexpr uint32_t kChunkNo = 0x4e445256;     // "VRDN": P2p, the number of this instance (4 bytes; a build that does not know it skips it)
constexpr uint32_t kChunkSnap = 0x50445256;   // "VRDP": P2c, the snapshot of this instance's settings (text; a build that does not know it skips it)
constexpr uint32_t kMaxSnap = 196000;
constexpr uint32_t kMaxChunk = 1u << 24;

uint32_t randomId() {
    // not a security matter: a name for the instance in the log. time and a counter are enough
    uint64_t t = (uint64_t)std::chrono::high_resolution_clock::now().time_since_epoch().count();
    t ^= t >> 29;
    t *= 0xbf58476d1ce4e5b9ULL;
    t ^= t >> 32;
    t += gInstanceCounter.load() * 0x9e3779b9u;
    return (uint32_t)(t & 0xffffffffu) | 1u;
}

double dbToLin(double db) { return db <= kMinGainDb ? 0.0 : std::pow(10.0, db / 20.0); }

double channelHz(int ch) {
    if (ch == 0) return kMainLeftHz;
    if (ch == 1) return kMainRightHz;
    return kAuxBaseHz * std::pow(2.0, (double)(toneVoice(ch - kMainChannels, kStereoAux) * kAuxSemitoneStep) / 12.0);
}

std::string busName(int aux) {
    char b[48];
    if (aux < kStereoAux) {
        std::snprintf(b, sizeof b, kTaggedNames ? "Voices %d+%d (stereo)" : "Voices %d+%d", aux * 2 + 1, aux * 2 + 2);
    } else {
        std::snprintf(b, sizeof b, kTaggedNames ? "Voice %d (mono)" : "Voice %d", aux - kStereoAux + 1);
    }
    return b;
}

} // namespace

CompanionProcessor::CompanionProcessor() {
    if (const char *e = std::getenv("VERDANDI_PUSH_TRACE")) traceCtl_ = e[0] && e[0] != '0';
    if (const char *e = std::getenv("VERDANDI_CC_RESET")) resetCtl_ = (e[0] == '1');
    setControllerClass(kControllerUID);
    info_ = std::make_shared<SharedInfo>();
    for (int i = 0; i < kMaxChannels; i++) {
        phase_[i] = 0.0;
        inc_[i] = 0.0;
    }
    if (kVoiceOutputs) voiceBuf_.assign((size_t)CIPC_VOICES * CIPC_MAX_BLOCK, 0.f);
    ++gInstanceCounter; // (only for randomId())
    takeNumber();
    tag_.id.store(randomId());
    info_->instanceId.store(tag_.id.load());
    info_->tonesOn.store(false);
    link_.reset(new CompanionLink(info_.get(), &tag_));
}

// P2p: the number of this instance: the lowest free one among the instances that exist in this process (instance_numbers.h). The state of the project may change it later (setState).
void CompanionProcessor::takeNumber() {
    uint32_t pinned = 0;
    if (const char *t = std::getenv("VERDANDI_P2F_INSTANCE_NO")) { // CI only: the test host runs one plug-in per program, a DAW counts the plug-ins of ONE program; with this a second host program gets the number of a second plug-in (its own ports)
        int v = std::atoi(t);
        if (v > 0) pinned = (uint32_t)v;
    }
    uint32_t no = 0;
    numId_ = instanceNumbers().add([this](uint32_t n) { tag_.no.store(n); info_->instanceNo.store(n); }, no, pinned);
    tag_.no.store(no);
    info_->instanceNo.store(no);
}

CompanionProcessor::~CompanionProcessor() {
    terminate();
}

tresult PLUGIN_API CompanionProcessor::initialize(FUnknown *context) {
    terminated_ = false;
    if (!numId_) takeNumber(); // (the host started this object again after terminate())
    tresult r = AudioEffect::initialize(context);
    if (r != kResultOk) return r;
    // the host's name (for the log): a question to the host, nothing else happens here (this runs while the host scans the plug-in too)
    if (context) {
        IHostApplication *app = nullptr;
        if (context->queryInterface(IHostApplication::iid, (void **)&app) == kResultOk && app) {
            String128 name = {0};
            if (app->getName(name) == kResultOk) {
                UString128 u(name);
                char buf[128];
                u.toAscii(buf, sizeof buf);
                setHostName(buf);
            }
            app->release();
        }
    }
    addEventInput(USTRING("MIDI in"), 16);
    {   // P2w: the event log (user environment variable VERDANDI_MIDI_LOG=1, off by default)
#ifdef _WIN32
        char lb[8] = {0};
        const unsigned long ln = GetEnvironmentVariableA("VERDANDI_MIDI_LOG", lb, sizeof lb);
        const char *lv = ln > 0 && ln < sizeof lb ? lb : nullptr;
#else
        const char *lv = getenv("VERDANDI_MIDI_LOG");
#endif
        evLog_ = lv && std::strcmp(lv, "1") == 0;
        if (evLog_) logText(&tag_, "MIDI event log is ON (VERDANDI_MIDI_LOG=1): every event written to the host's output list is logged with its channel index, data and sample offset. Remove the variable to switch it off.");
    }
    addEventOutput(USTRING("MIDI out"), 16); // P2v: ONE event output bus: what a script sends to the device "Verdandi host" leaves here (a Live track takes it with MIDI From = this track, the plug-in as source)
#ifdef COMPANION_MIDI_SPIKE
    {
#ifdef _WIN32
        char vb[16] = {0};   // the process's own environment block (a plug-in with a static C runtime has its own copy of the C runtime's environment, which a host's _putenv does not reach)
        unsigned long vn = GetEnvironmentVariableA("VERDANDI_MIDI_SPIKE", vb, sizeof vb);
        const char *sv = vn > 0 && vn < sizeof vb ? vb : nullptr;
#else
        const char *sv = getenv("VERDANDI_MIDI_SPIKE");
#endif
        spikeMap_ = sv && (std::strcmp(sv, "map") == 0 || std::strcmp(sv, "map+live") == 0);
        spikeLive_ = sv && std::strcmp(sv, "map+live") == 0;
        spikeCcBlock_ = sv && std::strcmp(sv, "ccblock") == 0; // P2y part C: the controller-per-block probe
        spike_ = sv && (std::strcmp(sv, "cc") == 0 || std::strcmp(sv, "cc+data") == 0);
        spikeData_ = sv && std::strcmp(sv, "cc+data") == 0;
        logText(&tag_, std::string("MIDI-out probe build (P2v/P2w): one event output bus 'MIDI out' (16 channels) is declared (one event input 'MIDI in', ") + std::to_string(1 + kAuxCount) + " audio outputs). The probe is " + (spikeMap_ ? (spikeLive_ ? "ON (VERDANDI_MIDI_SPIKE=map+live: the channel and event sweep, every event flagged kIsLive)" : "ON (VERDANDI_MIDI_SPIKE=map: the channel and event sweep)") : spike_ ? (spikeData_ ? "ON (VERDANDI_MIDI_SPIKE=cc+data)" : "ON (VERDANDI_MIDI_SPIKE=cc)") : "OFF (VERDANDI_MIDI_SPIKE is not cc, cc+data, map, map+live or ccblock): no probe event is sent"));
    }
#endif
    // P2y (S2): ONE stereo auxiliary audio INPUT "Sidechain", not active by default. Declared first among the buses of its kind (inputs and outputs are numbered apart, so the output
    // bus order and the plug-in's ids do not change). Nothing is read from it in this phase: norns' input stays digital silence (S3 of plugin/docs/design-plugin-audio.md)
    addAudioInput(USTRING("Sidechain"), SpeakerArr::kStereo, kAux, 0);
    addAudioOutput(USTRING("Main"), SpeakerArr::kStereo, kMain, BusInfo::kDefaultActive);
    for (int a = 0; a < kAuxCount; a++) {
        UString128 name(busName(a).c_str());
        addAudioOutput(name, auxChannelsOf(a) == 1 ? SpeakerArr::kMono : SpeakerArr::kStereo, kAux, COMPANION_AUX_DEFAULT_ACTIVE ? BusInfo::kDefaultActive : 0);
    }
    info_->busActiveMask.store(1u | (COMPANION_AUX_DEFAULT_ACTIVE ? ((1u << kBusCount) - 2u) : 0u));
    logRegister(&ring_, &tag_);
    registered_ = true;
    token_ = registryAdd(info_);
    return kResultOk;
}

tresult PLUGIN_API CompanionProcessor::terminate() {
    if (terminated_) return kResultOk;
    terminated_ = true;
    info_->outFlush.store(true, std::memory_order_release); // P2v
    { std::lock_guard<std::mutex> g(info_->hookMx); info_->dirtyHook = nullptr; } // P2m
    if (link_) link_->stop();
    pushActive().remove(info_->instanceNo.load()); // P2o: this instance is no candidate for the Push any more (if it was the active one, every other instance reads the Push again)
    if (numId_) { instanceNumbers().release(numId_); numId_ = 0; } // P2p: its number is free again
    if (acquired_) {
        acquired_ = false;
        info_->active.store(false);
        logRelease();
    }
    if (registered_) {
        registered_ = false;
        logUnregister(&ring_);
    }
    if (token_) {
        registryRemove(token_);
        token_ = 0;
    }
    return AudioEffect::terminate();
}

tresult PLUGIN_API CompanionProcessor::setActive(TBool state) {
    if (state) {
        if (!acquired_) {
            acquired_ = true;
            logAcquire(); // the log thread starts here, when audio is about to run: never while the host scans
        }
        info_->active.store(true);
        firstBlock_ = true;
        offlineLogged_ = false;
        lastFlags_ = 0xFFFFFFFFu;
        lastTempo_ = -1.0;
        sinceBeat_ = 0;
        winSamples_ = 0;
        minBlock_ = 0x7fffffff;
        maxBlock_ = 0;
        winStart_ = std::chrono::steady_clock::now();
        curGain_ = -1.f; // the first block starts at the target (no ramp from nothing)
        curTones_ = -1.f;
        LogRecord r;
        r.type = LT_ACTIVE;
        r.a = 1;
        push(r);
        sendToken();
        // the companion starts here, when audio is activated: never while the host scans
        seenEpoch_ = 0;
        outEpoch_ = 0;
        prevBlockUs_ = 0;
        priming_ = true;
        wasOffline_ = false;
        offlineSaid_ = false;
        wasRunning_ = false;
        nMidi_ = 0;
        blockNo_ = 0;
        fastWindows_ = 0;
        fastRender_ = false;
        if (procMode_ != kOffline && info_->offlineSilence.exchange(false, std::memory_order_relaxed)) { // back in real-time: the "OFFLINE ... real-time only" text of the pass before is over
            LogRecord e;
            e.type = LT_OFFLINE;
            e.a = 4;
            e.v[0] = (double)info_->midiDropOffline.load(std::memory_order_relaxed);
            push(e);
        }
        if (procMode_ == kOffline) {
            // a freeze of another track, or an export: nothing is sent to the companion, a companion that runs is held as it is (and none is started for a render)
            link_->offlineHold((uint32_t)(sampleRate_ > 0 ? sampleRate_ : 48000.0), (uint32_t)(setupMaxBlock_ > 0 ? setupMaxBlock_ : 512));
        } else {
            instanceNumbers().settle(numId_); // P2p: the companion runs with this number: no state of another instance takes it away
            link_->start((uint32_t)(sampleRate_ > 0 ? sampleRate_ : 48000.0), (uint32_t)(setupMaxBlock_ > 0 ? setupMaxBlock_ : 512));
        }
    } else {
        LogRecord r;
        r.type = LT_ACTIVE;
        r.a = 0;
        push(r);
        info_->active.store(false);
        info_->outFlush.store(true, std::memory_order_release); // P2v: what hangs is let go in the next block the host gives (it can only be done inside process())
        link_->release(); // kept for a while (the host may activate again at once); terminate() ends it for good
        if (acquired_) {
            // the record above is written by the log thread before it stops (it drains once more when it ends)
            acquired_ = false;
            logRelease();
        }
    }
    return AudioEffect::setActive(state);
}

tresult PLUGIN_API CompanionProcessor::setProcessing(TBool state) {
    if (!state) info_->outFlush.store(true, std::memory_order_release); // P2v: the host stops the plug-in (a device switch off, a bypass): hanging notes go in the next block
    if (state && info_->active.load()) link_->revive(); // P2c: Live's device switch (off, on) comes here, not to setActive
    return AudioEffect::setProcessing(state);
}

tresult PLUGIN_API CompanionProcessor::activateBus(MediaType type, BusDirection dir, int32 index, TBool state) {
    if (type == kAudio && dir == kInput && index == 0) {
        sidechainOn_.store(state != 0, std::memory_order_relaxed);
        logText(&tag_, state ? "input bus 0 (Sidechain) switched ON by the host: its audio goes into norns' audio input" : "input bus 0 (Sidechain) switched off by the host: norns' audio input is silent");
    }
    if (type == kAudio && dir == kOutput && index >= 0 && index < kBusCount) {
        uint32_t bit = 1u << index;
        if (state) info_->busActiveMask.fetch_or(bit); else info_->busActiveMask.fetch_and(~bit);
        char b[160];
        std::snprintf(b, sizeof b, "output bus %d (%s) switched %s by the host", (int)index, index == 0 ? "Main" : busName((int)index - 1).c_str(), state ? "ON" : "off");
        logText(&tag_, b);
    }
    return AudioEffect::activateBus(type, dir, index, state);
}

tresult PLUGIN_API CompanionProcessor::setupProcessing(ProcessSetup &setup) {
    sampleRate_ = setup.sampleRate;
    setupMaxBlock_ = setup.maxSamplesPerBlock;
    for (int c = 0; c < kTotalChannels; c++) {
        inc_[c] = 2.0 * M_PI * channelHz(c) / (setup.sampleRate > 0 ? setup.sampleRate : 48000.0);
    }
    info_->sampleRate.store(setup.sampleRate);
    info_->maxBlock.store(setup.maxSamplesPerBlock);
    info_->processMode.store((int32_t)setup.processMode);
    procMode_ = (int32_t)setup.processMode;
    if (setup.processMode == kOffline) info_->offlineSeen.store(true);
    char b[220];
    std::snprintf(b, sizeof b, "setup: sample rate %.0f Hz, max block %d, process mode %s, %s%s", setup.sampleRate, (int)setup.maxSamplesPerBlock,
                  setup.processMode == kRealtime ? "realtime" : setup.processMode == kPrefetch ? "prefetch" : "OFFLINE",
                  setup.symbolicSampleSize == kSample32 ? "32 bit float" : "64 bit float",
                  setup.processMode == kOffline ? " (OFFLINE RENDERING: this plug-in is real-time only)" : "");
    logText(&tag_, b);
    return AudioEffect::setupProcessing(setup);
}

tresult PLUGIN_API CompanionProcessor::canProcessSampleSize(int32 symbolicSampleSize) {
    return symbolicSampleSize == kSample32 ? kResultTrue : kResultFalse;
}

tresult PLUGIN_API CompanionProcessor::setBusArrangements(SpeakerArrangement *inputs, int32 numIns, SpeakerArrangement *outputs, int32 numOuts) {
    // P2y: no input (as before) or the one Sidechain input, stereo. Anything else is refused (the host then asks again with the bus's own arrangement)
    if (numIns < 0 || numIns > 1 || numOuts != kBusCount) return kResultFalse;
    if (numIns == 1 && inputs[0] != SpeakerArr::kStereo) return kResultFalse;
    if (outputs[0] != SpeakerArr::kStereo) return kResultFalse;
    for (int a = 0; a < kAuxCount; a++) {
        if (outputs[1 + a] != (auxChannelsOf(a) == 1 ? SpeakerArr::kMono : SpeakerArr::kStereo)) return kResultFalse;
    }
    return kResultTrue;
}

tresult PLUGIN_API CompanionProcessor::connect(IConnectionPoint *other) {
    tresult r = AudioEffect::connect(other);
    if (r == kResultTrue || r == kResultOk) {
        sendToken();
        info_->logTag = &tag_;
        std::lock_guard<std::mutex> g(info_->hookMx);
        info_->dirtyHook = [this]() { sendDirty(); };
    }
    return r;
}

void CompanionProcessor::sendDirty() {
    if (IMessage *msg = allocateMessage()) {
        msg->setMessageID("VCDirty");
        sendMessage(msg);
        msg->release();
    }
}

void CompanionProcessor::sendToken() {
    if (!token_) return;
    if (IMessage *msg = allocateMessage()) {
        msg->setMessageID("VCInfo");
        msg->getAttributes()->setInt("token", token_);
        sendMessage(msg);
        msg->release();
    }
}


// ---- state: the one small test value, the gain, the tones switch, the id of this instance, and how often the host saved it
tresult PLUGIN_API CompanionProcessor::getState(IBStream *state) {
    if (!state) return kResultFalse;
    uint32_t n = info_->saveCount.fetch_add(1) + 1;
    IBStreamer s(state, kLittleEndian);
    s.writeInt32u(kStateMagic);
    s.writeInt32(kStateVersion);
    s.writeInt32(info_->testValue.load());
    s.writeDouble(info_->gainDb.load());
    s.writeInt32(info_->tonesOn.load() ? 1 : 0);
    s.writeInt32u(info_->instanceId.load());
    s.writeInt32u(n);
    // chunks (version 2): the state of Verdandi itself will live here (P1 writes an empty one: the place is reserved, nothing is stored yet)
    // P2b: the record of this instance's real grids and arcs (text; empty while nothing is known, as in P1)
    {
        std::string rec = info_->getDevRecord();
        s.writeInt32u(kChunkScript);
        s.writeInt32u((uint32_t)rec.size());
        if (!rec.empty()) s.writeRaw(rec.data(), (int32)rec.size());
    }
    {   // P2p: the number of this instance ("Verdandi plug-in 2"): it comes back as it was when the project is opened again
        instanceNumbers().settle(numId_);
        s.writeInt32u(kChunkNo);
        s.writeInt32u(4);
        s.writeInt32u(info_->instanceNo.load());
    }
    {   // P2c: the snapshot of the settings (script, params, mods, system settings, grid slots, audio settings): nothing else of the folder, no audio, tape or samples
        std::string snap = dropRestartOnly(info_->getSnapshot()); // P2k: what is for a restart only is not the project's
        if (snap.size() > kMaxSnap) snap.clear();
        if (!snap.empty()) {
            s.writeInt32u(kChunkSnap);
            s.writeInt32u((uint32_t)snap.size());
            s.writeRaw(snap.data(), (int32)snap.size());
        }
    }
    if (kLiveMap) {   // version 13: LIVE MAP: the map text (which norns parameter sits in which slot, the names) and the last value of each slot. Never the pset: the map belongs to the project
        const std::string lm = info_->getLmap();
        if (!lm.empty() && lm.size() <= kMaxLmapText) {
            float vals[kLmapSlots];
            for (int i = 0; i < kLmapSlots; i++) vals[i] = info_->lmValue[i].load(std::memory_order_relaxed);
            const std::string chunk = lmapMakeChunk(lm, vals);
            s.writeInt32u(kChunkLmap);
            s.writeInt32u((uint32_t)chunk.size());
            s.writeRaw(chunk.data(), (int32)chunk.size());
        }
    }
    info_->dirty.baseline(info_->getSnapshot()); // P2m: this is what the project holds now: the cross can come again for the next change
    char b[160];
    std::snprintf(b, sizeof b, "state SAVED by the host (save number %u): test value %d, gain %.1f dB, tones %s", n, (int)info_->testValue.load(), info_->gainDb.load(), info_->tonesOn.load() ? "on" : "off");
    logText(&tag_, b);
    return kResultOk;
}

tresult PLUGIN_API CompanionProcessor::setState(IBStream *state) {
    if (!state) return kResultFalse;
    IBStreamer s(state, kLittleEndian);
    uint32 magic = 0;
    int32 version = 0, test = 0, tones = 1;
    double gain = kDefaultGainDb;
    uint32 id = 0, count = 0, savedNo = 0;
    if (!s.readInt32u(magic) || magic != kStateMagic || !s.readInt32(version) || version < 1 || version > kStateVersion) {
        logText(&tag_, "state RESTORE failed: not a state of this plug-in (ignored)");
        return kResultFalse;
    }
    if (!s.readInt32(test) || !s.readDouble(gain) || !s.readInt32(tones) || !s.readInt32u(id) || !s.readInt32u(count)) {
        logText(&tag_, "state RESTORE failed: the state is cut short (ignored)");
        return kResultFalse;
    }
    const std::string oldRec = info_->getDevRecord(), oldSnap = info_->getSnapshot(), oldLmap = info_->getLmap();
    std::string newLmap = oldLmap;
    std::vector<float> newLmapVals;
    bool haveLmap = false;
    const uint32_t oldId = info_->instanceId.load();
    std::string newRec = oldRec, newSnap = oldSnap;
    const bool wasStarted = link_ && link_->started(); // (true: the host gives the state after the companion started)
    // chunks of a version 2 state: read what is known, skip the rest (a state written by a newer build must not fail)
    if (version >= 2) {
        uint32 tag = 0, len = 0;
        while (s.readInt32u(tag) && s.readInt32u(len)) {
            if (len > kMaxChunk) break;
            if (tag == kChunkScript && len > 0 && len <= 4096) { // P2b: the record of the real grids and arcs
                std::string rec(len, '\0');
                if (s.readRaw(&rec[0], (int32)len) != (int32)len) break;
                newRec = rec;
                continue;
            }
            if (tag == kChunkNo && len == 4) { // P2p: the number of this instance
                uint32 v = 0;
                if (!s.readInt32u(v)) break;
                savedNo = v;
                continue;
            }
            if (tag == kChunkSnap && len > 0 && len <= kMaxSnap) { // P2c
                std::string sn(len, '\0');
                if (s.readRaw(&sn[0], (int32)len) != (int32)len) break;
                newSnap = sn;
                continue;
            }
            if (tag == kChunkLmap && kLiveMap && len >= 8 && len <= kMaxChunk) { // version 13: LIVE MAP (the chunk is read whole; a cut or foreign one is ignored: the project then simply has no map)
                std::string blob(len, '\0');
                if (s.readRaw(&blob[0], (int32)len) != (int32)len) break;
                if (lmapParseChunk(blob, newLmap, newLmapVals)) haveLmap = true;
                continue;
            }
            if (len && !s.skip((TSize)len)) break;
        }
    } else {
        tones = 0; // a P0 project: its test tones were switched on for the test, Verdandi must not be hidden by them
    }
    if (test < 0) test = 0;
    if (test > kTestValueMax) test = kTestValueMax;
    if (gain < kMinGainDb) gain = kMinGainDb;
    if (gain > kMaxGainDb) gain = kMaxGainDb;
    info_->testValue.store(test);
    info_->gainDb.store(gain);
    info_->tonesOn.store(tones != 0);
    if (id) {
        // P2c: a duplicated track copies the id; each instance has its own settings folder, named by its id: the copy gets an id of its own (and fills its folder from the copied snapshot)
        if (registryIdTaken(id, info_.get())) {
            uint32_t nid = randomId();
            while (registryIdTaken(nid, info_.get()) || nid == id) nid = randomId() + 1;
            char b2[160];
            std::snprintf(b2, sizeof b2, "state: the id %08x is used by another instance of this host (a duplicated track): this instance gets the id %08x", id, nid);
            logText(&tag_, b2);
            id = nid;
        }
        info_->instanceId.store(id);
        tag_.id.store(id);
    }
    // P2p: the number: the saved one if it is free (or only held for the moment by an instance whose state has not come yet), otherwise the lowest free one; a project without a number keeps what it has
    const uint32_t oldNo = info_->instanceNo.load();
    const uint32_t newNo = numId_ ? instanceNumbers().restore(numId_, savedNo) : oldNo;
    const bool renumber = newNo && newNo != oldNo;
    auto applyNumber = [this, newNo]() { tag_.no.store(newNo); info_->instanceNo.store(newNo); };
    if (renumber && !wasStarted) applyNumber();
    {
        char nb[200];
        if (renumber) std::snprintf(nb, sizeof nb, "instance number: %u (the project had %u saved%s; the number was %u until now)", newNo, savedNo, savedNo == newNo ? "" : ", it is used by another instance", oldNo);
        else std::snprintf(nb, sizeof nb, "instance number: %u (%s)", newNo ? newNo : oldNo, savedNo ? "as saved in the project" : "the project has no saved number: this one is kept and saved with the next save");
        logText(&tag_, nb);
    }
    if (kLiveMap && haveLmap) {   // version 13: the map and the slot values the project holds (the map is parsed once so that a text that is not a map is not kept)
        LmapMap lm;
        if (!lmapParse(newLmap, lm)) newLmap.clear();
        info_->setLmap(newLmap);
        for (int i = 0; i < kLmapSlots; i++) {
            float v = i < (int)newLmapVals.size() ? newLmapVals[(size_t)i] : 0.f;
            info_->lmValue[i].store((v >= 0.f && v <= 1.f) ? v : 0.f, std::memory_order_relaxed);
        }
    }
    info_->setDevRecord(newRec);
    info_->setSnapshot(newSnap);
    info_->dirty.baseline(newSnap); // P2m: a project that was just opened is not a changed project
    info_->saveCount.store(count);
    if (wasStarted && (newRec != oldRec || newSnap != dropRestartOnly(oldSnap) || (kLiveMap && haveLmap && lmapCanon(newLmap) != lmapCanon(oldLmap)) || (id && id != oldId) || renumber)) link_->restartForState([&]() { if (renumber) applyNumber(); }); // P2c: the host gave the state after the start (P2p: a new number also needs a new companion: its ports and its window names carry the number)
    char b[200];
    std::snprintf(b, sizeof b, "state RESTORED from the host (it had been saved %u times): test value %d, gain %.1f dB, tones %s, this instance is %08x", count, (int)test, gain, tones ? "on" : "off", id);
    logText(&tag_, b);
    {   // P2c: what the project handed over about devices and settings (so that a project that comes back without them can be told from one that never had them), and whether the companion had started already
        std::string one = newRec;
        for (auto &c : one) if (c == '\n') c = ';';
        std::string t = "state RESTORED: record of real grids and arcs: " + (one.empty() ? std::string("(none)") : one) + "; snapshot of settings: " + std::to_string(newSnap.size()) + " bytes; companion already started: " + (wasStarted ? "YES" : "no");
        logText(&tag_, t.c_str());
    }
    return kResultOk;
}

// ---- audio. nothing here allocates, locks or waits
uint32_t CompanionProcessor::voiceMask() const {
    if (!kVoiceOutputs) return 0;
    const uint32_t act = info_->busActiveMask.load(std::memory_order_relaxed);
    uint32_t m = 0;
    for (int v = 0; v < CIPC_VOICES; v++) {
        const int mono = voiceMonoAux(v), pair = voicePairAux(v);
        if ((mono >= 0 && ((act >> (1 + mono)) & 1u)) || (pair >= 0 && ((act >> (1 + pair)) & 1u))) m |= 1u << v;
    }
    return m;
}

// version 11: voice v (0..5) goes to its mono bus "Voice v+1 (mono)" and to channel (v & 1) of its pair "Voices ..(stereo)", when those buses are on. The same signal on both when both are on (nothing is doubled in the
// main mix: the companion takes the voice out of it once). Not while the test tones are on (the tones are the test of what a bus carries), and not while there is no sound from norns (the buses stay silent, as renderTones left them)
void CompanionProcessor::renderVoices(ProcessData &data) {
    if (!kVoiceOutputs || voiceFrames_ == 0) return;
    const uint32_t n = voiceFrames_;
    const uint32_t total = data.numSamples > 0 ? (uint32_t)data.numSamples : n;
    for (int b = 1; b < data.numOutputs && b < kBusCount; b++) {
        AudioBusBuffers &out = data.outputs[b];
        if (out.numChannels <= 0 || !out.channelBuffers32) continue;
        if (!((info_->busActiveMask.load(std::memory_order_relaxed) >> b) & 1u)) continue;
        const int aux = b - 1;
        for (int32 c = 0; c < out.numChannels && c < auxChannelsOf(aux); c++) {
            float *buf = out.channelBuffers32[c];
            if (!buf) continue;
            const int v = aux < kStereoAux ? 2 * aux + c : aux - kStereoAux;
            if (v < 0 || v >= CIPC_VOICES) continue;
            const float *src = voiceBuf_.data() + (size_t)v * CIPC_MAX_BLOCK;
            const uint32_t k = n < total ? n : total;
            for (uint32_t i = 0; i < k; i++) buf[i] = src[i];
            for (uint32_t i = k; i < total; i++) buf[i] = 0.f;
        }
        out.silenceFlags = 0;
    }
}

void CompanionProcessor::renderTones(ProcessData &data) {
    const int32 n = data.numSamples;
    const float targetGain = (float)dbToLin(info_->gainDb.load(std::memory_order_relaxed));
    const float targetOn = info_->tonesOn.load(std::memory_order_relaxed) ? 1.f : 0.f;
    float g0 = curGain_ < 0.f ? targetGain : curGain_;
    float o0 = curTones_ < 0.f ? targetOn : curTones_;
    const float g1 = targetGain, o1 = targetOn;
    const float a0 = g0 * o0, a1 = g1 * o1;
    const float step = n > 0 ? (a1 - a0) / (float)n : 0.f;
    int ch0 = 0;
    const bool silent = a0 == 0.f && a1 == 0.f;
    tonesAudible_ = !silent;
    for (int32 b = 0; b < data.numOutputs && b < kBusCount; b++) {
        AudioBusBuffers &out = data.outputs[b];
        const int busCh = b == 0 ? kMainChannels : auxChannelsOf(b - 1);
        if (b == 0 && silent) { // tones off: the main output is Verdandi's (renderMain)
            ch0 += busCh;
            continue;
        }
        if (out.numChannels > 0 && out.channelBuffers32) {
            for (int32 c = 0; c < out.numChannels && c < busCh; c++) {
                float *buf = out.channelBuffers32[c];
                if (!buf) continue;
                const int ch = ch0 + c;
                double ph = phase_[ch];
                const double inc = inc_[ch];
                float amp = a0;
                if (silent) {
                    for (int32 i = 0; i < n; i++) buf[i] = 0.f;
                    continue;
                }
                for (int32 i = 0; i < n; i++) {
                    buf[i] = amp * (float)std::sin(ph);
                    ph += inc;
                    amp += step;
                }
                if (ph > 2.0 * M_PI) ph = std::fmod(ph, 2.0 * M_PI);
                phase_[ch] = ph;
            }
            out.silenceFlags = (a0 == 0.f && a1 == 0.f) ? (((uint64)1 << out.numChannels) - 1) : 0;
        }
        ch0 += busCh;
    }
    curGain_ = g1;
    curTones_ = o1;
}

void CompanionProcessor::queueMidi(uint8_t status, uint8_t d1, uint8_t d2, int32_t offset) {
    if ((status & 0xf0) == 0xa0) {
        // polyphonic pressure (a Push 2 sends it for every pad many times a second): only the last value per key and channel of a block is sent, the earlier ones of the same block are replaced
        for (uint32_t i = 0; i < nMidi_; i++) {
            if (mbuf_[i].status == status && mbuf_[i].d1 == (d1 & 0x7f)) {
                mbuf_[i].d2 = d2 & 0x7f;
                info_->midiPressureMerged.fetch_add(1, std::memory_order_relaxed);
                return;
            }
        }
    }
    if (nMidi_ >= 256) {
        info_->midiOverflow.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    cipc_midi &m = mbuf_[nMidi_++];
    m.status = status;
    m.d1 = d1 & 0x7f;
    m.d2 = d2 & 0x7f;
    m.pad = 0;
    m.offset = (uint16_t)(offset < 0 ? 0 : (offset > 0xffff ? 0xffff : offset));
    m.pad2 = 0;
    m.block_no = blockNo_;
}

// P2v: MIDI out. What a script or mod sent to the device "Verdandi host" (the companion queued it with the time it was sent) is put into this block as VST3 events on the one event output bus, channel and data as sent
// (no change of channel). Kinds: note on / off, polyphonic pressure, controller, program change, channel pressure, pitch bend; controllers, bend, pressure and program change use the legacy CC out event (the same way the
// P2s and P2t spikes did). Hanging notes: what really went out is tracked, and let go when the host deactivates the plug-in (the next block), when the companion restarted or ended, and never twice.
void CompanionProcessor::emitMidiOut(ProcessData &data) {
    SharedInfo &I = *info_;
    CompanionLink &lk = *link_;
    const uint64_t nowUs = cipc_now_us();
    evBlocks_++;
    const uint64_t prevUs = prevBlockUs_;
    prevBlockUs_ = nowUs;
    cipc_t *ipc = lk.active() ? lk.ipc() : nullptr;
    IEventList *out = data.outputEvents;
    const int32 n = data.numSamples;
    const bool offline = data.processMode == kOffline;
    uint32_t refused = 0;
    auto put = [&](uint8_t st, uint8_t d1, uint8_t d2, int32 off) {
        if (!out) return;
        uint8_t kind = st & 0xf0;
        if (kind == 0x90 && d2 == 0) { st = (uint8_t)(0x80 | (st & 0x0f)); kind = 0x80; }
        const int16 ch = (int16)(st & 0x0f);
        Event e = {};
        e.busIndex = 0;
        e.sampleOffset = off;
        e.ppqPosition = 0;
        e.flags = 0;
        switch (kind) {
        case 0x90: e.type = Event::kNoteOnEvent; e.noteOn.channel = ch; e.noteOn.pitch = (int16)d1; e.noteOn.velocity = (float)d2 / 127.f; e.noteOn.length = 0; e.noteOn.tuning = 0.f; e.noteOn.noteId = -1; break;
        case 0x80: e.type = Event::kNoteOffEvent; e.noteOff.channel = ch; e.noteOff.pitch = (int16)d1; e.noteOff.velocity = (float)d2 / 127.f; e.noteOff.noteId = -1; e.noteOff.tuning = 0.f; break;
        case 0xa0: e.type = Event::kPolyPressureEvent; e.polyPressure.channel = ch; e.polyPressure.pitch = (int16)d1; e.polyPressure.pressure = (float)d2 / 127.f; e.polyPressure.noteId = -1; break;
        case 0xb0: e.type = Event::kLegacyMIDICCOutEvent; e.midiCCOut.channel = (int8)ch; e.midiCCOut.controlNumber = (uint8)d1; e.midiCCOut.value = (int8)d2; e.midiCCOut.value2 = 0; break;
        case 0xc0: e.type = Event::kLegacyMIDICCOutEvent; e.midiCCOut.channel = (int8)ch; e.midiCCOut.controlNumber = (uint8)kCtrlProgramChange; e.midiCCOut.value = (int8)d1; e.midiCCOut.value2 = 0; break;
        case 0xd0: e.type = Event::kLegacyMIDICCOutEvent; e.midiCCOut.channel = (int8)ch; e.midiCCOut.controlNumber = (uint8)kAfterTouch; e.midiCCOut.value = (int8)d1; e.midiCCOut.value2 = 0; break;
        case 0xe0: e.type = Event::kLegacyMIDICCOutEvent; e.midiCCOut.channel = (int8)ch; e.midiCCOut.controlNumber = (uint8)kPitchBend; e.midiCCOut.value = (int8)d1; e.midiCCOut.value2 = (int8)d2; break;
        default: return;
        }
        if (out->addEvent(e) != kResultOk) { refused++; return; }
        if (evLog_) {   // P2w: what was written, as written (channel index = the low nibble of the status byte, nothing else is added to it)
            LogRecord r;
            r.type = LT_MIDIEVT;
            r.a = kind == 0x90 ? 1 : kind == 0x80 ? 2 : kind == 0xa0 ? 3 : kind == 0xb0 ? 4 : kind == 0xc0 ? 5 : kind == 0xd0 ? 6 : 7;
            r.b = (uint16_t)ch; r.c = d1; r.d = d2;
            r.v[0] = off; r.v[1] = n; r.i = evBlocks_;
            push(r);
        }
        outTrack_.sent(st, d1, d2);
        if (kind == 0x90 || kind == 0x80) I.outNotes.fetch_add(1, std::memory_order_relaxed);
        else if (kind == 0xe0) I.outBend.fetch_add(1, std::memory_order_relaxed);
        else if (kind == 0xb0) I.outCC.fetch_add(1, std::memory_order_relaxed);
        else I.outOther.fetch_add(1, std::memory_order_relaxed);
        if (!outFirstLogged_) {
            outFirstLogged_ = true;
            LogRecord r;
            r.type = LT_MIDIOUT; r.a = 0; r.b = st; r.c = d1; r.d = d2;
            push(r);
        }
    };
    // 1. the companion restarted (a new epoch): what was queued is old, and what hangs is let go. Also when it is not running at all (it ended): nothing will ever end the notes it started
    bool why2 = false;
    if (ipc) {
        const uint32_t ep = lk.epoch();
        if (ep != outEpoch_) {
            outEpoch_ = ep;
            cipc_store(&ipc->sh->out_r, cipc_load(&ipc->sh->out_w));
            why2 = true;
        }
    }
    const bool whyOff = I.outFlush.exchange(false, std::memory_order_acq_rel);
    if (!lk.running() && outTrack_.any()) why2 = true;
    if ((whyOff || why2) && outTrack_.any()) {
        if (out && !offline) {
            const unsigned made = outTrack_.release([&](uint8_t st, uint8_t d1, uint8_t d2) { put(st, d1, d2, 0); });
            I.outReleased.fetch_add(made, std::memory_order_relaxed);
            LogRecord r;
            r.type = LT_MIDIOUT; r.a = 1; r.v[0] = made; r.v[1] = whyOff ? 1 : 2;
            push(r);
        } else if (whyOff) {
            I.outFlush.store(true, std::memory_order_release); // no list to write to now: try again in the next block
        }
    } else if (whyOff && !outTrack_.any()) {
        // nothing hangs: nothing to do
    }
    // 2. what norns queued
    if (ipc && lk.running()) {
        const uint32_t got = cipc_plugin_pop_out(ipc, obuf_, 512);
        const uint32_t rate = (uint32_t)(sampleRate_ > 1000.0 ? sampleRate_ : 48000.0);
        for (uint32_t i = 0; i < got; i++) {
            const cipc_midi_out &m = obuf_[i];
            if (offline) { I.outOffline.fetch_add(1, std::memory_order_relaxed); continue; }   // a freeze or an export: nothing is played (Verdandi is real-time only)
            if (!out) { I.outNoList.fetch_add(1, std::memory_order_relaxed); continue; }
            put(m.status, m.d1, m.d2, midiOutOffset(m.time_us, prevUs, rate, n));
        }
    }
    if (refused) {
        I.outHostRefused.fetch_add(refused, std::memory_order_relaxed);
        LogRecord r;
        r.type = LT_MIDIOUT; r.a = 2; r.v[0] = refused;
        push(r);
    }
}

// Verdandi's stereo sound on the main output. The audio thread never waits: it hands the block to the companion and takes what is ready (see companion_ipc.h)
void CompanionProcessor::renderMain(ProcessData &data, const cipc_desc &desc, bool offline) {
    if (data.numOutputs < 1) return;
    AudioBusBuffers &mb = data.outputs[0];
    if (mb.numChannels < 2 || !mb.channelBuffers32) return;
    float *L = mb.channelBuffers32[0], *R = mb.channelBuffers32[1];
    const uint32_t n = desc.frames > CIPC_MAX_BLOCK ? CIPC_MAX_BLOCK : desc.frames;
    CompanionLink &lk = *link_;
    bool sound = false;
    voiceFrames_ = 0;
    if (kVoiceOutputs && lk.active()) cipc_store(&lk.ipc()->sh->plug_voice_mask, voiceMask()); // the companion reads which voices' outputs are in use (written every block: one store, and a restarted companion needs no resend)
    if (offline) {
        info_->offlineSilence.store(true, std::memory_order_relaxed);
        if (lk.active()) cipc_store(&lk.ipc()->sh->plug_offline, 1);
        wasOffline_ = true;
        if (nMidi_) {
            info_->midiPreDropped.fetch_add(nMidi_, std::memory_order_relaxed);
            info_->midiDropOffline.fetch_add(nMidi_, std::memory_order_relaxed); // events the host delivered during an offline pass (freeze / export): they cannot be played, they are counted
        }
        if (!offlineSaid_) {
            offlineSaid_ = true;
            LogRecord r;
            r.type = LT_OFFLINE;
            r.a = 2; // "real-time only"
            push(r);
        }
    } else if (lk.active()) {
        cipc_t *ipc = lk.ipc();
        if (wasOffline_ || info_->offlineSilence.load(std::memory_order_relaxed)) { // (also when this activation never saw an offline block: Live sets the plug-in up again after the pass)
            wasOffline_ = false;
            offlineSaid_ = false;
            info_->offlineSilence.store(false, std::memory_order_relaxed);
            {
                LogRecord r;
                r.type = LT_OFFLINE;
                r.a = 4; // "back in real-time"
                r.v[0] = (double)info_->midiDropOffline.load(std::memory_order_relaxed);
                push(r);
            }
            cipc_store(&ipc->sh->plug_offline, 0);
            cipc_store(&ipc->sh->fifo_r, cipc_load(&ipc->sh->fifo_w)); // what was left from before is old
            cipc_plugin_input_reset(ipc);
            priming_ = true;
        }
        uint32_t ep = lk.epoch();
        if (ep != seenEpoch_) { // the companion (re)started: begin again
            seenEpoch_ = ep;
            cipc_store(&ipc->sh->fifo_r, cipc_load(&ipc->sh->fifo_w));
            cipc_plugin_input_reset(ipc);
            priming_ = true;
        }
        if (lk.running()) {
            // S3: the Sidechain's audio goes with the block (left to left, right to right; a mono bus is copied to both; a channel the host marks silent is silence, whatever its buffer holds; nothing
            // chosen, the bus inactive or no buffers: no input is sent and the block's input is silence). No allocation: the host's own buffers are read.
            const float *inL = nullptr, *inR = nullptr;
            uint32_t nin = 0;
            if (sidechainOn_.load(std::memory_order_relaxed) && data.numInputs >= 1 && data.inputs && data.inputs[0].numChannels >= 1 && data.inputs[0].channelBuffers32) {
                AudioBusBuffers &ib = data.inputs[0];
                const float *a = ib.channelBuffers32[0];
                const float *b = ib.numChannels >= 2 ? ib.channelBuffers32[1] : nullptr;
                const bool silA = ((ib.silenceFlags >> 0) & 1u) != 0, silB = ib.numChannels >= 2 ? (((ib.silenceFlags >> 1) & 1u) != 0) : silA;
                inL = (a && !silA) ? a : nullptr;
                inR = ib.numChannels >= 2 ? ((b && !silB) ? b : nullptr) : inL; // mono: the one channel to both sides
                if (inL || inR) nin = n;
            }
            cipc_plugin_push_block_in(ipc, &desc, mbuf_, nMidi_, inL, inR, nin);
            if (priming_ && cipc_plugin_fifo_level(ipc) >= lk.prime()) priming_ = false;
            if (!priming_) {
                uint32_t got;
                if (kVoiceOutputs) { // version 11: the six voices of the same frames, popped together with the main pair (the same latency); renderVoices puts them on the buses that are on
                    float *vp[CIPC_VOICES];
                    for (int j = 0; j < CIPC_VOICES; j++) vp[j] = voiceBuf_.data() + (size_t)j * CIPC_MAX_BLOCK;
                    got = cipc_plugin_pop_audio_v(ipc, L, R, vp, n);
                    voiceFrames_ = n;
                } else {
                    got = cipc_plugin_pop_audio(ipc, L, R, n);
                }
                if (got < n) {
                    cipc_add(&ipc->sh->plug_underruns, 1);
                    priming_ = true;
                }
                sound = true;
            }
        } else if (nMidi_) {
            info_->midiPreDropped.fetch_add(nMidi_, std::memory_order_relaxed); // Verdandi is not up yet: this MIDI is lost (counted, shown)
            info_->midiDropStarting.fetch_add(nMidi_, std::memory_order_relaxed);
        }
    }
    {
        // what was not filled with Verdandi's sound is silence: the whole block the host gave (a host block can be larger than the shared memory takes: the part beyond it is silent, never left as it was)
        const uint32_t total = data.numSamples > 0 ? (uint32_t)data.numSamples : n;
        for (uint32_t i = sound ? n : 0; i < total; i++) L[i] = R[i] = 0.f;
    }
    mb.silenceFlags = sound ? 0 : 3;
}

// ---- version 13, LIVE MAP (audio thread; nothing here allocates, locks or waits)
void CompanionProcessor::lmapFromHost(int slot, double v) {
    SharedInfo &I = *info_;
    if (slot < 0 || slot >= kLmapSlots) return;
    if (v < 0.0) v = 0.0;
    if (v > 1.0) v = 1.0;
    const uint64_t bit = 1ull << (slot & 63);
    if (I.lmTouching[slot >> 6].load(std::memory_order_relaxed) & bit) { // the touch's own movement (the controller gives the slot's value back at its end): not the user's edit, so norns never sees it
        I.lmEcho[slot >> 6].fetch_or(bit, std::memory_order_relaxed);
        return;
    }
    I.lmValue[slot].store((float)v, std::memory_order_relaxed);
    I.lmFromLive.fetch_add(1, std::memory_order_relaxed);
    CompanionLink &lk = *link_;
    if (lk.active() && lk.running()) cipc_lm_push_in(lk.ipc(), (uint32_t)slot, (float)v);
}

void CompanionProcessor::lmapToHost(ProcessData &data) {
    SharedInfo &I = *info_;
    CompanionLink &lk = *link_;
    if (!lk.active()) return;
    cipc_t *ipc = lk.ipc();
    uint64_t set[2] = {0, 0};
    for (int k = 0; k < 4; k++) { // (at most 1024 values a block; the rest stays in the ring for the next one)
        const uint32_t got = cipc_lm_pop_out(ipc, lmBuf_, 256);
        for (uint32_t i = 0; i < got; i++) {
            const uint32_t sl = lmBuf_[i].slot;
            if (sl >= (uint32_t)kLmapSlots) continue;
            float v = lmBuf_[i].value;
            if (!(v >= 0.f)) v = 0.f;
            if (v > 1.f) v = 1.f;
            lmOutVal_[sl] = v;
            set[sl >> 6] |= 1ull << (sl & 63);
        }
        if (got < 256) break;
    }
    if (!set[0] && !set[1]) return;
    for (int sl = 0; sl < kLmapSlots; sl++) {
        if (!((set[sl >> 6] >> (sl & 63)) & 1ull)) continue;
        I.lmValue[sl].store(lmOutVal_[sl], std::memory_order_relaxed);
        I.lmToLive.fetch_add(1, std::memory_order_relaxed);
        bool given = false;
        if (data.outputParameterChanges) {
            int32 qi = 0;
            if (IParamValueQueue *oq = data.outputParameterChanges->addParameterData((ParamID)(kParamLiveBase + sl), qi)) {
                int32 pi = 0;
                given = oq->addPoint(0, (ParamValue)lmOutVal_[sl], pi) == kResultOk;
            }
        }
        if (!given) I.lmToLiveDropped.fetch_add(1, std::memory_order_relaxed);
    }
}

tresult PLUGIN_API CompanionProcessor::process(ProcessData &data) {
    SharedInfo &I = *info_;
    nMidi_ = 0;
    blockNo_++;
    // P2o: the active instance for the Push (push_active.h): a waiting claim whose confirm time is over is decided; the notes and controllers this block carries are claims
    const int64_t pushNowUs = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    const uint32_t pushNo = I.instanceNo.load(std::memory_order_relaxed);
    int64_t pushBlockUs = 3000;
    { double sr = I.sampleRate.load(std::memory_order_relaxed); if (sr > 1000.0 && data.numSamples > 0) pushBlockUs = (int64_t)(data.numSamples * 1e6 / sr); }
    pushActive().poll(pushNowUs);

    // 1. parameters (the test value, the gain, the tones switch) and MIDI controllers (they arrive as parameter changes)
    if (data.inputParameterChanges) {
        int32 cnt = data.inputParameterChanges->getParameterCount();
        for (int32 q = 0; q < cnt; q++) {
            IParamValueQueue *queue = data.inputParameterChanges->getParameterData(q);
            if (!queue) continue;
            int32 pts = queue->getPointCount();
            if (pts <= 0) continue;
            ParamID id = queue->getParameterId();
            if (kLiveMap && id >= (ParamID)kParamLiveBase && id < (ParamID)(kParamLiveBase + kLmapSlots)) { // version 13: a LIVE MAP slot (the value is the last point of the block)
                int32 loff = 0;
                ParamValue lv = 0;
                if (queue->getPoint(pts - 1, loff, lv) == kResultTrue) lmapFromHost((int)(id - kParamLiveBase), lv);
                continue;
            }
            if (id >= kParamMidiBase) {
                uint16_t ctrl = (uint16_t)(id - kParamMidiBase);
                for (int32 p = 0; p < pts && p < 8; p++) {
                    int32 off = 0;
                    ParamValue v = 0;
                    if (queue->getPoint(p, off, v) != kResultTrue) continue;
                    uint16_t d2 = (uint16_t)(v * 16383.0 + 0.5);
                    I.pushMidi(packMidi(kController, 0, ctrl, d2, (uint16_t)(off > 0xffff ? 0xffff : off)));
                    uint32_t seenCtl = I.midiCtrlSeen.fetch_add(1, std::memory_order_relaxed) + 1;
                    if (ctrl < 128) {
                        queueMidi(0xB0, (uint8_t)ctrl, (uint8_t)(v * 127.0 + 0.5), off);
                        pushActive().claim(pushNo, pushClaimKey(kController, 0, ctrl, d2), PushClaimInfo{kController, ctrl}, pushNowUs, pushBlockUs);
                    }
                    else if (ctrl == 128) queueMidi(0xD0, (uint8_t)(v * 127.0 + 0.5), 0, off);                 // channel pressure
                    else if (ctrl == 129) { int b14 = (int)(v * 16383.0 + 0.5); queueMidi(0xE0, (uint8_t)(b14 & 0x7f), (uint8_t)(b14 >> 7), off); } // pitch bend
                    else if (ctrl == 130) queueMidi(0xC0, (uint8_t)(v * 127.0 + 0.5), 0, off);                 // program change
                    LogRecord r;
                    r.type = LT_MIDI;
                    r.a = kController;
                    r.c = ctrl;
                    r.d = d2;
                    r.i = off;
                    if (traceCtl_) {
                        // P2j trace: the plug-in's own line for every controller point: which block of the plug-in, the point's number in the queue and how many points the host gave in that queue, the value as the host gave it (0..1)
                        r.type = LT_CTLTRACE;
                        r.b = (uint8_t)p;
                        r.a = (uint8_t)(pts > 255 ? 255 : pts);
                        r.v[0] = v;
                        r.v[1] = (double)blockNo_;
                        push(r);
                    } else
                    if (seenCtl <= 32 || seenCtl % 64 == 0) push(r); // controller streams are counted; the log gets the first ones and every 64th, and a summary every 10 s
                }
                // P2j (the owner's slow Push turns): a host that hands a MIDI controller to a plug-in as a parameter change may only tell it when the value CHANGED. A relative encoder sends the same value (1) for every click of
                // a slow turn, so the 2nd, 3rd, ... click would never arrive. After the points are read the hidden parameter is put back to 0 through the output parameter changes, so that the host's own copy of it is 0 again and the
                // next 1 is a change. (An experiment: whether it works depends on the host; the trace shows what it did. Off by default since P2k: it had no effect in Live. VERDANDI_CC_RESET=1 switches it on.)
                if (resetCtl_ && data.outputParameterChanges && ctrl < 128) {
                    int32 lastOff = 0;
                    ParamValue lastV = 0;
                    if (queue->getPoint(pts - 1, lastOff, lastV) == kResultTrue && lastV > 0.0) {
                        int32 qi = 0;
                        if (IParamValueQueue *oq = data.outputParameterChanges->addParameterData(id, qi)) {
                            int32 pi = 0;
                            oq->addPoint(lastOff, 0.0, pi);
                            I.midiCtrlReset.fetch_add(1, std::memory_order_relaxed);
                        }
                    }
                }
                continue;
            }
            int32 off = 0;
            ParamValue v = 0;
            if (queue->getPoint(pts - 1, off, v) != kResultTrue) continue;
            if (id == kParamGain) I.gainDb.store(kMinGainDb + v * (kMaxGainDb - kMinGainDb), std::memory_order_relaxed);
            else if (id == kParamTest) I.testValue.store((int32_t)std::lround(v * kTestValueMax), std::memory_order_relaxed);
            else if (id == kParamTones) I.tonesOn.store(v > 0.5, std::memory_order_relaxed);
            LogRecord r;
            r.type = LT_PARAM;
            r.a = (uint8_t)(id & 0xff);
            r.v[0] = v;
            push(r);
        }
    }

    // 2. MIDI notes
    if (data.inputEvents) {
        int32 cnt = data.inputEvents->getEventCount();
        for (int32 e = 0; e < cnt; e++) {
            Event ev;
            if (data.inputEvents->getEvent(e, ev) != kResultOk) continue;
            uint8_t kind = 0, ch = 0;
            uint16_t d1 = 0, d2 = 0;
            if (ev.type == Event::kNoteOnEvent) {
                kind = kNoteOn; ch = (uint8_t)ev.noteOn.channel; d1 = (uint16_t)ev.noteOn.pitch; d2 = (uint16_t)(ev.noteOn.velocity * 16383.f + 0.5f);
            } else if (ev.type == Event::kNoteOffEvent) {
                kind = kNoteOff; ch = (uint8_t)ev.noteOff.channel; d1 = (uint16_t)ev.noteOff.pitch; d2 = (uint16_t)(ev.noteOff.velocity * 16383.f + 0.5f);
            } else if (ev.type == Event::kPolyPressureEvent) {
                kind = kPolyPressure; ch = (uint8_t)ev.polyPressure.channel; d1 = (uint16_t)ev.polyPressure.pitch; d2 = (uint16_t)(ev.polyPressure.pressure * 16383.f + 0.5f);
            } else {
                continue;
            }
            uint16_t off = (uint16_t)(ev.sampleOffset > 0xffff ? 0xffff : (ev.sampleOffset < 0 ? 0 : ev.sampleOffset));
            if (d1 > 127) { // a key above 127 is not a MIDI key (an MPE or a microtonal host): it must not become a status byte in the stream
                I.midiBad.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            if (d2 > 16383) d2 = 16383;
            {
                uint8_t chn = ch & 0x0f, v7 = (uint8_t)((d2 * 127 + 8191) / 16383);
                if (v7 > 127) v7 = 127;
                if (kind == kNoteOn) queueMidi(0x90 | chn, (uint8_t)d1, v7 ? v7 : 1, off);
                else if (kind == kNoteOff) queueMidi(0x80 | chn, (uint8_t)d1, v7, off);
                else queueMidi(0xA0 | chn, (uint8_t)d1, v7, off);
            }
            if (kind == kNoteOn || kind == kNoteOff) pushActive().claim(pushNo, pushClaimKey(kind, ch, d1, d2), PushClaimInfo{kind, d1}, pushNowUs, pushBlockUs);
            if (kind == kNoteOn) I.midiNoteOn.fetch_add(1, std::memory_order_relaxed);
            else if (kind == kNoteOff) I.midiNoteOff.fetch_add(1, std::memory_order_relaxed);
            else {
                // pressure comes in streams: counted, kept out of the window's short list and of the log (the log gets a summary every 10 s)
                I.midiPressure.fetch_add(1, std::memory_order_relaxed);
                continue;
            }
            I.pushMidi(packMidi(kind, ch, d1, d2, off));
            LogRecord r;
            r.type = LT_MIDI;
            r.a = kind;
            r.b = ch;
            r.c = d1;
            r.d = d2;
            r.i = ev.sampleOffset;
            push(r);
        }
    }

    if (kLiveMap) lmapToHost(data); // version 13: what norns changed since the last block goes to the host (also in a block that only carries parameters)
    const int32 n = data.numSamples;
    if (n <= 0) return kResultOk; // a block that only carries parameters
    emitMidiOut(data); // P2v
#ifdef COMPANION_MIDI_SPIKE
    if (spike_) spikeProcess(data);
    if (spikeMap_) mapProcess(data);
    if (spikeCcBlock_) ccBlockProcess(data);
#endif

    // 2b. what the plug-in sees of the host: block size, buses, process mode
    if (firstBlock_) {
        firstBlock_ = false;
        LogRecord r;
        r.type = LT_FIRSTBLOCK;
        r.i = n;
        r.a = (uint8_t)data.numOutputs;
        uint8_t withBuf = 0;
        for (int32 b = 0; b < data.numOutputs; b++) {
            if (data.outputs[b].numChannels > 0 && data.outputs[b].channelBuffers32) withBuf++;
        }
        r.b = withBuf;
        push(r);
        lastBlock_ = n;
    } else if (n != lastBlock_) {
        lastBlock_ = n;
        LogRecord r;
        r.type = LT_BLOCKSIZE;
        r.i = n;
        push(r);
    }
    I.lastBlock.store(n, std::memory_order_relaxed);
    if (n < minBlock_) minBlock_ = n;
    if (n > maxBlock_) maxBlock_ = n;
    if (data.processMode == kOffline) {
        I.offlineSeen.store(true, std::memory_order_relaxed);
        I.processMode.store(2, std::memory_order_relaxed);
        if (!offlineLogged_) {
            offlineLogged_ = true;
            LogRecord r;
            r.type = LT_OFFLINE;
            r.a = 0;
            push(r);
        }
    }

    // 3. the host's tempo, play state and position
    double tempo = 0, ppq = 0, bar = 0;
    int tsn = 0, tsd = 0;
    uint32_t flags = 0;
    int64_t proj = 0;
    if (const ProcessContext *c = data.processContext) {
        flags = c->state;
        if (flags & ProcessContext::kTempoValid) tempo = c->tempo;
        if (flags & ProcessContext::kProjectTimeMusicValid) ppq = c->projectTimeMusic;
        if (flags & ProcessContext::kBarPositionValid) bar = c->barPositionMusic;
        if (flags & ProcessContext::kTimeSigValid) { tsn = c->timeSigNumerator; tsd = c->timeSigDenominator; }
        proj = c->projectTimeSamples;
    }
    const bool playing = (flags & ProcessContext::kPlaying) != 0;
    I.ctxFlags.store(flags, std::memory_order_relaxed);
    I.tempo.store(tempo, std::memory_order_relaxed);
    I.ppq.store(ppq, std::memory_order_relaxed);
    I.barPos.store(bar, std::memory_order_relaxed);
    I.projSamples.store(proj, std::memory_order_relaxed);
    I.tsNum.store(tsn, std::memory_order_relaxed);
    I.tsDen.store(tsd, std::memory_order_relaxed);
    I.blocks.fetch_add(1, std::memory_order_relaxed);
    const uint32_t keyFlags = flags & ((1u << 1) | (1u << 2) | (1u << 3) | (1u << 9) | (1u << 10) | (1u << 13));
    bool jump = false;
    if (playing && lastPlaying_ && (flags & ProcessContext::kProjectTimeMusicValid) && lastTempo_ > 0 && prevN_ > 0) {
        // where the position should be after the block before; a different one is a jump (the owner clicked in the timeline, the loop wrapped)
        double expect = lastPpq_ + (double)prevN_ / sampleRate_ * lastTempo_ / 60.0;
        jump = std::fabs(ppq - expect) > 0.02;
    }
    if (keyFlags != lastFlags_ || std::fabs(tempo - lastTempo_) > 1e-6 || tsn != (int)lastTsNum_ || tsd != (int)lastTsDen_ || jump) {
        lastFlags_ = keyFlags;
        lastTempo_ = tempo;
        lastTsNum_ = tsn;
        lastTsDen_ = tsd;
        LogRecord r;
        r.type = LT_TRANSPORT;
        r.a = jump ? 1 : 0;
        r.c = (uint16_t)(flags & 0xffff);
        r.d = (uint16_t)(flags >> 16);
        r.v[0] = tempo; r.v[1] = ppq; r.v[2] = tsn; r.v[3] = tsd;
        r.i = proj;
        push(r);
    }
    lastPlaying_ = playing;
    lastPpq_ = ppq;
    prevN_ = n;

    // 4. Verdandi (the companion's sound on the main output), then the test tones when they are switched on
    {
        cipc_desc desc;
        memset(&desc, 0, sizeof desc);
        desc.frames = (uint32_t)n;
        desc.flags = (playing ? CIPC_F_PLAYING : 0) | ((flags & ProcessContext::kCycleActive) ? CIPC_F_LOOPING : 0) | ((flags & ProcessContext::kRecording) ? CIPC_F_RECORDING : 0) |
                     ((flags & ProcessContext::kTempoValid) ? CIPC_F_TEMPO : 0) | ((flags & ProcessContext::kProjectTimeMusicValid) ? CIPC_F_POS : 0) | (jump ? CIPC_F_JUMP : 0);
        desc.tempo = tempo;
        desc.ppq = ppq;
        desc.bar_ppq = bar;
        desc.proj_samples = proj;
        desc.host_time_us = cipc_now_us();
        desc.ts_num = tsn;
        desc.ts_den = tsd;
        desc.block_no = blockNo_;
        renderMain(data, desc, data.processMode == kOffline || fastRender_);
    }
    renderTones(data);
    if (kVoiceOutputs && !tonesAudible_) renderVoices(data);

    // 5. speed (audio time per wall clock time) and the heartbeat of the log
    winSamples_ += n;
    sinceBeat_ += n;
    if (winSamples_ >= (int64_t)(sampleRate_ * 0.5)) {
        auto now = std::chrono::steady_clock::now();
        double wall = std::chrono::duration<double>(now - winStart_).count();
        double audio = (double)winSamples_ / sampleRate_;
        double speed = wall > 1e-6 ? audio / wall : 0.0;
        I.speed.store(speed, std::memory_order_relaxed);
        if (speed > 2.5) {
            if (++fastWindows_ >= 2 && !fastRender_) { // a second at more than 2.5 times real-time: a render that did not say so. Verdandi is real-time only: silence, nothing sent to the companion
                fastRender_ = true;
                LogRecord q;
                q.type = LT_OFFLINE;
                q.a = 3;
                q.v[0] = speed;
                push(q);
            }
        } else if (speed < 1.5) {
            fastWindows_ = 0;
            fastRender_ = false;
        }
        if (speed > 2.5 && !speedWarned_) {
            speedWarned_ = true;
            I.offlineSeen.store(true, std::memory_order_relaxed);
            LogRecord r;
            r.type = LT_OFFLINE;
            r.a = 1;
            r.v[0] = speed;
            push(r);
        } else if (speed < 1.5) {
            speedWarned_ = false;
        }
        winSamples_ = 0;
        winStart_ = now;
    }
    if (sinceBeat_ >= (int64_t)(sampleRate_ * 2.0)) {
        sinceBeat_ = 0;
        // a render runs thousands of times faster than real time: the heartbeat is one line per two seconds of WALL time at most, or the log would be nothing but heartbeats
        auto nowHb = std::chrono::steady_clock::now();
        if (std::chrono::duration<double>(nowHb - lastHbAt_).count() < 2.0) return kResultOk;
        lastHbAt_ = nowHb;
        // the line is written when play / stop, the tempo or the range of block sizes changed, and otherwise once in five minutes (log_policy.h); the numbers below are kept every two seconds as before
        if (hbGate_.due(playing, tempo, (unsigned)minBlock_, (unsigned)maxBlock_, std::chrono::duration<double>(nowHb.time_since_epoch()).count())) {
            LogRecord r;
            r.type = LT_HEARTBEAT;
            r.v[0] = tempo; r.v[1] = ppq; r.v[2] = I.speed.load(std::memory_order_relaxed); r.v[3] = (double)I.blocks.load(std::memory_order_relaxed);
            r.a = playing ? 1 : 0;
            r.i = proj;
            r.b = (uint16_t)minBlock_;
            r.c = (uint16_t)maxBlock_;
            push(r);
        }
        I.minSeen.store(minBlock_, std::memory_order_relaxed);
        I.maxSeen.store(maxBlock_, std::memory_order_relaxed);
        minBlock_ = 0x7fffffff;
        maxBlock_ = 0;
    }
    return kResultOk;
}


#ifdef COMPANION_MIDI_SPIKE
// P2v spike (the CC probe). Once a second, at the sample where the second starts, on the one event output bus:
//   (a) controller 1 as a legacy CC out event with channel index 0, 1, 2 (values 16, 17, 18)  = what the normal build and the P2s / P2t spikes did
//   (b) the same with channel index + 1: 1, 2, 3 (values 49, 50, 51)
//   (d) only with VERDANDI_MIDI_SPIKE=cc+data: the three bytes B0 01 vv as a VST3 data event on channel indexes 0 and 1 (values 80, 81). That is OUTSIDE the VST3 specification (a data event is for system exclusive); it is an experiment.
// (c) A controller through the parameter route is not possible for an output: IMidiMapping maps incoming MIDI to parameters (host to plug-in), and output parameter changes are automation the host records, not MIDI. See plugin/docs/phase-p2v.md.
// Every event is logged with the variant letter, the channel index as sent and the value.
void CompanionProcessor::spikeProcess(ProcessData &data) {
    IEventList *out = data.outputEvents;
    const int32 n = data.numSamples;
    if (!out) {
        if (!spikeNoListLogged_) { spikeNoListLogged_ = true; LogRecord r; r.type = LT_SPIKE; r.a = 4; push(r); }
        spikeClock_ += n;
        return;
    }
    const int64_t second = (int64_t)(sampleRate_ > 1000.0 ? sampleRate_ : 48000.0);
    const int64_t blockEnd = spikeClock_ + n;
    auto log = [&](uint8_t kind, int variant, uint8_t ch, uint16_t cc, uint16_t val, int64_t at) { LogRecord r; r.type = LT_SPIKE; r.a = kind; r.b = ch; r.c = cc; r.d = val; r.i = at; r.v[0] = variant; push(r); };
    while (spikeNext_ >= spikeClock_ && spikeNext_ < blockEnd) {
        const int32 off = (int32)(spikeNext_ - spikeClock_);
        for (int variant = 1; variant <= 2; variant++) {       // a: indexes 0..2, b: indexes 1..3
            for (int k = 0; k < 3; k++) {
                const int idx = (variant == 1 ? 0 : 1) + k;
                const uint8_t val = (uint8_t)((variant == 1 ? 16 : 48) + idx);
                Event c = {};
                c.busIndex = 0; c.sampleOffset = off; c.type = Event::kLegacyMIDICCOutEvent;
                c.midiCCOut.channel = (int8)idx; c.midiCCOut.controlNumber = 1; c.midiCCOut.value = (int8)val; c.midiCCOut.value2 = 0;
                out->addEvent(c);
                log(5, variant, (uint8_t)idx, 1, val, spikeClock_ + off);
            }
        }
        if (spikeData_) {
            for (int k = 0; k < 2; k++) {
                Event d = {};
                d.busIndex = 0; d.sampleOffset = off; d.type = Event::kDataEvent;
                d.data.size = 3; d.data.type = DataEvent::kMidiSysEx; d.data.bytes = spikeRaw_[k];
                out->addEvent(d);
                log(6, 3, (uint8_t)k, 1, spikeRaw_[k][2], spikeClock_ + off);
            }
        }
        spikeNext_ += second;
    }
    spikeClock_ = blockEnd;
}

// P2w spike (VERDANDI_MIDI_SPIKE=map): a sweep that shows what Live accepts and on which channel it shows it. One cycle of 16 seconds, repeated; every event is logged (round, kind, channel index, number, value).
//   1 s    controller 1 on channel index 0..15, value = index + 1, one event every 100 ms (each in a block of its own)
//   3 s    controller 1 on all 16 channel indexes in ONE block (values 33..48): tests whether several events of one controller in one block are merged
//   4 s    controllers 7, 64 and 74 (values 100+i, 40+i, 20+i) on the indexes 0, 1, 2, 3, 8, 15, 100 ms apart
//   6.5 s  note on 36+index, velocity 60 + round % 40, on all 16 indexes (150 ms apart, 100 ms long), note id -1
//   9.3 s  the same with its own note id (1000 + round % 100 * 16 + index)
//   12.1 s pitch bend (up, then centre 50 ms later) / 12.7 s channel pressure (30+i) / 13.3 s poly pressure on note 60 (40+i) / 13.9 s program change (5+i), on the indexes 0, 1, 2, 3, 8, 15
// Note: the program change can change the sound of the instrument on the receiving track.
namespace {
struct MapEv { int32_t ms; uint8_t kind, ch, d1, d2; }; // kind: 1 controller, 2 note on, 3 note off, 4 note on with id, 5 note off with id, 6 pitch bend, 7 channel pressure, 8 poly pressure, 9 program change
constexpr int32_t kMapCycleMs = 16000;
const uint8_t kMapIdx[6] = {0, 1, 2, 3, 8, 15};
void mapTable(std::vector<MapEv> &v) {
    v.clear();
    for (int i = 0; i < 16; i++) v.push_back({1000 + i * 100, 1, (uint8_t)i, 1, (uint8_t)(i + 1)});
    for (int i = 0; i < 16; i++) v.push_back({3000, 1, (uint8_t)i, 1, (uint8_t)(33 + i)});
    for (int j = 0; j < 6; j++) {
        const uint8_t i = kMapIdx[j];
        v.push_back({4000 + j * 100, 1, i, 7, (uint8_t)(100 + i)});
        v.push_back({4700 + j * 100, 1, i, 64, (uint8_t)(40 + i)});
        v.push_back({5400 + j * 100, 1, i, 74, (uint8_t)(20 + i)});
    }
    for (int i = 0; i < 16; i++) { v.push_back({6500 + i * 150, 2, (uint8_t)i, (uint8_t)(36 + i), 0}); v.push_back({6600 + i * 150, 3, (uint8_t)i, (uint8_t)(36 + i), 0}); }
    for (int i = 0; i < 16; i++) { v.push_back({9300 + i * 150, 4, (uint8_t)i, (uint8_t)(36 + i), 0}); v.push_back({9400 + i * 150, 5, (uint8_t)i, (uint8_t)(36 + i), 0}); }
    for (int j = 0; j < 6; j++) {
        const uint8_t i = kMapIdx[j];
        v.push_back({12100 + j * 100, 6, i, 0, (uint8_t)(80 + i)});
        v.push_back({12150 + j * 100, 6, i, 0, 64});
        v.push_back({12700 + j * 100, 7, i, (uint8_t)(30 + i), 0});
        v.push_back({13300 + j * 100, 8, i, 60, (uint8_t)(40 + i)});
        v.push_back({13900 + j * 100, 9, i, (uint8_t)(5 + i), 0});
    }
    std::stable_sort(v.begin(), v.end(), [](const MapEv &a, const MapEv &b) { return a.ms < b.ms; });
}
} // namespace

void CompanionProcessor::mapProcess(ProcessData &data) {
    static const std::vector<MapEv> tab = [] { std::vector<MapEv> v; v.reserve(256); mapTable(v); return v; }(); // (built in the first block: this is the probe build, not the normal one)
    IEventList *out = data.outputEvents;
    const int32 n = data.numSamples;
    const int64_t rate = (int64_t)(sampleRate_ > 1000.0 ? sampleRate_ : 48000.0);
    if (!out) {
        if (!spikeNoListLogged_) { spikeNoListLogged_ = true; LogRecord r; r.type = LT_SPIKE; r.a = 4; push(r); }
        spikeClock_ += n;
        return;
    }
    const int64_t blockEnd = spikeClock_ + n;
    for (;;) {
        if (mapIdx_ >= (int32_t)tab.size()) {
            if (mapBase_ + kMapCycleMs * rate / 1000 > blockEnd) break;
            mapBase_ += kMapCycleMs * rate / 1000; mapIdx_ = 0; mapRound_++;
        }
        const MapEv &m = tab[(size_t)mapIdx_];
        const int64_t due = mapBase_ + m.ms * rate / 1000;
        if (due >= blockEnd) break;
        const int32 off = due > spikeClock_ ? (int32)(due - spikeClock_) : 0;
        Event e = {};
        e.busIndex = 0; e.sampleOffset = off;
        e.flags = spikeLive_ ? (uint16)Event::kIsLive : (uint16)0;   // map+live: the events are flagged "played live" (VST3: from a keyboard), to see whether Live then lights its MIDI indicator
        int32 id = 0;
        const int16 ch = (int16)m.ch;
        switch (m.kind) {
        case 1: e.type = Event::kLegacyMIDICCOutEvent; e.midiCCOut.channel = (int8)ch; e.midiCCOut.controlNumber = m.d1; e.midiCCOut.value = (int8)m.d2; break;
        case 2: case 4:
            id = m.kind == 4 ? 1000 + (mapRound_ % 100) * 16 + m.ch : -1;
            e.type = Event::kNoteOnEvent; e.noteOn.channel = ch; e.noteOn.pitch = m.d1; e.noteOn.velocity = (float)(60 + mapRound_ % 40) / 127.f; e.noteOn.noteId = id; break;
        case 3: case 5:
            id = m.kind == 5 ? 1000 + (mapRound_ % 100) * 16 + m.ch : -1;
            e.type = Event::kNoteOffEvent; e.noteOff.channel = ch; e.noteOff.pitch = m.d1; e.noteOff.velocity = 0.f; e.noteOff.noteId = id; break;
        case 6: e.type = Event::kLegacyMIDICCOutEvent; e.midiCCOut.channel = (int8)ch; e.midiCCOut.controlNumber = (uint8)kPitchBend; e.midiCCOut.value = (int8)m.d1; e.midiCCOut.value2 = (int8)m.d2; break;
        case 7: e.type = Event::kLegacyMIDICCOutEvent; e.midiCCOut.channel = (int8)ch; e.midiCCOut.controlNumber = (uint8)kAfterTouch; e.midiCCOut.value = (int8)m.d1; break;
        case 8: e.type = Event::kPolyPressureEvent; e.polyPressure.channel = ch; e.polyPressure.pitch = m.d1; e.polyPressure.pressure = (float)m.d2 / 127.f; e.polyPressure.noteId = -1; break;
        default: e.type = Event::kLegacyMIDICCOutEvent; e.midiCCOut.channel = (int8)ch; e.midiCCOut.controlNumber = (uint8)kCtrlProgramChange; e.midiCCOut.value = (int8)m.d1; break;
        }
        out->addEvent(e);
        LogRecord r;
        r.type = LT_SPIKE; r.a = 7; r.b = (uint16_t)(m.ch | (m.kind << 8)); r.c = m.d1; r.d = m.d2; r.i = spikeClock_ + off; r.v[0] = mapRound_; r.v[1] = id == -1 ? 0 : id;
        push(r);
        mapIdx_++;
    }
    spikeClock_ = blockEnd;
}
// P2y part C: VERDANDI_MIDI_SPIKE=ccblock. What reaches Live when controllers share a block? One round of 12 s, five cases, each a second or two apart (so the MIDI Monitor can be frozen on each). Every send
// is logged (round, case, step, channel index, controller, value). The cases (all on bus 0):
//  1 (t=1 s)  four different controllers 1, 2, 3, 74 on channel index 0 in the SAME block, values 11, 22, 33, 44
//  2 (t=3 s)  controller 1 on every channel index 0..15 in the SAME block, value = channel index + 1
//  3 (t=5 s)  controller 1 on channel index 0, five values 51..55 in the SAME block (sample offsets 0..4)
//  4 (t=7 s)  controller 1 on channel index 0, ONE value per block for five blocks (61..65)
//  5 (t=9 s)  controller 1 value 71 and a note on (pitch 60) on channel index 0 in the SAME block; the note off follows in the next block
void CompanionProcessor::ccBlockProcess(ProcessData &data) {
    IEventList *out = data.outputEvents;
    const int32 n = data.numSamples;
    const int64_t rate = (int64_t)(sampleRate_ > 1000.0 ? sampleRate_ : 48000.0);
    if (!out) {
        if (!spikeNoListLogged_) { spikeNoListLogged_ = true; LogRecord r; r.type = LT_SPIKE; r.a = 4; push(r); }
        spikeClock_ += n;
        return;
    }
    const int64_t blockEnd = spikeClock_ + n;
    auto send = [&](int cs, int step, int ch, int cc, int val, int32 off) {
        Event e = {};
        e.busIndex = 0; e.sampleOffset = off < n ? off : n - 1;
        e.type = Event::kLegacyMIDICCOutEvent; e.midiCCOut.channel = (int8)ch; e.midiCCOut.controlNumber = (uint8)cc; e.midiCCOut.value = (int8)val;
        out->addEvent(e);
        LogRecord r; r.type = LT_SPIKE; r.a = 8; r.b = (uint16_t)(ch | (cs << 8)); r.c = (uint16_t)cc; r.d = (uint16_t)val; r.i = spikeClock_ + e.sampleOffset; r.v[0] = ccRound_; r.v[1] = step; push(r);
    };
    auto note = [&](int cs, int step, bool on) {
        Event e = {};
        e.busIndex = 0; e.sampleOffset = 0; e.flags = 0;
        if (on) { e.type = Event::kNoteOnEvent; e.noteOn.channel = 0; e.noteOn.pitch = 60; e.noteOn.velocity = 0.8f; e.noteOn.noteId = -1; }
        else { e.type = Event::kNoteOffEvent; e.noteOff.channel = 0; e.noteOff.pitch = 60; e.noteOff.velocity = 0.f; e.noteOff.noteId = -1; }
        out->addEvent(e);
        LogRecord r; r.type = LT_SPIKE; r.a = 8; r.b = (uint16_t)(0x10 | (on ? 0 : 0x20) | (cs << 8)); r.c = 60; r.d = on ? 100 : 0; r.i = spikeClock_; r.v[0] = ccRound_; r.v[1] = step; push(r);
    };
    if (ccCase_ == 0) { ccCase_ = 1; ccBase_ = spikeClock_; } // the round starts with the first block
    const int64_t start = ccBase_ + (int64_t)(1 + 2 * (ccCase_ - 1)) * rate;
    if (ccCase_ <= 5 && blockEnd > start) {
        switch (ccCase_) {
        case 1: { static const int cc[4] = {1, 2, 3, 74}; static const int val[4] = {11, 22, 33, 44}; for (int k = 0; k < 4; k++) send(1, 0, 0, cc[k], val[k], k); ccCase_++; break; }
        case 2: for (int ch = 0; ch < 16; ch++) send(2, 0, ch, 1, ch + 1, ch); ccCase_++; break;
        case 3: for (int k = 0; k < 5; k++) send(3, 0, 0, 1, 51 + k, k); ccCase_++; break;
        case 4: send(4, ccStep_ + 1, 0, 1, 61 + ccStep_, 0); if (++ccStep_ >= 5) { ccStep_ = 0; ccCase_++; } break;
        default:
            if (ccStep_ == 0) { send(5, 1, 0, 1, 71, 0); note(5, 1, true); ccStep_ = 1; }
            else { note(5, 2, false); ccStep_ = 0; ccCase_++; }
            break;
        }
    } else if (ccCase_ > 5 && blockEnd >= ccBase_ + 12 * rate) { ccBase_ += 12 * rate; ccCase_ = 1; ccRound_++; }
    spikeClock_ = blockEnd;
}
#endif

} // namespace companion
