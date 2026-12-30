// Verdandi Probe Params: a TEST plug-in (not part of Verdandi). It exists to answer one question for the owner's idea "LIVE MAP":
// what do Ableton Live and Push 2 (regular device mode) do when a plug-in gives its host parameters new names while it runs?
// 128 host parameters "Slot 001".."Slot 128", an audio pass-through (so it can sit on a track), and a window with buttons that rename slots one by one,
// in three ways of telling the host (A, B, C), plus a "touch" button (beginEdit/performEdit/endEdit). The names and values are saved in the project.
// Nothing here talks to norns, the companion or any other Verdandi part.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "public.sdk/source/common/pluginview.h"
#include "public.sdk/source/main/pluginfactory.h"
#include "public.sdk/source/vst/vstaudioeffect.h"
#include "public.sdk/source/vst/vsteditcontroller.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "probe_ids.h"
#include "probe_model.h"

#ifndef PROBE_BUILD
#define PROBE_BUILD "dev"
#endif

using namespace Steinberg;
using namespace Steinberg::Vst;

bool InitModule() { return true; }
bool DeinitModule() { return true; }

namespace probe {

// ---------------------------------------------------------------- the log: %USERPROFILE%\Verdandi\logs\probe-params.log (PROBE_LOG overrides; none on Linux unless set). small: one earlier file is kept
static std::mutex g_logMutex;
static std::string logPath() {
    if (const char *e = std::getenv("PROBE_LOG")) return e;
#ifdef _WIN32
    const char *up = std::getenv("USERPROFILE");
    if (!up) return "";
    std::string d = std::string(up) + "\\Verdandi";
    CreateDirectoryA(d.c_str(), nullptr);
    d += "\\logs";
    CreateDirectoryA(d.c_str(), nullptr);
    return d + "\\probe-params.log";
#else
    return "";
#endif
}
static void plog(const char *fmt, ...) {
    static std::string path = logPath();
    static bool started = false;
    if (path.empty()) return;
    char line[600];
    va_list ap;
    va_start(ap, fmt);
    std::vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    std::lock_guard<std::mutex> lk(g_logMutex);
    if (!started) {
        started = true;
        if (FILE *f = std::fopen(path.c_str(), "rb")) { // a log from an earlier host session becomes .previous (one file kept)
            std::fseek(f, 0, SEEK_END);
            long sz = std::ftell(f);
            std::fclose(f);
            if (sz > 0) { std::remove((path + ".previous").c_str()); std::rename(path.c_str(), (path + ".previous").c_str()); }
        }
    }
    FILE *f = std::fopen(path.c_str(), "ab");
    if (!f) return;
    using namespace std::chrono;
    auto ms = duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
    std::time_t t = (std::time_t)(ms / 1000);
    char ts[32];
    std::strftime(ts, sizeof ts, "%H:%M:%S", std::localtime(&t));
#ifdef _WIN32
    unsigned long tid = GetCurrentThreadId();
#else
    unsigned long tid = 0;
#endif
    std::fprintf(f, "%s.%03d [t%lu] %s\n", ts, (int)(ms % 1000), tid, line);
    std::fclose(f);
}

static std::vector<uint8_t> readAll(IBStream *s) {
    std::vector<uint8_t> v;
    if (!s) return v;
    uint8_t buf[4096];
    for (;;) {
        int32 got = 0;
        if (s->read(buf, (int32)sizeof buf, &got) != kResultOk || got <= 0) break;
        v.insert(v.end(), buf, buf + got);
    }
    return v;
}

// ---------------------------------------------------------------- the processor: a stereo pass-through that keeps the 128 values and (from the controller) the names, for the saved state
class ProbeProcessor : public AudioEffect {
public:
    ProbeProcessor() { setControllerClass(kControllerUID); }
    static FUnknown *createInstance(void *) { return (IAudioProcessor *)new ProbeProcessor; }

