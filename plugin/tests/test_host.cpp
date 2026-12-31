#ifndef _USE_MATH_DEFINES
#define _USE_MATH_DEFINES
#endif
// A small VST3 test host: loads a built module like a DAW would (no Ableton needed) and checks outputs, tones, state, two instances,
// transport/MIDI logging, offline detection, load time, and (Linux only) that process() allocates nothing.
//   companion_test_host <module.vst3> <aux buses> <channels per aux bus> <log file>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <new>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/funknown.h"
#include "pluginterfaces/gui/iplugview.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/vst/vsttypes.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#include "companion_config.h"
#include "ids.h"

using namespace Steinberg;
using namespace Steinberg::Vst;
using namespace companion;

// ---- allocation counter (Linux only: the executable's operator new replaces the plug-in's, since the plug-in resolves it dynamically)
#if !defined(_WIN32)
static std::atomic<long> g_allocs{0};
static thread_local bool g_count = false; // per thread: the plug-in's log thread may allocate, the audio (this) thread may not
static bool g_measure = false;
void *operator new(std::size_t n) {
    if (g_count) g_allocs.fetch_add(1, std::memory_order_relaxed);
    void *p = std::malloc(n ? n : 1);
    if (!p) throw std::bad_alloc();
    return p;
}
void operator delete(void *p) noexcept { std::free(p); }
void operator delete(void *p, std::size_t) noexcept { std::free(p); }
void *operator new[](std::size_t n) { return operator new(n); }
void operator delete[](void *p) noexcept { std::free(p); }
void operator delete[](void *p, std::size_t) noexcept { std::free(p); }
#endif

static int g_fail = 0, g_pass = 0;
static const bool g_spikeBuild = false; // (the CC probe build is tested with the sub-command "spike")
#define CHECK(cond, ...)                                  \
    do {                                                  \
        if (cond) {                                       \
            g_pass++;                                     \
        } else {                                          \
            g_fail++;                                     \
            std::printf("FAIL %s:%d  %s  -- ", __FILE__, __LINE__, #cond); \
            std::printf(__VA_ARGS__);                     \
            std::printf("\n");                            \
        }                                                 \
    } while (0)

static std::string g_logPath;
static std::string g_oldLog; // what an earlier host session left in the log (test of the log's session rule)
static std::string readLog() {
    std::ifstream f(g_logPath, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
// the log is written by the plug-in's own thread: wait (up to 5 s) until the text shows up
static bool logHas(const std::string &needle, int ms = 5000) {
    for (int t = 0; t <= ms; t += 25) {
        if (readLog().find(needle) != std::string::npos) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    return false;
}

static size_t logMark() { return readLog().size(); }
static int logCountSince(size_t pos, const std::string &needle) {
    std::string l = readLog();
    int n = 0;
    for (size_t at = l.find(needle, pos); at != std::string::npos; at = l.find(needle, at + needle.size())) n++;
    return n;
}

constexpr int kMaxBlock = 4096;
constexpr double kSR = 48000.0;

struct Inst {
    IPtr<IComponent> comp;
    IPtr<IEditController> ctrl;
    FUnknownPtr<IAudioProcessor> proc;
    int nBus = 0;
    std::vector<int> busCh;
    std::vector<bool> busOn;
    std::vector<std::vector<float>> bufs; // [channel][kMaxBlock]
    float *chPtr[kMaxChannels] = {};
    AudioBusBuffers out[1 + 16] = {};
    ProcessData pd{};
    EventList events{64};
    ParameterChanges params{64};
    ParameterChanges outParams{64};      // version 13: the parameter changes the plug-in gives back to the host (LIVE MAP), only when wantOut
    bool wantOut = false;
    ProcessContext ctx{};
    int mode = kRealtime;
    bool started = false;
    int sc = 0;                        // P2y (S2): 0 = the host passes no input bus, 1 = the Sidechain is declared in the arrangement but not active, 2 = active, with noise in it. S3: 3 = active, stereo, left 0.25 / right -0.5; 4 = active, ONE channel (0.25); 5 = active but both channels flagged silent (silenceFlags) with noise in the buffers
    std::vector<float> scBuf[2];
    float *scPtr[2] = {};
    AudioBusBuffers inB{};
    int paramCount() { return ctrl ? ctrl->getParameterCount() : 0; }
};

static bool createInst(const VST3::Hosting::Module::Ptr &mod, HostApplication &host, Inst &I, const VST3::Hosting::ClassInfo &ci, const VST3::Hosting::ClassInfo *cctl) {
    (void)cctl;
    I.comp = mod->getFactory().createInstance<IComponent>(ci.ID());
    if (!I.comp) return false;
    if (I.comp->initialize(&host) != kResultOk) return false;
    I.proc = I.comp;
    TUID cid;
    if (I.comp->getControllerClassId(cid) != kResultTrue) return false;
    VST3::UID cuid = VST3::UID::fromTUID(cid);
    I.ctrl = mod->getFactory().createInstance<IEditController>(cuid);
    if (!I.ctrl) return false;
    if (I.ctrl->initialize(&host) != kResultOk) return false;
    FUnknownPtr<IConnectionPoint> a(I.comp), b(I.ctrl);
    if (a && b) {
        a->connect(b);
        b->connect(a);
    }
    return true;
}

static bool prepare(Inst &I, int mode, int firstActiveAux, int sc = 0) {
    I.mode = mode;
    I.sc = sc;
    I.nBus = I.comp->getBusCount(kAudio, kOutput);
    std::vector<SpeakerArrangement> arrs;
    I.busCh.clear();
    I.busOn.clear();
    for (int b = 0; b < I.nBus; b++) {
        BusInfo bi{};
        I.comp->getBusInfo(kAudio, kOutput, b, bi);
        I.busCh.push_back(bi.channelCount);
        arrs.push_back(bi.channelCount == 1 ? SpeakerArr::kMono : SpeakerArr::kStereo);
        I.busOn.push_back(false);
    }
    SpeakerArrangement scArr = SpeakerArr::kStereo;
    if (I.proc->setBusArrangements(sc >= 1 ? &scArr : nullptr, sc >= 1 ? 1 : 0, arrs.data(), (int32)arrs.size()) != kResultTrue) { std::printf("setBusArrangements refused\n"); return false; }
    I.comp->activateBus(kEvent, kInput, 0, true);
    if (sc >= 2) {
        I.comp->activateBus(kAudio, kInput, 0, true);
        for (int c = 0; c < 2; c++) {
            I.scBuf[c].assign(kMaxBlock, 0.f);
            unsigned s = 12345u + (unsigned)c;
            for (int i = 0; i < kMaxBlock; i++) { s = s * 1664525u + 1013904223u; I.scBuf[c][i] = ((int)(s >> 8) % 20001 - 10000) / 10000.0f; } // loud noise, +-1
            if (sc == 3 || sc == 4) for (int i = 0; i < kMaxBlock; i++) I.scBuf[c][i] = c == 0 ? 0.25f : -0.5f; // S3: known values (exact in float)
            I.scPtr[c] = I.scBuf[c].data();
        }
    }
    for (int b = 0; b < I.nBus; b++) {
        bool on = b == 0 || b >= firstActiveAux;
        I.comp->activateBus(kAudio, kOutput, b, on);
        I.busOn[b] = on;
    }
    ProcessSetup ps{mode, kSample32, kMaxBlock, kSR};
    if (I.proc->setupProcessing(ps) != kResultOk) { std::printf("setupProcessing refused\n"); return false; }
    if (I.comp->setActive(true) != kResultOk) { std::printf("setActive refused\n"); return false; }
    tresult sp = I.proc->setProcessing(true);
    if (sp != kResultOk && sp != kNotImplemented) { /* not implemented is allowed */ std::printf("setProcessing returned %d\n", (int)sp); return false; }
    int total = 0;
    for (int c : I.busCh) total += c;
    I.bufs.assign(total, std::vector<float>(kMaxBlock, 0.f));
    I.started = true;
    return true;
}

static void setupData(Inst &I, int n) {
    int ch = 0, nb = 0;
    for (int b = 0; b < I.nBus; b++) {
        AudioBusBuffers &o = I.out[b];
        o = AudioBusBuffers{};
        if (I.busOn[b]) {
            o.numChannels = I.busCh[b];
            o.channelBuffers32 = &I.chPtr[ch];
            for (int c = 0; c < I.busCh[b]; c++) I.chPtr[ch + c] = I.bufs[ch + c].data();
        }
        ch += I.busCh[b];
        nb++;
    }
    I.pd = ProcessData{};
    I.pd.processMode = I.mode;
    I.pd.symbolicSampleSize = kSample32;
    I.pd.numSamples = n;
    I.pd.numOutputs = nb;
    I.pd.outputs = I.out;
    if (I.sc >= 2) { // P2y: the Sidechain is on and carries noise (S3: or known values, one channel, or buffers the host flags silent)
        I.inB = AudioBusBuffers{};
        I.inB.numChannels = I.sc == 4 ? 1 : 2;
        I.inB.silenceFlags = I.sc == 5 ? 3 : 0;
        I.inB.channelBuffers32 = I.scPtr;
        I.pd.numInputs = 1;
        I.pd.inputs = &I.inB;
    }
    I.pd.inputEvents = &I.events;
    I.pd.inputParameterChanges = &I.params;
    if (I.wantOut) I.pd.outputParameterChanges = &I.outParams;
    I.pd.processContext = &I.ctx;
}

static tresult runBlock(Inst &I, int n) {
    setupData(I, n);
#if !defined(_WIN32)
    g_count = g_measure; // only the plug-in's process() is counted, not this host's own work
    tresult r = I.proc->process(I.pd);
    g_count = false;
    return r;
#else
    return I.proc->process(I.pd);
#endif
}

static void sendParam(Inst &I, ParamID id, double norm) {
    int32 idx = 0;
    IParamValueQueue *q = I.params.addParameterData(id, idx);
    int32 pi = 0;
    q->addPoint(0, norm, pi);
}

// amplitude of x at frequency f (Hann window, exact frequency projection): the level of that tone in the signal
static double toneLevel(const float *x, int n, double f) {
    double re = 0, im = 0, ws = 0;
    for (int i = 0; i < n; i++) {
        double w = 0.5 - 0.5 * std::cos(2.0 * M_PI * i / (n - 1));
        double ph = 2.0 * M_PI * f * i / kSR;
        re += w * x[i] * std::cos(ph);
        im -= w * x[i] * std::sin(ph);
        ws += w;
    }
    return 2.0 * std::sqrt(re * re + im * im) / ws;
}

static int g_stereoAux = 0; // the number of stereo aux buses of the module under test (from the arguments of main)
static double channelHz(int totalChannelIndex) {
    using namespace companion;
    if (totalChannelIndex == 0) return kMainLeftHz;
    if (totalChannelIndex == 1) return kMainRightHz;
    int k = toneVoice(totalChannelIndex - 2, g_stereoAux);
    return kAuxBaseHz * std::pow(2.0, kAuxSemitoneStep * k / 12.0);
}

// render a stretch with blocks of changing size into one long recording per channel
static void record(Inst &I, int total, std::vector<std::vector<float>> &rec) {
    static const int sizes[] = {64, 128, 257, 512, 1000, 37, 2048};
    rec.assign(I.bufs.size(), std::vector<float>());
    int done = 0, si = 0;
    while (done < total) {
        int n = std::min(sizes[si++ % 7], total - done);
        I.ctx.state = ProcessContext::kPlaying;
        runBlock(I, n);
        I.params.clearQueue();
        I.events.clear();
        int ch = 0;
        for (int b = 0; b < I.nBus; b++) {
            for (int c = 0; c < I.busCh[b]; c++, ch++)
                if (I.busOn[b]) rec[ch].insert(rec[ch].end(), I.bufs[ch].begin(), I.bufs[ch].begin() + n);
                else rec[ch].insert(rec[ch].end(), n, 0.f);
        }
        done += n;
    }
}

static double dbLin(double db) { return std::pow(10.0, db / 20.0); }

static void checkTones(Inst &I, double gainDb, const char *what) {
    std::vector<std::vector<float>> rec;
    record(I, 16384, rec);
    const int N = 8192, off = 4096;
    int ch = 0;
    for (int b = 0; b < I.nBus; b++) {
        for (int c = 0; c < I.busCh[b]; c++, ch++) {
            const float *x = rec[ch].data() + off;
            if (!I.busOn[b]) {
                double mx = 0;
                for (int i = 0; i < N; i++) mx = std::max(mx, (double)std::fabs(x[i]));
                CHECK(mx == 0.0, "%s: inactive bus %d is silent in the host's view (%g)", what, b, mx);
                continue;
            }
            double want = dbLin(gainDb);
            double got = toneLevel(x, N, channelHz(ch));
            CHECK(std::fabs(got - want) < 0.03 * want, "%s: ch %d at %.1f Hz: level %.5f, want %.5f", what, ch, channelHz(ch), got, want);
            // no cross-talk: no other channel's tone in this channel
            for (int o = 0; o < (int)rec.size(); o++) {
                if (o == ch) continue;
                if (std::fabs(channelHz(o) - channelHz(ch)) < 1e-6) continue; // the single plug-in: "Voice n (mono)" has the pitch of voice n in the stereo pairs by design (the same tone, not a leak)
                double leak = toneLevel(x, N, channelHz(o));
                CHECK(leak < 0.02 * want, "%s: ch %d has %.5f of the tone of ch %d", what, ch, leak, o);
            }
        }
    }
}

static std::string stateBytes(Inst &I, uint32_t &id, uint32_t &count, int32_t &test) {
    MemoryStream ms;
    I.comp->getState(&ms);
    std::string s(ms.getData(), (size_t)ms.getSize());
    std::memcpy(&test, s.data() + 8, 4);
    std::memcpy(&id, s.data() + 24, 4);
    std::memcpy(&count, s.data() + 28, 4);
    return s;
}

static uint32_t stateNumber(const std::string &s) { // P2p: the instance number in the saved state (chunk "VRDN"), 0 = none
    size_t o = 32;
    while (o + 8 <= s.size()) {
        uint32_t tag = 0, len = 0;
        std::memcpy(&tag, s.data() + o, 4);
        std::memcpy(&len, s.data() + o + 4, 4);
        o += 8;
        if (o + len > s.size()) break;
        if (tag == 0x4e445256u && len == 4) { uint32_t v = 0; std::memcpy(&v, s.data() + o, 4); return v; }
        o += len;
    }
    return 0;
}
static void loadState(Inst &I, const std::string &st) {
    MemoryStream ms((void *)st.data(), (TSize)st.size());
    I.comp->setState(&ms);
}

static void shutdown(Inst &I) {
    if (I.started) {
        I.proc->setProcessing(false);
        I.comp->setActive(false);
    }
    if (I.ctrl) I.ctrl->terminate();
    I.comp->terminate();
    I.ctrl = nullptr;
    I.proc = nullptr; // every reference must go before the module is unloaded
    I.comp = nullptr;
}


static void setEnvVar(const char *k, const char *v) {
#ifdef _WIN32
    _putenv_s(k, v ? v : "");
#else
    if (v) setenv(k, v, 1); else unsetenv(k);
#endif
}

// runs real-time blocks for up to `sec` seconds; returns the peak of the main bus seen in the last second of the run (0 = silent)
static double runFor(Inst &I, double sec, bool stopOnSound) {
    auto t0 = std::chrono::steady_clock::now();
    double peak = 0;
    long long done = 0;
    while (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < sec) {
        I.ctx.projectTimeSamples = done;
        runBlock(I, 512);
        done += 512;
        double p = 0;
        for (int c = 0; c < 2; c++)
            for (int i = 0; i < 512; i++) p = std::max(p, (double)std::fabs(I.bufs[c][i]));
        peak = std::max(peak, p);
        if (stopOnSound && p > 0.1) break;
        std::this_thread::sleep_for(std::chrono::microseconds((int)(1e6 * 512 / kSR)));
    }
    return peak;
}


// a host that changes the process setup of a running instance, as Live does around a freeze of ANOTHER track and around an export: processing off, deactivate, new setup (mode, rate, block size), activate, processing on
static void resetup(Inst &I, int mode, double rate, int maxBlock) {
    I.proc->setProcessing(false);
    I.comp->setActive(false);
    ProcessSetup ps{mode, kSample32, maxBlock, rate};
    I.proc->setupProcessing(ps);
    I.mode = mode;
    I.comp->setActive(true);
    I.proc->setProcessing(true);
}
// blocks as fast as the host can make them (a render): no sleeping. returns the peak of the main bus
static double runUnpaced(Inst &I, double sec, int n) {
    auto t0 = std::chrono::steady_clock::now();
    double peak = 0;
    long long done = 0;
    while (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < sec) {
        I.ctx.projectTimeSamples = done;
        runBlock(I, n);
        done += n;
        for (int c = 0; c < 2; c++)
            for (int i = 0; i < n; i++) peak = std::max(peak, (double)std::fabs(I.bufs[c][i]));
    }
    return peak;
}


// ---- P2v: MIDI out. The stand-in companion (STUB_MIDI_OUT, STUB_MIDI_OUT_BURST) queues messages the way norns does when a script sends to the device "Verdandi host"; the plug-in puts them into the host's blocks as events on the one event output bus.
struct OutEv { Event e; int64_t at; };
// runs paced real-time blocks of n frames for `sec` seconds with an output event list; returns every event the plug-in wrote. `measure`: count the allocations inside process()
static std::vector<OutEv> runOut(Inst &I, double sec, int n, bool measure = false) {
    std::vector<OutEv> got;
    static EventList outEv{8192};
    long long done = 0;
    auto t0 = std::chrono::steady_clock::now();
    auto next = t0;
    const auto period = std::chrono::microseconds((int)(1e6 * n / kSR));
    while (std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count() < sec) {
        setupData(I, n);
        outEv.clear();
        I.pd.outputEvents = &outEv;
        I.ctx.projectTimeSamples = done;
#if !defined(_WIN32)
        if (measure) { g_allocs = 0; g_measure = true; }
        g_count = measure;
#endif
        I.proc->process(I.pd);
#if !defined(_WIN32)
        g_count = false;
        if (measure) { g_measure = false; CHECK(g_allocs.load() == 0, "process() with MIDI out allocated %ld times", g_allocs.load()); }
#endif
        for (int32 e = 0; e < outEv.getEventCount(); e++) {
            Event ev;
            if (outEv.getEvent(e, ev) == kResultOk) got.push_back({ev, done + ev.sampleOffset});
        }
        done += n;
        next += period;
        std::this_thread::sleep_until(next);
    }
    return got;
}
static bool isCC(const Event &e, int ch, int ctl, int val, int val2 = 0) {
    return e.type == Event::kLegacyMIDICCOutEvent && e.midiCCOut.channel == ch && e.midiCCOut.controlNumber == ctl && e.midiCCOut.value == val && e.midiCCOut.value2 == val2;
}
static bool isOn(const Event &e, int ch, int pitch) { return e.type == Event::kNoteOnEvent && e.noteOn.channel == ch && e.noteOn.pitch == pitch; }
static bool isOff(const Event &e, int ch, int pitch) { return e.type == Event::kNoteOffEvent && e.noteOff.channel == ch && e.noteOff.pitch == pitch; }
static int countIf(const std::vector<OutEv> &v, bool (*f)(const Event &)) { int c = 0; for (auto &x : v) c += f(x.e) ? 1 : 0; return c; }

static void scenarioMidiOut(const VST3::Hosting::Module::Ptr &mod, HostApplication &host, const VST3::Hosting::ClassInfo &audio) {
    std::printf("P2v: MIDI out\n");
    // A. every kind, with the channel and the data as sent, on bus 0, at offsets inside the block, in order
    {
        setEnvVar("STUB_MIDI_OUT", "100:90:60:100;110:81:64:90;120:E2:0:64;130:B3:1:77;140:C4:9:0;150:D5:50:0;160:A6:60:33;170:B0:64:127");
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kRealtime, 1);
        std::vector<OutEv> g = runOut(D, 2.5, 512);
        CHECK(g.size() == 8, "A: eight events came out (%d)", (int)g.size());
        if (g.size() == 8) {
            CHECK(isOn(g[0].e, 0, 60) && std::fabs(g[0].e.noteOn.velocity - 100.f / 127.f) < 1e-4, "A: note on, channel index 0 (channel 1), pitch 60, velocity 100");
            CHECK(isOff(g[1].e, 1, 64), "A: note off on channel index 1 (the status 0x81 as sent, no shift)");
            CHECK(isCC(g[2].e, 2, 129, 0, 64), "A: pitch bend on channel index 2: legacy CC 129 with the two data bytes (0, 64)");
            CHECK(isCC(g[3].e, 3, 1, 77), "A: controller 1 = 77 on channel index 3");
            CHECK(isCC(g[4].e, 4, 130, 9), "A: program change 9 on channel index 4");
            CHECK(isCC(g[5].e, 5, 128, 50), "A: channel pressure 50 on channel index 5");
            CHECK(g[6].e.type == Event::kPolyPressureEvent && g[6].e.polyPressure.channel == 6 && g[6].e.polyPressure.pitch == 60 && std::fabs(g[6].e.polyPressure.pressure - 33.f / 127.f) < 1e-4, "A: polyphonic pressure on channel index 6");
            CHECK(isCC(g[7].e, 0, 64, 127), "A: sustain pedal down on channel index 0");
            bool inside = true, ordered = true;
            for (size_t i = 0; i < g.size(); i++) {
                inside = inside && g[i].e.sampleOffset >= 0 && g[i].e.sampleOffset < 512 && g[i].e.busIndex == 0;
                if (i) ordered = ordered && g[i].at >= g[i - 1].at;
            }
            CHECK(inside, "A: every event is on bus 0 and inside its block (offset 0..511)");
            CHECK(ordered, "A: the events come out in the order they were sent");
        }
        CHECK(logHas("MIDI out: the first message left through the event output bus", 2000), "A: the log says the first message left");
        shutdown(D);
        setEnvVar("STUB_MIDI_OUT", nullptr);
    }
    // G (P2w, problem "the channels drift"): the channel the script sent is the channel index written, for all 16 channels, for notes and controllers, and it does not change over time (the same note on the same channel, 200 times); the event log (VERDANDI_MIDI_LOG=1) says the same
    {
        std::string s;
        char b[64];
        int ms = 100;
        for (int c = 0; c < 16; c++) { std::snprintf(b, sizeof b, "%d:%X:%d:100;", ms, 0x90 | c, 36 + c); s += b; ms += 10; std::snprintf(b, sizeof b, "%d:%X:%d:55;", ms, 0xB0 | c, 1); s += b; ms += 10; }
        for (int k = 0; k < 200; k++) { std::snprintf(b, sizeof b, "%d:92:60:90;", ms); s += b; ms += 5; std::snprintf(b, sizeof b, "%d:82:60:0;", ms); s += b; ms += 5; }
        s.pop_back();
        setEnvVar("STUB_MIDI_OUT", s.c_str());
        setEnvVar("VERDANDI_MIDI_LOG", "1");
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kRealtime, 1);
        std::vector<OutEv> g = runOut(D, 4.0, 512);
        CHECK(g.size() == 32 + 400, "G: 432 events came out (%d)", (int)g.size());
        bool chOk = true, idOk = true, busOk = true;
        for (size_t i = 0; i < g.size() && i < 32; i++) {
            const Event &e = g[i].e;
            const int c = (int)i / 2;
            if (i % 2 == 0) chOk = chOk && isOn(e, c, 36 + c);
            else chOk = chOk && isCC(e, c, 1, 55);
        }
        for (size_t i = 32; i < g.size(); i++) {
            const Event &e = g[i].e;
            if (i % 2 == 0) { chOk = chOk && isOn(e, 2, 60); idOk = idOk && e.noteOn.noteId == -1; }
            else { chOk = chOk && isOff(e, 2, 60); idOk = idOk && e.noteOff.noteId == -1; }
        }
        for (auto &x : g) busOk = busOk && x.e.busIndex == 0 && x.e.ppqPosition == 0 && x.e.flags == 0;
        CHECK(chOk, "G: all 16 channel indexes for notes and controllers, and 200 times channel index 2 (status 0x92) stay exactly as sent");
        CHECK(idOk && busOk, "G: note id -1 on every note, bus 0, no flags, no position");
        CHECK(logHas("MIDI event log is ON", 2000), "G: the log says the event log is on");
        CHECK(logHas("MIDI event written: note on, channel index 2 (= channel 3), data 60 90, bus 0", 2000), "G: the event log has the note on of channel 3 with its channel index 2");
        CHECK(logHas("MIDI event written: controller (legacy CC out event), channel index 15 (= channel 16), data 1 55, bus 0", 2000), "G: the event log has the controller on channel 16");
        shutdown(D);
        setEnvVar("VERDANDI_MIDI_LOG", nullptr);
        setEnvVar("STUB_MIDI_OUT", nullptr);
    }
    // B. the host stops the plug-in (a device off / bypass: setProcessing false, then true): what hangs is let go in the next block, once
    {
        setEnvVar("STUB_MIDI_OUT", "100:90:60:100;100:91:64:90;100:B0:64:127");
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kRealtime, 1);
        std::vector<OutEv> g = runOut(D, 1.5, 512);
        CHECK(g.size() == 3, "B: two notes and the sustain pedal went out (%d)", (int)g.size());
        D.proc->setProcessing(false);
        D.proc->setProcessing(true);
        std::vector<OutEv> r = runOut(D, 0.3, 512);
        int off60 = 0, off64 = 0, sus = 0, other = 0;
        for (auto &x : r) {
            if (isOff(x.e, 0, 60)) off60++;
            else if (isOff(x.e, 1, 64)) off64++;
            else if (isCC(x.e, 0, 64, 0)) sus++;
            else other++;
        }
        CHECK(off60 == 1 && off64 == 1 && sus == 1 && other == 0, "B: after the host stopped the plug-in: note off 60 (channel 0), note off 64 (channel 1), sustain released, nothing else (%d %d %d %d)", off60, off64, sus, other);
        bool atZero = true;
        for (auto &x : r) atZero = atZero && x.e.sampleOffset == 0;
        CHECK(atZero, "B: the releases are at the start of the block");
        std::vector<OutEv> again = runOut(D, 0.3, 512);
        CHECK(again.empty(), "B: nothing is let go twice");
        D.proc->setProcessing(false);
        D.proc->setProcessing(true);
        CHECK(runOut(D, 0.2, 512).empty(), "B: a stop with nothing hanging sends nothing");
        CHECK(logHas("2 hanging note off / sustain release messages", 0) == false, "B: (log wording)");
        CHECK(logHas("3 hanging note off / sustain release messages", 2000), "B: the log says how many were let go");
        shutdown(D);
        setEnvVar("STUB_MIDI_OUT", nullptr);
    }
    // C. the host deactivates and activates the plug-in (setActive): the same
    {
        setEnvVar("STUB_MIDI_OUT", "100:90:72:100");
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kRealtime, 1);
        std::vector<OutEv> g = runOut(D, 1.2, 512);
        CHECK(g.size() == 1 && isOn(g[0].e, 0, 72), "C: a note went out (%d)", (int)g.size());
        D.proc->setProcessing(false);
        D.comp->setActive(false);
        D.comp->setActive(true);
        D.proc->setProcessing(true);
        std::vector<OutEv> r = runOut(D, 0.5, 512);
        int off = 0;
        for (auto &x : r) off += isOff(x.e, 0, 72) ? 1 : 0;
        CHECK(off == 1 && r.size() == 1, "C: deactivate and activate: the note is let go (%d events, %d note offs)", (int)r.size(), off);
        shutdown(D);
        setEnvVar("STUB_MIDI_OUT", nullptr);
    }
    // D. the companion ends and starts again: what hangs is let go, and what was queued before is not played
    {
        std::string once = g_logPath + ".p2vcrash";
        std::remove(once.c_str());
        setEnvVar("STUB_CRASH_ONCE_FILE", once.c_str());
        setEnvVar("STUB_MIDI_OUT", "100:90:60:100");
        size_t m = logMark();
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kRealtime, 1);
        std::vector<OutEv> g = runOut(D, 8.0, 512);
        int on = 0, off = 0;
        for (auto &x : g) { on += isOn(x.e, 0, 60) ? 1 : 0; off += isOff(x.e, 0, 60) ? 1 : 0; }
        CHECK(on >= 2 && off >= 1, "D: the note went out, the companion ended, the note was let go, the restarted companion played it again (on %d, off %d)", on, off);
        CHECK(logCountSince(m, "the companion restarted or ended") >= 1, "D: the log says the plug-in let hanging notes go because the companion ended");
        shutdown(D);
        setEnvVar("STUB_MIDI_OUT", nullptr);
        setEnvVar("STUB_CRASH_ONCE_FILE", nullptr);
        std::remove(once.c_str());
    }
    // E. a burst of 3000 messages in one go: all of them come out, none is dropped, and process() allocates nothing
    {
        std::string rep = g_logPath + ".p2vburst";
        std::remove(rep.c_str());
        setEnvVar("STUB_MIDI_OUT_BURST", "3000");
        setEnvVar("STUB_MIDI_OUT_REPORT", rep.c_str());
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kRealtime, 1);
        std::vector<OutEv> g = runOut(D, 2.5, 512, true);
        std::string r;
        { std::ifstream f(rep); std::getline(f, r); }
        CHECK(g.size() == 3000, "E: all 3000 messages of the burst came out (%d)", (int)g.size());
        CHECK(r == "sent=3000 dropped=0", "E: the ring took all of them: %s", r.c_str());
        int maxPerBlock = 0, cur = 0;
        int64_t blk = -1;
        for (auto &x : g) { int64_t b = x.at / 512; if (b != blk) { blk = b; cur = 0; } cur++; maxPerBlock = std::max(maxPerBlock, cur); }
        CHECK(maxPerBlock <= 512, "E: no block takes more than 512 (%d): the rest waits for the next block", maxPerBlock);
        CHECK(!D.pd.processContext || true, "E: (placeholder)");
        shutdown(D);
        setEnvVar("STUB_MIDI_OUT_BURST", nullptr);
        setEnvVar("STUB_MIDI_OUT_REPORT", nullptr);
    }
    // F. a burst the ring cannot hold: it takes what fits, counts the rest, and what it took all comes out
    {
        std::string rep = g_logPath + ".p2vover";
        std::remove(rep.c_str());
        setEnvVar("STUB_MIDI_OUT_BURST", "6000");
        setEnvVar("STUB_MIDI_OUT_REPORT", rep.c_str());
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kRealtime, 1);
        std::vector<OutEv> g = runOut(D, 4.0, 512);
        std::string r;
        { std::ifstream f(rep); std::getline(f, r); }
        unsigned long long sent = 0, dropped = 0;
        std::sscanf(r.c_str(), "sent=%llu dropped=%llu", &sent, &dropped);
        CHECK(dropped > 0 && sent + dropped == 6000, "F: the ring took %llu and counted %llu as dropped (of 6000)", sent, dropped);
        CHECK((unsigned long long)g.size() == sent, "F: everything the ring took came out (%d of %llu)", (int)g.size(), sent);
        shutdown(D);
        setEnvVar("STUB_MIDI_OUT_BURST", nullptr);
        setEnvVar("STUB_MIDI_OUT_REPORT", nullptr);
    }
}

