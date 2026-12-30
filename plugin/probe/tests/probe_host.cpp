// Test host of Verdandi Probe Params: loads the built module like a DAW would, with a host that RECORDS what the plug-in tells it, and checks:
// 128 parameters with the right names, ids and flags; the three "Name next slot" methods (what they tell the host, on which thread, when); reset; the same-name pair; the touch
// (begin/perform/end); the saved state (names and values survive a new instance; the announce at load); the audio pass-through. Linux and Windows.
//   probe_test_host <module.vst3> <units 0|1> <log file>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <tuple>
#include <vector>

#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivsteditcontroller.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstunits.h"
#include "public.sdk/source/common/memorystream.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"
#include "public.sdk/source/vst/hosting/parameterchanges.h"

#include "probe_model.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

static int g_fail = 0, g_ok = 0;
#define CHECK(c, msg) do { if (c) { g_ok++; } else { g_fail++; std::printf("FAIL: %s (line %d)\n", msg, __LINE__); } } while (0)

struct Call { int kind; uint32_t a; double v; std::thread::id tid; }; // kind 1 restart(flags=a), 2 begin(id=a), 3 perform(id=a, v), 4 end(id=a)
struct Handler : IComponentHandler {
    std::vector<Call> calls;
    tresult PLUGIN_API beginEdit(ParamID id) override { calls.push_back({2, id, 0, std::this_thread::get_id()}); return kResultOk; }
    tresult PLUGIN_API performEdit(ParamID id, ParamValue v) override { calls.push_back({3, id, v, std::this_thread::get_id()}); return kResultOk; }
    tresult PLUGIN_API endEdit(ParamID id) override { calls.push_back({4, id, 0, std::this_thread::get_id()}); return kResultOk; }
    tresult PLUGIN_API restartComponent(int32 flags) override { calls.push_back({1, (uint32_t)flags, 0, std::this_thread::get_id()}); return kResultOk; }
    tresult PLUGIN_API queryInterface(const TUID iid, void **obj) override {
        if (FUnknownPrivate::iidEqual(iid, IComponentHandler::iid) || FUnknownPrivate::iidEqual(iid, FUnknown::iid)) { *obj = this; return kResultOk; }
        *obj = nullptr;
        return kNoInterface;
    }
    uint32 PLUGIN_API addRef() override { return 1; }
    uint32 PLUGIN_API release() override { return 1; }
    int count(int kind) const { int n = 0; for (auto &c : calls) n += c.kind == kind; return n; }
    int restarts(uint32_t flag) const { int n = 0; for (auto &c : calls) n += (c.kind == 1 && c.a == flag); return n; }
};

struct Inst {
    IPtr<IComponent> comp;
    IPtr<IEditController> ctrl;
    FUnknownPtr<IAudioProcessor> proc;
    Handler handler;
};

static bool create(const VST3::Hosting::Module::Ptr &mod, HostApplication &host, const VST3::Hosting::ClassInfo &ci, Inst &I) {
    I.comp = mod->getFactory().createInstance<IComponent>(ci.ID());
    if (!I.comp || I.comp->initialize(&host) != kResultOk) return false;
    I.proc = I.comp;
    TUID cid;
    if (I.comp->getControllerClassId(cid) != kResultTrue) return false;
    I.ctrl = mod->getFactory().createInstance<IEditController>(VST3::UID::fromTUID(cid));
    if (!I.ctrl || I.ctrl->initialize(&host) != kResultOk) return false;
    I.ctrl->setComponentHandler(&I.handler);
    FUnknownPtr<IConnectionPoint> a(I.comp), b(I.ctrl);
    if (a && b) { a->connect(b); b->connect(a); }
    return true;
}