    tresult PLUGIN_API initialize(FUnknown *context) SMTG_OVERRIDE {
        tresult r = AudioEffect::initialize(context);
        if (r != kResultOk) return r;
        addAudioInput(STR16("Stereo In"), SpeakerArr::kStereo);
        addAudioOutput(STR16("Stereo Out"), SpeakerArr::kStereo);
        for (auto &v : values_) v.store(0.0);
        plog("---- %s build %s (%s): processor created", PROBE_NAME, PROBE_BUILD, PROBE_KIND);
        return kResultOk;
    }
    tresult PLUGIN_API setBusArrangements(SpeakerArrangement *in, int32 nIn, SpeakerArrangement *out, int32 nOut) SMTG_OVERRIDE {
        if (nIn == 1 && nOut == 1 && in[0] == SpeakerArr::kStereo && out[0] == SpeakerArr::kStereo) return AudioEffect::setBusArrangements(in, nIn, out, nOut);
        return kResultFalse;
    }
    tresult PLUGIN_API canProcessSampleSize(int32 s) SMTG_OVERRIDE { return s == kSample32 ? kResultTrue : kResultFalse; }

    tresult PLUGIN_API process(ProcessData &d) SMTG_OVERRIDE {
        if (d.inputParameterChanges) {
            int32 n = d.inputParameterChanges->getParameterCount();
            for (int32 i = 0; i < n; i++) {
                IParamValueQueue *q = d.inputParameterChanges->getParameterData(i);
                if (!q) continue;
                ParamID id = q->getParameterId();
                int32 pts = q->getPointCount();
                if (pts > 0 && id >= (ParamID)kFirstParamId && id < (ParamID)(kFirstParamId + kSlots)) {
                    int32 off;
                    ParamValue v;
                    if (q->getPoint(pts - 1, off, v) == kResultTrue) values_[id - kFirstParamId].store(v, std::memory_order_relaxed);
                }
            }
        }
        if (d.numOutputs < 1 || d.numSamples <= 0) return kResultOk;
        AudioBusBuffers &o = d.outputs[0];
        const bool haveIn = d.numInputs >= 1 && d.inputs[0].numChannels >= 1;
        for (int32 c = 0; c < o.numChannels; c++) {
            float *dst = o.channelBuffers32[c];
            if (haveIn && c < d.inputs[0].numChannels) {
                const float *src = d.inputs[0].channelBuffers32[c];
                if (src != dst) std::memmove(dst, src, sizeof(float) * (size_t)d.numSamples);
            } else {
                std::memset(dst, 0, sizeof(float) * (size_t)d.numSamples);
            }
        }
        o.silenceFlags = haveIn ? d.inputs[0].silenceFlags : 0x3;
        return kResultOk;
    }

    tresult PLUGIN_API notify(IMessage *message) SMTG_OVERRIDE {
        if (message && std::strcmp(message->getMessageID(), "probe.state") == 0) {
            const void *data = nullptr;
            uint32 size = 0;
            if (message->getAttributes() && message->getAttributes()->getBinary("blob", data, size) == kResultOk) {
                Model m;
                if (parse((const uint8_t *)data, size, m, nullptr)) {
                    std::lock_guard<std::mutex> lk(mutex_);
                    model_ = m;
                }
            }
            return kResultOk;
        }
        return AudioEffect::notify(message);
    }

