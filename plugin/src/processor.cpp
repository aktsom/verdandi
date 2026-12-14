#ifndef _USE_MATH_DEFINES
#define _USE_MATH_DEFINES
#endif
#include <cmath>
#include "processor.h"

#include <cmath>
#include <cstdio>

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstevents.h"
#include "pluginterfaces/vst/ivsthostapplication.h"
#include "pluginterfaces/vst/ivstmessage.h"
#include "pluginterfaces/vst/ivstparameterchanges.h"
#include "pluginterfaces/vst/ivstprocesscontext.h"
#include "pluginterfaces/vst/vstspeaker.h"

#include "ids.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace companion {
namespace {

std::atomic<uint32_t> gInstanceCounter{0};

constexpr uint32_t kStateMagic = 0x31544356; // "VCT1"
constexpr int32 kStateVersion = 1;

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
    return kAuxBaseHz * std::pow(2.0, (double)((ch - kMainChannels) * kAuxSemitoneStep) / 12.0);
}

std::string busName(int aux) {
    char b[48];
    if (kAuxChannels == 1) {
        std::snprintf(b, sizeof b, "Voice %d", aux + 1);
    } else {
        std::snprintf(b, sizeof b, "Voices %d+%d", aux * 2 + 1, aux * 2 + 2);
    }
    return b;
}

} // namespace

CompanionProcessor::CompanionProcessor() {
    setControllerClass(kControllerUID);
    info_ = std::make_shared<SharedInfo>();
    for (int i = 0; i < kMaxChannels; i++) {
        phase_[i] = 0.0;
        inc_[i] = 0.0;
    }
    uint32_t no = ++gInstanceCounter;
    tag_.no.store(no);
    tag_.id.store(randomId());
    info_->instanceNo.store(no);
    info_->instanceId.store(tag_.id.load());
}

CompanionProcessor::~CompanionProcessor() {
    terminate();
}

tresult PLUGIN_API CompanionProcessor::initialize(FUnknown *context) {
    terminated_ = false;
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
    addAudioOutput(USTRING("Main"), SpeakerArr::kStereo, kMain, BusInfo::kDefaultActive);
    for (int a = 0; a < kAuxCount; a++) {
        UString128 name(busName(a).c_str());
        addAudioOutput(name, kAuxChannels == 1 ? SpeakerArr::kMono : SpeakerArr::kStereo, kAux, COMPANION_AUX_DEFAULT_ACTIVE ? BusInfo::kDefaultActive : 0);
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
    } else {
        LogRecord r;
        r.type = LT_ACTIVE;
        r.a = 0;
        push(r);
        info_->active.store(false);
        if (acquired_) {
            // the record above is written by the log thread before it stops (it drains once more when it ends)
            acquired_ = false;
            logRelease();
        }
    }
    return AudioEffect::setActive(state);
}

tresult PLUGIN_API CompanionProcessor::activateBus(MediaType type, BusDirection dir, int32 index, TBool state) {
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
    for (int c = 0; c < kTotalChannels; c++) {
        inc_[c] = 2.0 * M_PI * channelHz(c) / (setup.sampleRate > 0 ? setup.sampleRate : 48000.0);
    }
    info_->sampleRate.store(setup.sampleRate);
    info_->maxBlock.store(setup.maxSamplesPerBlock);
    info_->processMode.store((int32_t)setup.processMode);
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
    (void)inputs;
    if (numIns != 0 || numOuts != kBusCount) return kResultFalse;
    if (outputs[0] != SpeakerArr::kStereo) return kResultFalse;
    for (int a = 0; a < kAuxCount; a++) {
        if (outputs[1 + a] != (kAuxChannels == 1 ? SpeakerArr::kMono : SpeakerArr::kStereo)) return kResultFalse;
    }
    return kResultTrue;
}

