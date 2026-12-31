#include "controller.h"

#include <cmath>

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"

#include <cstdlib>
#include <cstring>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "companion_config.h"
#include "log.h"
#include "ids.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace companion {

tresult PLUGIN_API CompanionController::initialize(FUnknown *context) {
    tresult r = EditController::initialize(context);
    if (r != kResultOk) return r;
    // the SINGLE plug-in (LIVE MAP): the three test parameters are hidden from the host (kIsHidden, not automatable), as the MIDI controllers and the state revision already are: the device and Push 2 list only the LIVE MAP slots.
    // They stay known to the host (the window's test buttons and the saved state use them), so nothing else changes.
    const int32 testFlags = kLiveMap ? (int32)ParameterInfo::kIsHidden : (int32)ParameterInfo::kCanAutomate;
    auto *gain = new RangeParameter(USTRING("Gain"), kParamGain, USTRING("dB"), kMinGainDb, kMaxGainDb, kDefaultGainDb, 0, testFlags);
    gain->setPrecision(1);
    parameters.addParameter(gain);
    auto *test = new RangeParameter(USTRING("Test value"), kParamTest, nullptr, 0, kTestValueMax, 0, kTestValueMax, testFlags);
    test->setPrecision(0);
    parameters.addParameter(test);
    parameters.addParameter(new RangeParameter(USTRING("Test tones"), kParamTones, nullptr, 0, 1, 0, 1, testFlags));
    parameters.addParameter(new RangeParameter(USTRING("State revision"), kParamRevision, nullptr, 0, 1, 0, 1, ParameterInfo::kIsHidden)); // P2m
    for (int n = 0; n < kMidiCtrlCount; n++) {
        char title[40];
        std::snprintf(title, sizeof title, "MIDI controller %d", n);
        UString128 t(title);
        parameters.addParameter(t, nullptr, 0, 0.0, ParameterInfo::kIsHidden, (ParamID)(kParamMidiBase + n));
    }
    if (kLiveMap) { // version 13: LIVE MAP: 128 visible, automatable host parameters, "Slot 001" .. "Slot 128" until norns gives them names; the timer runs on the host's main thread
        for (int i = 0; i < kLmapSlots; i++) {
            lmTitles_[i] = lmapDefaultTitle(i);
            UString128 t(lmTitles_[i].c_str());
            parameters.addParameter(new Parameter(static_cast<const TChar *>(t), (ParamID)(kParamLiveBase + i), nullptr, 0.0, 0, ParameterInfo::kCanAutomate, kRootUnitId, static_cast<const TChar *>(t)));
        }
        // version 15: the MIDI panic button, a fixed parameter AFTER the 128 slots (the slots keep their places on Push and in Live's lists): 0 -> 1 fires it, back to 0 arms it again. It is not a slot and is not saved with the project
        {
            UString128 pt("MIDI panic");
            parameters.addParameter(new Parameter(static_cast<const TChar *>(pt), (ParamID)kParamPanic, nullptr, 0.0, 1, ParameterInfo::kCanAutomate, kRootUnitId, static_cast<const TChar *>(pt)));
        }
        lmT0_ = std::chrono::steady_clock::now();
        lmTimerCreate();
    }
    return kResultOk;
}

tresult PLUGIN_API CompanionController::terminate() {
    lmTimerDestroy();
    info_.reset();
    return EditController::terminate();
}