    tresult PLUGIN_API getState(IBStream *s) SMTG_OVERRIDE {
        double v[kSlots];
        for (int i = 0; i < kSlots; i++) v[i] = values_[i].load(std::memory_order_relaxed);
        std::vector<uint8_t> b;
        {
            std::lock_guard<std::mutex> lk(mutex_);
            b = serialize(model_, v);
            plog("processor getState: %d names, %d bytes", model_.named(), (int)b.size());
        }
        int32 w = 0;
        return s && s->write(b.data(), (int32)b.size(), &w) == kResultOk && w == (int32)b.size() ? kResultOk : kResultFalse;
    }
    tresult PLUGIN_API setState(IBStream *s) SMTG_OVERRIDE {
        std::vector<uint8_t> b = readAll(s);
        Model m;
        double v[kSlots];
        if (!parse(b.data(), b.size(), m, v)) {
            plog("processor setState: %d bytes, not a probe state (ignored)", (int)b.size());
            return kResultOk; // a project that never held a state
        }
        for (int i = 0; i < kSlots; i++) values_[i].store(v[i]);
        {
            std::lock_guard<std::mutex> lk(mutex_);
            model_ = m;
        }
        plog("processor setState: %d names, %d bytes", m.named(), (int)b.size());
        return kResultOk;
    }

private:
    std::atomic<double> values_[kSlots];
    std::mutex mutex_;
    Model model_;
};

// ---------------------------------------------------------------- the controller: owns the names, tells the host, runs the commands
#if PROBE_UNITS
typedef EditControllerEx1 ProbeControllerBase;
#else
typedef EditController ProbeControllerBase;
#endif

class ProbeController : public ProbeControllerBase {
public:
    static FUnknown *createInstance(void *) { return (IEditController *)new ProbeController; }

    // the test hook and the buttons use the same numbers
    enum Cmd { kNameA = 1, kNameB = 2, kNameC = 3, kReset = 4, kDup = 5, kTouch = 6, kToggleLoad = 7, kTick = 8, kTouchNext = 9, kTouchPrev = 10, kName16 = 11, kRenameTouched = 12 };

    tresult PLUGIN_API initialize(FUnknown *context) SMTG_OVERRIDE {
        tresult r = ProbeControllerBase::initialize(context);
        if (r != kResultOk) return r;
#if PROBE_UNITS
        for (int u = 0; u < 8; u++) {
            char nm[24];
            std::snprintf(nm, sizeof nm, "Group %c (slots %03d-%03d)", 'A' + u, u * 16 + 1, u * 16 + 16);
            UString128 un(nm);
            addUnit(new Unit(static_cast<const TChar *>(un), (UnitID)(u + 1), kRootUnitId));
        }
#endif
        for (int i = 0; i < kSlots; i++) {
            UString128 t(model_.shown(i).c_str());
#if PROBE_UNITS
            UnitID uid = (UnitID)(i / 16 + 1);
#else
            UnitID uid = kRootUnitId;
#endif
            parameters.addParameter(new Parameter(static_cast<const TChar *>(t), (ParamID)(kFirstParamId + i), nullptr, 0.0, 0, ParameterInfo::kCanAutomate, uid, static_cast<const TChar *>(t)));
        }
        t0_ = std::chrono::steady_clock::now();
        createTimer();
        plog("controller initialized (%s): %d host parameters", PROBE_KIND, kSlots);
        return kResultOk;
    }
    tresult PLUGIN_API terminate() SMTG_OVERRIDE {
        destroyTimer();
        return ProbeControllerBase::terminate();
    }

    tresult PLUGIN_API getParameterInfo(int32 index, ParameterInfo &info) SMTG_OVERRIDE {
        infoCalls_.fetch_add(1, std::memory_order_relaxed);
        return ProbeControllerBase::getParameterInfo(index, info);
    }

    // the saved state of the project (the processor's state is handed to the controller by the host): names, values, the load switch
    tresult PLUGIN_API setComponentState(IBStream *s) SMTG_OVERRIDE {
        std::vector<uint8_t> b = readAll(s);
        Model m;
        double v[kSlots];
        if (!parse(b.data(), b.size(), m, v)) {
            plog("controller setComponentState: %d bytes, not a probe state (ignored)", (int)b.size());
            return kResultOk;
        }
        model_ = m;
        for (int i = 0; i < kSlots; i++) {
            applyTitle(i);
            setParamNormalized((ParamID)(kFirstParamId + i), v[i]);
        }
        plog("controller setComponentState: %d names restored, %d bytes; announce at load: %s", m.named(), (int)b.size(), m.reannounceAtLoad ? "ON" : "OFF");
        if (m.reannounceAtLoad && m.named() > 0) { // the host may have read the list before the state arrived, and ignores a flag raised inside this call: ask again a moment later, from the timer
            schedule(150, kParamTitlesChanged, "at load");
            schedule(700, kParamTitlesChanged, "at load");
        }
        return kResultOk;
    }