static void cmd(HostApplication &host, Inst &I, int c, int ms = 0) {
    IMessage *m = nullptr;
    TUID id;
    std::memcpy(id, IMessage::iid, sizeof(TUID));
    host.createInstance(id, id, (void **)&m);
    m->setMessageID("probe.cmd");
    m->getAttributes()->setInt("cmd", c);
    m->getAttributes()->setInt("ms", ms);
    FUnknownPtr<IConnectionPoint> cp(I.ctrl);
    cp->notify(m);
    m->release();
}
static std::string titleOf(Inst &I, int idx) {
    ParameterInfo pi{};
    I.ctrl->getParameterInfo(idx, pi);
    char8 buf[160];
    UString128(pi.title).toAscii(buf, 160);
    return buf;
}
static void readAllParams(Inst &I) { ParameterInfo pi{}; for (int i = 0; i < I.ctrl->getParameterCount(); i++) I.ctrl->getParameterInfo(i, pi); }

int main(int argc, char **argv) {
    if (argc < 4) { std::printf("usage: probe_test_host <module> <units 0|1> <log>\n"); return 2; }
    const bool units = std::atoi(argv[2]) != 0;
    std::remove(argv[3]);
    std::remove((std::string(argv[3]) + ".previous").c_str());
#ifdef _WIN32
    _putenv_s("PROBE_LOG", argv[3]);
#else
    setenv("PROBE_LOG", argv[3], 1);
#endif
    std::string err;
    auto mod = VST3::Hosting::Module::create(argv[1], err);
    if (!mod) { std::printf("cannot load %s: %s\n", argv[1], err.c_str()); return 2; }
    HostApplication host;
    const VST3::Hosting::ClassInfo *audio = nullptr;
    auto factory = mod->getFactory();
    const auto classes = factory.classInfos();
    for (auto &ci : classes) if (ci.category() == kVstAudioEffectClass) audio = &ci;
    CHECK(classes.size() == 2, "the module has two classes (processor, controller)");
    CHECK(audio && audio->name() == (units ? "Verdandi Probe Params Units" : "Verdandi Probe Params"), "class name");
    CHECK(audio && audio->subCategories().size() == 1 && audio->subCategories()[0] == "Fx", "category Fx");
    if (!audio) return 2;
    const auto mainTid = std::this_thread::get_id();

    // ---- 1: 128 parameters, ids, names, flags
    Inst A;
    CHECK(create(mod, host, *audio, A), "instance A created");
    CHECK(A.ctrl->getParameterCount() == 128, "128 host parameters (none hidden, none extra)");
    bool names = true, flags = true, ids = true;
    for (int i = 0; i < 128; i++) {
        ParameterInfo pi{};
        A.ctrl->getParameterInfo(i, pi);
        char b[32]; std::snprintf(b, sizeof b, "Slot %03d", i + 1);
        names = names && titleOf(A, i) == b;
        flags = flags && (pi.flags & ParameterInfo::kCanAutomate) && !(pi.flags & ParameterInfo::kIsHidden);
        ids = ids && pi.id == (ParamID)(1 + i);
    }
    CHECK(names, "titles are 'Slot 001' .. 'Slot 128'");
    CHECK(flags, "every slot can be automated and none is hidden");
    CHECK(ids, "ids are 1 .. 128 in order");
    FUnknownPtr<IUnitInfo> ui(A.ctrl);
    if (units) { CHECK(ui && ui->getUnitCount() == 8, "units variant: 8 units"); ParameterInfo pi{}; A.ctrl->getParameterInfo(40, pi); CHECK(pi.unitId == 3, "slot 041 is in unit 3"); }
    else CHECK(!ui || ui->getUnitCount() == 0, "flat variant: no units");

    // ---- 2: method A: titles flag, once, on the calling thread, the title is there
    cmd(host, A, 1);
    CHECK(titleOf(A, 0) == "reverb level", "A renames slot 001 to 'reverb level'");
    CHECK(A.handler.count(1) == 1 && A.handler.restarts(kParamTitlesChanged) == 1, "A: exactly one restartComponent(kParamTitlesChanged)");
    CHECK(A.handler.calls.back().tid == mainTid, "A: called on the calling (main) thread");
    cmd(host, A, 8, 5000);
    CHECK(A.handler.count(1) == 1, "A: nothing more is announced later");
    cmd(host, A, 1);
    CHECK(titleOf(A, 1) == "LEVELS output", "A: second press names slot 002");

    // ---- 3: method B: titles flag now, again at 0.3 s and 1 s
    size_t before = A.handler.calls.size();
    cmd(host, A, 2);
    CHECK(titleOf(A, 2) == "tape speed", "B names slot 003");
    CHECK(A.handler.calls.size() == before + 1 && A.handler.calls.back().a == (uint32_t)kParamTitlesChanged, "B: one titles flag at once");
    cmd(host, A, 8, 100);
    CHECK(A.handler.calls.size() == before + 1, "B: nothing at 0.1 s");
    cmd(host, A, 8, 250);
    CHECK(A.handler.calls.size() == before + 2, "B: the second announce after 0.3 s");
    cmd(host, A, 8, 800);
    CHECK(A.handler.calls.size() == before + 3 && A.handler.restarts(kParamTitlesChanged) == 5, "B: the third announce after 1 s (five titles flags in all so far)");
    bool allMain = true; for (auto &c : A.handler.calls) allMain = allMain && c.tid == mainTid;
    CHECK(allMain, "every call to the host came from the calling thread");

    // ---- 4: method C: the reload flag, and no titles flag
    int titlesBefore = A.handler.restarts(kParamTitlesChanged);
    cmd(host, A, 3);
    CHECK(titleOf(A, 3) == "delay feedback", "C names slot 004");
    CHECK(A.handler.restarts(kReloadComponent) == 1 && A.handler.restarts(kParamTitlesChanged) == titlesBefore, "C: kReloadComponent only");

    // ---- 5: the same-name pair and the reset (the reset uses the method used last: C)
    cmd(host, A, 5);
    CHECK(titleOf(A, 9) == "level" && titleOf(A, 10) == "level", "slots 010 and 011 are both 'level'");
    ParameterInfo p9{}, p10{};
    A.ctrl->getParameterInfo(9, p9); A.ctrl->getParameterInfo(10, p10);
    CHECK(p9.id != p10.id, "...with different ids");
    cmd(host, A, 4);
    bool back = true; for (int i = 0; i < 128; i++) { char b[32]; std::snprintf(b, sizeof b, "Slot %03d", i + 1); back = back && titleOf(A, i) == b; }
    CHECK(back, "reset: all 128 names are back");
    CHECK(A.handler.restarts(kReloadComponent) >= 3, "reset announced with the method last used (C)");
    // the whole list again: realistic names, long names, slash and colon names, then the generated ones
    for (int i = 0; i < 60; i++) cmd(host, A, 1);
    CHECK(titleOf(A, 7) == "SOFTCUT voice outputs" && titleOf(A, 24) == "softcut: rec level 1" && titleOf(A, 59) == "norns param 060", "naming goes on through the fixed list and then generated names");
    CHECK(titleOf(A, 27) == "LEVELS: monitor and input mix" && titleOf(A, 27).size() >= 28, "a long name (about 30 characters) is whole");
    CHECK(titleOf(A, 26).find('/') != std::string::npos && titleOf(A, 24).find(':') != std::string::npos, "names with a slash and a colon are whole");
    CHECK(titleOf(A, 127) == "Slot 128", "slot 128 is still unnamed");
    cmd(host, A, 4); // back to Slot nnn for the next steps
    CHECK(titleOf(A, 59) == "Slot 060", "reset again");

    // ---- 6: touch: begin, 40 performEdit, end, same thread, values in 0..1
    size_t c0 = A.handler.calls.size();
    cmd(host, A, 6);
    for (int i = 0; i < 60; i++) cmd(host, A, 8, 50);
    int nb = 0, np = 0, ne = 0; bool inRange = true, sameId = true, tidOk = true;
    for (size_t i = c0; i < A.handler.calls.size(); i++) {
        auto &c = A.handler.calls[i];
        if (c.kind == 2) nb++; else if (c.kind == 3) { np++; inRange = inRange && c.v >= 0 && c.v <= 1; sameId = sameId && c.a == 77; } else if (c.kind == 4) ne++;
        tidOk = tidOk && c.tid == mainTid;
    }
    CHECK(nb == 1 && np == 40 && ne == 1, "touch: one beginEdit, 40 performEdit, one endEdit");
    CHECK(inRange && sameId && tidOk, "touch: slot 077 (id 77), values in 0..1, main thread");
    CHECK(A.handler.calls[c0].kind == 2 && A.handler.calls.back().kind == 4, "touch: begin first, end last");

    // ---- 6b: touch next / previous: 1, 2, 3 ... (wrapping), not while one is still moving
    {
        auto touchOnce = [&](int c) {
            size_t k0 = A.handler.calls.size();
            cmd(host, A, c);
            for (int i = 0; i < 40; i++) cmd(host, A, 8, 50);
            uint32_t id = 0; int bb = 0, pp = 0, ee = 0;
            for (size_t i = k0; i < A.handler.calls.size(); i++) { auto &q = A.handler.calls[i]; if (q.kind == 2) { bb++; id = q.a; } if (q.kind == 3) pp++; if (q.kind == 4) ee++; }
            return std::make_tuple(id, bb, pp, ee);
        };
        auto t1 = touchOnce(9), t2 = touchOnce(9), t3 = touchOnce(9);
        // lastTouched_ was slot 077 (id 77) from step 6, so 'next' goes to 78, 79, 80
        CHECK(std::get<0>(t1) == 78 && std::get<0>(t2) == 79 && std::get<0>(t3) == 80, "next: 78, 79, 80 after slot 077");
        CHECK(std::get<1>(t1) == 1 && std::get<2>(t1) == 20 && std::get<3>(t1) == 1, "next: one begin, 20 perform, one end");
        auto p1 = touchOnce(10), p2 = touchOnce(10);
        CHECK(std::get<0>(p1) == 79 && std::get<0>(p2) == 78, "previous: 79, 78");
        // pressed again while moving: ignored
        size_t k1 = A.handler.calls.size();
        cmd(host, A, 9); cmd(host, A, 9);
        for (int i = 0; i < 40; i++) cmd(host, A, 8, 50);
        int bb = 0; for (size_t i = k1; i < A.handler.calls.size(); i++) bb += A.handler.calls[i].kind == 2;
        CHECK(bb == 1, "a second press while the first touch moves is ignored");
        // wrap: the first touched slot was 077, so walk to 128 and round to 1 is long; the cursor is tested through previous from slot 1 in a new instance
        Inst W; create(mod, host, *audio, W);
        size_t w0 = 0;
        cmd(host, W, 10);
        for (int i = 0; i < 40; i++) cmd(host, W, 8, 50);
        CHECK(W.handler.calls.size() > w0 && W.handler.calls[0].kind == 2 && W.handler.calls[0].a == 128, "previous as the first touch goes to slot 128");
        cmd(host, W, 9);
        for (int i = 0; i < 40; i++) cmd(host, W, 8, 50);
        uint32_t nextId = 0; for (auto &q : W.handler.calls) if (q.kind == 2) nextId = q.a;
        CHECK(nextId == 1, "next after slot 128 wraps to slot 1");
    }

    // ---- 6c: name 16 slots in one go: one announce at the end; then rename the touched slots
    {
        Inst N; create(mod, host, *audio, N);
        cmd(host, N, 11);
        CHECK(titleOf(N, 0) == "reverb level" && titleOf(N, 15) == "MOD depth" && titleOf(N, 16) == "Slot 017", "16 slots named in one go (001-016), 017 not");
        CHECK(N.handler.count(1) == 1 && N.handler.restarts(kParamTitlesChanged) == 1, "...with exactly one announce, the titles flag");
        cmd(host, N, 11);
        CHECK(titleOf(N, 16) == "MOD rate" && titleOf(N, 31) == "compressor: threshold level" && N.handler.count(1) == 2, "the next 16 follow (017-032), one more announce");
        for (int i = 0; i < 6; i++) cmd(host, N, 11); // up to 128: the last press names the rest
        CHECK(N.ctrl->getParameterCount() == 128 && titleOf(N, 127) == "norns param 128", "all 128 can be named");
        cmd(host, N, 4);
        size_t before = N.handler.calls.size();
        cmd(host, N, 12);
        CHECK(N.handler.calls.size() == before && titleOf(N, 0) == "Slot 001", "rename-touched with nothing touched: nothing happens");
        cmd(host, N, 9); for (int i = 0; i < 40; i++) cmd(host, N, 8, 50); // slot 1
        cmd(host, N, 9); for (int i = 0; i < 40; i++) cmd(host, N, 8, 50); // slot 2
        cmd(host, N, 11);                                                   // 16 names, slots 001..016
        size_t b2 = N.handler.calls.size();
        cmd(host, N, 12);
        CHECK(titleOf(N, 0) == "reverb level v2" && titleOf(N, 1) == "LEVELS output v2" && titleOf(N, 2) == "tape speed", "touched slots 001, 002 got ' v2', 003 did not");
        CHECK(N.handler.calls.size() == b2 + 1 && N.handler.calls.back().a == (uint32_t)kParamTitlesChanged, "...announced once with the titles flag");
        cmd(host, N, 12);
        CHECK(titleOf(N, 0) == "reverb level v3", "a second press makes ' v3'");
        CHECK(titleOf(N, 0).size() < 128, "title length ok");
        MemoryStream stN; N.comp->getState(&stN);
        Inst N2; create(mod, host, *audio, N2);
        int64 pq; stN.seek(0, IBStream::kIBSeekSet, &pq); N2.comp->setState(&stN); stN.seek(0, IBStream::kIBSeekSet, &pq); N2.ctrl->setComponentState(&stN);
        CHECK(titleOf(N2, 0) == "reverb level v3" && titleOf(N2, 20) == "Slot 021", "renamed names are in the saved state");
    }

    // ---- 7: the log says whether the host read the list again after an announce
    cmd(host, A, 1);
    readAllParams(A);
    cmd(host, A, 8, 100);
    cmd(host, A, 1);
    cmd(host, A, 8, 3500);

    // ---- 8: the audio goes through; a parameter change reaches the saved state
    {
        const int N = 64;
        std::vector<float> inL(N), inR(N), outL(N), outR(N);
        for (int i = 0; i < N; i++) { inL[i] = i / 100.f; inR[i] = -i / 100.f; }
        SpeakerArrangement stereo = SpeakerArr::kStereo;
        CHECK(A.proc->setBusArrangements(&stereo, 1, &stereo, 1) == kResultTrue, "stereo in, stereo out accepted");
        SpeakerArrangement mono = SpeakerArr::kMono;
        CHECK(A.proc->setBusArrangements(&mono, 1, &stereo, 1) != kResultTrue, "mono in is refused");
        A.proc->setBusArrangements(&stereo, 1, &stereo, 1);
        A.comp->activateBus(kAudio, kInput, 0, true);
        A.comp->activateBus(kAudio, kOutput, 0, true);
        ProcessSetup ps{kRealtime, kSample32, N, 48000.0};
        A.proc->setupProcessing(ps);
        A.comp->setActive(true);
        A.proc->setProcessing(true);
        float *ip[2] = {inL.data(), inR.data()}, *op[2] = {outL.data(), outR.data()};
        AudioBusBuffers ib{}, ob{};
        ib.numChannels = 2; ib.channelBuffers32 = ip; ob.numChannels = 2; ob.channelBuffers32 = op;
        ParameterChanges pc(4);
        int32 qi = 0;
        pc.addParameterData(78, qi)->addPoint(0, 0.25, qi); // slot 078
        ProcessData pd{};
        pd.processMode = kRealtime; pd.symbolicSampleSize = kSample32; pd.numSamples = N; pd.numInputs = 1; pd.numOutputs = 1; pd.inputs = &ib; pd.outputs = &ob; pd.inputParameterChanges = &pc;
        CHECK(A.proc->process(pd) == kResultOk, "process ok");
        CHECK(outL == inL && outR == inR, "the audio passes through unchanged");
        A.proc->setProcessing(false);
        A.comp->setActive(false);
    }

    // ---- 9: the state: a new instance gets the names, the values, the switch
    MemoryStream st;
    CHECK(A.comp->getState(&st) == kResultOk && st.getSize() > 128 * 8, "getState writes the names and values");
    Inst B;
    CHECK(create(mod, host, *audio, B), "instance B created");
    int64 pos;
    st.seek(0, IBStream::kIBSeekSet, &pos);
    CHECK(B.comp->setState(&st) == kResultOk, "processor setState");
    st.seek(0, IBStream::kIBSeekSet, &pos);
    size_t b0 = B.handler.calls.size();
    CHECK(B.ctrl->setComponentState(&st) == kResultOk, "controller setComponentState");
    bool same = true; for (int i = 0; i < 128; i++) same = same && titleOf(A, i) == titleOf(B, i);
    CHECK(same, "all 128 names came back in the new instance");
    CHECK(titleOf(B, 0) == "reverb level" && titleOf(B, 1) == "LEVELS output", "names survived");
    CHECK(std::fabs(B.ctrl->getParamNormalized(78) - 0.25) < 1e-9, "slot 078 value 0.25 survived");
    CHECK(B.handler.calls.size() == b0, "no announce inside setComponentState (a host may ignore it there)");
    cmd(host, B, 8, 200);
    CHECK(B.handler.calls.size() == b0 + 1 && B.handler.calls.back().a == (uint32_t)kParamTitlesChanged, "at load (ON): one announce after 0.15 s");
    cmd(host, B, 8, 600);
    CHECK(B.handler.calls.size() == b0 + 2, "at load (ON): a second after 0.7 s");
    cmd(host, B, 7); // switch OFF
    MemoryStream st3;
    B.comp->getState(&st3);
    Inst C;
    create(mod, host, *audio, C);
    st3.seek(0, IBStream::kIBSeekSet, &pos);
    C.comp->setState(&st3);
    st3.seek(0, IBStream::kIBSeekSet, &pos);
    C.ctrl->setComponentState(&st3);
    cmd(host, C, 8, 2000);
    CHECK(C.handler.calls.empty(), "at load OFF: nothing is announced");
    MemoryStream junk; const char jb[] = "not a probe state"; int32 w = 0; junk.write((void *)jb, (int32)sizeof jb, &w); junk.seek(0, IBStream::kIBSeekSet, &pos);
    Inst D; create(mod, host, *audio, D);
    CHECK(D.comp->setState(&junk) == kResultOk && D.ctrl->getParameterCount() == 128, "a state that is not ours is ignored");

    // ---- the log
    FILE *f = std::fopen(argv[3], "rb");
    std::string log;
    if (f) { char buf[4096]; size_t n; while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) log.append(buf, n); std::fclose(f); }
    CHECK(log.find("announce #1 (method A)") != std::string::npos, "the log has the announces");
    CHECK(log.find("the host read the parameter list again") != std::string::npos, "the log says when the host read the list again");
    CHECK(log.find("did NOT read") != std::string::npos, "...and when it did not");

    std::printf("%s: %d checks passed, %d failed\n", argv[1], g_ok, g_fail);
    return g_fail ? 1 : 0;
}