tresult PLUGIN_API CompanionController::setComponentState(IBStream *state) {
    if (!state) return kResultFalse;
    IBStreamer s(state, kLittleEndian);
    uint32 magic = 0;
    int32 version = 0, test = 0, tones = 1;
    double gain = kDefaultGainDb;
    if (!s.readInt32u(magic) || magic != 0x31544356 || !s.readInt32(version) || !s.readInt32(test) || !s.readDouble(gain) || !s.readInt32(tones)) return kResultFalse;
    setParamNormalized(kParamTest, (double)test / kTestValueMax);
    setParamNormalized(kParamGain, (gain - kMinGainDb) / (kMaxGainDb - kMinGainDb));
    setParamNormalized(kParamTones, (version >= 2 && tones) ? 1.0 : 0.0);
    if (kLiveMap && version >= 2) { // version 13: the map and the slot values the project holds (the titles are given at once; the host may ignore a flag raised in this call, so the announce comes from the timer a moment later)
        uint32 id = 0, count = 0, tag = 0, len = 0;
        if (s.readInt32u(id) && s.readInt32u(count)) {
            while (s.readInt32u(tag) && s.readInt32u(len)) {
                if (len > (1u << 24)) break;
                if (tag == kChunkLmap && len >= 8) {
                    std::string blob(len, '\0');
                    if (s.readRaw(&blob[0], (int32)len) != (int32)len) break;
                    std::string text;
                    std::vector<float> vals;
                    if (lmapParseChunk(blob, text, vals)) {
                        lmApplyMap(text, "project", false);
                        lmInternal_ = true;
                        for (size_t i = 0; i < vals.size() && i < (size_t)kLmapSlots; i++) setParamNormalized((ParamID)(kParamLiveBase + (int)i), vals[i]);
                        lmInternal_ = false;
                        if (lmap_.mapped() > 0) { lmDue_.push_back({lmNowMs() + 150, kParamTitlesChanged, "at load"}); lmDue_.push_back({lmNowMs() + 700, kParamTitlesChanged, "at load"}); }
                    }
                    continue;
                }
                if (len && !s.skip((TSize)len)) break;
            }
        }
    }
    return kResultOk;
}

tresult PLUGIN_API CompanionController::notify(IMessage *message) {
    if (!message) return kInvalidArgument;
    if (FIDStringsEqual(message->getMessageID(), "VCInfo")) {
        int64 token = 0;
        if (message->getAttributes()->getInt("token", token) == kResultOk) {
            info_ = registryFind(token); // empty when the processor lives in another process: the window says so
        }
        return kResultOk;
    }
    if (kLiveMap && FIDStringsEqual(message->getMessageID(), "VCLmapTick")) { // the test host stands in for the timer: "ms" moves the clock on, then one tick
        int64 ms = 0;
        message->getAttributes()->getInt("ms", ms);
        lmTestOffsetMs_ += ms;
        lmapTick();
        return kResultOk;
    }
    if (kLiveMap && FIDStringsEqual(message->getMessageID(), "VCLmapTest")) { // (the window's button, for the tests)
        lmapTestToggle();
        return kResultOk;
    }
    if (FIDStringsEqual(message->getMessageID(), "VCDirty")) { // P2m: a saved setting of this instance changed: tell the host that the project needs saving
        // VERDANDI_DIRTY=set (IComponentHandler2::setDirty only), param (a hidden parameter edit only), both (the default)
        const char *how = std::getenv("VERDANDI_DIRTY");
        bool useSet = !how || !*how || !std::strcmp(how, "set") || !std::strcmp(how, "both");
        bool useParam = !how || !*how || !std::strcmp(how, "param") || !std::strcmp(how, "both");
        std::string said;
        if (useSet) {
            if (componentHandler2) {
                tresult r = componentHandler2->setDirty(true);
                said += std::string("setDirty(true) answered ") + (r == kResultOk || r == kResultTrue ? "OK" : "not OK");
                if (info_ && (r == kResultOk || r == kResultTrue)) info_->dirtySetDirtyOk.fetch_add(1);
            } else said += "the host gave no IComponentHandler2 (no setDirty)";
        }
        if (useParam) {
            rev_ = rev_ > 0.5 ? 0.0 : 1.0;
            if (beginEdit(kParamRevision) == kResultOk) {
                setParamNormalized(kParamRevision, rev_);
                performEdit(kParamRevision, rev_);
                endEdit(kParamRevision);
                if (info_) info_->dirtyParamEdits.fetch_add(1);
                said += std::string(said.empty() ? "" : "; ") + "a hidden parameter was edited";
            } else said += std::string(said.empty() ? "" : "; ") + "the host refused the parameter edit";
        }
        if (info_ && info_->logTag) logText(info_->logTag, "project marked as changed for the host: " + said);
        return kResultOk;
    }
    return EditController::notify(message);
}

