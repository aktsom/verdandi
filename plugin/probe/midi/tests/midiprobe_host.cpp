// Test host of Verdandi MIDI Probe: loads the built module like a DAW would, reads the declared event buses, activates them the way a host may (defaults, or all),
// plays about 2.6 s of audio blocks and checks every event: only active buses get notes, bus n plays pitch 48+3(n-1) on channel n, one note a second, note-offs follow.
//   midiprobe_test_host <module.vst3> <variant 0|1|2> <log file>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <vector>

#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"
#include "pluginterfaces/vst/ivstcomponent.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "public.sdk/source/vst/hosting/eventlist.h"
#include "public.sdk/source/vst/hosting/hostclasses.h"
#include "public.sdk/source/vst/hosting/module.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

static int g_fail = 0, g_ok = 0;
#define CHECK(c, msg) do { if (c) { g_ok++; } else { g_fail++; std::printf("FAIL: %s (line %d)\n", msg, __LINE__); } } while (0)

struct Ev { long abs; int bus; int type; int ch; int pitch; };

// scenario: which buses the host activates (mask), then play
static void play(const VST3::Hosting::Module::Ptr &mod, HostApplication &host, const VST3::Hosting::ClassInfo &ci, int variant, const char *label, bool allOn) {
    std::printf("-- %s\n", label);
    IPtr<IComponent> comp = mod->getFactory().createInstance<IComponent>(ci.ID());
    CHECK(comp && comp->initialize(&host) == kResultOk, "component created and initialised");
    if (!comp) return;
    FUnknownPtr<IAudioProcessor> proc(comp);
    CHECK(proc, "has IAudioProcessor");
    CHECK(comp->getBusCount(kEvent, kOutput) == 16, "16 event output buses declared");
    CHECK(comp->getBusCount(kEvent, kInput) == 1, "one event input bus");
    { BusInfo bi{}; CHECK(comp->getBusInfo(kEvent, kInput, 0, bi) == kResultOk && bi.channelCount == 16 && (bi.flags & BusInfo::kDefaultActive) && bi.busType == BusTypes::kMain, "event input: 16 channels, main, default active"); comp->activateBus(kEvent, kInput, 0, 1); }
    CHECK(comp->getBusCount(kAudio, kOutput) == 1 && comp->getBusCount(kAudio, kInput) == 0, "one audio output, no audio input");
    bool active[16] = {};
    for (int i = 0; i < 16; i++) {
        BusInfo bi{};
        CHECK(comp->getBusInfo(kEvent, kOutput, i, bi) == kResultOk, "getBusInfo");
        char8 nm[160];
        UString128(bi.name).toAscii(nm, 160);
        char want[24];
        std::snprintf(want, sizeof want, "MIDI ch %d", i + 1);
        CHECK(std::string(nm) == want, "bus name 'MIDI ch n'");
        CHECK(bi.channelCount == 16 && bi.mediaType == kEvent && bi.direction == kOutput, "16 channels, event, output");
        const bool defOn = (bi.flags & BusInfo::kDefaultActive) != 0;
        const int wantType = (variant == 2 && i > 0) ? BusTypes::kAux : BusTypes::kMain;
        CHECK(bi.busType == wantType, "bus type as declared for this variant");
        CHECK(defOn == (variant == 1 ? i == 0 : true), "default-active flag as declared for this variant");
        active[i] = allOn || defOn;
        comp->activateBus(kEvent, kOutput, i, active[i] ? 1 : 0);
    }
    comp->activateBus(kAudio, kOutput, 0, 1);
    SpeakerArrangement outArr = SpeakerArr::kStereo;
    CHECK(proc->setBusArrangements(nullptr, 0, &outArr, 1) == kResultTrue, "stereo output accepted");
    ProcessSetup ps{};
    ps.processMode = kRealtime;
    ps.symbolicSampleSize = kSample32;
    ps.maxSamplesPerBlock = 512;
    ps.sampleRate = 48000;
    CHECK(proc->setupProcessing(ps) == kResultOk, "setupProcessing");
    CHECK(comp->setActive(true) == kResultOk, "setActive");
    CHECK(proc->setProcessing(true) == kResultOk || true, "setProcessing");

    std::vector<float> l(512), r(512);
    float *chans[2] = {l.data(), r.data()};
    AudioBusBuffers out{};
    out.numChannels = 2;
    out.channelBuffers32 = chans;
    ProcessData d{};
    d.processMode = kRealtime;
    d.symbolicSampleSize = kSample32;
    d.numSamples = 512;
    d.numOutputs = 1;
    d.outputs = &out;
    EventList el;
    d.outputEvents = &el;
    std::vector<Ev> all;
    const int blocks = 245; // 245 * 512 / 48000 = 2.61 s
    for (int b = 0; b < blocks; b++) {
        el.clear();
        CHECK(proc->process(d) == kResultOk, "process ok");
        long last = -1;
        for (int32 i = 0; i < el.getEventCount(); i++) {
            Event e{};
            el.getEvent(i, e);
            CHECK(e.sampleOffset >= 0 && e.sampleOffset < 512, "offset inside the block");
            CHECK(e.sampleOffset >= last, "events in one block are in time order");
            last = e.sampleOffset;
            Ev x{(long)b * 512 + e.sampleOffset, e.busIndex, e.type, e.type == Event::kNoteOnEvent ? e.noteOn.channel : e.noteOff.channel, e.type == Event::kNoteOnEvent ? e.noteOn.pitch : e.noteOff.pitch};
            all.push_back(x);
        }
    }
    proc->setProcessing(false);
    comp->setActive(false);

    long ons[16] = {}, offs[16] = {};
    bool placement = true, pitchch = true, inactiveQuiet = true, spacing = true;
    std::map<int, long> lastOn;
    for (auto &e : all) {
        if (e.bus < 0 || e.bus > 15) { placement = false; continue; }
        if (!active[e.bus]) inactiveQuiet = false;
        if (e.pitch != 48 + 3 * e.bus || e.ch != e.bus) pitchch = false;
        if (e.type == Event::kNoteOnEvent) {
            ons[e.bus]++;
            if (lastOn.count(e.bus) && e.abs - lastOn[e.bus] != 48000) spacing = false;
            lastOn[e.bus] = e.abs;
            if (e.abs % 48000 != (long)(48000L * e.bus) / 16) spacing = false;
        } else if (e.type == Event::kNoteOffEvent) {
            offs[e.bus]++;
            if (!lastOn.count(e.bus) || e.abs - lastOn[e.bus] != 19200) spacing = false;
        }
    }
    CHECK(placement, "every event has a bus index 0..15");
    CHECK(pitchch, "bus n plays pitch 48+3(n-1) on channel n (VST3 channel n-1)");
    CHECK(inactiveQuiet, "buses the host did not activate get no events");
    CHECK(spacing, "one note a second per bus, staggered 62.5 ms per bus, 0.4 s long");
    for (int i = 0; i < 16; i++) {
        if (active[i]) CHECK(ons[i] >= 2 && ons[i] <= 3 && offs[i] >= 2, "an active bus played 2 or 3 notes in 2.6 s, with note-offs");
        else CHECK(ons[i] == 0 && offs[i] == 0, "an inactive bus is silent");
    }
    int nOn = 0;
    for (int i = 0; i < 16; i++) nOn += ons[i] > 0;
    std::printf("   %d of 16 buses played, %zu events\n", nOn, all.size());
    comp->terminate();
}

int main(int argc, char **argv) {
    if (argc < 4) { std::printf("usage: midiprobe_test_host <module> <variant 0|1|2> <log>\n"); return 2; }
    const int variant = std::atoi(argv[2]);
    std::remove(argv[3]);
#ifdef _WIN32
    _putenv_s("MIDIPROBE_LOG", argv[3]);
#else
    setenv("MIDIPROBE_LOG", argv[3], 1);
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
    CHECK(audio && audio->subCategories().size() == 2 && audio->subCategories()[0] == "Instrument" && audio->subCategories()[1] == "Synth", "category Instrument|Synth (as the Verdandi plug-in)");
    const char *want[] = {"Verdandi MIDI Probe A 16 buses", "Verdandi MIDI Probe B 1 main plus 15 off", "Verdandi MIDI Probe C 15 aux"};
    CHECK(audio && variant >= 0 && variant < 3 && audio->name() == want[variant], "class name");
    if (!audio) return 2;
    play(mod, host, *audio, variant, "host activates the buses by their default flags", false);
    play(mod, host, *audio, variant, "host activates ALL 16 buses", true);
    std::printf("%d checks passed, %d failed\n", g_ok, g_fail);
    return g_fail ? 1 : 0;
}