tresult PLUGIN_API CompanionProcessor::connect(IConnectionPoint *other) {
    tresult r = AudioEffect::connect(other);
    if (r == kResultTrue || r == kResultOk) sendToken();
    return r;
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
    uint32 id = 0, count = 0;
    if (!s.readInt32u(magic) || magic != kStateMagic || !s.readInt32(version) || version != kStateVersion) {
        logText(&tag_, "state RESTORE failed: not a state of this plug-in (ignored)");
        return kResultFalse;
    }
    if (!s.readInt32(test) || !s.readDouble(gain) || !s.readInt32(tones) || !s.readInt32u(id) || !s.readInt32u(count)) {
        logText(&tag_, "state RESTORE failed: the state is cut short (ignored)");
        return kResultFalse;
    }
    if (test < 0) test = 0;
    if (test > kTestValueMax) test = kTestValueMax;
    if (gain < kMinGainDb) gain = kMinGainDb;
    if (gain > kMaxGainDb) gain = kMaxGainDb;
    info_->testValue.store(test);
    info_->gainDb.store(gain);
    info_->tonesOn.store(tones != 0);
    if (id) {
        info_->instanceId.store(id);
        tag_.id.store(id);
    }
    info_->saveCount.store(count);
    char b[200];
    std::snprintf(b, sizeof b, "state RESTORED from the host (it had been saved %u times): test value %d, gain %.1f dB, tones %s, this instance is %08x", count, (int)test, gain, tones ? "on" : "off", id);
    logText(&tag_, b);
    return kResultOk;
}

// ---- audio. nothing here allocates, locks or waits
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
    for (int32 b = 0; b < data.numOutputs && b < kBusCount; b++) {
        AudioBusBuffers &out = data.outputs[b];
        const int busCh = b == 0 ? kMainChannels : kAuxChannels;
        if (out.numChannels > 0 && out.channelBuffers32) {
            for (int32 c = 0; c < out.numChannels && c < busCh; c++) {
                float *buf = out.channelBuffers32[c];
                if (!buf) continue;
                const int ch = ch0 + c;
                double ph = phase_[ch];
                const double inc = inc_[ch];
                float amp = a0;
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

tresult PLUGIN_API CompanionProcessor::process(ProcessData &data) {
    SharedInfo &I = *info_;

    // 1. parameters (the test value, the gain, the tones switch) and MIDI controllers (they arrive as parameter changes)
    if (data.inputParameterChanges) {
        int32 cnt = data.inputParameterChanges->getParameterCount();
        for (int32 q = 0; q < cnt; q++) {
            IParamValueQueue *queue = data.inputParameterChanges->getParameterData(q);
            if (!queue) continue;
            int32 pts = queue->getPointCount();
            if (pts <= 0) continue;
            ParamID id = queue->getParameterId();
            if (id >= kParamMidiBase) {
                uint16_t ctrl = (uint16_t)(id - kParamMidiBase);
                for (int32 p = 0; p < pts && p < 8; p++) {
                    int32 off = 0;
                    ParamValue v = 0;
                    if (queue->getPoint(p, off, v) != kResultTrue) continue;
                    uint16_t d2 = (uint16_t)(v * 16383.0 + 0.5);
                    I.pushMidi(packMidi(kController, 0, ctrl, d2, (uint16_t)(off > 0xffff ? 0xffff : off)));
                    I.midiCtrlSeen.fetch_add(1, std::memory_order_relaxed);
                    LogRecord r;
                    r.type = LT_MIDI;
                    r.a = kController;
                    r.c = ctrl;
                    r.d = d2;
                    r.i = off;
                    push(r);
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

    const int32 n = data.numSamples;
    if (n <= 0) return kResultOk; // a block that only carries parameters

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

    // 4. the tones
    renderTones(data);

    // 5. speed (audio time per wall clock time) and the heartbeat of the log
    winSamples_ += n;
    sinceBeat_ += n;
    if (winSamples_ >= (int64_t)(sampleRate_ * 0.5)) {
        auto now = std::chrono::steady_clock::now();
        double wall = std::chrono::duration<double>(now - winStart_).count();
        double audio = (double)winSamples_ / sampleRate_;
        double speed = wall > 1e-6 ? audio / wall : 0.0;
        I.speed.store(speed, std::memory_order_relaxed);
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
        LogRecord r;
        r.type = LT_HEARTBEAT;
        r.v[0] = tempo; r.v[1] = ppq; r.v[2] = I.speed.load(std::memory_order_relaxed); r.v[3] = (double)I.blocks.load(std::memory_order_relaxed);
        r.a = playing ? 1 : 0;
        r.i = proj;
        r.b = (uint16_t)minBlock_;
        r.c = (uint16_t)maxBlock_;
        push(r);
        I.minSeen.store(minBlock_, std::memory_order_relaxed);
        I.maxSeen.store(maxBlock_, std::memory_order_relaxed);
        minBlock_ = 0x7fffffff;
        maxBlock_ = 0;
    }
    return kResultOk;
}

} // namespace companion