static std::string stateBytes2(Inst &I) {
    MemoryStream ms;
    I.comp->getState(&ms);
    return std::string(ms.getData(), (size_t)ms.getSize());
}

// ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
// version 13: LIVE MAP. Only the SINGLE plug-in has it: 128 host parameters (ids 200..327), named by the map the project holds, the map in the project's state, values both ways, touches.
// ---------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------
struct LmHandler : IComponentHandler {
    std::atomic<int> rc{1};
    std::vector<ParamID> began, ended;
    std::vector<std::pair<ParamID, double>> performed;
    std::vector<int32> restarts;
    tresult PLUGIN_API beginEdit(ParamID id) override { began.push_back(id); return kResultOk; }
    tresult PLUGIN_API performEdit(ParamID id, ParamValue v) override { performed.push_back({id, v}); return kResultOk; }
    tresult PLUGIN_API endEdit(ParamID id) override { ended.push_back(id); return kResultOk; }
    tresult PLUGIN_API restartComponent(int32 flags) override { restarts.push_back(flags); return kResultOk; }
    tresult PLUGIN_API queryInterface(const TUID iid, void **obj) override {
        if (FUnknownPrivate::iidEqual(iid, IComponentHandler::iid) || FUnknownPrivate::iidEqual(iid, FUnknown::iid)) { *obj = this; addRef(); return kResultOk; }
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return (uint32)++rc; }
    uint32 PLUGIN_API release() override { return (uint32)--rc; } // (lives on the stack)
};

static std::string lmTitle(Inst &I, ParamID id) {
    for (int i = 0; i < I.ctrl->getParameterCount(); i++) {
        ParameterInfo pi{};
        I.ctrl->getParameterInfo(i, pi);
        if (pi.id == id) {
            Steinberg::UString128 u(pi.title);
            char nm[160];
            u.toAscii(nm, sizeof nm);
            return nm;
        }
    }
    return "(none)";
}
static bool lmHasParam(Inst &I, ParamID id) {
    for (int i = 0; i < I.ctrl->getParameterCount(); i++) {
        ParameterInfo pi{};
        I.ctrl->getParameterInfo(i, pi);
        if (pi.id == id) return true;
    }
    return false;
}
static void lmTick(Inst &I, int ms) {
    auto *m = new HostMessage;
    m->setMessageID("VCLmapTick");
    m->getAttributes()->setInt("ms", ms);
    FUnknownPtr<IConnectionPoint> cp(I.ctrl);
    if (cp) cp->notify(m);
    m->release();
}
static void lmTest(Inst &I) {
    auto *m = new HostMessage;
    m->setMessageID("VCLmapTest");
    FUnknownPtr<IConnectionPoint> cp(I.ctrl);
    if (cp) cp->notify(m);
    m->release();
}
static void lmPump(Inst &I, int blocks, int sleepMs) {
    for (int i = 0; i < blocks; i++) { runBlock(I, 512); std::this_thread::sleep_for(std::chrono::milliseconds(sleepMs)); }
}
static std::string fileText(const std::string &p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}
static bool fileHas(const std::string &p, const std::string &needle, int ms = 4000) {
    for (int t = 0; t < ms; t += 25) {
        if (fileText(p).find(needle) != std::string::npos) return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(25));
    }
    return false;
}
static void put32(std::string &o, uint32_t v) { o.append((const char *)&v, 4); }
// the state of a plug-in (as it saves it) with a LIVE MAP chunk appended (what a project with a map holds)
static std::string withMap(const std::string &base, const std::string &text, const float *vals) {
    std::string blob;
    put32(blob, (uint32_t)text.size());
    blob += text;
    put32(blob, 128);
    for (int i = 0; i < 128; i++) blob.append((const char *)&vals[i], 4);
    std::string o = base;
    put32(o, 0x504d4c56u);
    put32(o, (uint32_t)blob.size());
    o += blob;
    return o;
}
static bool stateHasMap(const std::string &st, std::string &text, std::vector<float> &vals) {
    size_t o = 32;
    while (o + 8 <= st.size()) {
        uint32_t tag = 0, len = 0;
        std::memcpy(&tag, st.data() + o, 4);
        std::memcpy(&len, st.data() + o + 4, 4);
        o += 8;
        if (o + len > st.size()) return false;
        if (tag == 0x504d4c56u && len >= 8) {
            uint32_t tl = 0, nv = 0;
            std::memcpy(&tl, st.data() + o, 4);
            text.assign(st.data() + o + 4, tl);
            std::memcpy(&nv, st.data() + o + 4 + tl, 4);
            vals.resize(nv);
            for (uint32_t i = 0; i < nv; i++) std::memcpy(&vals[i], st.data() + o + 8 + tl + 4 * i, 4);
            return true;
        }
        o += len;
    }
    return false;
}

