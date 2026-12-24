#pragma once
#include <chrono>
#include <memory>

#include "public.sdk/source/vst/vstaudioeffect.h"

#include "companion_config.h"
#include "link.h"
#include "log.h"
#include "shared_info.h"

namespace companion {

class CompanionProcessor : public Steinberg::Vst::AudioEffect {
  public:
    CompanionProcessor();
    ~CompanionProcessor() override;

    static Steinberg::FUnknown *createInstance(void *) { return static_cast<Steinberg::Vst::IAudioProcessor *>(new CompanionProcessor); }

    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown *context) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API terminate() SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API setActive(Steinberg::TBool state) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API activateBus(Steinberg::Vst::MediaType type, Steinberg::Vst::BusDirection dir, Steinberg::int32 index, Steinberg::TBool state) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API setupProcessing(Steinberg::Vst::ProcessSetup &setup) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API setProcessing(Steinberg::TBool state) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API canProcessSampleSize(Steinberg::int32 symbolicSampleSize) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API setBusArrangements(Steinberg::Vst::SpeakerArrangement *inputs, Steinberg::int32 numIns, Steinberg::Vst::SpeakerArrangement *outputs, Steinberg::int32 numOuts) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API process(Steinberg::Vst::ProcessData &data) SMTG_OVERRIDE;
    Steinberg::uint32 PLUGIN_API getLatencySamples() SMTG_OVERRIDE { return info_ ? info_->latencyFrames.load() : 0; }
    Steinberg::tresult PLUGIN_API setState(Steinberg::IBStream *state) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API getState(Steinberg::IBStream *state) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API connect(Steinberg::Vst::IConnectionPoint *other) SMTG_OVERRIDE;

  private:
    void sendToken();
    void sendDirty(); // P2m: tells the controller that the project needs saving (it calls the host)
    void push(const LogRecord &r) { ring_.push(r); }
    void renderTones(Steinberg::Vst::ProcessData &data);
    void renderMain(Steinberg::Vst::ProcessData &data, const cipc_desc &desc, bool offline);
    void queueMidi(uint8_t status, uint8_t d1, uint8_t d2, int32_t offset);

    std::shared_ptr<SharedInfo> info_;
    InstanceTag tag_;
    uint64_t numId_ = 0; // P2p: this instance's entry in instance_numbers.h (its number: lowest free, saved in the project)
    void takeNumber();
    std::unique_ptr<CompanionLink> link_;
    Ring ring_;
    int64_t token_ = 0;
    bool registered_ = false, acquired_ = false, terminated_ = false;

    // audio thread state (fixed size: nothing is allocated while playing)
    double sampleRate_ = 48000.0;
    double phase_[kMaxChannels];
    double inc_[kMaxChannels];
    float curGain_ = 0.f;
    float curTones_ = 0.f;
    int32_t lastBlock_ = 0, prevN_ = 0;
    bool firstBlock_ = true;
    bool offlineLogged_ = false;
    uint32_t lastFlags_ = 0xFFFFFFFFu;
    double lastTempo_ = -1.0, lastPpq_ = 0.0, lastTsNum_ = -1.0, lastTsDen_ = -1.0;
    bool lastPlaying_ = false;
    int64_t sinceBeat_ = 0, winSamples_ = 0;
    std::chrono::steady_clock::time_point lastHbAt_{};
    int32_t minBlock_ = 0x7fffffff, maxBlock_ = 0;
    std::chrono::steady_clock::time_point winStart_;
    bool speedWarned_ = false;
#ifdef COMPANION_MIDI_SPIKE
    // P2s spike (separate build only, and only when the user environment variable VERDANDI_MIDI_SPIKE=1 is set): test MIDI out of the plug-in, to see what Live does with it
    bool spike_ = false, spikeNoListLogged_ = false;
    int64_t spikeClock_ = 0, spikeNext_ = 0, spikeOff_[4] = {-1, -1, -1, -1};
    int spikeSecond_ = 0;
    uint8_t spikeNotes_[4] = {60, 64, 67, 72};   // bus 1..4
    void spikeProcess(Steinberg::Vst::ProcessData &data);
#endif

    // the companion (P1), audio thread state (fixed size)
    uint32_t seenEpoch_ = 0;
    bool priming_ = true, wasOffline_ = false, offlineSaid_ = false, wasRunning_ = false;
    uint64_t blockNo_ = 0;
    cipc_midi mbuf_[256];
    uint32_t nMidi_ = 0;
    bool traceCtl_ = false;  // P2j: VERDANDI_PUSH_TRACE=1 in the host's environment: every controller point the host gives is logged (block, point number, value, offset)
    bool resetCtl_ = false;  // P2j experiment, off since P2k (it had no effect in Live): VERDANDI_CC_RESET=1 switches it on, see process()
    int32_t setupMaxBlock_ = 512;
    int32_t procMode_ = 0; // the host's process mode from the last setupProcessing (0 real-time, 1 prefetch, 2 offline)
    int fastWindows_ = 0;  // consecutive half seconds in which the host ran faster than real-time (a render that says it is real-time)
    bool fastRender_ = false;
};

} // namespace companion
