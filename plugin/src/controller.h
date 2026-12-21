#pragma once
#include <memory>

#include "public.sdk/source/vst/vsteditcontroller.h"
#include "pluginterfaces/vst/ivstmidicontrollers.h"

#include "shared_info.h"

namespace companion {

class CompanionController : public Steinberg::Vst::EditController, public Steinberg::Vst::IMidiMapping {
  public:
    static Steinberg::FUnknown *createInstance(void *) { return static_cast<Steinberg::Vst::IEditController *>(new CompanionController); }

    Steinberg::tresult PLUGIN_API initialize(Steinberg::FUnknown *context) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API terminate() SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API setComponentState(Steinberg::IBStream *state) SMTG_OVERRIDE;
    Steinberg::tresult PLUGIN_API notify(Steinberg::Vst::IMessage *message) SMTG_OVERRIDE;
    Steinberg::IPlugView *PLUGIN_API createView(Steinberg::FIDString name) SMTG_OVERRIDE;
    // IMidiMapping: every MIDI controller (and after touch, pitch bend, program change) is mapped to a hidden parameter so the host sends it to the processor
    Steinberg::tresult PLUGIN_API getMidiControllerAssignment(Steinberg::int32 busIndex, Steinberg::int16 channel, Steinberg::Vst::CtrlNumber midiControllerNumber, Steinberg::Vst::ParamID &id) SMTG_OVERRIDE;

    std::shared_ptr<SharedInfo> info() const { return info_; }

    OBJ_METHODS(CompanionController, Steinberg::Vst::EditController)
    DEFINE_INTERFACES
        DEF_INTERFACE(Steinberg::Vst::IMidiMapping)
    END_DEFINE_INTERFACES(Steinberg::Vst::EditController)
    REFCOUNT_METHODS(Steinberg::Vst::EditController)

  private:
    std::shared_ptr<SharedInfo> info_;
    double rev_ = 0.0; // P2m: the value of the hidden "State revision" parameter (toggled by each change)
};

#ifdef _WIN32
Steinberg::IPlugView *createCompanionView(CompanionController *c);
#endif

} // namespace companion