    tresult PLUGIN_API notify(IMessage *message) SMTG_OVERRIDE { // the test hook: probe.cmd with "cmd" (and "ms" for the tick)
        if (message && std::strcmp(message->getMessageID(), "probe.cmd") == 0 && message->getAttributes()) {
            int64 cmd = 0, ms = 0;
            message->getAttributes()->getInt("cmd", cmd);
            message->getAttributes()->getInt("ms", ms);
            if (cmd == kTick) testOffsetMs_ += ms;
            command((int)cmd);
            return kResultOk;
        }
        return ProbeControllerBase::notify(message);
    }

#ifdef _WIN32
    IPlugView *PLUGIN_API createView(FIDString name) SMTG_OVERRIDE;
#endif

    // ---- commands (always on the host's main thread: from the window's buttons or the timer)
    void command(int c) {
        switch (c) {
        case kNameA: nameNext(kMethodA); break;
        case kNameB: nameNext(kMethodB); break;
        case kNameC: nameNext(kMethodC); break;
        case kReset: resetAll(); break;
        case kDup: dup(); break;
        case kTouch: touch(kTouchSlot, 40); break;
        case kTouchNext: touch(lastTouched_ < 0 ? 0 : (lastTouched_ + 1) % kSlots, 20); break;
        case kTouchPrev: touch(lastTouched_ < 0 ? kSlots - 1 : (lastTouched_ + kSlots - 1) % kSlots, 20); break;
        case kName16: name16(); break;
        case kRenameTouched: renameTouched(); break;
        case kToggleLoad:
            model_.reannounceAtLoad = model_.reannounceAtLoad ? 0 : 1;
            last_ = std::string("announce at load is now ") + (model_.reannounceAtLoad ? "ON" : "OFF");
            plog("%s", last_.c_str());
            pushState();
            markChanged();
            break;
        case kTick: tick(); break;
        default: break;
        }
    }
    const Model &model() const { return model_; }

    std::string status() {
        char b[900];
        std::string r;
        std::snprintf(b, sizeof b, "%s   build %s   (%s)\r\n", PROBE_NAME, PROBE_BUILD, PROBE_KIND);
        r += b;
        int nx = model_.nextUnnamed();
        std::snprintf(b, sizeof b, "Slots named: %d of %d.   Next slot to name: %s.   Announce at load: %s.\r\n", model_.named(), kSlots, nx < 0 ? "none" : model_.shown(nx).c_str(), model_.reannounceAtLoad ? "ON" : "OFF");
        r += b;
        std::snprintf(b, sizeof b, "Announces sent: %d.   Host has read the parameter list %d times in all.   Slots touched so far: %d.\r\n", announces_, (int)infoCalls_.load(), touchedCount());
        r += b;
        if (lastTouched_ >= 0) {
            std::snprintf(b, sizeof b, "Last touched: slot %03d, now called '%s', value %.3f.%s\r\n", lastTouched_ + 1, model_.shown(lastTouched_).c_str(), getParamNormalized(idOf(lastTouched_)), touchActive_ ? "  (moving ...)" : "");
            r += b;
        } else {
            r += "Last touched: none yet.\r\n";
        }
        r += "Last: " + (last_.empty() ? std::string("nothing yet") : last_) + "\r\n";
        r += "Log file: %USERPROFILE%\\Verdandi\\logs\\probe-params.log";
        return r;
    }

private:
    Model model_;
    std::string last_;
    int announces_ = 0;
    std::atomic<int> infoCalls_{0};
    std::chrono::steady_clock::time_point t0_;
    int64_t testOffsetMs_ = 0;
    struct Due { int64_t at; int32 flags; std::string why; };
    std::vector<Due> due_;
    struct Watch { int id; int infoAt; int64_t since; bool logged; } watch_{0, 0, 0, true};
    bool touchActive_ = false;
    int touchSlot_ = kTouchSlot, touchSteps_ = 40, lastTouched_ = -1;
    std::vector<bool> touched_ = std::vector<bool>(kSlots, false);
    int touchStep_ = 0;
    int64_t lastTouchMs_ = 0;