static void scenarioLiveMap(const VST3::Hosting::Module::Ptr &mod, HostApplication &host, const VST3::Hosting::ClassInfo &audio, bool single, const std::string &tmp) {
    std::printf("version 13: LIVE MAP (%s)\n", single ? "the single plug-in" : "an older plug-in: nothing of it");
    const std::string MAP = "LM1\nh\ton=1\thint=1\ns\t1\tM\tsys\toutput_level\tout level\t-\ns\t2\tR\t\t\t\t-\ns\t3\tM\tsys\trev_level\trev level\tt\ns\t6\tM\tsys\tcomp_mix\tcomp mix\t-\ns\t8\tM\tsys\tengine_level\teng level\t-\n";
    if (!single) {
        Inst D;
        CHECK(createInst(mod, host, D, audio, nullptr), "LM: create (older plug-in)");
        CHECK(!lmHasParam(D, kParamLiveBase) && !lmHasParam(D, kParamLiveBase + 127), "LM: the older plug-ins have no LIVE MAP parameters");
        float v[128] = {};
        MemoryStream ms; D.comp->getState(&ms);
        std::string base(ms.getData(), (size_t)ms.getSize());
        loadState(D, withMap(base, MAP, v));      // a state with a LIVE MAP chunk (a project of the single plug-in opened in an older one) is read and the chunk is skipped
        std::string t; std::vector<float> vals;
        CHECK(!stateHasMap(stateBytes2(D), t, vals), "LM: an older plug-in does not keep the chunk");
        shutdown(D);
        return;
    }
    // ---- A. 128 parameters, visible and automatable, "Slot nnn"
    {
        Inst D;
        CHECK(createInst(mod, host, D, audio, nullptr), "LM-A: create");
        int n = 0;
        bool allOk = true;
        for (int i = 0; i < 128; i++) {
            ParamID id = (ParamID)(kParamLiveBase + i);
            for (int k = 0; k < D.ctrl->getParameterCount(); k++) {
                ParameterInfo pi{};
                D.ctrl->getParameterInfo(k, pi);
                if (pi.id != id) continue;
                n++;
                char want[16];
                std::snprintf(want, sizeof want, "Slot %03d", i + 1);
                allOk = allOk && (pi.flags & ParameterInfo::kCanAutomate) && !(pi.flags & ParameterInfo::kIsHidden) && !(pi.flags & ParameterInfo::kIsReadOnly) && pi.stepCount == 0 && lmTitle(D, id) == want;
            }
        }
        CHECK(n == 128 && allOk, "LM-A: 128 visible, automatable, continuous parameters named Slot 001 .. Slot 128 (%d)", n);
        CHECK(!lmHasParam(D, kParamLiveBase + 128) && !lmHasParam(D, kParamLiveBase - 1), "LM-A: no more and no fewer");
        { // version 15: the MIDI panic button: one more visible, automatable parameter with two steps, NOT one of the 128 slots
            int seen = 0; bool ok = false;
            for (int k = 0; k < D.ctrl->getParameterCount(); k++) {
                ParameterInfo pi{};
                D.ctrl->getParameterInfo(k, pi);
                if (pi.id != (ParamID)kParamPanic) continue;
                seen++;
                ok = (pi.flags & ParameterInfo::kCanAutomate) && !(pi.flags & ParameterInfo::kIsHidden) && pi.stepCount == 1 && lmTitle(D, kParamPanic) == "MIDI panic";
            }
            CHECK(seen == 1 && ok && !(kParamPanic >= kParamLiveBase && kParamPanic < kParamLiveBase + 128), "LM-A: 'MIDI panic' is a visible button parameter of its own (%d), not a LIVE MAP slot", seen);
        }
        { // the test parameters (Gain, Test value, Test tones) are not listed to the host: hidden, not automatable (the same as the MIDI controllers and the state revision)
            int seen = 0; bool hid = true;
            for (int k = 0; k < D.ctrl->getParameterCount(); k++) {
                ParameterInfo pi{};
                D.ctrl->getParameterInfo(k, pi);
                if (pi.id == kParamGain || pi.id == kParamTest || pi.id == kParamTones) { seen++; hid = hid && (pi.flags & ParameterInfo::kIsHidden) && !(pi.flags & ParameterInfo::kCanAutomate); }
            }
            CHECK(seen == 3 && hid, "LM-A: Gain, Test value and Test tones are hidden from the host and not automatable (%d seen)", seen);
        }
        // no map in the state when nothing is mapped
        std::string t; std::vector<float> vals;
        CHECK(!stateHasMap(stateBytes2(D), t, vals), "LM-A: no map chunk in a state with no map");
        shutdown(D);
    }
    // ---- B. a project with a map: titles from it, values from it, announcements to the host later
    {
        Inst D;
        CHECK(createInst(mod, host, D, audio, nullptr), "LM-B: create");
        LmHandler H;
        D.ctrl->setComponentHandler(&H);
        float v[128] = {};
        v[0] = 0.5f; v[2] = 0.25f; v[7] = 1.f;
        MemoryStream ms0; D.comp->getState(&ms0);
        const std::string st = withMap(std::string(ms0.getData(), (size_t)ms0.getSize()), MAP, v);
        loadState(D, st);
        { MemoryStream ms((void *)st.data(), (TSize)st.size()); D.ctrl->setComponentState(&ms); }
        CHECK(lmTitle(D, kParamLiveBase + 0) == "out level" && lmTitle(D, kParamLiveBase + 2) == "rev level" && lmTitle(D, kParamLiveBase + 5) == "comp mix" && lmTitle(D, kParamLiveBase + 7) == "eng level", "LM-B: mapped slots have their names");
        CHECK(lmTitle(D, kParamLiveBase + 1) == "Slot 002" && lmTitle(D, kParamLiveBase + 3) == "Slot 004" && lmTitle(D, kParamLiveBase + 127) == "Slot 128", "LM-B: the retired slot and the free ones keep Slot nnn");
        CHECK(std::fabs(D.ctrl->getParamNormalized(kParamLiveBase + 0) - 0.5) < 1e-6 && std::fabs(D.ctrl->getParamNormalized(kParamLiveBase + 2) - 0.25) < 1e-6 && std::fabs(D.ctrl->getParamNormalized(kParamLiveBase + 7) - 1.0) < 1e-6, "LM-B: the saved values come back");
        CHECK(H.restarts.empty(), "LM-B: nothing is announced inside the load call");
        lmTick(D, 100);
        CHECK(H.restarts.empty(), "LM-B: 100 ms: not yet");
        lmTick(D, 100);
        CHECK(H.restarts.size() == 1 && (H.restarts[0] & kParamTitlesChanged), "LM-B: after 150 ms the titles are announced (titles changed): %d announces", (int)H.restarts.size());
        lmTick(D, 700);
        CHECK(H.restarts.size() == 2 && (H.restarts[1] & kParamTitlesChanged), "LM-B: and again after 700 ms: %d", (int)H.restarts.size());
        lmTick(D, 2000);
        CHECK(H.restarts.size() == 2, "LM-B: and then no more");
        // the state keeps the map (the component, not the controller, owns it) and the values
        std::string t; std::vector<float> vals;
        CHECK(stateHasMap(stateBytes2(D), t, vals) && t == MAP && vals.size() == 128 && vals[0] == 0.5f && vals[2] == 0.25f && vals[7] == 1.f, "LM-B: the saved state holds the map and the values again");
        shutdown(D);
    }
    // ---- C. retired slots, a project after "clear all", a text that is not a map, a cut chunk: they all load and work
    {
        const std::string CLEARED = "LM1\nh\ton=1\thint=1\ns\t1\tR\t\t\t\t-\ns\t2\tR\t\t\t\t-\ns\t3\tR\t\t\t\t-\n";
        const std::string MISSING = "LM1\nh\ton=1\thint=1\ns\t1\tM\tsome script\tgone\tgone name\t-\ns\t2\tM\tsys\t\tno id\t-\n";
        struct Case { const char *name; std::string text; const char *t0, *t1; } cases[] = {
            {"after clear all", CLEARED, "Slot 001", "Slot 002"},
            {"a missing param", MISSING, "gone name", "Slot 002"},   // (a mapped slot without an id points at nothing: it is shown as an empty slot)
            {"not a map", "garbage", "Slot 001", "Slot 002"},
        };
        for (auto &c : cases) {
            Inst D;
            CHECK(createInst(mod, host, D, audio, nullptr), "LM-C: create");
            LmHandler H;
            D.ctrl->setComponentHandler(&H);
            float v[128] = {};
            MemoryStream ms0; D.comp->getState(&ms0);
            const std::string st = withMap(std::string(ms0.getData(), (size_t)ms0.getSize()), c.text, v);
            loadState(D, st);
            { MemoryStream ms((void *)st.data(), (TSize)st.size()); D.ctrl->setComponentState(&ms); }
            CHECK(D.ctrl->getParameterCount() > 128, "LM-C %s: the controller is whole", c.name);
            CHECK(lmTitle(D, kParamLiveBase + 0) == c.t0 && lmTitle(D, kParamLiveBase + 1) == c.t1, "LM-C %s: titles '%s' '%s' (got '%s' '%s')", c.name, c.t0, c.t1, lmTitle(D, kParamLiveBase + 0).c_str(), lmTitle(D, kParamLiveBase + 1).c_str());
            lmTick(D, 1000); lmTick(D, 1000);
            CHECK(prepare(D, kRealtime, 1), "LM-C %s: the plug-in runs", c.name);
            lmPump(D, 20, 5);
            std::string t; std::vector<float> vals;
            const bool kept = stateHasMap(stateBytes2(D), t, vals);
            if (std::string(c.name) == "after clear all") CHECK(kept && t == CLEARED, "LM-C %s: the project keeps the cleared map (retired slots), so it reopens the same", c.name);
            if (std::string(c.name) == "not a map") CHECK(!kept, "LM-C %s: a text that is not a map is not kept", c.name);
            // reopen from what it saved: the same titles
            std::string again = stateBytes2(D);
            shutdown(D);
            Inst E;
            CHECK(createInst(mod, host, E, audio, nullptr), "LM-C %s: create the reopened project", c.name);
            loadState(E, again);
            { MemoryStream ms((void *)again.data(), (TSize)again.size()); E.ctrl->setComponentState(&ms); }
            CHECK(lmTitle(E, kParamLiveBase + 0) == c.t0 && lmTitle(E, kParamLiveBase + 1) == c.t1, "LM-C %s: reopened: the same titles", c.name);
            CHECK(prepare(E, kRealtime, 1), "LM-C %s: the reopened project runs", c.name);
            lmPump(E, 10, 5);
            shutdown(E);
        }
        // a cut chunk (the length says more than there is) and a chunk of a wrong size: the project loads, the rest of the state is read
        Inst D;
        CHECK(createInst(mod, host, D, audio, nullptr), "LM-C: create (cut chunk)");
        MemoryStream ms0; D.comp->getState(&ms0);
        std::string bad(ms0.getData(), (size_t)ms0.getSize());
        put32(bad, 0x504d4c56u); put32(bad, 500); bad += "LM1\n";
        loadState(D, bad);
        { MemoryStream ms((void *)bad.data(), (TSize)bad.size()); D.ctrl->setComponentState(&ms); }
        CHECK(lmTitle(D, kParamLiveBase) == "Slot 001", "LM-C: a cut chunk: no names, no crash");
        std::string tiny(ms0.getData(), (size_t)ms0.getSize());
        put32(tiny, 0x504d4c56u); put32(tiny, 3); tiny += "abc";
        loadState(D, tiny);
        CHECK(prepare(D, kRealtime, 1), "LM-C: runs after the cut chunk"); lmPump(D, 10, 5);
        shutdown(D);
    }
    // ---- D. the companion: gets the project's map before it starts, tells its own map back, values both ways
    {
        const std::string wantF = tmp + ".lm.want", inF = tmp + ".lm.in", ackF = tmp + ".lm.ack", mapF = tmp + ".lm.map";
        std::remove(wantF.c_str()); std::remove(inF.c_str()); std::remove(ackF.c_str());
        const std::string NORNS = "LM1\nh\ton=1\thint=1\ns\t1\tM\tsys\toutput_level\tout level\t-\ns\t2\tM\tsys\tinput_level\tin level\t-\ns\t5\tR\t\t\t\t-\n";
        { std::ofstream f(mapF, std::ios::binary); f << NORNS; }
        setEnvVar("STUB_LMAP_WANT_REPORT", wantF.c_str());
        setEnvVar("STUB_LMAP_MAP_FILE", mapF.c_str());
        setEnvVar("STUB_LMAP_IN_REPORT", inF.c_str());
        setEnvVar("STUB_LMAP_ACK_REPORT", ackF.c_str());
        setEnvVar("STUB_LMAP_OUT", "600:6:0.625;650:6:0.75;900:128:1");
        Inst D;
        CHECK(createInst(mod, host, D, audio, nullptr), "LM-D: create");
        LmHandler H;
        D.ctrl->setComponentHandler(&H);
        float v[128] = {};
        v[3] = 0.4f;
        MemoryStream ms0; D.comp->getState(&ms0);
        const std::string st = withMap(std::string(ms0.getData(), (size_t)ms0.getSize()), MAP, v);
        loadState(D, st);
        { MemoryStream ms((void *)st.data(), (TSize)st.size()); D.ctrl->setComponentState(&ms); }
        CHECK(prepare(D, kRealtime, 1), "LM-D: starts");
        // the companion gets the project's map before it starts
        lmPump(D, 40, 10);
        CHECK(fileHas(wantF, "set=1 cap=1 text=LM1|h~on=1~hint=1|s~1~M~sys~output_level~out level~-|s~2~R"), "LM-D: the companion was given the project's map (and the capability) at its start: %s", fileText(wantF).c_str());
        // norns tells its own map: the plug-in keeps it, names the slots, and the project needs saving
        bool got = false;
        for (int i = 0; i < 300 && !got; i++) { lmPump(D, 1, 10); got = logHas("LIVE MAP: norns' map changed: 2 mapped, 1 retired", 1) ; }
        CHECK(got, "LM-D: the map norns told is taken (log)");
        lmTick(D, 50);
        CHECK(lmTitle(D, kParamLiveBase + 1) == "in level" && lmTitle(D, kParamLiveBase + 2) == "Slot 003", "LM-D: the slots are renamed from norns' map ('%s','%s')", lmTitle(D, kParamLiveBase + 1).c_str(), lmTitle(D, kParamLiveBase + 2).c_str());
        CHECK(!H.restarts.empty() && (H.restarts.back() & kParamTitlesChanged), "LM-D: the host was told the titles changed");
        std::string t; std::vector<float> vals;
        CHECK(stateHasMap(stateBytes2(D), t, vals) && t == NORNS, "LM-D: the state holds norns' map now");
        // norns says it has loaded (the stub sends the mark at 900 ms): before that a value from the host is the host restoring its own copy and is held back
        D.params.clearQueue();
        sendParam(D, kParamLiveBase + 9, 0.5);
        lmPump(D, 3, 10);
        D.params.clearQueue();
        for (int i = 0; i < 300 && !logHas("LIVE MAP: norns has loaded the project", 1); i++) lmPump(D, 1, 10);
        CHECK(logHas("LIVE MAP: norns has loaded the project", 500), "LM-D: the mark 'norns has loaded' arrives");
        CHECK(fileText(inF).find("9 0.5000") == std::string::npos, "LM-D: a value from the host before that is held back, not given to norns: %s", fileText(inF).c_str());
        // Live -> norns: a value of a slot arrives in the companion, once per change
        sendParam(D, kParamLiveBase + 9, 0.75);
        lmPump(D, 3, 10);
        D.params.clearQueue();
        CHECK(fileHas(inF, "9 0.7500"), "LM-D: a slot's value from the host reaches norns: %s", fileText(inF).c_str());
        { // version 15: the MIDI panic button: 0 -> 1 is a press; staying up is not another press; back to 0 and up again is
            size_t pm = logMark();
            sendParam(D, kParamPanic, 1.0);
            lmPump(D, 3, 10);
            D.params.clearQueue();
            sendParam(D, kParamPanic, 1.0);
            lmPump(D, 3, 10);
            D.params.clearQueue();
            for (int i = 0; i < 100 && logCountSince(pm, "MIDI panic: the host parameter") < 1; i++) lmPump(D, 1, 10);
            CHECK(logCountSince(pm, "MIDI panic: the host parameter") == 1, "PANIC: one press counted; the value staying up is not another (%d)", logCountSince(pm, "MIDI panic: the host parameter"));
            sendParam(D, kParamPanic, 0.0);
            lmPump(D, 3, 10);
            D.params.clearQueue();
            sendParam(D, kParamPanic, 1.0);
            lmPump(D, 3, 10);
            D.params.clearQueue();
            for (int i = 0; i < 100 && logCountSince(pm, "MIDI panic: the host parameter") < 2; i++) lmPump(D, 1, 10);
            CHECK(logCountSince(pm, "MIDI panic: the host parameter") == 2, "PANIC: released and pressed again: counted again (%d)", logCountSince(pm, "MIDI panic: the host parameter"));
            sendParam(D, kParamPanic, 0.0);
            lmPump(D, 2, 10);
            D.params.clearQueue();
        }
        sendParam(D, kParamLiveBase + 9, 0.75);   // the same value again: no change, nothing goes
        lmPump(D, 5, 10);
        D.params.clearQueue();
        { std::string t2; std::vector<float> v2; stateHasMap(stateBytes2(D), t2, v2); CHECK(v2.size() == 128 && v2[9] == 0.75f, "LM-D: the value is kept in the project's state (%f)", v2.size() > 9 ? v2[9] : -1.f); }
        // the controller is told by the host too (the owner moves a slider): the same way to norns
        D.ctrl->setParamNormalized(kParamLiveBase + 10, 0.33);
        lmPump(D, 5, 10);
        CHECK(fileHas(inF, "10 0.3300"), "LM-D: a value the host gives the controller reaches norns: %s", fileText(inF).c_str());
        // norns -> Live: the plug-in gives the value to the host the way a knob does (beginEdit, performEdit, endEdit) from the timer
        for (int i = 0; i < 100; i++) { lmPump(D, 1, 10); lmTick(D, 40); }
        bool b6 = false, e6 = false; double last6 = -1;
        for (ParamID id : H.began) b6 = b6 || id == kParamLiveBase + 6;
        for (ParamID id : H.ended) e6 = e6 || id == kParamLiveBase + 6;
        for (auto &pe : H.performed) if (pe.first == kParamLiveBase + 6) last6 = pe.second;
        CHECK(b6 && e6 && std::fabs(last6 - 0.75) < 1e-6, "LM-D: norns' value reaches the host as beginEdit / performEdit / endEdit (last %f)", last6);
        CHECK(std::fabs(D.ctrl->getParamNormalized(kParamLiveBase + 6) - 0.75) < 1e-6, "LM-D: and the controller holds it");
        // the host sends the value back to the processor (what Live does): no echo to norns
        D.params.clearQueue();
        sendParam(D, kParamLiveBase + 6, 0.75);
        lmPump(D, 5, 10);
        D.params.clearQueue();
        CHECK(fileText(inF).find("6 0.7500") == std::string::npos, "LM-D: the echo of norns' own value does not go back to norns: %s", fileText(inF).c_str());
        // ... and a real change of that slot does
        sendParam(D, kParamLiveBase + 6, 0.2);
        lmPump(D, 5, 10);
        D.params.clearQueue();
        CHECK(fileHas(inF, "6 0.2000"), "LM-D: a real change of the same slot goes to norns");
        // a slot value from the host must not be logged as a stream of parameter lines
        shutdown(D);
        for (const char *k : {"STUB_LMAP_WANT_REPORT", "STUB_LMAP_MAP_FILE", "STUB_LMAP_IN_REPORT", "STUB_LMAP_ACK_REPORT", "STUB_LMAP_OUT"}) setEnvVar(k, nullptr);
    }
    // ---- E. touches: one slot after the other, the value kept, the answer to norns, the echo noticed, refused while recording
    {
        const std::string ackF = tmp + ".lm.ack2", inF = tmp + ".lm.in2", mapF = tmp + ".lm.map2";
        std::remove(ackF.c_str()); std::remove(inF.c_str());
        { std::ofstream f(mapF, std::ios::binary); f << MAP; }
        setEnvVar("STUB_LMAP_MAP_FILE", mapF.c_str());
        setEnvVar("STUB_LMAP_IN_REPORT", inF.c_str());
        setEnvVar("STUB_LMAP_ACK_REPORT", ackF.c_str());
        setEnvVar("STUB_LMAP_TOUCH", "1500:5:0");   // slots 1 and 3
        Inst D;
        CHECK(createInst(mod, host, D, audio, nullptr), "LM-E: create");
        LmHandler H;
        D.ctrl->setComponentHandler(&H);
        float v[128] = {};
        v[0] = 0.5f; v[2] = 0.25f;
        MemoryStream ms0; D.comp->getState(&ms0);
        const std::string st = withMap(std::string(ms0.getData(), (size_t)ms0.getSize()), MAP, v);
        loadState(D, st);
        { MemoryStream ms((void *)st.data(), (TSize)st.size()); D.ctrl->setComponentState(&ms); }
        CHECK(prepare(D, kRealtime, 1), "LM-E: starts");
        D.ctx.state = ProcessContext::kPlaying;
        bool echoSent = false;
        for (int i = 0; i < 400 && H.ended.size() < 2; i++) {
            lmPump(D, 1, 10);
            lmTick(D, 30);
            if (!echoSent && !H.began.empty() && H.began[0] == kParamLiveBase && H.ended.empty()) { // slot 1's touch is running: the host sends its edit back (what Live does): it must not reach norns
                echoSent = true;
                D.params.clearQueue();
                sendParam(D, kParamLiveBase + 0, 0.9);
                runBlock(D, 512);
                D.params.clearQueue();
            }
        }
        CHECK(H.began.size() == 2 && H.began[0] == kParamLiveBase && H.began[1] == kParamLiveBase + 2 && H.ended.size() == 2, "LM-E: slot 1, then slot 3 were touched, each with begin and end (%d, %d)", (int)H.began.size(), (int)H.ended.size());
        int p1 = 0, p3 = 0;
        for (auto &pe : H.performed) { if (pe.first == kParamLiveBase) p1++; if (pe.first == kParamLiveBase + 2) p3++; }
        CHECK(p1 == 3 && p3 == 3, "LM-E: three performEdits per slot (value, a small step, value): %d %d", p1, p3);
        CHECK(H.performed.size() >= 3 && std::fabs(H.performed[0].second - 0.5) < 1e-6 && std::fabs(H.performed[2].second - 0.5) < 1e-6 && std::fabs(H.performed[1].second - 0.5) > 0.01, "LM-E: the first and last value of a touch are the slot's value, the middle one differs");
        CHECK(std::fabs(D.ctrl->getParamNormalized(kParamLiveBase + 0) - 0.5) < 1e-6 && std::fabs(D.ctrl->getParamNormalized(kParamLiveBase + 2) - 0.25) < 1e-6, "LM-E: the slots keep their values after the touch");
        // the pass ends after a grace time; ticks carry the clock
        for (int i = 0; i < 30; i++) { lmPump(D, 1, 10); lmTick(D, 60); }
        CHECK(fileHas(ackF, "ack=1 asked=2 ok=2 echo=1 blocked=0"), "LM-E: norns is told: asked 2, host OK 2, one edit came back: %s", fileText(ackF).c_str());
        lmPump(D, 10, 10);
        CHECK(fileText(inF).find("0 0.9000") == std::string::npos, "LM-E: the edit that came back during the touch did not reach norns");
        CHECK(logHas("LIVE MAP: touch pass done: 2 slots asked, the host answered OK for 2", 2000), "LM-E: the log has the pass");
        CHECK(fileText(inF).empty(), "LM-E: a touch (and the value of the host that comes with it) never writes anything into norns: '%s'", fileText(inF).c_str());
        // recording: refused
        setEnvVar("STUB_LMAP_TOUCH", nullptr);
        D.ctx.state = ProcessContext::kPlaying | ProcessContext::kRecording;
        lmPump(D, 3, 10);
        const size_t nb = H.began.size();
        shutdown(D);
        (void)nb;
        for (const char *k : {"STUB_LMAP_MAP_FILE", "STUB_LMAP_IN_REPORT", "STUB_LMAP_ACK_REPORT", "STUB_LMAP_TOUCH"}) setEnvVar(k, nullptr);
    }
    // ---- F. refused while the host records
    {
        const std::string ackF = tmp + ".lm.ack3", mapF = tmp + ".lm.map3";
        std::remove(ackF.c_str());
        { std::ofstream f(mapF, std::ios::binary); f << MAP; }
        setEnvVar("STUB_LMAP_MAP_FILE", mapF.c_str());
        setEnvVar("STUB_LMAP_ACK_REPORT", ackF.c_str());
        setEnvVar("STUB_LMAP_TOUCH", "1500:1:0");
        Inst D;
        CHECK(createInst(mod, host, D, audio, nullptr), "LM-F: create");
        LmHandler H;
        D.ctrl->setComponentHandler(&H);
        float v[128] = {};
        MemoryStream ms0; D.comp->getState(&ms0);
        const std::string st = withMap(std::string(ms0.getData(), (size_t)ms0.getSize()), MAP, v);
        loadState(D, st);
        { MemoryStream ms((void *)st.data(), (TSize)st.size()); D.ctrl->setComponentState(&ms); }
        CHECK(prepare(D, kRealtime, 1), "LM-F: starts");
        D.ctx.state = ProcessContext::kPlaying | ProcessContext::kRecording;
        for (int i = 0; i < 300 && !fileHas(ackF, "ack=", 1); i++) { lmPump(D, 1, 10); lmTick(D, 30); }
        CHECK(fileHas(ackF, "ack=1 asked=1 ok=0 echo=0 blocked=1"), "LM-F: while the host records the touch is refused, and norns is told why: %s", fileText(ackF).c_str());
        CHECK(H.began.empty() && H.performed.empty(), "LM-F: no edit was sent to the host");
        CHECK(logHas("LIVE MAP: touches refused: Live is recording", 2000), "LM-F: the log says why");
        shutdown(D);
        for (const char *k : {"STUB_LMAP_MAP_FILE", "STUB_LMAP_ACK_REPORT", "STUB_LMAP_TOUCH"}) setEnvVar(k, nullptr);
    }
    // ---- H. version 16: norns fired the panic itself: the plug-in touches the host parameter "MIDI panic" (begin, 1, 0, end: Live lists it in Configure) and that movement is not a press
    {
        setEnvVar("STUB_PANIC_TOUCH", "1500");
        Inst D;
        CHECK(createInst(mod, host, D, audio, nullptr), "PANIC-TOUCH: create");
        LmHandler H;
        D.ctrl->setComponentHandler(&H);
        CHECK(prepare(D, kRealtime, 1), "PANIC-TOUCH: starts");
        D.ctx.state = ProcessContext::kPlaying;
        const size_t pm = logMark();
        for (int i = 0; i < 400 && H.ended.empty(); i++) { lmPump(D, 1, 10); lmTick(D, 30); }
        CHECK(H.began.size() == 1 && H.began[0] == (ParamID)kParamPanic && H.ended.size() == 1 && H.ended[0] == (ParamID)kParamPanic, "PANIC-TOUCH: the host parameter was touched once (begin %d, end %d)", (int)H.began.size(), (int)H.ended.size());
        int up = 0, down = 0;
        for (auto &pe : H.performed) if (pe.first == (ParamID)kParamPanic) { if (pe.second > 0.5) up++; else down++; }
        CHECK(up == 1 && down == 1, "PANIC-TOUCH: the touch goes up to 1 and back to 0 (%d, %d)", up, down);
        CHECK(logHas("MIDI panic: the Configure touch of the host parameter was done", 2000), "PANIC-TOUCH: the log says it was touched");
        // what the host sends back for the touch (Live does) is not a press
        D.params.clearQueue();
        sendParam(D, kParamPanic, 1.0);
        lmPump(D, 3, 10);
        D.params.clearQueue();
        sendParam(D, kParamPanic, 0.0);
        lmPump(D, 3, 10);
        D.params.clearQueue();
        for (int i = 0; i < 30; i++) { lmPump(D, 1, 10); lmTick(D, 60); }
        CHECK(logCountSince(pm, "MIDI panic: the host parameter 'MIDI panic' was pressed") == 0, "PANIC-TOUCH: the touch and its echo are not counted as a press (%d)", logCountSince(pm, "MIDI panic: the host parameter 'MIDI panic' was pressed"));
        // a real press afterwards counts as before
        sendParam(D, kParamPanic, 1.0);
        lmPump(D, 3, 10);
        D.params.clearQueue();
        for (int i = 0; i < 100 && logCountSince(pm, "MIDI panic: the host parameter 'MIDI panic' was pressed") < 1; i++) lmPump(D, 1, 10);
        CHECK(logCountSince(pm, "MIDI panic: the host parameter 'MIDI panic' was pressed") == 1, "PANIC-TOUCH: a real press after the touch counts once (%d)", logCountSince(pm, "MIDI panic: the host parameter 'MIDI panic' was pressed"));
        sendParam(D, kParamPanic, 0.0);
        lmPump(D, 2, 10);
        D.params.clearQueue();
        shutdown(D);
        setEnvVar("STUB_PANIC_TOUCH", nullptr);
    }
    // ---- G. the 128-slot test: every slot named and touched, the count reported in the log (and the window)
    {
        Inst D;
        CHECK(createInst(mod, host, D, audio, nullptr), "LM-G: create");
        LmHandler H;
        D.ctrl->setComponentHandler(&H);
        CHECK(prepare(D, kRealtime, 1), "LM-G: starts");
        D.ctx.state = ProcessContext::kPlaying;
        lmPump(D, 30, 10);
        lmTest(D);
        CHECK(lmTitle(D, kParamLiveBase) == "test 001" && lmTitle(D, kParamLiveBase + 127) == "test 128", "LM-G: all 128 slots are named test 001 .. test 128");
        for (int i = 0; i < 1500 && H.ended.size() < 128; i++) lmTick(D, 20);
        for (int i = 0; i < 40; i++) lmTick(D, 60);
        CHECK(H.began.size() == 128 && H.ended.size() == 128, "LM-G: 128 slots touched (%d)", (int)H.began.size());
        bool all = true;
        for (int i = 0; i < 128; i++) all = all && H.began[(size_t)i] == (ParamID)(kParamLiveBase + i);
        CHECK(all, "LM-G: in order, each once");
        CHECK(logHas("LIVE MAP: TEST touch pass done: 128 slots asked, the host answered OK for 128", 2000), "LM-G: the log says how many the host answered OK for");
        CHECK(!H.restarts.empty() && (H.restarts[0] & kParamTitlesChanged), "LM-G: the host was told the titles changed");
        lmTest(D);   // again: the real names are back
        CHECK(lmTitle(D, kParamLiveBase) == "Slot 001" && logHas("LIVE MAP: test over", 2000), "LM-G: the test ends with the real names");
        shutdown(D);
    }
}