tresult PLUGIN_API CompanionController::getMidiControllerAssignment(int32 busIndex, int16 channel, CtrlNumber midiControllerNumber, ParamID &id) {
    (void)channel; // the channel of a controller is not kept (hidden parameters have no channel); notes carry their channel
    if (busIndex != 0 || midiControllerNumber < 0 || midiControllerNumber >= kMidiCtrlCount) return kResultFalse;
    id = (ParamID)(kParamMidiBase + midiControllerNumber);
    return kResultTrue;
}

// ---- version 13, LIVE MAP (the SINGLE plug-in). Everything below runs on the host's main thread.
tresult PLUGIN_API CompanionController::setParamNormalized(ParamID id, ParamValue value) {
    const tresult r = EditController::setParamNormalized(id, value);
    if (kLiveMap && !lmInternal_ && info_ && id >= (ParamID)kParamLiveBase && id < (ParamID)(kParamLiveBase + kLmapSlots)) info_->lmFromHost((int)(id - kParamLiveBase), value);
    return r;
}

// norns' values to the host: the way a plug-in's own knob does it (beginEdit, performEdit, endEdit on the main thread). The host moves its slider and Push 2's encoder, and sends the value on to the processor,
// which finds it equal to what it holds ("no change"): no echo goes back to norns.
void CompanionController::lmDeliver() {
    if (!info_ || !componentHandler) return;
    for (int w = 0; w < 2; w++) {
        uint64_t m = info_->lmOutDirty[w].exchange(0, std::memory_order_acq_rel);
        for (int b = 0; b < 64 && m; b++) {
            if (!((m >> b) & 1ull)) continue;
            m &= ~(1ull << b);
            const int sl = w * 64 + b;
            if (info_->lmTouching[w].load() & (1ull << b)) { info_->lmOutDirty[w].fetch_or(1ull << b); continue; } // (a touch is running on this slot: the value waits)
            const ParamID id = (ParamID)(kParamLiveBase + sl);
            const double v = (double)info_->lmOutVal[sl].load(std::memory_order_relaxed);
            lmInternal_ = true;
            componentHandler->beginEdit(id);
            setParamNormalized(id, v);
            componentHandler->performEdit(id, v);
            componentHandler->endEdit(id);
            lmInternal_ = false;
            info_->lmToLiveDone.fetch_add(1);
        }
    }
}

int64_t CompanionController::lmNowMs() const {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - lmT0_).count() + lmTestOffsetMs_;
}

std::string CompanionController::lmTitle(int slot) const {
    if (lmTest_) {
        char b[24];
        std::snprintf(b, sizeof b, "test %03d", slot + 1);
        return b;
    }
    return lmapTitle(lmap_, slot);
}

// gives the host parameters the titles of the map (or of the test); true when one changed
bool CompanionController::lmApplyTitles() {
    bool changed = false;
    for (int i = 0; i < kLmapSlots; i++) {
        const std::string t = lmTitle(i);
        if (t == lmTitles_[i]) continue;
        if (Parameter *p = getParameterObject((ParamID)(kParamLiveBase + i))) {
            UString128 u(t.c_str());
            ParameterInfo &inf = p->getInfo();
            u.copyTo(inf.title, 128);
            u.copyTo(inf.shortTitle, 128);
        }
        lmTitles_[i] = t;
        changed = true;
    }
    return changed;
}