    int64_t nowMs() const { return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0_).count() + testOffsetMs_; }
    ParamID idOf(int slot) const { return (ParamID)(kFirstParamId + slot); }

    void applyTitle(int slot) {
        if (Parameter *p = getParameterObject(idOf(slot))) {
            UString128 t(model_.shown(slot).c_str());
            ParameterInfo &inf = p->getInfo();
            t.copyTo(inf.title, 128);
            t.copyTo(inf.shortTitle, 128);
        }
    }
    void markChanged() { // the project needs saving: the controller cannot say it directly; setDirty is for the host's undo: use IComponentHandler2 when there is one
        if (componentHandler2) componentHandler2->setDirty(true);
    }
    void pushState() { // the names and switches go to the processor, which keeps them for the saved state
        double v[kSlots];
        for (int i = 0; i < kSlots; i++) v[i] = getParamNormalized(idOf(i));
        std::vector<uint8_t> b = serialize(model_, v);
        if (IMessage *m = allocateMessage()) {
            m->setMessageID("probe.state");
            m->getAttributes()->setBinary("blob", b.data(), (uint32)b.size());
            sendMessage(m);
            m->release();
        } else {
            plog("pushState: the host gave no message object (the names will not be saved)");
        }
    }
    tresult announce(int32 flags, const char *why) {
        if (!componentHandler) { plog("announce (%s): there is no component handler", why); return kResultFalse; }
        tresult r = componentHandler->restartComponent(flags);
        announces_++;
        watch_ = {announces_, infoCalls_.load(), nowMs(), false};
        plog("announce #%d (%s): restartComponent(%s) -> %d", announces_, why, flags == kReloadComponent ? "kReloadComponent" : (flags == kParamTitlesChanged ? "kParamTitlesChanged" : "other"), (int)r);
        return r;
    }
    void schedule(int64_t afterMs, int32 flags, const char *why) { due_.push_back({nowMs() + afterMs, flags, why}); }