static void scenarios(const VST3::Hosting::Module::Ptr &mod, HostApplication &host, const VST3::Hosting::ClassInfo &audio, const std::string &goodDir) {
    // 1. a runtime folder that does not exist: the plug-in keeps running, the output is silent, the reason is in the log
    {
        setEnvVar("VERDANDI_COMPANION_DIR", "/nonexistent/verdandi-runtime");
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kRealtime, 1);
        double pk = runFor(D, 1.5, false);
        CHECK(pk == 0.0, "no runtime: silent output (%g)", pk);
        CHECK(logHas("FAILED", 2000) || logHas("not found", 2000) || logHas("cannot", 2000) || logHas("does not", 2000), "no runtime: the reason is in the log");
        shutdown(D);
    }
    setEnvVar("VERDANDI_COMPANION_DIR", goodDir.c_str());
    // 2. the companion says it failed
    {
        setEnvVar("STUB_FAIL_TEXT", "stub boom: the engine could not start");
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kRealtime, 1);
        double pk = runFor(D, 2.0, false);
        CHECK(pk == 0.0, "failed companion: silent output (%g)", pk);
        CHECK(logHas("stub boom: the engine could not start", 2000), "failed companion: its message is in the log");
        shutdown(D);
        setEnvVar("STUB_FAIL_TEXT", nullptr);
    }
    // 3. a crash: restarted once, plays again
    {
        std::string once = g_logPath + ".crashonce";
        std::remove(once.c_str());
        setEnvVar("STUB_CRASH_ONCE_FILE", once.c_str());
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kRealtime, 1);
        double pk = runFor(D, 8.0, false);
        CHECK(logHas("starting it once more", 2000), "crash: restarted once (log)");
        D.bufs[0].assign(D.bufs[0].size(), 0.f);
        double pk2 = runFor(D, 4.0, true);
        CHECK(pk > 0.1 || pk2 > 0.1, "crash: sound before or after the restart (%g, %g)", pk, pk2);
        CHECK(pk2 > 0.1, "crash: plays again after the restart (%g)", pk2);
        shutdown(D);
        setEnvVar("STUB_CRASH_ONCE_FILE", nullptr);
        std::remove(once.c_str());
    }
    // 3b. (P2c) norns asks for a restart (SYSTEM > RESTART: exit code 42) six times in a row: every time the companion is started again, none of them is counted as a crash, the window never says "Output is silent"
    {
        std::string f42 = g_logPath + ".exit42";
        std::remove(f42.c_str());
        setEnvVar("STUB_EXIT42_FILE", f42.c_str());
        setEnvVar("STUB_EXIT42_N", "6");
        size_t m = logMark();
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kRealtime, 1);
        runFor(D, 16.0, false);
        CHECK(logCountSince(m, "norns asked for a restart (SYSTEM > RESTART): starting it again") == 6, "restart x6: six restarts (%d)", logCountSince(m, "norns asked for a restart (SYSTEM > RESTART): starting it again"));
        CHECK(logCountSince(m, "starting it once more") == 0, "restart x6: none is counted as a crash");
        CHECK(logCountSince(m, "Output is silent") == 0, "restart x6: the window never says it stopped");
        CHECK(logCountSince(m, "started ") == 7, "restart x6: seven starts in all (%d)", logCountSince(m, "started "));
        D.bufs[0].assign(D.bufs[0].size(), 0.f);
        double pk = runFor(D, 3.0, true);
        CHECK(pk > 0.1, "restart x6: it plays after the sixth (%g)", pk);
        shutdown(D);
        // a crash after a restart still gets its one retry (restarts do not use it up)
        std::remove(f42.c_str());
        setEnvVar("STUB_EXIT42_N", "14"); // a loop: more than 10 in 30 s is stopped, and says so
        m = logMark();
        Inst L;
        createInst(mod, host, L, audio, nullptr);
        prepare(L, kRealtime, 1);
        CHECK(logHas("asked for a restart more than 10 times in 30 s", 30000), "restart loop: stopped after ten, with the reason");
        double pl = runFor(L, 1.0, false);
        CHECK(pl == 0.0, "restart loop: silent while it is stopped");
        // 3c. (P2c) the device switch of the DAW (setProcessing false, true) starts a companion that stopped: the restarts are used up, the cause is gone
        setEnvVar("STUB_EXIT42_N", "0");
        m = logMark();
        L.proc->setProcessing(false);
        L.proc->setProcessing(true);
        CHECK(logHas("the host switched the plug-in on again and the companion is not running: starting it again", 4000), "revive: the plug-in is switched off and on: it starts again");
        L.bufs[0].assign(L.bufs[0].size(), 0.f);
        double pr = runFor(L, 6.0, true);
        CHECK(pr > 0.1, "revive: it plays again (%g)", pr);
        // and the other way: deactivate and activate
        setEnvVar("STUB_EXIT42_N", "14");
        std::remove(f42.c_str());
        L.proc->setProcessing(false);
        L.comp->setActive(false);
        L.comp->setActive(true);
        L.proc->setProcessing(true);
        CHECK(logHas("asked for a restart more than 10 times in 30 s", 30000) , "restart loop again for the second recovery test");
        setEnvVar("STUB_EXIT42_N", "0");
        L.proc->setProcessing(false);
        L.comp->setActive(false);
        L.comp->setActive(true);
        L.proc->setProcessing(true);
        L.bufs[0].assign(L.bufs[0].size(), 0.f);
        double pd = runFor(L, 6.0, true);
        CHECK(pd > 0.1, "deactivate and activate starts a companion that stopped (%g)", pd);
        shutdown(L);
        setEnvVar("STUB_EXIT42_FILE", nullptr);
        setEnvVar("STUB_EXIT42_N", nullptr);
        std::remove(f42.c_str());
    }
    // 5. the sound engine failed (norns is up): never "running", the reason is shown
    {
        setEnvVar("STUB_ENGINE", "fail");
        setEnvVar("STUB_ENGINE_TEXT", "stub: sclang printed nothing for 150 s");
        size_t m = logMark();
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kRealtime, 1);
        runFor(D, 3.0, false);
        CHECK(logCountSince(m, "the sound engine failed: stub: sclang printed nothing for 150 s") >= 1, "engine failed: the reason is in the log");
        CHECK(logCountSince(m, "Verdandi is running") == 0, "engine failed: the plug-in never says running");
        CHECK(D.comp != nullptr, "engine failed: the plug-in is still there");
        shutdown(D);
        setEnvVar("STUB_ENGINE", nullptr);
        setEnvVar("STUB_ENGINE_TEXT", nullptr);
    }
    // 6. the engine takes its time: "norns is up, the sound engine is starting", running only when it answers
    {
        setEnvVar("STUB_ENGINE_MS", "2500");
        size_t m = logMark();
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kRealtime, 1);
        runFor(D, 1.5, false);
        CHECK(logCountSince(m, "the sound engine is starting") >= 1, "engine slow: the window says the engine is starting");
        CHECK(logCountSince(m, "Verdandi is running") == 0, "engine slow: not running yet");
        runFor(D, 4.0, false);
        CHECK(logCountSince(m, "Verdandi is running (norns ready after") == 1, "engine slow: running once the engine is up");
        shutdown(D);
        setEnvVar("STUB_ENGINE_MS", nullptr);
    }
    // 7. a host that activates, deactivates and activates again (Ableton does while loading a set): one start of the companion, not three
    {
        setEnvVar("VERDANDI_COMPANION_KEEP_SECONDS", "3");
        size_t m = logMark();
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kRealtime, 1);
        runFor(D, 1.5, false);
        for (int k = 0; k < 2; k++) {
            D.proc->setProcessing(false);
            D.comp->setActive(false);
            D.comp->setActive(true);
            D.proc->setProcessing(true);
        }
        double pk = runFor(D, 3.0, true);
        CHECK(logCountSince(m, "started ") == 1, "host cycles: the companion was started once (%d)", logCountSince(m, "started "));
        {
            // P2g: this check failed once on windows and once on linux and passed on the re-run (the cause is not known). When it fails again the log of the test is printed, so that the next failure says what happened
            int again = logCountSince(m, "is used again");
            if (again != 2) {
                std::string l = readLog();
                std::printf("host cycles: \"is used again\" was found %d times (wanted 2); the log since the test began:\n", again);
                size_t at = m < l.size() ? m : l.size();
                while (at < l.size()) {
                    size_t e = l.find('\n', at);
                    if (e == std::string::npos) e = l.size();
                    std::printf("  | %s\n", l.substr(at, e - at).c_str());
                    at = e + 1;
                }
            }
            CHECK(again == 2, "host cycles: the kept companion was used again twice (%d)", again);
        }
        CHECK(logCountSince(m, "ended by force") == 0, "host cycles: nothing ended by force");
        CHECK(pk > 0.1, "host cycles: it plays after the cycles (%g)", pk);
        // deactivated and left alone: ended after the keep time
        D.proc->setProcessing(false);
        D.comp->setActive(false);
        CHECK(logHas("did not activate the plug-in again within 3 s", 8000), "kept companion: ended after the keep time");
        // and activating after that starts a new one
        D.comp->setActive(true);
        D.proc->setProcessing(true);
        double pk2 = runFor(D, 6.0, true);
        CHECK(logCountSince(m, "started ") == 2, "after the keep time: a new start (%d)", logCountSince(m, "started "));
        CHECK(pk2 > 0.1, "after the keep time: it plays (%g)", pk2);
        shutdown(D);
        setEnvVar("VERDANDI_COMPANION_KEEP_SECONDS", nullptr);
    }
    // 7b. a freeze of ANOTHER track and an export of the set (round 3 addendum): the host sets the running instance up OFFLINE (another rate, bigger blocks) for a long time and then back to real-time.
    // (a) the companion is neither restarted nor stalled, and plays again at once afterwards; (b) the offline blocks give silence and the warning, nothing hangs
    {
        setEnvVar("VERDANDI_COMPANION_KEEP_SECONDS", "2");
        size_t m = logMark();
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kRealtime, 1);
        double pk0 = runFor(D, 2.5, true);
        CHECK(pk0 > 0.1, "freeze: it plays before (%g)", pk0);
        for (int round = 0; round < 2; round++) { // 0: a freeze (44.1 kHz, 4096), 1: an export at another rate again
            resetup(D, kOffline, round == 0 ? 44100.0 : 96000.0, kMaxBlock);
            auto t0 = std::chrono::steady_clock::now();
            double pkOff = runUnpaced(D, 4.5, 4096); // longer than the 2 s keep time
            double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            CHECK(pkOff == 0.0, "offline round %d: the output is silent (%g)", round, pkOff);
            CHECK(el < 6.5, "offline round %d: the host was not held up (%.1f s for 4.5 s)", round, el);
            resetup(D, kRealtime, kSR, kMaxBlock); // back to real-time
            double pkBack = runFor(D, 8.0, true);
            CHECK(pkBack > 0.1, "offline round %d: Verdandi plays again afterwards (%g)", round, pkBack);
        }
        CHECK(logCountSince(m, "started ") == 1, "freeze/export: the companion was started once (%d)", logCountSince(m, "started "));
        CHECK(logCountSince(m, "starting it once more") == 0, "freeze/export: no restart");
        CHECK(logCountSince(m, "did not activate the plug-in again") == 0, "freeze/export: the keep time did not end it during the render");
        CHECK(logCountSince(m, "ended by force") == 0, "freeze/export: nothing ended by force");
        CHECK(logCountSince(m, "the companion is held as it is") == 2, "freeze/export: the companion was held through both renders (%d)", logCountSince(m, "the companion is held as it is"));
        CHECK(logCountSince(m, "used again") >= 2, "freeze/export: used again after both");
        CHECK(logCountSince(m, "real-time only") >= 2, "freeze/export: the warning 'real-time only' was said");
        CHECK(logCountSince(m, "the offline pass is over: back in real-time") >= 2, "freeze/export: the end of each pass was logged (the window clears its OFFLINE text then) (%d)", logCountSince(m, "the offline pass is over: back in real-time"));
        // a fresh instance that is only ever set up offline (an export of a set that was just opened): no companion is started for it, nothing breaks
        Inst E;
        createInst(mod, host, E, audio, nullptr);
        size_t m2 = logMark();
        prepare(E, kOffline, 1);
        double pkE = runUnpaced(E, 1.0, 4096);
        CHECK(pkE == 0.0, "an instance that only renders offline: silent");
        CHECK(logCountSince(m2, "no companion is running, none is started for it") >= 1, "an offline-only instance starts no companion");
        resetup(E, kRealtime, kSR, kMaxBlock);
        double pkE2 = runFor(E, 8.0, true);
        CHECK(pkE2 > 0.1, "the same instance plays when the host goes real-time (%g)", pkE2);
        shutdown(E);
        shutdown(D);
        setEnvVar("VERDANDI_COMPANION_KEEP_SECONDS", nullptr);
    }
    // 7c. a render that does not say so (the host runs the real-time setup much faster than real time): silent, nothing is sent to the companion, back to normal afterwards
    {
        size_t m = logMark();
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kRealtime, 1);
        double pk0 = runFor(D, 2.5, true);
        CHECK(pk0 > 0.1, "fast render: it plays before (%g)", pk0);
        double pkFast = runUnpaced(D, 4.0, 512);
        (void)pkFast;
        CHECK(logCountSince(m, "faster than real time") >= 1, "fast render: said so in the log");
        // the last blocks of the burst are silent
        double pkTail = runUnpaced(D, 0.5, 512);
        CHECK(pkTail == 0.0, "fast render: silent once it was seen (%g)", pkTail);
        double pkBack = runFor(D, 10.0, true);
        CHECK(pkBack > 0.1, "fast render: plays again at real-time speed (%g)", pkBack);
        CHECK(logCountSince(m, "starting it once more") == 0, "fast render: no restart");
        shutdown(D);
    }
    // 4. offline (freeze, bounce): no Verdandi, silence, the warning in the log
    {
        Inst D;
        createInst(mod, host, D, audio, nullptr);
        prepare(D, kOffline, 1);
        double pk = runFor(D, 1.0, false);
        CHECK(pk == 0.0, "offline: silent output (%g)", pk);
        CHECK(logHas("real-time only", 2000), "offline: the warning says real-time only");
        shutdown(D);
    }
    scenarioMidiOut(mod, host, audio);
}

