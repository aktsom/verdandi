#pragma once
#include <atomic>
#include <chrono>
#include <memory>
#include <vector>

#include "public.sdk/source/vst/vstaudioeffect.h"

#include "companion_config.h"
#include "link.h"
#include "log.h"
#include "log_policy.h"
#include "midi_out.h"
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
    void renderVoices(Steinberg::Vst::ProcessData &data); // version 11: the SINGLE plug-in's softcut voices on the extra outputs (companion_config.h: kVoiceOutputs)
    std::vector<float> voiceBuf_;       // 6 voices x CIPC_MAX_BLOCK, made once (the constructor): the last block's voices as the companion sent them
    bool tonesAudible_ = false;         // this block's test tones are on (they own the extra outputs then)
    uint32_t voiceFrames_ = 0;          // frames of them that are valid this block (0 = the voices are silence)
    uint32_t voiceMask() const;         // bit v: the output of voice v+1 is switched on in the host (its mono bus or its stereo pair)
    void renderMain(Steinberg::Vst::ProcessData &data, const cipc_desc &desc, bool offline);
    void queueMidi(uint8_t status, uint8_t d1, uint8_t d2, int32_t offset);
    // version 13, LIVE MAP (the SINGLE plug-in): a slot's value from the host goes to norns (a ring in the shared memory); norns' values go to the host as output parameter changes. Fixed size, the audio thread never waits
    void lmapFromHost(int slot, double v);
    void lmapToHost(Steinberg::Vst::ProcessData &data);
    cipc_lm_ev lmBuf_[256];
    float lmOutVal_[kLmapSlots];
    void emitMidiOut(Steinberg::Vst::ProcessData &data); // P2v: what norns sent to the device "Verdandi host" goes into this block as VST3 events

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
    HeartbeatGate hbGate_; // when the log gets a heartbeat line (log_policy.h)
    int32_t minBlock_ = 0x7fffffff, maxBlock_ = 0;
    std::chrono::steady_clock::time_point winStart_;
    bool speedWarned_ = false;
    // P2v: MIDI out (one event output bus). All of it is fixed size: the audio thread allocates nothing
    MidiOutTracker outTrack_;           // what the host was really given: the notes that are on, the sustain pedals that are down
    uint64_t prevBlockUs_ = 0;          // the time the previous block began (the plug-in's clock: cipc_now_us)
    uint32_t outEpoch_ = 0;             // the companion's epoch the output has seen (a change = it restarted: the ring is emptied, hanging notes go)
    bool outFirstLogged_ = false;
    bool evLog_ = false;                // P2w: the user environment variable VERDANDI_MIDI_LOG=1 (read once, when the plug-in is created): every event written to the output list is logged. Off: one test of this flag per event, nothing else
    std::atomic<bool> sidechainOn_{false}; // P2y (S2): the host switched the Sidechain input bus on. S3: while it is on, its audio goes into norns' audio input (renderMain)
    int64_t evBlocks_ = 0;
    cipc_midi_out obuf_[512];           // what one block takes out of the ring at most (the rest stays for the next block: nothing is dropped by this limit)
#ifdef COMPANION_MIDI_SPIKE
    // P2v spike (separate build only, and only when the user environment variable VERDANDI_MIDI_SPIKE is "cc" or "cc+data"): once a second variants of controller 1 on the event output bus, to see in a MIDI monitor which one gets through
    bool spike_ = false, spikeData_ = false, spikeNoListLogged_ = false, spikeMap_ = false, spikeLive_ = false;
    int32_t mapIdx_ = 0, mapRound_ = 0;
    int64_t mapBase_ = 0;
    void mapProcess(Steinberg::Vst::ProcessData &data);
    bool spikeCcBlock_ = false;          // P2y part C: VERDANDI_MIDI_SPIKE=ccblock
    int32_t ccCase_ = 0, ccStep_ = 0, ccRound_ = 0;
    int64_t ccBase_ = 0;
    void ccBlockProcess(Steinberg::Vst::ProcessData &data);
    int64_t spikeClock_ = 0, spikeNext_ = 0;
    uint8_t spikeRaw_[2][3] = {{0xB0, 1, 80}, {0xB1, 1, 81}};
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