void CompanionController::lmAnnounce(int32_t flags, const char *why) {
    if (!componentHandler) { if (info_ && info_->logTag) logText(info_->logTag, std::string("LIVE MAP: titles not announced (") + why + "): the host gave no component handler"); return; }
    const tresult r = componentHandler->restartComponent(flags);
    lmAnnounces_++;
    if (info_) info_->lmTitlesApplied.fetch_add(1);
    if (info_ && info_->logTag) logText(info_->logTag, std::string("LIVE MAP: titles announced to the host (") + why + "): restartComponent(" + (flags == kParamTitlesChanged ? "titles changed" : "other") + ") answered " + std::to_string((int)r));
}

void CompanionController::lmApplyMap(const std::string &text, const char *why, bool announce) {
    LmapMap m;
    if (!lmapParse(text, m)) m = LmapMap(); // (a text that is not a map: no names)
    lmap_ = m;
    const bool changed = lmApplyTitles();
    if (info_ && info_->logTag) logText(info_->logTag, std::string("LIVE MAP: map taken from ") + why + ": " + std::to_string(m.mapped()) + " mapped, " + std::to_string(m.retired()) + " retired, " + std::to_string(m.touchedCount()) + " touched; " + (changed ? "titles changed" : "titles the same"));
    if (changed && announce) lmAnnounce(kParamTitlesChanged, why);
}

void CompanionController::lmTouchStart(uint64_t seq, const uint64_t mask[2], bool test) {
    LmJob &j = lmJob_;
    j = LmJob();
    j.seq = seq;
    j.test = test;
    for (int i = 0; i < kLmapSlots; i++) if ((mask[i >> 6] >> (i & 63)) & 1ull) j.slots.push_back(i);
    int reason = 0;
    if (!info_) reason = 2;
    else if (!componentHandler) reason = 2;
    else if (info_->ctxFlags.load() & ProcessContext::kRecording) reason = 1; // never while Live is recording: a touch would be written into the automation
    if (reason) {
        if (info_) {
            info_->lmAsked.store(j.slots.size());
            info_->lmOk.store(0);
            info_->lmEchoN.store(0);
            info_->lmBlocked.store((uint64_t)reason);
            if (test) info_->lmTestState.store(2);
            else info_->lmTouchAck.store(seq);
            if (info_->logTag) logText(info_->logTag, std::string("LIVE MAP: touches refused: ") + (reason == 1 ? "Live is recording (stop the recording, then press SEND TOUCHES again)" : "the host gave no component handler"));
        }
        lmLast_ = std::string("touches refused: ") + (reason == 1 ? "Live is recording" : "no host handler");
        return;
    }
    j.running = true;
    j.nextAt = lmNowMs();
    info_->lmBlocked.store(0);
    if (test) { info_->lmTestState.store(1); info_->lmTestAsked.store(j.slots.size()); }
    if (info_->logTag) logText(info_->logTag, std::string("LIVE MAP: ") + (test ? "test: touching all " : "touching ") + std::to_string(j.slots.size()) + " slots (request " + std::to_string((unsigned long long)seq) + ")");
}

void CompanionController::lmTouchFinish(int64_t now) {
    (void)now;
    LmJob &j = lmJob_;
    info_->lmAsked.store(j.slots.size());
    info_->lmOk.store(j.ok);
    info_->lmEchoN.store(j.echo);
    info_->lmBlocked.store(0);
    if (j.test) {
        info_->lmTestOk.store(j.ok);
        info_->lmTestEcho.store(j.echo);
        info_->lmTestState.store(2);
    } else info_->lmTouchAck.store(j.seq); // (the numbers first, the ack last)
    char b[200];
    std::snprintf(b, sizeof b, "touch pass done: %u slots asked, the host answered OK for %llu, Live sent the edit back for %llu", (unsigned)j.slots.size(), (unsigned long long)j.ok, (unsigned long long)j.echo);
    lmLast_ = b;
    if (info_->logTag) logText(info_->logTag, std::string("LIVE MAP: ") + (j.test ? "TEST " : "") + b);
    j.running = false;
}