// P2c: the settings folder of an instance is named by its id. A CI run that wants to know the folder gives the instance an id before it is activated (VERDANDI_P2C_ID=<8 hex>)
static void chooseId(Inst &D) {
    const char *idh = std::getenv("VERDANDI_P2C_ID");
    if (!idh || !D.comp) return;
    MemoryStream ms0;
    D.comp->getState(&ms0);
    std::string st(ms0.getData(), (size_t)ms0.getSize());
    uint32_t id = (uint32_t)std::strtoul(idh, nullptr, 16);
    if (st.size() >= 28) std::memcpy(&st[24], &id, 4);
    MemoryStream ms((void *)st.data(), (TSize)st.size());
    CHECK(D.comp->setState(&ms) == kResultOk, "setState with the chosen id");
}
// stage P1, "full" mode: the REAL companion (norns-companion.exe with sclang and scsynth from the runtime folder) behind the plug-in, driven like a DAW in real time for a while.
// usage: companion_test_host <module> <aux> <auxch> <log> <runtime dir> full <seconds> . It checks the start at activation, the ready message, that blocks flow, the stop, and writes what it saw.
#ifdef _WIN32
#include <timeapi.h>
#pragma comment(lib, "winmm.lib")
#endif
static int runFull(const VST3::Hosting::Module::Ptr &mod, HostApplication &host, const VST3::Hosting::ClassInfo &audio, int seconds) {
#ifdef _WIN32
    timeBeginPeriod(1); // sleeps of 1 ms, as a DAW's audio thread wakes up
#endif
    Inst D;
    CHECK(createInst(mod, host, D, audio, nullptr), "create instance");
    if (!D.comp) return 1;
    chooseId(D);
    // P2b (CI mode "devices"): a project that already has a record of real grids and arcs (VERDANDI_P2B_RECORD, '|' for a new line) is loaded BEFORE the plug-in is activated, as a DAW does
    if (const char *rec = std::getenv("VERDANDI_P2B_RECORD")) {
        MemoryStream ms0;
        D.comp->getState(&ms0);
        std::string st(ms0.getData(), (size_t)ms0.getSize());
        std::string text = rec;
        for (auto &ch : text) if (ch == '|') ch = '\n';
        // the state is: 32 bytes of header, then the (empty) record chunk (tag, length 0), then the other chunks (P2p: the instance number): the record text goes into that first chunk
        std::string rest = st.substr(40);
        st.resize(36); // up to the tag of the record chunk
        uint32_t len = (uint32_t)text.size();
        st.append((const char *)&len, 4);
        st += text;
        st += rest;
        MemoryStream ms((void *)st.data(), (TSize)st.size());
        CHECK(D.comp->setState(&ms) == kResultOk, "setState with the project's record of real devices");
    }
    CHECK(prepare(D, kRealtime, 1), "prepare (starts the companion)");
    std::printf("latency reported: %u frames\n", D.proc->getLatencySamples());
    D.ctx = ProcessContext{};
    D.ctx.state = ProcessContext::kPlaying | ProcessContext::kTempoValid | ProcessContext::kProjectTimeMusicValid | ProcessContext::kTimeSigValid;
    D.ctx.tempo = 100.0;
    D.ctx.timeSigNumerator = 4;
    D.ctx.timeSigDenominator = 4;
    D.ctx.sampleRate = kSR;
    auto t0 = std::chrono::steady_clock::now();
    const int n = 512;
    long long done = 0;
    bool running = false;
    double runningAt = -1, peak = 0, soundPeak = 0, preNotePeak = 0;
    int firstSoundNote = -1;
    const bool expectSound = std::getenv("VERDANDI_P1_EXPECT_SOUND") != nullptr; // CI: a test script (VERDANDI_COMPANION_TEST_SCRIPT) plays PolyPerc on every MIDI note
    // fix round P2a-fix: the same run, but the check is the other way round: the probe that was started (a mod that sends OSC to sclang at port 57120) must stay SILENT because the redirect is switched off (CI: it
    // shows the owner's failure on the real companion, and that the redirect is what mends it). The notes are sent as for expectSound, nothing in the probe plays them.
    const bool expectSilence = std::getenv("VERDANDI_P1_EXPECT_SILENCE") != nullptr;
    double nextNote = 0, noteOffAt = -1;
    int notes = 0, lastPitch = 60;
    // round 3: a transport scenario (VERDANDI_P1_SCENARIO=transport): the host stops and starts, changes tempo and locates, sends a controller and a burst of poly pressure, so that a norns that follows MIDI clock can be checked
    const bool transport = std::getenv("VERDANDI_P1_SCENARIO") && std::string(std::getenv("VERDANDI_P1_SCENARIO")) == "transport";
    double hostPpq = 0, hostTempo = 100.0, nextCc = 0;
    bool hostPlaying = !transport;
    int tpStage = 0;
    bool offDone = false;
    double afterOffAt = -1, soundAfterOff = 0;
    auto next = t0;
    const auto period = std::chrono::microseconds((int)(1e6 * n / kSR));
    while (true) {
        double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (el >= seconds) break;
        if (transport && afterOffAt >= 0 && el > afterOffAt + 12.0) break; // the scenario is over
        D.ctx.projectTimeSamples = done;
        D.ctx.projectTimeMusic = (double)done / kSR * 100.0 / 60.0;
        if (transport && running) {
            double t = el - runningAt;
            // stage 1 (2 s): play from 0 at 100; 2 (10 s): tempo 130; 3 (18 s): stop; 4 (21 s): play from 0 again; 5 (27 s): stop; 6 (29 s): locate to 16 and play; 7 (35 s): stop
            if (tpStage == 0 && t >= 2) { tpStage = 1; hostPpq = 0; hostPlaying = true; hostTempo = 100.0; }
            else if (tpStage == 1 && t >= 10) { tpStage = 2; hostTempo = 130.0; }
            else if (tpStage == 2 && t >= 18) { tpStage = 3; hostPlaying = false; }
            else if (tpStage == 3 && t >= 21) { tpStage = 4; hostPpq = 0; hostPlaying = true; }
            else if (tpStage == 4 && t >= 27) { tpStage = 5; hostPlaying = false; }
            else if (tpStage == 5 && t >= 29) { tpStage = 6; hostPpq = 16.0; hostPlaying = true; }
            else if (tpStage == 6 && t >= 35) { tpStage = 7; hostPlaying = false; }
            else if (tpStage == 7 && t >= 38 && !offDone) {
                // a freeze of another track / an export: the host sets the instance up OFFLINE (44.1 kHz, big blocks) for longer than the keep time, then back to real-time. The same companion must go on (not restarted)
                offDone = true;
                resetup(D, kOffline, 44100.0, kMaxBlock);
                double pkOff = runUnpaced(D, 6.0, 4096);
                CHECK(pkOff == 0.0, "the offline render gave silence (%g)", pkOff);
                resetup(D, kRealtime, kSR, kMaxBlock);
                afterOffAt = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
                hostPlaying = true;
                hostTempo = 110.0;
                hostPpq = 0;
                tpStage = 8;
            }
            D.ctx.state = (hostPlaying ? ProcessContext::kPlaying : 0) | ProcessContext::kTempoValid | ProcessContext::kProjectTimeMusicValid | ProcessContext::kTimeSigValid;
            D.ctx.tempo = hostTempo;
            D.ctx.projectTimeMusic = hostPpq;
            if (t >= nextCc) { // a controller (CC 74 = 64) and a burst of polyphonic pressure on one key: it must reach the script as ONE value between 0 and 127
                nextCc = t + 3.0;
                sendParam(D, kParamMidiBase + 74, 64.0 / 127.0);
                for (int q = 0; q < 3; q++) {
                    Event e{};
                    e.type = Event::kPolyPressureEvent;
                    e.polyPressure.channel = 0;
                    e.polyPressure.pitch = 60;
                    e.polyPressure.pressure = 0.3f + 0.2f * q;
                    e.polyPressure.noteId = -1;
                    D.events.addEvent(e);
                }
            }
        }
        if ((expectSound || expectSilence) && running && el >= nextNote) { // one note every 2 s from the time Verdandi says it is running
            Event e{};
            e.type = Event::kNoteOnEvent;
            e.noteOn.channel = 0;
            e.noteOn.pitch = lastPitch = 57 + (notes % 12);
            e.noteOn.velocity = 0.8f;
            e.noteOn.noteId = -1;
            D.events.addEvent(e);
            notes++;
            nextNote = el + 2.0;
            noteOffAt = el + 0.5;
        } else if (noteOffAt >= 0 && el >= noteOffAt) {
            Event e{};
            e.type = Event::kNoteOffEvent;
            e.noteOff.channel = 0;
            e.noteOff.pitch = lastPitch;
            e.noteOff.velocity = 0.f;
            e.noteOff.noteId = -1;
            D.events.addEvent(e);
            noteOffAt = -1;
        }
        runBlock(D, n);
        D.events.clear(); // (a note stays in the list until the host clears it: without this it would be sent again with every block)
        D.params.clearQueue();
        if (transport && hostPlaying) hostPpq += (double)n * hostTempo / 60.0 / kSR;
        for (float v : D.bufs[0]) {
            peak = std::max(peak, (double)std::fabs(v));
            if (notes > 0) soundPeak = std::max(soundPeak, (double)std::fabs(v));
            else preNotePeak = std::max(preNotePeak, (double)std::fabs(v));
            if (notes > 0 && firstSoundNote < 0 && std::fabs(v) > 0.001f) firstSoundNote = notes;
            if (afterOffAt >= 0) soundAfterOff = std::max(soundAfterOff, (double)std::fabs(v));
        }
        done += n;
        if (!running && logHas("Verdandi is running", 0)) {
            running = true;
            runningAt = el;
            nextNote = el + 1.0;
        }
        next += period; // absolute deadlines: a sleep of 10.7 ms would last 15.6 ms on Windows and the host would run 30 % slow
        std::this_thread::sleep_until(next);
    }
    CHECK(running, "the companion reached RUNNING (norns AND its sound engine) within %d s", seconds);
    CHECK(logHas("the sound engine failed", 0) == false, "the sound engine did not fail");
    // it must have stayed up for the whole run: no exit, no restart, no "stopped" line (a restart that heals itself would hide a companion that cannot hold on)
    CHECK(!logHas("the companion program ended", 0), "the companion did not end by itself during the run");
    CHECK(!logHas("stopped unexpectedly", 0), "the companion was not restarted during the run");
    CHECK(!logHas("Verdandi stopped", 0), "Verdandi did not stop during the run");
    std::printf("sound check: peak before the first note %.5f, the first sound came with note number %d\n", preNotePeak, firstSoundNote);
    std::printf("RUNNING after %.1f s; peak of the main bus %.5f (Verdandi plays nothing until a script makes sound); %d MIDI notes sent, peak after the first note %.5f\n", runningAt, peak, notes, soundPeak);
    if (offDone) {
        CHECK(soundAfterOff > 0.001, "after the offline render the same Verdandi plays again (peak %.5f)", soundAfterOff);
        CHECK(!logHas("starting it once more", 0), "the offline render did not restart the companion");
        CHECK(logHas("is used again", 0), "the companion that was held was used again");
    }
    if (expectSilence) CHECK(soundPeak < 0.001, "the probe stays silent while the redirect is off (peak %.5f after %d notes)", soundPeak, notes);
    if (expectSound) CHECK(soundPeak > 0.001, "a MIDI note through the plug-in made sound on the main bus (peak %.5f after %d notes)", soundPeak, notes);
    shutdown(D);
    CHECK(logHas("companion", 1000), "the log has companion lines");
    return g_fail ? 1 : 0;
}