    void finishRename(Method m, const char *what) {
        model_.lastMethod = m;
        pushState();
        markChanged();
        char b[300];
        tresult r;
        if (m == kMethodC) {
            r = announce(kReloadComponent, "method C");
            std::snprintf(b, sizeof b, "%s with C (reload flag): host answered %d", what, (int)r);
        } else {
            r = announce(kParamTitlesChanged, m == kMethodA ? "method A" : "method B");
            if (m == kMethodB) { schedule(300, kParamTitlesChanged, "method B again after 0.3 s"); schedule(1000, kParamTitlesChanged, "method B again after 1 s"); }
            std::snprintf(b, sizeof b, "%s with %s: host answered %d%s", what, m == kMethodA ? "A (titles flag)" : "B (titles flag, then again at 0.3 s and 1 s)", (int)r, m == kMethodB ? "" : "");
        }
        last_ = b;
        plog("%s", b);
    }
    void nameNext(Method m) {
        int s = model_.nextUnnamed();
        if (s < 0) { last_ = "all 128 slots are named: use 'Rename all slots back'"; plog("%s", last_.c_str()); return; }
        model_.name[s] = nameFor(s);
        applyTitle(s);
        char what[160];
        std::snprintf(what, sizeof what, "slot %03d renamed to '%s'", s + 1, model_.name[s].c_str());
        finishRename(m, what);
    }
    void resetAll() {
        for (int i = 0; i < kSlots; i++) { model_.name[i].clear(); applyTitle(i); }
        finishRename((Method)model_.lastMethod, "all slots renamed back to 'Slot nnn'");
    }
    void dup() {
        model_.name[kDupA] = "level";
        model_.name[kDupB] = "level";
        applyTitle(kDupA);
        applyTitle(kDupB);
        finishRename((Method)model_.lastMethod, "slots 010 and 011 both renamed to 'level'");
    }
    int touchedCount() const { int n = 0; for (bool t : touched_) n += t ? 1 : 0; return n; }
    void touch(int slot, int steps) {
        if (touchActive_) { last_ = "touch: the last touch is still moving (wait 1-2 s)"; plog("%s", last_.c_str()); return; }
        if (!componentHandler) { last_ = "touch: there is no component handler"; return; }
        tresult r = componentHandler->beginEdit(idOf(slot));
        touchActive_ = true;
        touchSlot_ = slot;
        touchSteps_ = steps;
        lastTouched_ = slot;
        touched_[(size_t)slot] = true;
        touchStep_ = 0;
        lastTouchMs_ = 0;
        last_ = "touch: beginEdit on slot " + model_.shown(slot) + " (slot " + std::to_string(slot + 1) + ", host answered " + std::to_string((int)r) + "), the value goes up and down, then endEdit";
        plog("%s", last_.c_str());
    }
    void touchStep() {
        const int steps = touchSteps_, half = touchSteps_ / 2;
        if (touchStep_ < steps) {
            double v = touchStep_ < half ? touchStep_ / (double)(half - 1) : (steps - 1 - touchStep_) / (double)(half - 1);
            setParamNormalized(idOf(touchSlot_), v);
            componentHandler->performEdit(idOf(touchSlot_), v);
            touchStep_++;
        } else {
            tresult r = componentHandler->endEdit(idOf(touchSlot_));
            touchActive_ = false;
            last_ = "touch: endEdit on slot " + std::to_string(touchSlot_ + 1) + " '" + model_.shown(touchSlot_) + "' (host answered " + std::to_string((int)r) + "): " + std::to_string(steps) + " performEdit calls were made";
            plog("%s", last_.c_str());
        }
    }
    void name16() {
        int first = -1, n = 0;
        for (int k = 0; k < 16; k++) {
            int s = model_.nextUnnamed();
            if (s < 0) break;
            if (first < 0) first = s;
            model_.name[s] = nameFor(s);
            applyTitle(s);
            plog("name16: slot %03d -> '%s'", s + 1, model_.name[s].c_str());
            n++;
        }
        if (n == 0) { last_ = "all 128 slots are named: use 'Rename all slots back'"; plog("%s", last_.c_str()); return; }
        char what[120];
        std::snprintf(what, sizeof what, "%d slots named in one go (slot %03d to %03d)", n, first + 1, first + n);
        finishRename(kMethodA, what); // one announce at the end
    }
    void renameTouched() {
        int n = 0;
        for (int s = 0; s < kSlots; s++) {
            if (!touched_[(size_t)s]) continue;
            std::string cur = model_.shown(s), base = cur;
            int ver = 1;
            size_t at = cur.rfind(" v");
            if (at != std::string::npos && at + 2 < cur.size() && cur.find_first_not_of("0123456789", at + 2) == std::string::npos) { ver = std::atoi(cur.c_str() + at + 2); base = cur.substr(0, at); }
            model_.name[s] = base + " v" + std::to_string(ver + 1);
            applyTitle(s);
            plog("renameTouched: slot %03d '%s' -> '%s'", s + 1, cur.c_str(), model_.name[s].c_str());
            n++;
        }
        if (n == 0) { last_ = "no slot has been touched yet: use 'Touch next slot' first"; plog("%s", last_.c_str()); return; }
        char what[120];
        std::snprintf(what, sizeof what, "%d touched slots renamed (' v2', ' v3' ...)", n);
        finishRename(kMethodA, what);
    }
    void tick() {
        int64_t now = nowMs();
        for (size_t i = 0; i < due_.size();) {
            if (due_[i].at <= now) { Due d = due_[i]; due_.erase(due_.begin() + (long)i); announce(d.flags, d.why.c_str()); } else i++;
        }
        if (touchActive_ && componentHandler && now - lastTouchMs_ >= 45) { lastTouchMs_ = now; touchStep(); }
        if (!watch_.logged && infoCalls_.load() > watch_.infoAt) { // did the host read the parameter list again after the last announce?
            watch_.logged = true;
            plog("after announce #%d the host read the parameter list again (%d calls, %lld ms later)", watch_.id, infoCalls_.load() - watch_.infoAt, (long long)(now - watch_.since));
        } else if (!watch_.logged && now - watch_.since > 3000) {
            watch_.logged = true;
            plog("after announce #%d the host did NOT read the parameter list again within 3 s", watch_.id);
        }
    }