void CompanionController::lmTouchStep(int64_t now) {
    LmJob &j = lmJob_;
    // slots whose grace time is over: was there an echo? then they may count again
    for (size_t k = 0; k < j.grace.size();) {
        if (j.grace[k].second <= now) {
            const int s = j.grace[k].first;
            const uint64_t bit = 1ull << (s & 63);
            if (info_->lmEcho[s >> 6].load() & bit) j.echo++;
            info_->lmEcho[s >> 6].fetch_and(~bit);
            info_->lmTouching[s >> 6].fetch_and(~bit);
            j.grace.erase(j.grace.begin() + (long)k);
        } else k++;
    }
    if (j.idx >= j.slots.size()) {
        if (j.grace.empty()) lmTouchFinish(now);
        return;
    }
    if (now < j.nextAt) return;
    const int s = j.slots[j.idx];
    const ParamID id = (ParamID)(kParamLiveBase + s);
    const uint64_t bit = 1ull << (s & 63);
    // the touch gives the slider back the value the HOST holds for it now (never the plug-in's own copy, which can be older): a touch changes nothing
    lmInternal_ = true;
    const double v = j.phase == 0 ? getParamNormalized(id) : j.hostValue;
    if (j.phase == 0) {
        j.hostValue = v;
        // the slot is "being touched": what the host sends back for it is the touch's own movement, not the user's edit (the audio thread drops it and notes it)
        info_->lmEcho[s >> 6].fetch_and(~bit);
        info_->lmTouching[s >> 6].fetch_or(bit);
        const tresult a = componentHandler->beginEdit(id);
        const tresult b = componentHandler->performEdit(id, v);
        j.curOk = (a == kResultOk && b == kResultOk);
        setParamNormalized(id, v);
        j.phase = 1;
    } else if (j.phase == 1) { // a small step away and back: Live lists a slider for a parameter that was moved, and the slot's value is given back at the end, so norns never sees the movement
        const double v2 = v < 0.5 ? v + 0.04 : v - 0.04;
        setParamNormalized(id, v2);
        const tresult a = componentHandler->performEdit(id, v2);
        j.curOk = j.curOk && a == kResultOk;
        j.phase = 2;
    } else {
        setParamNormalized(id, v);
        const tresult a = componentHandler->performEdit(id, v);
        const tresult b = componentHandler->endEdit(id);
        j.curOk = j.curOk && a == kResultOk && b == kResultOk;
        if (j.curOk) j.ok++;
        j.grace.push_back({s, now + 320});
        j.phase = 0;
        j.idx++;
    }
    j.nextAt = now; // one step per tick
    lmInternal_ = false;
}

void CompanionController::lmapTick() {
    if (!kLiveMap) return;
    const int64_t now = lmNowMs();
    for (size_t i = 0; i < lmDue_.size();) { // announces that were put off
        if (lmDue_[i].at <= now) { const LmDue d = lmDue_[i]; lmDue_.erase(lmDue_.begin() + (long)i); lmAnnounce(d.flags, d.why); } else i++;
    }
    if (!info_) return;
    const uint32_t g = info_->lmapGen.load();
    if (g != lmGenSeen_) { // norns (or the project) gave a new map
        lmGenSeen_ = g;
        lmApplyMap(info_->getLmap(), "norns", true);
    }
    lmDeliver(); // norns' values to the host
    if (!lmJob_.running) {
        const uint64_t seq = info_->lmTouchSeq.load();
        if (seq == 0) lmSeqHandled_ = 0;
        else if (seq != lmSeqHandled_) {
            lmSeqHandled_ = seq;
            const uint64_t mask[2] = {info_->lmTouchReq[0].load(), info_->lmTouchReq[1].load()};
            lmTouchStart(seq, mask, false);
            panicTouch_.pending = true; // version 16: the host parameter "MIDI panic" is touched in every touch pass (it is one parameter beside the 128 slots)
        }
    }
    if (lmJob_.running) lmTouchStep(now);
    panicTouchStep(now);
}