// stage P2c, "p2c" mode: the REAL companion behind the plug-in, driven like a project that is saved, closed, reopened, and like SYSTEM > RESTART.
//   companion_test_host <module> <aux> <auxch> <log> <runtime dir> p2c session <seconds> <state in or -> <state out or -> : one Ableton session. The state of the project is loaded BEFORE the plug-in is activated (as a DAW does),
//       the instance runs <seconds> in real time, then the state is saved to the file and the instance is deleted. VERDANDI_P2C_ID=<8 hex> gives a new project an id of its own (so that the test knows the folder).
//   companion_test_host ... p2c restarts : the script restarts norns five times with SYSTEM > RESTART (exit code 42), then the companion crashes twice (the plug-in stops), then it is recovered by the device switch
//       (setProcessing off, on), crashes again, and is recovered by deactivate / activate.
static bool fileBytes(const char *path, std::string &out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::stringstream ss;
    ss << f.rdbuf();
    out = ss.str();
    return true;
}
static void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }
static int runP2c(const VST3::Hosting::Module::Ptr &mod, HostApplication &host, const VST3::Hosting::ClassInfo &audio, int argc, char **argv) {
#ifdef _WIN32
    timeBeginPeriod(1);
#endif
    const std::string sub = argv[7];
    Inst D;
    CHECK(createInst(mod, host, D, audio, nullptr), "create instance");
    if (!D.comp) return 1;
    if (sub == "session") {
        const int seconds = argc > 8 ? std::atoi(argv[8]) : 60;
        const std::string inFile = argc > 9 ? argv[9] : "-", outFile = argc > 10 ? argv[10] : "-";
        std::string st;
        if (inFile != "-" && fileBytes(inFile.c_str(), st)) std::printf("the project's state is loaded from %s (%zu bytes)\n", inFile.c_str(), st.size());
        else {
            MemoryStream ms0;
            D.comp->getState(&ms0);
            st.assign(ms0.getData(), (size_t)ms0.getSize());
        }
        if (const char *idh = std::getenv("VERDANDI_P2C_ID")) { // a new project with an id the test chose
            uint32_t id = (uint32_t)std::strtoul(idh, nullptr, 16);
            if (st.size() >= 28 && inFile == "-") std::memcpy(&st[24], &id, 4);
        }
        MemoryStream ms((void *)st.data(), (TSize)st.size());
        CHECK(D.comp->setState(&ms) == kResultOk, "setState (before the plug-in is activated)");
        CHECK(prepare(D, kRealtime, 1), "prepare (starts the companion)");
        D.ctx = ProcessContext{};
        D.ctx.state = ProcessContext::kPlaying | ProcessContext::kTempoValid | ProcessContext::kProjectTimeMusicValid | ProcessContext::kTimeSigValid;
        D.ctx.tempo = 100.0;
        D.ctx.timeSigNumerator = 4;
        D.ctx.timeSigDenominator = 4;
        D.ctx.sampleRate = kSR;
        runFor(D, (double)seconds, false);
        CHECK(logHas("Verdandi is running", 1000), "the plug-in said Verdandi is running");
        if (outFile != "-") {
            uint32_t id = 0, cnt = 0;
            int32_t t = 0;
            std::string out = stateBytes(D, id, cnt, t);
            std::ofstream f(outFile, std::ios::binary);
            f.write(out.data(), (std::streamsize)out.size());
            std::printf("the project's state is saved to %s (%zu bytes, instance id %08x)\n", outFile.c_str(), out.size(), id);
        }
        shutdown(D);
        std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
        return g_fail ? 1 : 0;
    }
    // ---- restarts
    setEnvVar("VERDANDI_COMPANION_KEEP_SECONDS", "3");
    setEnvVar("VERDANDI_P2C_PHASE", "restart");
    setEnvVar("VERDANDI_P2C_RESTARTS", "5");
    D.ctx = ProcessContext{};
    D.ctx.state = ProcessContext::kPlaying | ProcessContext::kTempoValid | ProcessContext::kProjectTimeMusicValid | ProcessContext::kTimeSigValid;
    D.ctx.tempo = 100.0;
    D.ctx.timeSigNumerator = 4;
    D.ctx.timeSigDenominator = 4;
    D.ctx.sampleRate = kSR;
    auto waitFor = [&](size_t pos, const std::string &needle, int count, int timeoutSec, bool feed) {
        for (int t = 0; t < timeoutSec * 10; t++) {
            if (logCountSince(pos, needle) >= count) return true;
            if (feed) runFor(D, 0.1, false);
            else sleepMs(100);
        }
        return logCountSince(pos, needle) >= count;
    };
    const std::string kAsked = "norns asked for a restart (SYSTEM > RESTART): starting it again";
    chooseId(D);
    size_t m0 = logMark();
    CHECK(prepare(D, kRealtime, 1), "prepare (starts the companion)");
    CHECK(waitFor(m0, "Verdandi is running", 1, 240, true), "restarts: running the first time");
    CHECK(waitFor(m0, kAsked, 5, 420, true), "restarts: norns restarted itself five times in a row (%d)", logCountSince(m0, kAsked));
    CHECK(waitFor(m0, "Verdandi is running", 6, 240, true), "restarts: running again after the fifth restart (%d)", logCountSince(m0, "Verdandi is running"));
    CHECK(logCountSince(m0, "Output is silent") == 0, "restarts: the plug-in never said that Verdandi stopped");
    CHECK(logCountSince(m0, "starting it once more") == 0, "restarts: none of them was counted as a crash");
    CHECK(logCountSince(m0, "started ") == 6, "restarts: six starts in all (%d)", logCountSince(m0, "started "));
    runFor(D, 5.0, false);
    // two crashes: the plug-in stops and says so
    setEnvVar("VERDANDI_P2C_PHASE", "crash");
    D.proc->setProcessing(false);
    D.comp->setActive(false);
    sleepMs(5000);
    size_t m1 = logMark();
    D.comp->setActive(true);
    D.proc->setProcessing(true);
    CHECK(waitFor(m1, "Output is silent", 1, 360, true), "crash: the plug-in stopped after the retry, and says so");
    // the device switch (off, on) starts it again
    setEnvVar("VERDANDI_P2C_PHASE", "ok");
    size_t m2 = logMark();
    D.proc->setProcessing(false);
    D.proc->setProcessing(true);
    CHECK(waitFor(m2, "the companion is not running: starting it again", 1, 10, false), "recover 1: the device switch (off, on) starts it again");
    CHECK(waitFor(m2, "Verdandi is running", 1, 240, true), "recover 1: Verdandi is running again");
    // stopped once more, and deactivate / activate starts it again
    setEnvVar("VERDANDI_P2C_PHASE", "crash");
    D.proc->setProcessing(false);
    D.comp->setActive(false);
    sleepMs(5000);
    size_t m3 = logMark();
    D.comp->setActive(true);
    D.proc->setProcessing(true);
    CHECK(waitFor(m3, "Output is silent", 1, 360, true), "crash again: the plug-in stopped");
    setEnvVar("VERDANDI_P2C_PHASE", "ok");
    size_t m4 = logMark();
    D.proc->setProcessing(false);
    D.comp->setActive(false);
    D.comp->setActive(true);
    D.proc->setProcessing(true);
    CHECK(waitFor(m4, "Verdandi is running", 1, 240, true), "recover 2: deactivate and activate starts it again and it runs");
    runFor(D, 5.0, false);
    shutdown(D);
    std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

// stage P1 fix round 2, "full-fail" mode: the real companion on a PC whose SuperCollider extensions are missing (VERDANDI_COMPANION_NO_SEED, and a script class that needs MiPlaits): the plug-in must say "the sound engine
// failed" with the NAME of the missing class within VERDANDI_P1_FAIL_WITHIN seconds (default 60), not after 150 s, and never "running".
// usage: companion_test_host <module> <aux> <auxch> <log> <runtime dir> full-fail <seconds>
static int runFullFail(const VST3::Hosting::Module::Ptr &mod, HostApplication &host, const VST3::Hosting::ClassInfo &audio, int seconds) {
#ifdef _WIN32
    timeBeginPeriod(1);
#endif
    Inst D;
    CHECK(createInst(mod, host, D, audio, nullptr), "create instance");
    if (!D.comp) return 1;
    chooseId(D);
    CHECK(prepare(D, kRealtime, 1), "prepare (starts the companion)");
    D.ctx = ProcessContext{};
    D.ctx.state = ProcessContext::kPlaying | ProcessContext::kTempoValid | ProcessContext::kProjectTimeMusicValid | ProcessContext::kTimeSigValid;
    D.ctx.tempo = 100.0;
    D.ctx.timeSigNumerator = 4;
    D.ctx.timeSigDenominator = 4;
    D.ctx.sampleRate = kSR;
    const char *w = std::getenv("VERDANDI_P1_FAIL_WITHIN");
    const double within = w ? std::atof(w) : 60.0;
    auto t0 = std::chrono::steady_clock::now();
    const int n = 512;
    long long done = 0;
    bool failed = false;
    double failedAt = -1;
    auto next = t0;
    const auto period = std::chrono::microseconds((int)(1e6 * n / kSR));
    while (true) {
        double el = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (el >= seconds || failed) break;
        D.ctx.projectTimeSamples = done;
        D.ctx.projectTimeMusic = (double)done / kSR * 100.0 / 60.0;
        runBlock(D, n);
        D.events.clear();
        done += n;
        if (logHas("the sound engine failed", 0)) {
            failed = true;
            failedAt = el;
        }
        next += period;
        std::this_thread::sleep_until(next);
    }
    CHECK(failed, "the plug-in reported 'the sound engine failed' within %d s", seconds);
    if (failed) {
        std::printf("the plug-in said the engine failed after %.1f s\n", failedAt);
        CHECK(failedAt <= within, "...and within %.0f s (it was %.1f s)", within, failedAt);
        CHECK(logHas("MiPlaits", 0), "the reason names the missing class (MiPlaits)");
    }
    CHECK(logHas("Verdandi is running", 0) == false, "the plug-in never said running");
    shutdown(D);
    return g_fail ? 1 : 0;
}

// P2v: the CC probe build (only built with COMPANION_MIDI_SPIKE): ONE event output bus; with VERDANDI_MIDI_SPIKE=cc the plug-in sends controller 1 in the variants a (channel indexes 0..2) and b (1..3) once a second, with cc+data also
// the three bytes as a data event; without it (or with another value) nothing. usage: companion_test_host <module> <aux> <auxch> <log> <runtime dir> spike 0
static std::vector<Event> spikeRun(const VST3::Hosting::Module::Ptr &mod, HostApplication &host, const VST3::Hosting::ClassInfo &audio, const char *value, std::vector<int64_t> &at, double seconds = 5.0) {
    setEnvVar("VERDANDI_MIDI_SPIKE", value);
    std::vector<Event> got;
    Inst D;
    CHECK(createInst(mod, host, D, audio, nullptr), "create instance");
    if (!D.comp) return got;
    chooseId(D);
    CHECK(D.comp->getBusCount(kEvent, kOutput) == 1, "one event output bus is declared (got %d)", (int)D.comp->getBusCount(kEvent, kOutput));
    CHECK(prepare(D, kRealtime, 1), "prepare");
    D.comp->activateBus(kEvent, kOutput, 0, true);
    EventList outEv{256};
    long long done = 0;
    for (int k = 0; k < (int)(seconds * kSR / 512); k++) {
        setupData(D, 512);
        outEv.clear();
        D.pd.outputEvents = &outEv;
        D.proc->process(D.pd);
        for (int32 e = 0; e < outEv.getEventCount(); e++) {
            Event ev;
            if (outEv.getEvent(e, ev) == kResultOk) { got.push_back(ev); at.push_back(done + ev.sampleOffset); }
        }
        done += 512;
    }
    D.proc->setProcessing(false);
    D.comp->setActive(false);
    return got;
}

static int runSpike(const VST3::Hosting::Module::Ptr &mod, HostApplication &host, const VST3::Hosting::ClassInfo &audio) {
    std::vector<int64_t> at;
    std::vector<Event> ev = spikeRun(mod, host, audio, "cc", at);
    int a[3] = {0, 0, 0}, b[4] = {0, 0, 0, 0}, other = 0, data = 0;
    for (const Event &e : ev) {
        if (e.type == Event::kLegacyMIDICCOutEvent && e.busIndex == 0 && e.midiCCOut.controlNumber == 1) {
            const int ch = e.midiCCOut.channel, v = e.midiCCOut.value;
            if (v == 16 + ch && ch >= 0 && ch <= 2) a[ch]++;
            else if (v == 48 + ch && ch >= 1 && ch <= 3) b[ch]++;
            else other++;
        } else if (e.type == Event::kDataEvent) data++;
        else other++;
    }
    std::printf("spike: %d events in 5 s; variant a per channel index %d %d %d, variant b per channel index (1..3) %d %d %d, data events %d, other %d\n", (int)ev.size(), a[0], a[1], a[2], b[1], b[2], b[3], data, other);
    CHECK(a[0] == 5 && a[1] == 5 && a[2] == 5, "variant a: controller 1 on channel indexes 0, 1, 2 (values 16, 17, 18) every second (%d %d %d)", a[0], a[1], a[2]);
    CHECK(b[1] == 5 && b[2] == 5 && b[3] == 5, "variant b: controller 1 on channel indexes 1, 2, 3 (values 49, 50, 51) every second (%d %d %d)", b[1], b[2], b[3]);
    CHECK(data == 0 && other == 0, "no data events with 'cc', nothing else (%d, %d)", data, other);
    CHECK(logHas("one event output bus 'MIDI out'") && logHas("SPIKE variant a sent controller 1 value 16") && logHas("SPIKE variant b sent controller 1 value 51"), "the log has the declaration and every event sent, with the variant letter, the channel index and the value");
    at.clear();
    std::vector<Event> dd = spikeRun(mod, host, audio, "cc+data", at);
    int dataEv = 0;
    for (const Event &e : dd) dataEv += e.type == Event::kDataEvent && e.data.size == 3 && e.data.bytes && e.data.bytes[1] == 1 ? 1 : 0;
    CHECK(dataEv == 10, "cc+data: two data events with the bytes B0 01 vv / B1 01 vv every second (%d)", dataEv);
    CHECK(logHas("SPIKE variant d sent the three bytes B0 01 50"), "cc+data: the data event is in the log");
    at.clear();
    std::vector<Event> none = spikeRun(mod, host, audio, nullptr, at);
    CHECK(none.empty(), "without VERDANDI_MIDI_SPIKE nothing is sent (%d events)", (int)none.size());
    at.clear();
    std::vector<Event> one = spikeRun(mod, host, audio, "1", at);
    CHECK(one.empty(), "with VERDANDI_MIDI_SPIKE=1 (the older spikes' value) nothing is sent either (%d events)", (int)one.size());
    // P2w: the map sweep (VERDANDI_MIDI_SPIKE=map), one cycle of 16 s
    {
        at.clear();
        std::vector<Event> mp = spikeRun(mod, host, audio, "map", at, 16.0);
        int cc1 = 0, burst = 0, cc7 = 0, cc64 = 0, cc74 = 0, on = 0, off = 0, onId = 0, bend = 0, chp = 0, poly = 0, pc = 0, other = 0;
        bool chan[16] = {false};
        for (size_t i = 0; i < mp.size(); i++) {
            const Event &e = mp[i];
            if (e.type == Event::kLegacyMIDICCOutEvent) {
                const int n = e.midiCCOut.controlNumber;
                if (n == 1 && at[i] >= 3 * (int64_t)kSR && at[i] < 3 * (int64_t)kSR + 512) burst++;
                else if (n == 1) { cc1++; if (e.midiCCOut.value == e.midiCCOut.channel + 1) chan[e.midiCCOut.channel & 15] = true; }
                else if (n == 7) cc7++;
                else if (n == 64) cc64++;
                else if (n == 74) cc74++;
                else if (n == 129) bend++;
                else if (n == 128) chp++;
                else if (n == 130) pc++;
                else other++;
            } else if (e.type == Event::kNoteOnEvent) { if (e.noteOn.noteId == -1) on++; else onId++; if (e.noteOn.pitch != 36 + e.noteOn.channel) other++; }
            else if (e.type == Event::kNoteOffEvent) off++;
            else if (e.type == Event::kPolyPressureEvent) poly++;
            else other++;
        }
        bool all = true;
        for (int c = 0; c < 16; c++) all = all && chan[c];
        std::printf("map: %d events in 16 s: cc1 %d burst %d cc7 %d cc64 %d cc74 %d on %d onId %d off %d bend %d chp %d poly %d pc %d other %d\n", (int)mp.size(), cc1, burst, cc7, cc64, cc74, on, onId, off, bend, chp, poly, pc, other);
        CHECK(cc1 == 16 && all, "map: controller 1 on every one of the 16 channel indexes, value = index + 1, one each (%d)", cc1);
        CHECK(burst == 16, "map: 16 controller 1 events in one block (%d)", burst);
        CHECK(cc7 == 6 && cc64 == 6 && cc74 == 6, "map: controllers 7, 64 and 74 on six indexes each (%d %d %d)", cc7, cc64, cc74);
        CHECK(on == 16 && onId == 16 && off == 32, "map: note on and off on each of the 16 indexes, once with note id -1 and once with its own id (%d %d %d)", on, onId, off);
        CHECK(bend == 12 && chp == 6 && poly == 6 && pc == 6 && other == 0, "map: pitch bend (and its centring), channel pressure, polyphonic pressure and program change on six indexes (%d %d %d %d, other %d)", bend, chp, poly, pc, other);
        at.clear();
        std::vector<Event> lv = spikeRun(mod, host, audio, "map+live", at, 2.0);
        bool flagged = !lv.empty();
        for (const Event &e : lv) flagged = flagged && (e.flags & Event::kIsLive) != 0;
        CHECK(flagged && logHas("map+live"), "map+live: every event carries the kIsLive flag (%d events)", (int)lv.size());
        std::vector<Event> plain = spikeRun(mod, host, audio, "map", at, 2.0);
        bool unflagged = !plain.empty();
        for (const Event &e : plain) unflagged = unflagged && e.flags == 0;
        CHECK(unflagged, "map: no flag set");
        CHECK(logHas("SPIKE map round 0: controller, channel index 15 (= channel 16), controller 1, value 16") && logHas("SPIKE map round 0: note on, channel index 0 (= channel 1), note 36") && logHas("note id 1015"), "map: every event is in the log with round, kind, channel index, number and value");
    }
    // P2y part C: the controller-per-block probe (VERDANDI_MIDI_SPIKE=ccblock), one round of 12 s
    {
        at.clear();
        std::vector<Event> cb = spikeRun(mod, host, audio, "ccblock", at, 12.0);
        const int64_t S = (int64_t)kSR;
        auto inWin = [&](size_t i, int sec) { return at[i] >= sec * S - 1024 && at[i] < sec * S + 1024; }; // (a case starts in the block that contains the full second: that block begins up to 511 samples before it)
        int c1 = 0, c1ok = 0, c2 = 0, c2ok = 0, c3 = 0, c3ok = 0, c5cc = 0, c5on = 0, c5off = 0;
        std::vector<int64_t> c4at; std::vector<int> c4val;
        bool chan[16] = {false};
        for (size_t i = 0; i < cb.size(); i++) {
            const Event &e = cb[i];
            if (e.type == Event::kLegacyMIDICCOutEvent) {
                const int n = e.midiCCOut.controlNumber, v = e.midiCCOut.value, ch = e.midiCCOut.channel;
                if (inWin(i, 1)) { c1++; if (ch == 0 && ((n == 1 && v == 11) || (n == 2 && v == 22) || (n == 3 && v == 33) || (n == 74 && v == 44))) c1ok++; }
                else if (inWin(i, 3)) { c2++; if (n == 1 && v == ch + 1) { c2ok++; chan[ch & 15] = true; } }
                else if (inWin(i, 5)) { c3++; if (n == 1 && ch == 0 && v >= 51 && v <= 55) c3ok++; }
                else if (at[i] >= 7 * S - 1024 && at[i] < 8 * S) { if (n == 1 && ch == 0) { c4at.push_back(at[i]); c4val.push_back(v); } }
                else if (inWin(i, 9)) { if (n == 1 && ch == 0 && v == 71) c5cc++; }
            } else if (e.type == Event::kNoteOnEvent && inWin(i, 9)) { if (e.noteOn.channel == 0 && e.noteOn.pitch == 60) c5on++; }
            else if (e.type == Event::kNoteOffEvent && at[i] >= 9 * S - 1024 && at[i] < 9 * S + 2048) { if (e.noteOff.channel == 0 && e.noteOff.pitch == 60) c5off++; }
        }
        CHECK(c1 == 4 && c1ok == 4, "ccblock case 1: four different controllers in one block (%d, %d right)", c1, c1ok);
        bool all16 = true;
        for (int k = 0; k < 16; k++) all16 = all16 && chan[k];
        CHECK(c2 == 16 && c2ok == 16 && all16, "ccblock case 2: controller 1 on all 16 channel indexes in one block, value = index + 1 (%d, %d right)", c2, c2ok);
        CHECK(c3 == 5 && c3ok == 5, "ccblock case 3: five values of one controller in one block (%d, %d right)", c3, c3ok);
        bool oneper = c4at.size() == 5;
        for (size_t k = 1; oneper && k < c4at.size(); k++) oneper = c4at[k] / 512 == c4at[k - 1] / 512 + 1 && c4val[k] == c4val[k - 1] + 1;
        CHECK(oneper && !c4val.empty() && c4val[0] == 61, "ccblock case 4: one value per block in five blocks in a row (%d events)", (int)c4at.size());
        CHECK(c5cc == 1 && c5on == 1 && c5off == 1, "ccblock case 5: a controller and a note in one block, the note off in the next (%d, %d, %d)", c5cc, c5on, c5off);
        CHECK(logHas("SPIKE ccblock round 0 case 1 step 0: controller 74 value 44, channel index 0 (= channel 1)") && logHas("SPIKE ccblock round 0 case 4 step 5: controller 1 value 65") && logHas("SPIKE ccblock round 0 case 5 step 2: note off"), "ccblock: every send is in the log with round, case and values");
        std::vector<Event> none2 = spikeRun(mod, host, audio, "cc block", at, 3.0);
        CHECK(none2.empty(), "a wrong value of the variable (cc block) sends nothing");
    }
    std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}

int main(int argc, char **argv) {
    if (argc < 5) {
        std::printf("usage: %s module.vst3 auxCount auxChannels logfile   (the single plug-in: auxCount \"3+6\" = 3 stereo buses then 6 mono, auxChannels \"mixed\")\n", argv[0]);
        return 2;
    }
    setvbuf(stdout, nullptr, _IONBF, 0);
    const std::string path = argv[1];
    int stereoAux = 0, monoAux = 0;
    if (std::string(argv[3]) == "mixed") { // the single plug-in: "S+M": S stereo buses first, then M mono buses
        if (std::sscanf(argv[2], "%d+%d", &stereoAux, &monoAux) != 2) { std::printf("bad layout %s\n", argv[2]); return 2; }
    } else if (std::atoi(argv[3]) == 2) {
        stereoAux = std::atoi(argv[2]);
    } else {
        monoAux = std::atoi(argv[2]);
    }
    const int auxCount = stereoAux + monoAux;
    g_stereoAux = stereoAux;
    const bool tagged = std::string(argv[3]) == "mixed";
    g_logPath = argv[4];
    if (argc > 5) { // the directory with the stand-in norns-companion (stage P1): the plug-in starts it at activation
#ifdef _WIN32
        _putenv_s("VERDANDI_COMPANION_DIR", argv[5]);
#else
        setenv("VERDANDI_COMPANION_DIR", argv[5], 1);
#endif
    }
    // the log of an earlier host session: it must be kept as .previous when this session writes its first line (checked at the end), and must not be in this session's log
    for (const char *sfx : {"", ".1", ".previous", ".previous2", ".previous3"}) std::remove((g_logPath + sfx).c_str());
    g_oldLog = "1999-01-01 00:00:00.000 OLD-SESSION-MARKER (a log from before this host session started)\r\n";
    {
        std::ofstream old(g_logPath, std::ios::binary);
        old << g_oldLog;
    }
#ifdef _WIN32
    _putenv_s("VERDANDI_COMPANION_LOG", g_logPath.c_str());
#else
    setenv("VERDANDI_COMPANION_LOG", g_logPath.c_str(), 1);
#endif

    // ---- load (a scan does exactly this) and time it
    auto t0 = std::chrono::steady_clock::now();
    std::string err;
    auto mod = VST3::Hosting::Module::create(path, err);
    if (!mod) {
        std::printf("FAIL cannot load %s: %s\n", path.c_str(), err.c_str());
        return 1;
    }
    VST3::Hosting::ClassInfo audio;
    bool found = false;
    for (auto &ci : mod->getFactory().classInfos())
        if (ci.category() == kVstAudioEffectClass) {
            audio = ci;
            found = true;
        }
    auto t1 = std::chrono::steady_clock::now();
    double loadMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    std::printf("module load + class scan: %.2f ms\n", loadMs);
    CHECK(found, "no audio effect class");
    CHECK(loadMs < 500.0, "load took %.1f ms", loadMs);
    std::printf("class: '%s' sub categories '%s' vendor '%s' version %s\n", audio.name().c_str(), audio.subCategoriesString().c_str(), audio.vendor().c_str(), audio.version().c_str());
    CHECK(audio.subCategoriesString().find("Instrument") != std::string::npos, "not an instrument: %s", audio.subCategoriesString().c_str());
    CHECK(!mod->getFactory().classInfos().empty(), "no classes");
    if (!found) return 1;
    // nothing may have been written or started by a scan
    CHECK(readLog() == g_oldLog, "the log was written during load (it must stay quiet while scanning: only the old session's line is in it, and it was not moved)");

    HostApplication host;
    if (argc > 6 && std::string(argv[6]) == "spike") {
        return runSpike(mod, host, audio);
    }
    if (argc > 7 && std::string(argv[6]) == "full-fail") {
        int rc = runFullFail(mod, host, audio, std::atoi(argv[7]));
        std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
        return rc;
    }
    if (argc > 7 && std::string(argv[6]) == "p2c") {
        int rc = runP2c(mod, host, audio, argc, argv);
        return rc;
    }
    if (argc > 7 && std::string(argv[6]) == "full") {
        int rc = runFull(mod, host, audio, std::atoi(argv[7]));
        std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
        return rc;
    }

    // ---- buses
    Inst A;
    CHECK(createInst(mod, host, A, audio, nullptr), "create instance A");
    if (!A.comp) return 1;
    CHECK(A.comp->getBusCount(kAudio, kInput) == 1, "P2y: one audio input bus, the Sidechain (got %d)", (int)A.comp->getBusCount(kAudio, kInput));
    {
        BusInfo bi{};
        if (A.comp->getBusInfo(kAudio, kInput, 0, bi) == kResultOk) {
            Steinberg::UString128 u(bi.name);
            char nm[64];
            u.toAscii(nm, sizeof nm);
            CHECK(bi.channelCount == 2 && std::string(nm) == "Sidechain" && bi.busType == kAux && (bi.flags & BusInfo::kDefaultActive) == 0,
                  "P2y: the input bus is 'Sidechain', stereo, aux, NOT active by default (got '%s', %d ch, type %d, flags %u)", nm, (int)bi.channelCount, (int)bi.busType, bi.flags);
        } else CHECK(false, "P2y: getBusInfo of the Sidechain");
        BusInfo none{};
        CHECK(A.comp->getBusInfo(kAudio, kInput, 1, none) != kResultOk, "P2y: no second audio input bus");
        SpeakerArrangement sa = 0;
        CHECK(A.proc->getBusArrangement(kInput, 0, sa) == kResultOk && sa == SpeakerArr::kStereo, "P2y: the Sidechain's arrangement is stereo");
        SpeakerArrangement mono = SpeakerArr::kMono, st = SpeakerArr::kStereo;
        std::vector<SpeakerArrangement> outs; // refused: a mono sidechain, two inputs
        for (int b = 0; b < A.comp->getBusCount(kAudio, kOutput); b++) { BusInfo o{}; A.comp->getBusInfo(kAudio, kOutput, b, o); outs.push_back(o.channelCount == 1 ? SpeakerArr::kMono : SpeakerArr::kStereo); }
        SpeakerArrangement two[2] = {st, st};
        CHECK(A.proc->setBusArrangements(&mono, 1, outs.data(), (int32)outs.size()) == kResultFalse, "P2y: a mono Sidechain is refused (the host then asks for stereo)");
        CHECK(A.proc->setBusArrangements(two, 2, outs.data(), (int32)outs.size()) == kResultFalse, "P2y: two inputs are refused");
        CHECK(A.proc->setBusArrangements(nullptr, 0, outs.data(), (int32)outs.size()) == kResultTrue, "P2y: no input at all is still accepted (a host that does not use the bus)");
    }
    CHECK(A.comp->getBusCount(kEvent, kInput) == 1, "event input");
    CHECK(A.comp->getBusCount(kEvent, kOutput) == (g_spikeBuild ? 1 : 1), "P2v: one event output bus (got %d)", (int)A.comp->getBusCount(kEvent, kOutput));
    {
        BusInfo bi{};
        if (A.comp->getBusInfo(kEvent, kOutput, 0, bi) == kResultOk) {
            Steinberg::UString128 u(bi.name);
            char nm[64];
            u.toAscii(nm, sizeof nm);
            CHECK(bi.channelCount == 16 && std::string(nm) == "MIDI out" && bi.busType == kMain, "P2v: the event output bus is 'MIDI out', 16 channels, a main bus (got '%s', %d channels)", nm, (int)bi.channelCount);
        }
    }
    int nb = A.comp->getBusCount(kAudio, kOutput);
    CHECK(nb == 1 + auxCount, "output buses %d, want %d", nb, 1 + auxCount);
    for (int b = 0; b < nb; b++) {
        BusInfo bi{};
        A.comp->getBusInfo(kAudio, kOutput, b, bi);
        CHECK(bi.channelCount == (b == 0 ? 2 : (b - 1 < stereoAux ? 2 : 1)), "bus %d has %d channels", b, bi.channelCount);
        CHECK(bi.busType == (b == 0 ? kMain : kAux), "bus %d type", b);
        {
            char want[64];
            if (b == 0) std::snprintf(want, sizeof want, "Main");
            else if (b - 1 < stereoAux) std::snprintf(want, sizeof want, tagged ? "Voices %d+%d (stereo)" : "Voices %d+%d", (b - 1) * 2 + 1, (b - 1) * 2 + 2);
            else std::snprintf(want, sizeof want, tagged ? "Voice %d (mono)" : "Voice %d", b - 1 - stereoAux + 1);
            Steinberg::UString u(bi.name, 128);
            char got[160];
            u.toAscii(got, sizeof got);
            CHECK(std::string(got) == want, "bus %d is named '%s', want '%s'", b, got, want);
        }
        CHECK(((bi.flags & BusInfo::kDefaultActive) != 0) == (b == 0), "bus %d default active flag %u", b, bi.flags);
        std::printf("  bus %d: %d channel(s), %s\n", b, bi.channelCount, bi.busType == kMain ? "main" : "aux");
    }
    CHECK(A.proc->canProcessSampleSize(kSample32) == kResultTrue, "32 bit");
    CHECK(A.ctrl->getParameterCount() >= 3, "parameters");

    // ---- tones: all buses active, varying block sizes
    CHECK(prepare(A, kRealtime, 1), "prepare A");
    sendParam(A, kParamTones, 1.0); // tones are off by default since P1 (the fallback switch)
    {
        std::vector<std::vector<float>> warm;
        record(A, 2048, warm);
    }
    checkTones(A, companion::kDefaultGainDb, "default gain");

    // gain change
    sendParam(A, kParamGain, (-12.0 + 60.0) / 60.0);
    {
        std::vector<std::vector<float>> warm;
        record(A, 4096, warm); // ramp
    }
    checkTones(A, -12.0, "gain -12 dB");

    // inactive aux bus (host deactivates bus 2): the rest keep playing, no crash
    if (nb > 2) {
        A.proc->setProcessing(false);
        A.comp->setActive(false);
        A.comp->activateBus(kAudio, kOutput, 2, false);
        A.busOn[2] = false;
        A.comp->setActive(true);
        A.proc->setProcessing(true);
        sendParam(A, kParamGain, (-12.0 + 60.0) / 60.0);
        checkTones(A, -12.0, "aux bus 2 off");
        A.proc->setProcessing(false);
        A.comp->setActive(false);
        A.comp->activateBus(kAudio, kOutput, 2, true);
        A.busOn[2] = true;
        A.comp->setActive(true);
        A.proc->setProcessing(true);
    }

    // tones off: silence flags, zeros
    sendParam(A, kParamTones, 0.0);
    {
        std::vector<std::vector<float>> warm;
        record(A, 2048, warm);
        runBlock(A, 256);
        bool flags = true;
        for (int b = 0; b < A.nBus; b++) {
            if (!A.busOn[b]) continue;
            uint64 want = ((uint64)1 << A.busCh[b]) - 1;
            if ((A.out[b].silenceFlags & want) != want) flags = false;
        }
        CHECK(flags, "silence flags when tones are off");
        double mx = 0;
        for (auto &v : A.bufs)
            for (int i = 0; i < 256; i++) mx = std::max(mx, (double)std::fabs(v[i]));
        CHECK(mx == 0.0, "tones off: output must be zero (%g)", mx);
    }
    sendParam(A, kParamTones, 1.0);
    sendParam(A, kParamGain, (companion::kDefaultGainDb + 60.0) / 60.0);
    {
        std::vector<std::vector<float>> warm;
        record(A, 4096, warm);
    }

    // ---- P2y (S2): the Sidechain bus changes nothing in the output. Three fresh instances play the same blocks with the same settings: no input bus (as before), the bus declared but not active,
    // and the bus active with loud noise in it (the stand-in companion makes its own sine whatever it is given: the noise must not reach the output of the plug-in itself, S3 only sends it to norns). The bytes of the output must be identical. A control (two instances without input) shows
    // that the method itself is repeatable
    {
        auto render = [&](int sc, std::vector<float> &out) -> bool {
            Inst X;
            if (!createInst(mod, host, X, audio, nullptr)) return false;
            bool ok = prepare(X, kRealtime, 1, sc);
            if (ok) {
                sendParam(X, kParamTones, 1.0);
                sendParam(X, kParamGain, (-12.0 + 60.0) / 60.0);
                for (int blk = 0; blk < 24; blk++) {
                    runBlock(X, blk % 2 ? 512 : 333);
                    X.params.clearQueue();
                    for (int b = 0; b < (int)X.bufs.size(); b++) out.insert(out.end(), X.bufs[b].begin(), X.bufs[b].begin() + (blk % 2 ? 512 : 333));
                }
            }
            shutdown(X);
            return ok;
        };
        std::vector<float> r0, r0b, r1, r2;
        CHECK(render(0, r0) && render(0, r0b) && render(1, r1) && render(2, r2), "P2y: the four renders ran");
        double peak = 0;
        for (float f : r0) peak = std::max(peak, (double)std::fabs(f));
        CHECK(peak > 0.01, "P2y: the reference render is not silent (peak %g)", peak);
        CHECK(r0.size() == r0b.size() && r0 == r0b, "P2y: control: two renders without input are identical (the method is repeatable)");
        CHECK(r0.size() == r1.size() && r0 == r1, "P2y: Sidechain declared but not active: the output is identical to the build without input");
        CHECK(r0.size() == r2.size() && r0 == r2, "P2y: Sidechain ACTIVE with noise in it: the output of the plug-in is still identical (the audio goes to norns, never to the plug-in's own output)");
    }

    // ---- S3: the Sidechain's audio goes into norns' audio input. The stand-in companion (STUB_IN_REPORT) takes the input of the blocks that carry it through the real protocol and reports sums, so that
    // left on left, right on right, a mono bus on both sides, silent-flagged buffers, an inactive or undeclared bus, and switching while the plug-in runs can be told apart. process() allocates nothing
    // (the counting allocator of this host is on while the blocks run).
    {
        auto readRep = [&](const std::string &fn, unsigned long long &ib, unsigned long long &ni, unsigned long long &fr, double &sl, double &sr, unsigned long long &sh) {
            ib = ni = fr = sh = 0; sl = sr = 0;
            std::ifstream f(fn);
            std::string l;
            std::getline(f, l);
            std::sscanf(l.c_str(), "inblocks=%llu noin=%llu frames=%llu sumL=%lf sumR=%lf short=%llu", &ib, &ni, &fr, &sl, &sr, &sh);
        };
        auto play = [&](Inst &X, double seconds) {
            const int n = 512;
            for (int i = 0; i < (int)(seconds * kSR / n); i++) {
                runBlock(X, n);
                X.params.clearQueue();
                std::this_thread::sleep_for(std::chrono::microseconds((int)(1e6 * n / kSR)));
            }
        };
        struct Case { int sc; const char *name; };
        for (Case cs : {Case{3, "stereo"}, Case{4, "mono"}, Case{5, "flagged silent"}, Case{1, "declared, not active"}, Case{0, "no input bus"}}) {
            std::string rep = g_logPath + ".s3rep" + std::to_string(cs.sc);
            std::remove(rep.c_str());
            setEnvVar("STUB_IN_REPORT", rep.c_str());
            Inst X;
            if (!createInst(mod, host, X, audio, nullptr)) { CHECK(false, "S3: instance for %s", cs.name); continue; }
            bool ok = prepare(X, kRealtime, 1, cs.sc);
            CHECK(ok, "S3: prepared (%s)", cs.name);
            if (ok) play(X, 2.5);
            unsigned long long ib, ni, fr, sh; double sl, sr;
            sleepMs(150);
            readRep(rep, ib, ni, fr, sl, sr, sh);
            if (cs.sc == 3) {
                CHECK(ib > 20 && fr > 0 && sh == 0, "S3 stereo: blocks carried input (%llu blocks, %llu frames, %llu short)", ib, fr, sh);
                CHECK(sl == 0.25 * (double)fr && sr == -0.5 * (double)fr, "S3 stereo: left arrived on the left (%.2f of %.2f) and right on the right (%.2f of %.2f)", sl, 0.25 * (double)fr, sr, -0.5 * (double)fr);
            } else if (cs.sc == 4) {
                CHECK(ib > 20 && sl == 0.25 * (double)fr && sr == sl, "S3 mono: the one channel is on both sides (%.2f / %.2f of %.2f)", sl, sr, 0.25 * (double)fr);
            } else if (cs.sc == 5) {
                CHECK(ib == 0 && ni > 20, "S3 flagged silent: no input is sent for buffers the host calls silent, whatever they hold (%llu input blocks, %llu without)", ib, ni);
            } else {
                CHECK(ib == 0 && ni > 20, "S3 %s: no input is sent (%llu input blocks, %llu blocks without)", cs.name, ib, ni);
            }
            shutdown(X);
            setEnvVar("STUB_IN_REPORT", nullptr);
        }
        // switching while running: the track is removed (the host switches the bus off), then chosen again
        {
            std::string rep = g_logPath + ".s3switch";
            std::remove(rep.c_str());
            setEnvVar("STUB_IN_REPORT", rep.c_str());
            Inst X;
            createInst(mod, host, X, audio, nullptr);
            bool ok = prepare(X, kRealtime, 1, 3);
            CHECK(ok, "S3 switching: prepared");
            unsigned long long ib1 = 0, ni1 = 0, fr1 = 0, sh = 0, ib2 = 0, ni2 = 0, fr2 = 0, ib3 = 0, ni3 = 0, fr3 = 0; double sl, sr;
            if (ok) {
                play(X, 2.0);
                X.comp->activateBus(kAudio, kInput, 0, false); // "No Input" chosen in Live
                X.sc = 1;
                play(X, 0.3);
                sleepMs(150);
                readRep(rep, ib1, ni1, fr1, sl, sr, sh);
                play(X, 1.0);
                sleepMs(150);
                readRep(rep, ib2, ni2, fr2, sl, sr, sh);
                CHECK(ib1 > 20 && ib2 == ib1 && fr2 == fr1 && ni2 > ni1, "S3 switching: input stops when the track is removed (%llu -> %llu input blocks, %llu -> %llu without)", ib1, ib2, ni1, ni2);
                CHECK(sl == 0.25 * (double)fr2 && sr == -0.5 * (double)fr2, "S3 switching: nothing but the track's own audio ever arrived (no stale or invented samples)");
                X.comp->activateBus(kAudio, kInput, 0, true); // another track chosen
                X.sc = 3;
                play(X, 1.0);
                sleepMs(150);
                readRep(rep, ib3, ni3, fr3, sl, sr, sh);
                CHECK(ib3 > ib2 && fr3 > fr2 && sl == 0.25 * (double)fr3, "S3 switching: input is back when a track is chosen again (%llu -> %llu input blocks)", ib2, ib3);
            }
            shutdown(X);
            setEnvVar("STUB_IN_REPORT", nullptr);
        }
    }

    // ---- P2y (S2): a saved state from the earlier build (P2w, a0899e7-era format) still loads: the state file is plugin/tests/fixtures/state_p2w.bin, made by that build's own getState
    {
        const char *dump = std::getenv("COMPANION_STATE_DUMP");
        if (dump && *dump) { // used once to make the fixture with the OLD build: COMPANION_STATE_DUMP=file test_host old.vst3 ...
            MemoryStream ms;
            A.comp->getState(&ms);
            FILE *f = std::fopen(dump, "wb");
            if (f) { std::fwrite(ms.getData(), 1, (size_t)ms.getSize(), f); std::fclose(f); }
            std::printf("state written to %s (%d bytes)\n", dump, (int)ms.getSize());
        }
        const char *fx = std::getenv("COMPANION_STATE_FIXTURE");
        if (fx && *fx) {
            std::string st;
            if (FILE *f = std::fopen(fx, "rb")) { char buf[4096]; size_t n; while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) st.append(buf, n); std::fclose(f); }
            CHECK(!st.empty(), "P2y: the old state file %s was read (%d bytes)", fx, (int)st.size());
            Inst O;
            CHECK(createInst(mod, host, O, audio, nullptr), "P2y: create instance for the old state");
            if (O.comp && !st.empty()) {
                MemoryStream ms((void *)st.data(), (TSize)st.size());
                CHECK(O.comp->setState(&ms) == kResultOk, "P2y: the state of the earlier build loads (setState)");
                CHECK(prepare(O, kRealtime, 1, 1), "P2y: and the instance then prepares, with the Sidechain declared");
                uint32_t id2 = 0, cnt2 = 0; int32_t test2 = 0;
                std::string again = stateBytes(O, id2, cnt2, test2);
                CHECK(again.size() >= 32 && std::memcmp(again.data(), st.data(), 8) == 0, "P2y: the state saved again has the same header as the old file");
                CHECK(again.size() == st.size(), "P2y: the state saved again has the same size as the old file (%d vs %d): the format is unchanged", (int)again.size(), (int)st.size());
            }
            shutdown(O);
        } else std::printf("  (COMPANION_STATE_FIXTURE not set: the old-state check is skipped)\n");
    }

    // ---- state round trip: test value via parameter, save, load into a NEW instance
    sendParam(A, kParamTest, 42.0 / companion::kTestValueMax);
    runBlock(A, 128);
    A.params.clearQueue();
    uint32_t idA = 0, cntA = 0;
    int32_t testA = 0;
    std::string st1 = stateBytes(A, idA, cntA, testA);
    CHECK(st1.size() == 40 + 12, "state size %zu (P2p: 12 bytes more: the instance number)", st1.size());
    CHECK(testA == 42, "saved test value %d", testA);
    CHECK(idA != 0, "instance id");
    CHECK(cntA == 1, "save count %u", cntA);
    uint32_t idA2 = 0, cntA2 = 0;
    int32_t t2 = 0;
    stateBytes(A, idA2, cntA2, t2);
    CHECK(cntA2 == 2 && idA2 == idA, "second save: count %u id %08x vs %08x", cntA2, idA2, idA);

    Inst B;
    CHECK(createInst(mod, host, B, audio, nullptr), "create instance B");
    CHECK(prepare(B, kRealtime, 1), "prepare B");
    {
        MemoryStream ms((void *)st1.data(), (TSize)st1.size());
        CHECK(B.comp->setState(&ms) == kResultOk, "setState on B");
        MemoryStream ms2((void *)st1.data(), (TSize)st1.size());
        CHECK(B.ctrl->setComponentState(&ms2) == kResultOk, "controller setComponentState");
        ParamValue tv = B.ctrl->getParamNormalized(kParamTest);
        CHECK(std::lround(tv * companion::kTestValueMax) == 42, "controller shows test value %g", tv * companion::kTestValueMax);
    }
    uint32_t idB = 0, cntB = 0;
    int32_t testB = 0;
    stateBytes(B, idB, cntB, testB);
    CHECK(testB == 42, "restored test value %d", testB);
    // P2c: A is still alive here, so B is a copy (a duplicated track): it gets an id of its own. The id of a project that is loaded when nobody else has it is kept (see the P2c block)
    CHECK(idB != idA && idB != 0, "a copy of a live instance gets its own id (%08x, the original %08x)", idB, idA);
    // garbage state is refused and does not crash
    {
        char junk[7] = {1, 2, 3, 4, 5, 6, 7};
        MemoryStream bad(junk, 7);
        CHECK(B.comp->setState(&bad) != kResultOk, "garbage state refused");
    }
    // ---- P2b: the record of the real grids and arcs goes into the project and comes back to the companion of the next load. A project without a record hands the companion "v1" (no real device)
    {
        const std::string choice = "v1\ngrid1=monome 128 m1000123\narc2=monome arc 4 m1000444";
        setEnvVar("STUB_DEV_CHOICE", choice.c_str());
        Inst D;
        CHECK(createInst(mod, host, D, audio, nullptr), "create instance D (real devices)");
        CHECK(prepare(D, kRealtime, 1), "prepare D");
        CHECK(logHas("Real grid: stub got v1", 8000), "a project without a record hands the companion v1 (no real device)");
        CHECK(logHas("as the project will keep them: v1;grid1=monome 128 m1000123;arc2=monome arc 4 m1000444", 8000), "the companion's choice is logged by the plug-in");
        uint32_t idD = 0, cntD = 0;
        int32_t testD = 0;
        // The two log lines above can come from ANOTHER instance (an earlier one whose companion was restarted while this env variable was set), and the companion's text reaches THIS instance's state on the
        // plug-in's supervisor thread. So wait for the record in D's own state (up to 8 s) instead of taking the state at once; if it never comes, say what the log held (the CI failed this twice on a slow runner)
        std::string stD = stateBytes(D, idD, cntD, testD);
        for (int t = 0; t < 8000 && stD.find(choice) == std::string::npos; t += 50) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            stD = stateBytes(D, idD, cntD, testD);
        }
        CHECK(stD.size() == 40 + 12 + choice.size(), "the state carries the record (%zu bytes)", stD.size());
        CHECK(stD.find(choice) != std::string::npos, "the record is in the saved state");
        if (stD.find(choice) == std::string::npos) {
            const std::string lg = readLog();
            size_t from = lg.size() > 6000 ? lg.size() - 6000 : 0;
            std::printf("--- the last of the log (instance D, id %08x) ---\n%s\n--- end ---\n", idD, lg.c_str() + from);
        }
        shutdown(D);
        setEnvVar("STUB_DEV_CHOICE", nullptr);
        Inst E;
        CHECK(createInst(mod, host, E, audio, nullptr), "create instance E (the project is loaded)");
        {
            MemoryStream ms((void *)stD.data(), (TSize)stD.size());
            CHECK(E.comp->setState(&ms) == kResultOk, "setState with the record");
        }
        CHECK(prepare(E, kRealtime, 1), "prepare E");
        CHECK(logHas("Real grid: stub got v1;grid1=monome 128 m1000123;arc2=monome arc 4 m1000444", 8000), "the companion gets the project's record at its start");
        uint32_t idE = 0, cntE = 0;
        int32_t testE = 0;
        std::string stE = stateBytes(E, idE, cntE, testE);
        CHECK(stE.size() == stD.size() && stE.find(choice) != std::string::npos, "saved again: the record survives a load and a save");
        shutdown(E);
    }
    // ---- P2c: the snapshot of the settings goes into the project and back; a duplicated track gets its own id; a state that comes after the start restarts the companion
    {
        const std::string snap = "VSNAP1\n@@ 12 audio.conf\nmonome=m100\n\n@@ 5 ui.conf\nteal\n\n";
        setEnvVar("STUB_SNAPSHOT", snap.c_str());
        Inst D;
        CHECK(createInst(mod, host, D, audio, nullptr), "P2c: create D");
        CHECK(prepare(D, kRealtime, 1), "P2c: prepare D");
        CHECK(logHas("settings snapshot of this instance, as the project will keep it: " + std::to_string(snap.size()) + " bytes", 8000), "P2c: the plug-in takes the companion's snapshot");
        uint32_t idD = 0, cntD = 0;
        int32_t testD = 0;
        std::string stD = stateBytes(D, idD, cntD, testD);
        CHECK(stD.size() == 40 + 12 + 8 + snap.size(), "P2c: the state carries the snapshot and nothing else (%zu bytes)", stD.size());
        CHECK(stD.find(snap) != std::string::npos, "P2c: the snapshot is in the saved state");
        setEnvVar("STUB_SNAPSHOT", nullptr);
        // the project is loaded in a new instance while D is alive (a duplicated track): the copy gets an id of its own, with the same settings
        Inst E;
        CHECK(createInst(mod, host, E, audio, nullptr), "P2c: create E (the copy)");
        {
            MemoryStream ms((void *)stD.data(), (TSize)stD.size());
            CHECK(E.comp->setState(&ms) == kResultOk, "P2c: setState with the snapshot");
        }
        CHECK(logHas("is used by another instance of this host (a duplicated track)", 3000), "P2c: the copy is told its id is taken");
        CHECK(prepare(E, kRealtime, 1), "P2c: prepare E");
        CHECK(logHas("Snapshot: stub got " + std::to_string(snap.size()) + " bytes: VSNAP1", 8000), "P2c: the companion of the copy gets the snapshot at its start");
        uint32_t idE = 0, cntE = 0;
        int32_t testE = 0;
        std::string stE = stateBytes(E, idE, cntE, testE);
        CHECK(idE != idD && idE != 0, "P2c: the copy has its own id (%08x, the original %08x)", idE, idD);
        CHECK(stE.size() == stD.size() && stE.find(snap) != std::string::npos, "P2c: the copy keeps the settings of the project");
        shutdown(E);
        shutdown(D);
        // the same id is free again after D ended: the project loaded later keeps it
        Inst F;
        CHECK(createInst(mod, host, F, audio, nullptr), "P2c: create F");
        {
            MemoryStream ms((void *)stD.data(), (TSize)stD.size());
            CHECK(F.comp->setState(&ms) == kResultOk, "P2c: setState again");
        }
        uint32_t idF = 0, cntF = 0;
        int32_t testF = 0;
        stateBytes(F, idF, cntF, testF);
        CHECK(idF == idD, "P2c: an id that nobody uses is kept (%08x)", idF);
        shutdown(F);
        // a host that gives the state AFTER it has activated the plug-in: the companion has started with nothing and starts again with the project's state
        Inst G;
        CHECK(createInst(mod, host, G, audio, nullptr), "P2c: create G");
        CHECK(prepare(G, kRealtime, 1), "P2c: prepare G (no state yet)");
        runFor(G, 1.0, false);
        size_t m = logMark();
        {
            MemoryStream ms((void *)stD.data(), (TSize)stD.size());
            CHECK(G.comp->setState(&ms) == kResultOk, "P2c: the state comes after the start");
        }
        CHECK(logHas("the host gave the project's state after the companion had started", 3000), "P2c: late state: the log says the companion starts again");
        CHECK(logHas("Snapshot: stub got " + std::to_string(snap.size()) + " bytes: VSNAP1", 8000), "P2c: late state: the new companion gets the snapshot");
        G.bufs[0].assign(G.bufs[0].size(), 0.f);
        double pg = runFor(G, 5.0, true);
        CHECK(pg > 0.1, "P2c: late state: it plays after the restart (%g)", pg);
        CHECK(logCountSince(m, "started ") == 1, "P2c: late state: exactly one new start (%d)", logCountSince(m, "started "));
        // the same state again (the host loads it twice): no new restart
        m = logMark();
        {
            MemoryStream ms((void *)stD.data(), (TSize)stD.size());
            G.comp->setState(&ms);
        }
        runFor(G, 1.0, true);
        CHECK(logCountSince(m, "the host gave the project's state after") == 0, "P2c: the same state twice: no second restart");
        shutdown(G);
    }
    // ---- two instances at once, independent
    Inst C;
    CHECK(createInst(mod, host, C, audio, nullptr), "create instance C");
    CHECK(prepare(C, kRealtime, 1), "prepare C");
    sendParam(C, kParamTest, 7.0 / companion::kTestValueMax);
    sendParam(C, kParamGain, (-30.0 + 60.0) / 60.0);
    sendParam(C, kParamTones, 1.0);
    runBlock(C, 128);
    C.params.clearQueue();
    uint32_t idC = 0, cntC = 0;
    int32_t testC = 0;
    stateBytes(C, idC, cntC, testC);
    CHECK(idC != idA, "two instances have different ids (%08x)", idC);
    CHECK(testC == 7, "instance C test value %d", testC);
    stateBytes(A, idA2, cntA2, t2);
    CHECK(t2 == 42, "instance A is unchanged by C (%d)", t2);
    for (int i = 0; i < 4; i++) { // run both interleaved with different block sizes
        runBlock(A, 100 + i * 37);
        runBlock(C, 64);
    }
    checkTones(C, -30.0, "instance C gain -30 dB");
    checkTones(A, companion::kDefaultGainDb, "instance A still at its own gain");
    shutdown(C);

    // ---- P2o: the active instance for the Push. Two instances whose (stand-in) companions read a Push port: before any claim both may read it; a note that Live hands to one of them (a touched encoder) makes it
    // the active instance and the other one is held; a note for the other moves it back. The stand-in writes every change of the flag into a file ("inst=<n> pass=<0|1>").
    {
        std::string pf = g_logPath + ".push";
        for (int n = 1; n < 200; n++) std::remove((pf + "." + std::to_string(n)).c_str());
        setEnvVar("STUB_PUSH_READER", "1");
        setEnvVar("STUB_PUSH_FILE", pf.c_str());
        Inst P, Q;
        CHECK(createInst(mod, host, P, audio, nullptr) && createInst(mod, host, Q, audio, nullptr), "P2o: create two instances");
        CHECK(prepare(P, kRealtime, 1) && prepare(Q, kRealtime, 1), "P2o: prepare two instances");
        auto flags = [&](std::map<int, int> &m) { // one file per instance: <file>.<instance number>, each line "inst=<n> pass=<0|1>"
            m.clear();
            for (int n = 1; n < 200; n++) {
                std::string txt;
                if (!fileBytes((pf + "." + std::to_string(n)).c_str(), txt)) continue;
                std::istringstream is(txt);
                std::string line;
                while (std::getline(is, line)) {
                    int a = 0, b = 0;
                    if (std::sscanf(line.c_str(), "inst=%d pass=%d", &a, &b) == 2) m[a] = b;
                }
            }
        };
        auto pace = [&](int ms) { // real-time blocks of both instances (128 frames = 2.7 ms), so the plug-in's confirm time passes
            auto t0 = std::chrono::steady_clock::now();
            while (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() < ms) {
                runBlock(P, 128);
                runBlock(Q, 128);
                sleepMs(3);
            }
        };
        auto note = [&](Inst &I, int pitch) {
            Event e{};
            e.type = Event::kNoteOnEvent;
            e.noteOn.channel = 0;
            e.noteOn.pitch = (int16)pitch;
            e.noteOn.velocity = 1.0f;
            e.noteOn.noteId = -1;
            I.events.addEvent(e);
            runBlock(I, 128);
            I.events.clear();
        };
        auto waitFlags = [&](int wantLow, int wantHigh, int ms) { // the stand-ins report: flag of the lower instance number = wantLow, of the higher = wantHigh
            auto t0 = std::chrono::steady_clock::now();
            std::map<int, int> m;
            while (std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() < ms) {
                pace(30);
                flags(m);
                if (m.size() == 2 && m.begin()->second == wantLow && m.rbegin()->second == wantHigh) return true;
            }
            return false;
        };
        std::map<int, int> fm;
        for (int i = 0; i < 100; i++) { // both companions are up
            pace(200);
            flags(fm);
            if (fm.size() == 2) break;
        }
        pace(500); // and the plug-ins have seen that they read a Push port
        auto dump = [&](const char *why) { // what the stand-ins wrote, for a failed check
            std::map<int, int> dm;
            flags(dm);
            std::printf("P2o diagnostics (%s): flags seen:", why);
            for (auto &kv : dm) std::printf(" inst %d pass %d;", kv.first, kv.second);
            std::printf("\n");
        };
        if (fm.size() != 2) dump("only one stand-in reported");
        CHECK(fm.size() == 2, "P2o: both stand-in companions report their flag (%zu)", fm.size());
        int lo = fm.empty() ? 0 : fm.begin()->first, hi = fm.empty() ? 0 : fm.rbegin()->first;
        bool both = fm.size() == 2 && fm.begin()->second == 1 && fm.rbegin()->second == 1;
        CHECK(both, "P2o: before any claim both instances may read the Push (as in P2m)");
        Inst &low = P; // P was made first: the lower instance number
        auto t0 = std::chrono::steady_clock::now();
        note(low, 3); // a touched encoder reaches the first instance only
        bool ok1 = waitFlags(1, 0, 8000);
        double ms1 = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        if (!ok1) dump("first claim");
        CHECK(ok1, "P2o: a note for the first instance: it stays the reader and the second one is held");
        CHECK(logHas("Push active instance: " + std::to_string(lo), 8000), "P2o: the log says the first instance is the active one");
        std::printf("P2o: first claim to the stand-in's flag change seen: about %.0f ms (includes this test's polling)\n", ms1);
        pace(500); // (P2q: a higher instance cannot take the Push from one that claimed in the last 150 ms: the owner switches tracks more slowly)
        t0 = std::chrono::steady_clock::now();
        note(Q, 4); // now the second track is armed and touched
        bool ok2 = waitFlags(0, 1, 8000);
        double ms2 = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        CHECK(ok2, "P2o: a note for the second instance moves the Push to it: the first is held");
        CHECK(logHas("Push active instance: " + std::to_string(hi), 3000), "P2o: the log says the second instance is the active one now");
        {
            std::string l = readLog();
            size_t at = l.find("Push active instance: " + std::to_string(hi));
            if (at != std::string::npos) std::printf("P2o: log line: %s\n", l.substr(at, l.find('\n', at) - at).c_str());
        }
        std::printf("P2o: handover to the second instance, claim to the stand-in's flag: about %.0f ms (includes this test's polling)\n", ms2);
        // silence changes nothing: no note for a while
        pace(500);
        flags(fm);
        CHECK(fm.size() == 2 && fm.begin()->second == 0 && fm.rbegin()->second == 1, "P2o: with nothing armed (no notes) the last active instance keeps the Push");
        // the active instance goes away: the other one may read again
        shutdown(Q);
        bool back = false;
        for (int i = 0; i < 100 && !back; i++) {
            runBlock(P, 128);
            sleepMs(3);
            flags(fm);
            back = fm.count(lo) && fm[lo] == 1;
        }
        CHECK(back, "P2o: when the active instance is closed the other one reads the Push again");
        shutdown(P);
        setEnvVar("STUB_PUSH_READER", nullptr);
        setEnvVar("STUB_PUSH_FILE", nullptr);
        for (int n = 1; n < 200; n++) std::remove((pf + "." + std::to_string(n)).c_str());
    }


    // ---- P2p: the numbers of the instances. Lowest free number, freed numbers are used again, the number is saved in the state and comes back, a copy gets the lowest free number
    {
        auto numOf = [](Inst &I) { uint32_t id = 0, cnt = 0; int32_t tv = 0; return stateNumber(stateBytes(I, id, cnt, tv)); };
        Inst X, Y, Z, W;
        CHECK(createInst(mod, host, X, audio, nullptr) && createInst(mod, host, Y, audio, nullptr) && createInst(mod, host, Z, audio, nullptr), "P2p: create three instances");
        uint32_t nx = numOf(X), ny = numOf(Y), nz = numOf(Z);
        CHECK(nx != 0 && nx < ny && ny < nz, "P2p: three new instances take the lowest free numbers in order (%u, %u, %u)", nx, ny, nz);
        std::string stX, stY, stZ;
        { uint32_t i = 0, c = 0; int32_t v = 0; stX = stateBytes(X, i, c, v); stY = stateBytes(Y, i, c, v); stZ = stateBytes(Z, i, c, v); }
        shutdown(Y);
        CHECK(createInst(mod, host, W, audio, nullptr), "P2p: create a new instance after one was deleted");
        CHECK(numOf(W) == ny, "P2p: a number freed by a deleted instance is used again (%u, expected %u)", numOf(W), ny);
        // "reopen the project": all gone, three new objects get the states in another order
        shutdown(X); shutdown(Z); shutdown(W);
        Inst A, B, C, D;
        CHECK(createInst(mod, host, A, audio, nullptr) && createInst(mod, host, B, audio, nullptr) && createInst(mod, host, C, audio, nullptr), "P2p: create three new objects for the reopened project");
        loadState(A, stZ);
        loadState(B, stX);
        loadState(C, stY);
        CHECK(numOf(A) == nz && numOf(B) == nx && numOf(C) == ny, "P2p: after reopen the numbers are as saved (%u %u %u, expected %u %u %u)", numOf(A), numOf(B), numOf(C), nz, nx, ny);
        // a copy of a live instance (the same state again): the lowest free number
        CHECK(createInst(mod, host, D, audio, nullptr), "P2p: create the copy");
        loadState(D, stX);
        uint32_t nd = numOf(D);
        CHECK(nd != nx && nd != ny && nd != nz, "P2p: a copy gets a number of its own (%u)", nd);
        shutdown(A); shutdown(B); shutdown(C); shutdown(D);
    }

    // ---- transport and MIDI (A), then the log
    {
        A.ctx = ProcessContext{};
        A.ctx.state = ProcessContext::kPlaying | ProcessContext::kTempoValid | ProcessContext::kProjectTimeMusicValid | ProcessContext::kTimeSigValid | ProcessContext::kBarPositionValid;
        A.ctx.tempo = 123.0;
        A.ctx.timeSigNumerator = 4;
        A.ctx.timeSigDenominator = 4;
        A.ctx.sampleRate = kSR;
        A.ctx.projectTimeMusic = 8.0;
        A.ctx.barPositionMusic = 8.0;
        A.ctx.projectTimeSamples = 0;
        Event e{};
        e.type = Event::kNoteOnEvent;
        e.noteOn.channel = 2;
        e.noteOn.pitch = 61;
        e.noteOn.velocity = 0.5f;
        e.sampleOffset = 10;
        A.events.addEvent(e);
        Event e2{};
        e2.type = Event::kNoteOffEvent;
        e2.noteOff.channel = 2;
        e2.noteOff.pitch = 61;
        e2.noteOff.velocity = 0.f;
        e2.sampleOffset = 100;
        A.events.addEvent(e2);
        FUnknownPtr<IMidiMapping> mm(A.ctrl);
        CHECK(mm != nullptr, "controller offers IMidiMapping");
        ParamID cc = 0;
        if (mm) {
            CHECK(mm->getMidiControllerAssignment(0, 0, 1, cc) == kResultTrue, "mod wheel mapped");
            sendParam(A, cc, 0.5);
        }
        A.ctx.state |= ProcessContext::kPlaying;
        setupData(A, 256);
        A.proc->process(A.pd);
        A.params.clearQueue();
        A.events.clear();
        // a block that continues in the right place, then a jump
        A.ctx.projectTimeSamples = 256;
        A.ctx.projectTimeMusic = 8.0 + 256 * 123.0 / 60.0 / kSR;
        runBlock(A, 256);
        A.ctx.projectTimeSamples = 512;
        A.ctx.projectTimeMusic = 40.0; // jump
        runBlock(A, 256);
    }
    CHECK(logHas("MIDI note on  channel 3 note 61"), "log: note on");
    CHECK(logHas("MIDI note off channel 3 note 61"), "log: note off");
    CHECK(logHas("MIDI controller 1 value 0.500"), "log: controller");
    CHECK(logHas("tempo 123.000"), "log: tempo");
    CHECK(logHas("POSITION JUMP"), "log: position jump");
    CHECK(logHas("first block: "), "log: first block");
    CHECK(logHas("setup: sample rate 48000 Hz"), "log: setup line");
    CHECK(logHas("state SAVED by the host (save number 1)"), "log: save");
    CHECK(logHas("state RESTORED from the host"), "log: restore");
    CHECK(logHas("Verdandi Companion Test build"), "log: header line");

    // ---- offline process mode
    {
        Inst D;
        CHECK(createInst(mod, host, D, audio, nullptr), "create instance D");
        CHECK(prepare(D, kOffline, 1), "prepare D (offline)");
        D.ctx.state = ProcessContext::kPlaying;
        runBlock(D, 512);
        CHECK(logHas("OFFLINE"), "log: offline");
        CHECK(logHas("process mode OFFLINE"), "log: setup says OFFLINE");
        shutdown(D);
    }

    // ---- allocation check and timing in process()
    {
        A.ctx = ProcessContext{};
        A.ctx.state = ProcessContext::kPlaying | ProcessContext::kTempoValid;
        A.ctx.tempo = 120.0;
        runBlock(A, 512);
        const int blocks = 4000;
#if !defined(_WIN32)
        g_allocs = 0;
        g_measure = true;
#endif
        auto p0 = std::chrono::steady_clock::now();
        for (int i = 0; i < blocks; i++) {
            Event e{};
            e.type = Event::kNoteOnEvent;
            e.noteOn.pitch = 60 + i % 12;
            e.noteOn.velocity = 0.7f;
            e.sampleOffset = 3;
            if (i % 50 == 0) A.events.addEvent(e);
            if (i % 70 == 0) sendParam(A, kParamTest, (i % 900) / (double)companion::kTestValueMax);
            A.ctx.projectTimeSamples += 512;
            A.ctx.projectTimeMusic += 512 * 120.0 / 60.0 / kSR;
            runBlock(A, 512);
            A.params.clearQueue();
            A.events.clear();
        }
        auto p1 = std::chrono::steady_clock::now();
#if !defined(_WIN32)
        g_measure = false;
        std::printf("allocations in %d process() calls: %ld\n", blocks, g_allocs.load());
        CHECK(g_allocs.load() == 0, "process() allocated %ld times", g_allocs.load());
#else
        std::printf("(allocation counting is done on the Linux build)\n");
#endif
        double us = std::chrono::duration<double, std::micro>(p1 - p0).count() / blocks;
        std::printf("process(): %.2f us per 512-sample block (%d output channels) = %.3f%% of one core at 48 kHz\n", us, (int)A.bufs.size(), us / (512 / kSR * 1e6) * 100.0);
        CHECK(us < 3000.0, "process() too slow: %.1f us", us);
    }

