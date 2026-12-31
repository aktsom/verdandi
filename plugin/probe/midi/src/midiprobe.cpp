// Verdandi MIDI Probe (A, B, C): a TEST plug-in, not part of Verdandi. It answers one question for the owner's idea "MIDI out per channel":
// does Ableton Live list several VST3 event (MIDI) output buses of ONE plug-in as separate sources in the second "MIDI From" chooser?
// The plug-in has no sound. It declares 16 event output buses (variants differ in how: see midiprobe_ids.h) and plays, once a second per bus,
// a short note: bus n (1..16) plays pitch 48 + 3*(n-1) on MIDI channel n. The 16 notes are spread over the second (62.5 ms apart) so a clip is easy to read.
// Notes are written only to buses the host has activated. Nothing here talks to norns, the companion or any other Verdandi part.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>
#include <vector>

#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstevents.h"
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

#include "midiprobe_ids.h"

#ifndef PROBE_BUILD
#define PROBE_BUILD "dev"
#endif

using namespace Steinberg;
using namespace Steinberg::Vst;

bool InitModule() { return true; }
bool DeinitModule() { return true; }

namespace midiprobe {

static constexpr int kBuses = 16;
static constexpr int kBasePitch = 48, kPitchStep = 3;
static inline int pitchOf(int bus) { return kBasePitch + kPitchStep * bus; }

// the note name the way Live shows it (Live: 60 = C3)
static std::string liveName(int pitch) {
    static const char *n[] = {"C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"};
    char b[16];
    std::snprintf(b, sizeof b, "%s%d", n[pitch % 12], pitch / 12 - 2);
    return b;
}

// ---------------------------------------------------------------- what the plug-in declared and what the host did (one global status: the newest instance wins; a probe has one instance)
struct Status {
    std::mutex m;
    struct B { std::string name; int ch = 0; int type = 0; int flags = 0; };
    B declared[kBuses];
    int declaredCount = 0, declaredIn = 0;
    std::atomic<bool> active[kBuses];
    std::atomic<long> sent[kBuses];
    std::atomic<long> activateCalls{0}, processCalls{0}, refused{0}, noEventList{0}, skippedInactive{0};
    std::atomic<int> sampleRate{0};
    std::atomic<bool> inActive{false};
    Status() { for (int i = 0; i < kBuses; i++) { active[i] = false; sent[i] = 0; } }
};
static Status g_status;

static std::mutex g_logMutex;
static std::string logPath() {
    if (const char *e = std::getenv("MIDIPROBE_LOG")) return e;
#ifdef _WIN32
    const char *up = std::getenv("USERPROFILE");
    if (!up) return "";
    std::string d = std::string(up) + "\\Verdandi";
    CreateDirectoryA(d.c_str(), nullptr);
    d += "\\logs";
    CreateDirectoryA(d.c_str(), nullptr);
    return d + "\\probe-midi.log";
#else
    return "";
#endif
}
static void plog(const char *fmt, ...) {
    static std::string path = logPath();
    static bool started = false;
    if (path.empty()) return;
    char line[500];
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
    std::fprintf(f, "%s.%03d %s\n", ts, (int)(ms % 1000), line);
    std::fclose(f);
}

[[maybe_unused]] static std::string statusText() {
    std::string s;
    char b[300];
    std::snprintf(b, sizeof b, "Verdandi MIDI Probe %s  (build %s)\r\n%s\r\n\r\n", MIDIPROBE_LETTER, PROBE_BUILD, MIDIPROBE_WHAT);
    s += b;
    std::lock_guard<std::mutex> lk(g_status.m);
    std::snprintf(b, sizeof b, "DECLARED: %d event output buses, %d event input buses, 1 audio output (stereo, silent)\r\n", g_status.declaredCount, g_status.declaredIn);
    s += b;
    s += "bus  name        pitch      channels  type  default-on   host: active   notes sent\r\n";
    for (int i = 0; i < g_status.declaredCount; i++) {
        const auto &d = g_status.declared[i];
        std::snprintf(b, sizeof b, "%2d   %-10s  %2d (%-3s)   %2d        %-4s  %-10s   %-12s   %ld\r\n", i + 1, d.name.c_str(), pitchOf(i), liveName(pitchOf(i)).c_str(), d.ch,
                      d.type == BusTypes::kMain ? "main" : "aux", (d.flags & BusInfo::kDefaultActive) ? "yes" : "no", g_status.active[i].load() ? "yes" : "no", g_status.sent[i].load());
        s += b;
    }
    std::snprintf(b, sizeof b, "\r\nEVENT INPUT bus 'MIDI in' (16 channels, default on): host active: %s\r\n", g_status.inActive.load() ? "yes" : "no");
    s += b;
    {
        int on = 0;
        for (int i = 0; i < g_status.declaredCount; i++) on += g_status.active[i].load();
        std::snprintf(b, sizeof b, "Event output buses the host activated: %d of %d\r\n", on, g_status.declaredCount);
        s += b;
    }
    std::snprintf(b, sizeof b, "HOST: activateBus calls %ld, process calls %ld, sample rate %d, notes refused by host %ld, no event list %ld, skipped (bus not active) %ld\r\n",
                  g_status.activateCalls.load(), g_status.processCalls.load(), g_status.sampleRate.load(), g_status.refused.load(), g_status.noEventList.load(), g_status.skippedInactive.load());
    s += b;
    s += "\r\nEach active bus plays one note a second (0.4 s long) on the MIDI channel of its bus number.\r\n";
    return s;
}

// ---------------------------------------------------------------- the processor
class ProbeProcessor : public AudioEffect {
public:
    ProbeProcessor() { setControllerClass(kControllerUID); }
    static FUnknown *createInstance(void *) { return (IAudioProcessor *)new ProbeProcessor; }