void CompanionController::panicTouchStep(int64_t now) {
    PanicTouch &t = panicTouch_;
    const uint64_t ps = info_->panicTouchSeq.load();
    if (ps != panicTouchHandled_) { panicTouchHandled_ = ps; t.pending = true; } // norns fired the panic itself
    if (t.phase == 0 && t.pending && !lmJob_.running) {   // (after a touch pass of the slots, never in the middle of one)
        t.pending = false;
        const char *why = nullptr;
        if (!componentHandler) why = "the host gave no component handler";
        else if (info_->ctxFlags.load() & ProcessContext::kRecording) why = "Live is recording (a touch would be written into the automation)";
        if (why) { if (info_->logTag) logText(info_->logTag, std::string("MIDI panic: the Configure touch of the host parameter was NOT done: ") + why); return; }
        info_->panicTouching.store(true);
        lmInternal_ = true;
        const ParamID id = (ParamID)kParamPanic;
        const tresult a = componentHandler->beginEdit(id);
        const tresult b = componentHandler->performEdit(id, 1.0);
        setParamNormalized(id, 1.0);
        lmInternal_ = false;
        t.ok = (a == kResultOk && b == kResultOk);
        t.phase = 1;
        t.nextAt = now;
        return;
    }
    if (t.phase == 1 && now > t.nextAt) {
        lmInternal_ = true;
        const ParamID id = (ParamID)kParamPanic;
        setParamNormalized(id, 0.0);
        const tresult a = componentHandler->performEdit(id, 0.0);
        const tresult b = componentHandler->endEdit(id);
        lmInternal_ = false;
        t.ok = t.ok && a == kResultOk && b == kResultOk;
        if (info_->logTag) logText(info_->logTag, std::string("MIDI panic: the Configure touch of the host parameter was done (begin, 1, 0, end edit): the host answered ") + (t.ok ? "OK" : "with an error") + ". With Configure on in Live it is listed now");
        t.clearAt = now + 400;
        t.phase = 2;
        return;
    }
    if (t.phase == 2 && now >= t.clearAt) { info_->panicTouching.store(false); t.phase = 0; }
}

void CompanionController::lmapTestToggle() {
    if (!kLiveMap || !info_) return;
    if (lmJob_.running) return;
    if (!lmTest_) { // the 128-slot check: names "test 001" .. "test 128" and a touch of every slot
        lmTest_ = true;
        if (lmApplyTitles()) lmAnnounce(kParamTitlesChanged, "test");
        const uint64_t all[2] = {~0ull, ~0ull};
        lmTouchStart(0, all, true);
    } else {
        lmTest_ = false;
        info_->lmTestState.store(0);
        if (lmApplyTitles()) lmAnnounce(kParamTitlesChanged, "test over");
        lmLast_ = "test over: the slots have the names of the real map again";
        if (info_->logTag) logText(info_->logTag, "LIVE MAP: test over");
    }
}