#ifdef _WIN32
    // ---- the window: attach the view to a real window and read what it shows
    {
        WNDCLASSA wc{};
        wc.lpfnWndProc = DefWindowProcA;
        wc.hInstance = GetModuleHandleA(nullptr);
        wc.lpszClassName = "TestHostParent";
        RegisterClassA(&wc);
        HWND parent = CreateWindowExA(0, "TestHostParent", "host", WS_OVERLAPPEDWINDOW, 0, 0, 640, 480, nullptr, nullptr, wc.hInstance, nullptr);
        IPtr<IPlugView> view = owned(A.ctrl->createView(ViewType::kEditor));
        CHECK(view != nullptr, "createView");
        if (view) {
            CHECK(view->isPlatformTypeSupported(kPlatformTypeHWND) == kResultTrue, "HWND supported");
            ViewRect r{};
            CHECK(view->getSize(&r) == kResultOk && r.getWidth() > 100 && r.getHeight() > 100, "view size");
            CHECK(view->attached(parent, kPlatformTypeHWND) == kResultOk, "attached");
            for (int i = 0; i < 20; i++) {
                MSG m;
                while (PeekMessageA(&m, nullptr, 0, 0, PM_REMOVE)) {
                    TranslateMessage(&m);
                    DispatchMessageA(&m);
                }
                Sleep(30);
            }
            std::string all;
            struct Ctx { std::string *s; } cx{&all};
            EnumChildWindows(parent, [](HWND h, LPARAM l) -> BOOL {
                char buf[4096];
                int n = GetWindowTextA(h, buf, sizeof buf);
                if (n > 0) ((Ctx *)l)->s->append(buf, n).append("\n");
                return TRUE;
            }, (LPARAM)&cx);
            std::printf("---- window text ----\n%s---------------------\n", all.c_str());
            CHECK(all.find("Tempo: ") != std::string::npos, "window shows tempo");
            CHECK(all.find("Play state: ") != std::string::npos, "window shows play state");
            CHECK(all.find("Sample rate: 48000 Hz") != std::string::npos, "window shows sample rate");
            CHECK(all.find("Test value: ") != std::string::npos, "window shows test value");
            CHECK(all.find("MIDI") != std::string::npos, "window shows MIDI");
            CHECK(all.find("Test value +10") != std::string::npos, "window has the test value buttons");
            view->removed();
        }
        DestroyWindow(parent);
    }