    tresult PLUGIN_API initialize(FUnknown *context) SMTG_OVERRIDE {
        tresult r = AudioEffect::initialize(context);
        if (r != kResultOk) return r;
        addEventInput(STR16("MIDI in"), 16); // Live refuses an instrument without an event input bus (same declaration as the Verdandi plug-in)
        addAudioOutput(STR16("Main"), SpeakerArr::kStereo, BusTypes::kMain, BusInfo::kDefaultActive);
        for (int i = 0; i < kBuses; i++) {
            char nm[24];
            std::snprintf(nm, sizeof nm, "MIDI ch %d", i + 1);
            UString128 u;
            u.fromAscii(nm);
#if PROBE_VARIANT == 0
            addEventOutput((const TChar *)u, 16, BusTypes::kMain, BusInfo::kDefaultActive);
#elif PROBE_VARIANT == 1
            addEventOutput((const TChar *)u, 16, BusTypes::kMain, i == 0 ? BusInfo::kDefaultActive : 0);
#else
            addEventOutput((const TChar *)u, 16, i == 0 ? BusTypes::kMain : BusTypes::kAux, BusInfo::kDefaultActive);
#endif
        }
        {
            std::lock_guard<std::mutex> lk(g_status.m);
            g_status.declaredCount = getBusList(kEvent, kOutput) ? (int)getBusList(kEvent, kOutput)->size() : 0;
            g_status.declaredIn = getBusList(kEvent, kInput) ? (int)getBusList(kEvent, kInput)->size() : 0;
            for (int i = 0; i < g_status.declaredCount && i < kBuses; i++) {
                BusInfo bi{};
                getBusInfo(kEvent, kOutput, i, bi);
                char8 a[160];
                UString128(bi.name).toAscii(a, 160);
                g_status.declared[i].name = a;
                g_status.declared[i].ch = bi.channelCount;
                g_status.declared[i].type = bi.busType;
                g_status.declared[i].flags = bi.flags;
                g_status.active[i] = false;
                g_status.sent[i] = 0;
            }
            g_status.inActive = false;
            g_status.activateCalls = g_status.processCalls = g_status.refused = g_status.noEventList = g_status.skippedInactive = 0;
        }
        plog("---- Verdandi MIDI Probe %s build %s: %d event output buses declared", MIDIPROBE_LETTER, PROBE_BUILD, g_status.declaredCount);
        for (int i = 0; i < g_status.declaredCount && i < kBuses; i++)
            plog("declared bus %d: name \"%s\" channels %d type %s default-active %s", i + 1, g_status.declared[i].name.c_str(), g_status.declared[i].ch,
                 g_status.declared[i].type == BusTypes::kMain ? "main" : "aux", (g_status.declared[i].flags & BusInfo::kDefaultActive) ? "yes" : "no");
        return kResultOk;
    }