std::string CompanionController::lmapStatus() const {
    if (!kLiveMap) return "";
    char b[900];
    std::string r;
    if (!info_) return "LIVE MAP: no audio information\r\n";
    std::snprintf(b, sizeof b, "LIVE MAP: %d slots mapped, %d retired (empty, kept), %d touched. Titles given to the host %d times.\r\n",
                  lmap_.mapped(), lmap_.retired(), lmap_.touchedCount(), lmAnnounces_);
    r += b;
    std::snprintf(b, sizeof b, "LIVE MAP values: from Live %llu (to norns %llu, dropped %llu), held back: touch %llu, same value %llu, before norns had loaded %llu%s. norns to Live: %llu taken from norns, %llu given to the host. norns ticks seen: %llu\r\n",
                  (unsigned long long)info_->lmFromLive.load(), (unsigned long long)info_->lmFwd.load(), (unsigned long long)info_->lmFwdDropped.load(), (unsigned long long)info_->lmIgnTouch.load(), (unsigned long long)info_->lmIgnSame.load(), (unsigned long long)info_->lmIgnGate.load(),
                  info_->lmReady.load() ? "" : " (norns has not said it is loaded yet)", (unsigned long long)info_->lmToLive.load(), (unsigned long long)info_->lmToLiveDone.load(), (unsigned long long)info_->lmPolls.load());
    r += b;
    const uint64_t blk = info_->lmBlocked.load();
    std::snprintf(b, sizeof b, "LIVE MAP touches (last pass): asked %llu, the host answered OK for %llu, Live sent the edit back for %llu%s%s\r\n", (unsigned long long)info_->lmAsked.load(), (unsigned long long)info_->lmOk.load(), (unsigned long long)info_->lmEchoN.load(),
                  blk == 1 ? "   REFUSED: Live is recording" : blk == 2 ? "   REFUSED: no host handler" : "", lmJob_.running ? "   (running ...)" : "");
    r += b;
    const uint32_t ts = info_->lmTestState.load();
    if (ts) {
        std::snprintf(b, sizeof b, "LIVE MAP 128-slot test: %s. Touched %llu of 128, the host answered OK for %llu, Live sent the edit back for %llu. Count the sliders in the device (Configure on) and page through them on Push: that is how many Live kept.\r\n",
                      ts == 1 ? "RUNNING" : "finished", (unsigned long long)info_->lmTestAsked.load(), (unsigned long long)info_->lmTestOk.load(), (unsigned long long)info_->lmTestEcho.load());
        r += b;
    }
    if (!lmLast_.empty()) r += "LIVE MAP last: " + lmLast_ + "\r\n";
    return r;
}

// the timer: a hidden window on the host's main thread (the controller is made there); every 40 ms it calls lmapTick(). Without it (Linux tests) the message "VCLmapTick" does the same
#ifdef _WIN32
namespace {
LRESULT CALLBACK lmTimerProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    if (m == WM_TIMER) {
        if (auto *c = (CompanionController *)GetWindowLongPtrW(h, GWLP_USERDATA)) c->lmapTick();
        return 0;
    }
    return DefWindowProcW(h, m, w, l);
}
} // namespace
void CompanionController::lmTimerCreate() {
    static bool reg = false;
    if (!reg) {
        WNDCLASSW wc{};
        wc.lpfnWndProc = lmTimerProc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.lpszClassName = L"VerdandiCompanionLiveMapTimer";
        RegisterClassW(&wc);
        reg = true;
    }
    HWND w = CreateWindowExW(0, L"VerdandiCompanionLiveMapTimer", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
    lmWnd_ = w;
    if (w) {
        SetWindowLongPtrW(w, GWLP_USERDATA, (LONG_PTR)this);
        SetTimer(w, 1, 40, nullptr);
        lmTimer_ = true;
    }
}
void CompanionController::lmTimerDestroy() {
    if (HWND w = (HWND)lmWnd_) {
        KillTimer(w, 1);
        SetWindowLongPtrW(w, GWLP_USERDATA, 0);
        DestroyWindow(w);
        lmWnd_ = nullptr;
        lmTimer_ = false;
    }
}
#else
void CompanionController::lmTimerCreate() {}
void CompanionController::lmTimerDestroy() {}
#endif

IPlugView *PLUGIN_API CompanionController::createView(FIDString name) {
#ifdef _WIN32
    if (name && FIDStringsEqual(name, ViewType::kEditor)) return createCompanionView(this);
#else
    (void)name;
#endif
    return nullptr;
}

} // namespace companion