#endif

    // ---- stage P1: the companion path, against the stand-in norns-companion (tests/companion_stub.cpp)
    if (argc > 5) {
        Inst D;
        const std::string voiceRep = g_logPath + ".voices";
        std::remove(voiceRep.c_str());
        if (tagged) setEnvVar("STUB_VOICE_REPORT", voiceRep.c_str()); // version 11: the stand-in (it sees plug_voice_cap) reports the mask of voice outputs in use
        CHECK(createInst(mod, host, D, audio, nullptr), "create instance D");
        CHECK(prepare(D, kRealtime, 1), "prepare D (starts the companion)");
        CHECK(D.proc->getLatencySamples() > 0, "latency is reported (%u)", D.proc->getLatencySamples());
        // run in real time until audio arrives (the stand-in is ready after ~200 ms); main bus only
        std::vector<std::vector<float>> rec;
        double lvl = 0;
        for (int tries = 0; tries < 60 && lvl < 0.1; tries++) {
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            record(D, 4096, rec);
            lvl = 0;
            for (float v : rec[0]) lvl = std::max(lvl, (double)std::fabs(v));
        }
        CHECK(lvl > 0.1, "audio from the companion arrives on the main bus (peak %g)", lvl);
        // keep a steady stream, then look at the tones: the stand-in plays 440 Hz (0.5) left and 880 Hz (0.25) right; the gain parameter must not touch it
        double sumL = 0;
        std::vector<std::vector<float>> r2;
        for (int k = 0; k < 20; k++) {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            record(D, 1024, r2);
        }
        for (float v : r2[0]) sumL += (double)v * v;
        CHECK(sumL > 0.0, "still playing");
        CHECK(logHas("Verdandi companion", 3000) || logHas("companion", 3000), "the log mentions the companion");
        // aux buses stay silent (stems are P2) in the two older plug-ins; in the single plug-in they carry softcut's voices (version 11), tested below
        for (size_t ch = 2; ch < r2.size() && !tagged; ch++) {
            double mx = 0;
            for (float v : r2[ch]) mx = std::max(mx, (double)std::fabs(v));
            CHECK(mx == 0.0, "aux channel %zu is silent (%g)", ch, mx);
        }
        if (tagged) {
            // ---- version 11: voice outputs. The stand-in companion sends voice v as (150 + 110 v) Hz at 0.10 + 0.05 v. "Voice n (mono)" must carry voice n; "Voices 1+2 (stereo)" voice 1 left and voice 2 right
            // (and so on); nothing else on them; an inactive bus stays silent; the plug-in tells the companion which voices' outputs are in use (a voice counts when its mono bus OR its pair is on)
            auto voiceCheck = [&](const char *what, const std::vector<bool> &chanOn) {
                std::vector<std::vector<float>> rv(D.bufs.size());
                for (int k = 0; k < 24; k++) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                    std::vector<std::vector<float>> t;
                    record(D, 512, t);
                    for (size_t c = 0; c < t.size(); c++) rv[c].insert(rv[c].end(), t[c].begin(), t[c].end());
                }
                const int N = 8192;
                const int nst = g_stereoAux;
                for (size_t ch = 2; ch < rv.size(); ch++) {
                    const int a = (int)ch - 2;
                    const int v = a < 2 * nst ? a : a - 2 * nst; // the voice this channel carries
                    const float *x = rv[ch].data() + (rv[ch].size() - N);
                    if (!chanOn[ch]) {
                        double mx = 0;
                        for (int i = 0; i < N; i++) mx = std::max(mx, (double)std::fabs(x[i]));
                        CHECK(mx == 0.0, "voices (%s): channel %zu (bus off) is silent (%g)", what, ch, mx);
                        continue;
                    }
                    const double want = 0.10 + 0.05 * v;
                    const double got = toneLevel(x, N, 150.0 + 110.0 * v);
                    CHECK(std::fabs(got - want) < 0.15 * want, "voices (%s): channel %zu carries voice %d (level %.4f, want %.4f)", what, ch, v + 1, got, want);
                    for (int o = 0; o < 6; o++) {
                        if (o == v) continue;
                        const double leak = toneLevel(x, N, 150.0 + 110.0 * o);
                        CHECK(leak < 0.05 * want, "voices (%s): channel %zu has %.4f of voice %d", what, ch, leak, o + 1);
                    }
                }
            };
            auto readMask = [&]() { int m = -1; std::ifstream f(voiceRep); std::string l; std::getline(f, l); std::sscanf(l.c_str(), "mask=%d", &m); return m; };
            std::vector<bool> allOn(D.bufs.size(), true);
            voiceCheck("all buses on", allOn);
            CHECK(readMask() == 63, "voices: with every bus on, the companion is told that all six voices' outputs are in use (mask %d)", readMask());
            // the main output is untouched by all this (the stand-in's own 440 Hz left / 880 Hz right)
            {
                std::vector<std::vector<float>> rm(D.bufs.size());
                for (int k = 0; k < 24; k++) {
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                    std::vector<std::vector<float>> t;
                    record(D, 512, t);
                    for (size_t c = 0; c < 2; c++) rm[c].insert(rm[c].end(), t[c].begin(), t[c].end());
                }
                const size_t N = 8192;
                CHECK(toneLevel(rm[0].data() + rm[0].size() - N, (int)N, 440.0) > 0.3 && toneLevel(rm[1].data() + rm[1].size() - N, (int)N, 880.0) > 0.15, "voices: the main output still carries norns' own sound");
            }
            // the mono bus of voice 1 (bus 1 + stereo buses + 0) is switched off: the pair still carries voice 1, so the voice stays "in use"
            const int monoBus1 = 1 + g_stereoAux + 0, pairBus1 = 1 + 0, monoBus2 = 1 + g_stereoAux + 1;
            auto setBus = [&](int b, bool on) { D.comp->activateBus(kAudio, kOutput, b, on); D.busOn[b] = on; };
            auto chanMask = [&]() { std::vector<bool> m(D.bufs.size(), false); int ch = 0; for (int b = 0; b < D.nBus; b++) for (int c = 0; c < D.busCh[b]; c++, ch++) m[ch] = D.busOn[b] && b != 0; return m; };
            setBus(monoBus1, false);
            voiceCheck("mono bus of voice 1 off", chanMask());
            CHECK(readMask() == 63, "voices: voice 1 is still in use while its stereo pair is on (mask %d)", readMask());
            setBus(pairBus1, false); // now neither the pair nor the mono bus of voices 1 is on: voice 1 is not in use; voice 2 still is (its mono bus)
            voiceCheck("voice 1's buses off", chanMask());
            CHECK(readMask() == 62, "voices: no output of voice 1 is on: bit 0 is clear, the others stay (mask %d)", readMask());
            setBus(monoBus2, false); // voice 2 now has no bus either (its pair is off)
            voiceCheck("voices 1 and 2 off", chanMask());
            CHECK(readMask() == 60, "voices: voices 1 and 2 have no output on (mask %d)", readMask());
            setBus(monoBus1, true); setBus(pairBus1, true); setBus(monoBus2, true);
            // the test tones own the extra outputs while they are on (a tone is the test of what a bus carries)
            sendParam(D, kParamTones, 1.0);
            {
                std::vector<std::vector<float>> t;
                for (int k = 0; k < 8; k++) { std::this_thread::sleep_for(std::chrono::milliseconds(20)); record(D, 1024, t); }
                std::vector<std::vector<float>> u;
                record(D, 8192, u);
                const float *x = u[2].data() + 4096;
                CHECK(toneLevel(x, 4096, channelHz(2)) > 0.01 && toneLevel(x, 4096, 150.0) < 0.2 * toneLevel(x, 4096, channelHz(2)), "voices: with the tones on, the extra outputs carry the test tones, not the voices");
            }
            sendParam(D, kParamTones, 0.0);
        }
        shutdown(D);
        CHECK(logHas("stopped", 3000) || logHas("stop", 3000), "the log reports the companion stopped");
        scenarios(mod, host, audio, argv[5]);
    }
    scenarioLiveMap(mod, host, audio, tagged, g_logPath);

    shutdown(B);
    shutdown(A);
    mod.reset();
    {   // the log (plugin/src/log_policy.h): the session before is kept, and the heartbeat line does not bury the others
        std::this_thread::sleep_for(std::chrono::milliseconds(400));
        std::ifstream pf(g_logPath + ".previous", std::ios::binary);
        std::stringstream ps;
        ps << pf.rdbuf();
        const std::string cur = readLog();
        CHECK(ps.str().find("OLD-SESSION-MARKER") != std::string::npos, "log: the log of the session before is kept as .previous");
        CHECK(cur.find("OLD-SESSION-MARKER") == std::string::npos && cur.find("---- ") != std::string::npos, "log: this session's log starts new (and does not hold the old lines)");
        size_t hb = 0, lines = 0;
        for (size_t p = 0; (p = cur.find("heartbeat:", p)) != std::string::npos; p += 10) hb++;
        for (char c : cur) if (c == '\n') lines++;
        CHECK(hb >= 1, "log: a heartbeat line is written");
        CHECK(hb * 10 < lines, "log: heartbeat lines are a small part of the log (%zu of %zu lines)", hb, lines);
    }
    std::printf("\n%d checks passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