    tresult PLUGIN_API activateBus(MediaType type, BusDirection dir, int32 index, TBool state) SMTG_OVERRIDE {
        tresult r = AudioEffect::activateBus(type, dir, index, state);
        if (type == kEvent && dir == kOutput && index >= 0 && index < kBuses) {
            active_[index].store(state != 0);
            g_status.active[index].store(state != 0);
            g_status.activateCalls++;
            plog("host: activateBus event output %d -> %s", index + 1, state ? "ON" : "off");
        } else if (type == kEvent) {
            if (dir == kInput && index == 0) g_status.inActive.store(state != 0);
            plog("host: activateBus event %s %d -> %s", dir == kInput ? "input" : "output", (int)index, state ? "ON" : "off");
        }
        return r;
    }

    tresult PLUGIN_API setupProcessing(ProcessSetup &setup) SMTG_OVERRIDE {
        sr_ = (int64_t)(setup.sampleRate > 0 ? setup.sampleRate : 48000);
        pos_ = 0;
        g_status.sampleRate = (int)sr_;
        plog("host: setupProcessing sample rate %d, max block %d", (int)sr_, (int)setup.maxSamplesPerBlock);
        return AudioEffect::setupProcessing(setup);
    }
    tresult PLUGIN_API canProcessSampleSize(int32 s) SMTG_OVERRIDE { return s == kSample32 ? kResultTrue : kResultFalse; }