    // ---- the timer (Windows): a hidden window of the host's thread; every 40 ms it runs tick()
#ifdef _WIN32
    HWND timerWnd_ = nullptr;
    static LRESULT CALLBACK timerProc(HWND h, UINT m, WPARAM w, LPARAM l) {
        if (m == WM_TIMER) {
            if (auto *c = (ProbeController *)GetWindowLongPtrW(h, GWLP_USERDATA)) c->tick();
            return 0;
        }
        return DefWindowProcW(h, m, w, l);
    }
    void createTimer() {
        static bool reg = false;
        if (!reg) {
            WNDCLASSW wc{};
            wc.lpfnWndProc = timerProc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName = L"VerdandiProbeParamsTimer";
            RegisterClassW(&wc);
            reg = true;
        }
        timerWnd_ = CreateWindowExW(0, L"VerdandiProbeParamsTimer", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, GetModuleHandleW(nullptr), nullptr);
        if (timerWnd_) {
            SetWindowLongPtrW(timerWnd_, GWLP_USERDATA, (LONG_PTR)this);
            SetTimer(timerWnd_, 1, 40, nullptr);
        } else {
            plog("the timer window could not be created: the 'again' announces and the touch button will not run");
        }
    }
    void destroyTimer() {
        if (timerWnd_) { KillTimer(timerWnd_, 1); SetWindowLongPtrW(timerWnd_, GWLP_USERDATA, 0); DestroyWindow(timerWnd_); timerWnd_ = nullptr; }
    }
#else
    void createTimer() {}
    void destroyTimer() {}
#endif
};

// ---------------------------------------------------------------- the window (Windows): buttons and a status text
#ifdef _WIN32
class ProbeView : public CPluginView {
public:
    explicit ProbeView(ProbeController *c) : controller_(c) {
        controller_->addRef();
        rect = ViewRect(0, 0, kW, kH);
    }
    ~ProbeView() override { controller_->release(); }

    tresult PLUGIN_API isPlatformTypeSupported(FIDString type) SMTG_OVERRIDE { return std::strcmp(type, kPlatformTypeHWND) == 0 ? kResultTrue : kResultFalse; }
    tresult PLUGIN_API attached(void *parent, FIDString type) SMTG_OVERRIDE {
        if (std::strcmp(type, kPlatformTypeHWND) != 0) return kResultFalse;
        static bool reg = false;
        if (!reg) {
            WNDCLASSW wc{};
            wc.lpfnWndProc = proc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName = L"VerdandiProbeParamsView";
            wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            RegisterClassW(&wc);
            reg = true;
        }
        wnd_ = CreateWindowExW(0, L"VerdandiProbeParamsView", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, kW, kH, (HWND)parent, nullptr, GetModuleHandleW(nullptr), this);
        if (!wnd_) return kResultFalse;
        return CPluginView::attached(parent, type);
    }
    tresult PLUGIN_API removed() SMTG_OVERRIDE {
        if (wnd_) { KillTimer(wnd_, 2); DestroyWindow(wnd_); wnd_ = nullptr; }
        return CPluginView::removed();
    }

private:
    static constexpr int kW = 640, kH = 640;
    ProbeController *controller_;
    HWND wnd_ = nullptr, status_ = nullptr, loadBtn_ = nullptr;

