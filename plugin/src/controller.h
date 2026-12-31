#pragma once
#include <chrono>
#include <memory>
#include <string>
#include <vector>

#include "public.sdk/source/vst/vsteditcontroller.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"

#include "lmap.h"
#include "shared_info.h"

namespace companion {

class CompanionController : public Steinberg::Vst::EditController, public Steinberg::Vst::IMidiMapping {
  public:
    static Steinberg::FUnknown *createInstance(void *) { return static_cast<Steinberg::Vst::IEditController *>(new CompanionController); }

    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown *context) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API terminate() SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API setComponentState(Steinberg::IBStream *state) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API notify(Steinberg::Vst::IMessage *message) SMTG_OVERRIDE;
    // version 14 (LIVE MAP): the host tells the controller a slot's value when the owner moves the slider (the processor gets it too; either one tells norns, the first one wins, the second sees "no change")
    Steinberg::tresult PLUGIN_API setParamNormalized(Steinberg::Vst::ParamID id, Steinberg::Vst::ParamValue value) SMTG_OVERRIDE;
    Steinberg::IPlugView *PLUGIN_API createView(Steinberg::FIDString name) SMTG_OVERRIDE;
    // IMidiMapping: every MIDI controller (and after touch, pitch bend, program change) is mapped to a hidden parameter so the host sends it to the processor
    Steinberg::tresult PLUGIN_API getMidiControllerAssignment(Steinberg::int32 busIndex, Steinberg::int16 channel, Steinberg::Vst::CtrlNumber midiControllerNumber, Steinberg::Vst::ParamID &id) SMTG_OVERRIDE;

    std::shared_ptr<SharedInfo> info() const { return info_; }

    // version 13, LIVE MAP (the SINGLE plug-in). All of it runs on the host's main thread: the timer below (Windows) or, in the tests, the message "VCLmapTick".
    void lmapTick();                    // titles from norns' map, touch requests, announces that were put off
    void lmapTestToggle();              // the window's button: name all 128 slots "test nnn", touch them all, say how many Live took; again: back to the real map
    std::string lmapStatus() const;     // the lines of the plug-in window

    OBJ_METHODS(CompanionController, Steinberg::Vst::EditController)
    DEFINE_INTERFACES
        DEF_INTERFACE(Steinberg::Vst::IMidiMapping)
    END_DEFINE_INTERFACES(Steinberg::Vst::EditController)
    REFCOUNT_METHODS(Steinberg::Vst::EditController)

  private:
    // ---- LIVE MAP
    struct LmDue { int64_t at; int32_t flags; const char *why; };
    int64_t lmNowMs() const;
    void lmApplyMap(const std::string &text, const char *why, bool announce);
    bool lmApplyTitles();
    void lmAnnounce(int32_t flags, const char *why);
    void lmTouchStart(uint64_t seq, const uint64_t mask[2], bool test);
    void lmTouchStep(int64_t now);
    void lmTouchFinish(int64_t now);
    void lmTimerCreate();
    void lmTimerDestroy();
    std::string lmTitle(int slot) const;
    LmapMap lmap_;
    std::string lmTitles_[kLmapSlots];
    uint32_t lmGenSeen_ = 0;
    bool lmTest_ = false, lmTimer_ = false;
    int64_t lmTestOffsetMs_ = 0;
    std::chrono::steady_clock::time_point lmT0_ = std::chrono::steady_clock::now();
    std::vector<LmDue> lmDue_;
    std::string lmLast_;                // the last thing that happened, for the window
    int lmAnnounces_ = 0;
    struct LmJob {
        bool running = false, test = false;
        uint64_t seq = 0;
        std::vector<int> slots;
        size_t idx = 0;
        int phase = 0;
        int64_t nextAt = 0, graceUntil = 0;
        uint64_t ok = 0, echo = 0;
        bool curOk = true;
        double hostValue = 0;
        std::vector<std::pair<int, int64_t>> grace; // (slot, when its "touching" bit may go)
    } lmJob_;
    uint64_t lmSeqHandled_ = 0;
    // version 16: the touch of the host parameter "MIDI panic" (so that Live lists it in Configure): 0 -> 1 -> 0 as one edit, flagged so that the audio thread does not count it as a press
    struct PanicTouch { int phase = 0; int64_t nextAt = 0, clearAt = 0; bool pending = false; bool ok = true; } panicTouch_;
    uint64_t panicTouchHandled_ = 0;
    void panicTouchStep(int64_t now);
    bool lmInternal_ = false;           // our own setParamNormalized calls (a touch, a value from norns, the project's values) are not the owner's moves
    void lmDeliver();                   // norns' values to the host
    void *lmWnd_ = nullptr;
    std::shared_ptr<SharedInfo> info_;
    double rev_ = 0.0; // P2m: the value of the hidden "State revision" parameter (toggled by each change)
};

#ifdef _WIN32
Steinberg::IPlugView *createCompanionView(CompanionController *c);
#endif

} // namespace companion