    tresult PLUGIN_API process(ProcessData &d) SMTG_OVERRIDE {
        g_status.processCalls++;
        const int32 n = d.numSamples;
        for (int32 i = 0; i < d.numOutputs; i++) {
            AudioBusBuffers &o = d.outputs[i];
            for (int32 c = 0; c < o.numChannels; c++) if (o.channelBuffers32 && o.channelBuffers32[c] && n > 0) std::memset(o.channelBuffers32[c], 0, sizeof(float) * (size_t)n);
            o.silenceFlags = 0x3;
        }
        if (n <= 0) return kResultOk;
        if (!d.outputEvents) { g_status.noEventList++; pos_ += n; return kResultOk; }
        const int64_t P = sr_, L = (P * 4) / 10;
        struct Ev { int32 off; int bus; bool on; };
        Ev evs[2 * kBuses + 2];
        int ne = 0;
        for (int b = 0; b < kBuses; b++) {
            const int64_t st = (P * b) / kBuses;
            for (int on = 1; on >= 0; on--) {
                const int64_t first = st + (on ? 0 : L);
                int64_t x = pos_ <= first ? first : first + ((pos_ - first + P - 1) / P) * P;
                for (; x < pos_ + n && ne < 2 * kBuses; x += P) {
                    if (!active_[b].load(std::memory_order_relaxed)) { g_status.skippedInactive++; continue; }
                    evs[ne++] = {(int32)(x - pos_), b, on != 0};
                }
            }
        }
        std::sort(evs, evs + ne, [](const Ev &a, const Ev &b) { return a.off < b.off; });
        for (int i = 0; i < ne; i++) {
            Event e{};
            e.busIndex = evs[i].bus;
            e.sampleOffset = evs[i].off;
            e.ppqPosition = 0;
            e.flags = 0;
            if (evs[i].on) {
                e.type = Event::kNoteOnEvent;
                e.noteOn.channel = (int16)evs[i].bus;
                e.noteOn.pitch = (int16)pitchOf(evs[i].bus);
                e.noteOn.velocity = 0.8f;
                e.noteOn.length = 0;
                e.noteOn.tuning = 0;
                e.noteOn.noteId = evs[i].bus;
            } else {
                e.type = Event::kNoteOffEvent;
                e.noteOff.channel = (int16)evs[i].bus;
                e.noteOff.pitch = (int16)pitchOf(evs[i].bus);
                e.noteOff.velocity = 0.f;
                e.noteOff.noteId = evs[i].bus;
                e.noteOff.tuning = 0;
            }
            if (d.outputEvents->addEvent(e) != kResultOk) g_status.refused++;
            else if (evs[i].on) g_status.sent[evs[i].bus]++;
        }
        pos_ += n;
        return kResultOk;
    }

private:
    std::atomic<bool> active_[kBuses] = {};
    int64_t sr_ = 48000, pos_ = 0;
};

// ---------------------------------------------------------------- the controller: no parameters, only the window
#ifdef _WIN32
class ProbeController;
class ProbeView : public CPluginView {
public:
    ProbeView() { rect = ViewRect(0, 0, kW, kH); }
    tresult PLUGIN_API isPlatformTypeSupported(FIDString type) SMTG_OVERRIDE { return std::strcmp(type, kPlatformTypeHWND) == 0 ? kResultTrue : kResultFalse; }
    tresult PLUGIN_API attached(void *parent, FIDString type) SMTG_OVERRIDE {
        if (std::strcmp(type, kPlatformTypeHWND) != 0) return kResultFalse;
        static bool reg = false;
        if (!reg) {
            WNDCLASSW wc{};
            wc.lpfnWndProc = proc;
            wc.hInstance = GetModuleHandleW(nullptr);
            wc.lpszClassName = L"VerdandiMidiProbeView";
            wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
            wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
            RegisterClassW(&wc);
            reg = true;
        }
        wnd_ = CreateWindowExW(0, L"VerdandiMidiProbeView", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN, 0, 0, kW, kH, (HWND)parent, nullptr, GetModuleHandleW(nullptr), this);
        if (!wnd_) return kResultFalse;
        return CPluginView::attached(parent, type);
    }
    tresult PLUGIN_API removed() SMTG_OVERRIDE {
        if (wnd_) { KillTimer(wnd_, 2); DestroyWindow(wnd_); wnd_ = nullptr; }
        return CPluginView::removed();
    }

private:
    static constexpr int kW = 760, kH = 470;
    HWND wnd_ = nullptr, text_ = nullptr;
    static std::wstring wide(const std::string &s) {
        int n = MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, nullptr, 0);
        std::wstring w((size_t)(n > 0 ? n : 1), L'\0');
        MultiByteToWideChar(CP_UTF8, 0, s.c_str(), -1, &w[0], n);
        return w;
    }
    void build() {
        text_ = CreateWindowExW(0, L"STATIC", L"", WS_CHILD | WS_VISIBLE | SS_LEFT, 8, 8, kW - 16, kH - 16, wnd_, nullptr, GetModuleHandleW(nullptr), nullptr);
        SendMessageW(text_, WM_SETFONT, (WPARAM)GetStockObject(ANSI_FIXED_FONT), TRUE);
        refresh();
        SetTimer(wnd_, 2, 400, nullptr);
    }
    void refresh() { if (text_) SetWindowTextW(text_, wide(statusText()).c_str()); }
    static LRESULT CALLBACK proc(HWND h, UINT m, WPARAM w, LPARAM l) {
        if (m == WM_NCCREATE) SetWindowLongPtrW(h, GWLP_USERDATA, (LONG_PTR)((CREATESTRUCTW *)l)->lpCreateParams);
        auto *v = (ProbeView *)GetWindowLongPtrW(h, GWLP_USERDATA);
        if (v) {
            if (m == WM_CREATE) { v->wnd_ = h; v->build(); return 0; }
            if (m == WM_TIMER && w == 2) { v->refresh(); return 0; }
        }
        return DefWindowProcW(h, m, w, l);
    }
};
#endif

class ProbeController : public EditController {
public:
    static FUnknown *createInstance(void *) { return (IEditController *)new ProbeController; }
    IPlugView *PLUGIN_API createView(FIDString name) SMTG_OVERRIDE {
#ifdef _WIN32
        if (name && std::strcmp(name, ViewType::kEditor) == 0) return new ProbeView;
#else
        (void)name;
#endif
        return nullptr;
    }
};

} // namespace midiprobe

BEGIN_FACTORY_DEF("Verdandi project", "", "")

DEF_CLASS2(INLINE_UID_FROM_FUID(midiprobe::kProcessorUID), PClassInfo::kManyInstances, kVstAudioEffectClass, MIDIPROBE_NAME, 0, PlugType::kInstrumentSynth, "0.1.0", kVstVersionString, midiprobe::ProbeProcessor::createInstance)

DEF_CLASS2(INLINE_UID_FROM_FUID(midiprobe::kControllerUID), PClassInfo::kManyInstances, kVstComponentControllerClass, MIDIPROBE_NAME " Controller", 0, "", "0.1.0", kVstVersionString, midiprobe::ProbeController::createInstance)

END_FACTORY