    static std::wstring wide(const std::string &s) {
        int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
        std::wstring w((size_t)(n > 0 ? n : 1), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
        return w;
    }
    void build() {
        HFONT font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
        struct B { int id; const char *text; } btn[] = {
            {1, "Name next slot  -  A: tell the host with the titles flag"},
            {2, "Name next slot  -  B: titles flag, and again after 0.3 s and 1 s"},
            {3, "Name next slot  -  C (last resort): reload flag; Live may reload the device"},
            {4, "Rename all slots back to Slot 001 ... Slot 128 (with the method used last)"},
            {5, "Make slots 010 and 011 both called 'level' (the same name twice)"},
            {6, "Touch slot 077: beginEdit / performEdit / endEdit, up and down in 2 s"},
            {7, "At load: announce the titles again - click to switch ON / OFF"},
            {8, "Touch next slot  (1, 2, 3 ... 128, then 1 again)"},
            {9, "Touch previous slot"},
            {10, "Name next 16 slots in one go (method A, one announce at the end)"},
            {11, "Rename already-touched slots (appends ' v2', ' v3' ...) and announce (A)"},
        };
        int y = 10;
        for (auto &b : btn) {
            HWND h = CreateWindowExW(0, L"BUTTON", wide(b.text).c_str(), WS_CHILD | WS_VISIBLE | BS_PUSHBUTTON | WS_TABSTOP, 10, y, kW - 20, 28, wnd_, (HMENU)(INT_PTR)b.id, GetModuleHandleW(nullptr), nullptr);
            SendMessageW(h, WM_SETFONT, (WPARAM)font, TRUE);
            if (b.id == 7) loadBtn_ = h;
            y += 33;
        }
        status_ = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT, 10, y + 6, kW - 20, kH - y - 16, wnd_, nullptr, GetModuleHandleW(nullptr), nullptr);
        SendMessageW(status_, WM_SETFONT, (WPARAM)font, TRUE);
        refresh();
        SetTimer(wnd_, 2, 400, nullptr);
    }
    void refresh() {
        if (status_) SetWindowTextW(status_, wide(controller_->status()).c_str());
        if (loadBtn_) {
            std::string t = std::string("At load: announce the titles again - ") + (controller_->model().reannounceAtLoad ? "ON" : "OFF") + " (click to switch)";
            SetWindowTextW(loadBtn_, wide(t).c_str());
        }
    }
    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
        if (m == WM_NCCREATE) { SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW *)l)->lpCreateParams); }
        auto *v = (ProbeView *)GetWindowLongPtrW(h, GWLP_USERDATA);
        if (v) {
            if (m == WM_CREATE) { v->wnd_ = h; v->build(); return 0; }
            if (m == WM_COMMAND && HIWORD(w) == BN_CLICKED) {
                int id = LOWORD(w);
                static const int map[] = {0, ProbeController::kNameA, ProbeController::kNameB, ProbeController::kNameC, ProbeController::kReset, ProbeController::kDup, ProbeController::kTouch, ProbeController::kToggleLoad, ProbeController::kTouchNext, ProbeController::kTouchPrev, ProbeController::kName16, ProbeController::kRenameTouched};
                if (id >= 1 && id <= 11) { v->controller_->command(map[id]); v->refresh(); }
                SetFocus(h);
                return 0;
            }
            if (m == WM_TIMER && w == 2) { v->refresh(); return 0; }
        }
        return DefWindowProcW(h, m, w, l);
    }
};

IPlugView *PLUGIN_API ProbeController::createView(FIDString name) {
    if (name && std::strcmp(name, ViewType::kEditor) == 0) return new ProbeView(this);
    return nullptr;
}
#endif

} // namespace probe

BEGIN_FACTORY_DEF("Verdandi project", "", "")

DEF_CLASS2(INLINE_UID_FROM_FUID(probe::kProcessorUID), PClassInfo::kManyInstances, kVstAudioEffectClass, PROBE_NAME, 0, PlugType::kFx, "0.1.0", kVstVersionString, probe::ProbeProcessor::createInstance)

DEF_CLASS2(INLINE_UID_FROM_FUID(probe::kControllerUID), PClassInfo::kManyInstances, kVstComponentControllerClass, PROBE_NAME " Controller", 0, "", "0.1.0", kVstVersionString, probe::ProbeController::createInstance)

END_FACTORY
