#include "controller.h"

#include <cmath>

#include "base/source/fstreamer.h"
#include "pluginterfaces/base/ibstream.h"
#include "pluginterfaces/base/ustring.h"
#include "pluginterfaces/vst/ivstmessage.h"

#include <cstdlib>
#include <cstring>

#include "companion_config.h"
#include "log.h"
#include "ids.h"

using namespace Steinberg;
using namespace Steinberg::Vst;

namespace companion {

tresult PLUGIN_API CompanionController::initialize(FUnknown *context) {
    tresult r = EditController::initialize(context);
    if (r != kResultOk) return r;
    auto *gain = new RangeParameter(USTRING("Gain"), kParamGain, USTRING("dB"), kMinGainDb, kMaxGainDb, kDefaultGainDb, 0, ParameterInfo::kCanAutomate);
    gain->setPrecision(1);
    parameters.addParameter(gain);
    auto *test = new RangeParameter(USTRING("Test value"), kParamTest, nullptr, 0, kTestValueMax, 0, kTestValueMax, ParameterInfo::kCanAutomate);
    test->setPrecision(0);
    parameters.addParameter(test);
    parameters.addParameter(new RangeParameter(USTRING("Test tones"), kParamTones, nullptr, 0, 1, 0, 1, ParameterInfo::kCanAutomate));
    parameters.addParameter(new RangeParameter(USTRING("State revision"), kParamRevision, nullptr, 0, 1, 0, 1, ParameterInfo::kIsHidden)); // P2m
    for (int n = 0; n < kMidiCtrlCount; n++) {
        char title[40];
        std::snprintf(title, sizeof title, "MIDI controller %d", n);
        UString128 t(title);
        parameters.addParameter(t, nullptr, 0, 0.0, ParameterInfo::kIsHidden, (ParamID)(kParamMidiBase + n));
    }
    return kResultOk;
}

tresult PLUGIN_API CompanionController::terminate() {
    info_.reset();
    return EditController::terminate();
}

tresult PLUGIN_API CompanionController::setComponentState(IBStream *state) {
    if (!state) return kResultFalse;
    IBStreamer s(state, kLittleEndian);
    uint32 magic = 0;
    int32 version = 0, test = 0, tones = 1;
    double gain = kDefaultGainDb;
    if (!s.readInt32u(magic) || magic != 0x31544356 || !s.readInt32(version) || !s.readInt32(test) || !s.readDouble(gain) || !s.readInt32(tones)) return kResultFalse;
    setParamNormalized(kParamTest, (double)test / kTestValueMax);
    setParamNormalized(kParamGain, (gain - kMinGainDb) / (kMaxGainDb - kMinGainDb));
    setParamNormalized(kParamTones, (version >= 2 && tones) ? 1.0 : 0.0);
    return kResultOk;
}

tresult PLUGIN_API CompanionController::notify(IMessage *message) {
    if (!message) return kInvalidArgument;
    if (FIDStringsEqual(message->getMessageID(), "VCInfo")) {
        int64 token = 0;
        if (message->getAttributes()->getInt("token", token) == kResultOk) {
            info_ = registryFind(token); // empty when the processor lives in another process: the window says so
        }
        return kResultOk;
    }
    if (FIDStringsEqual(message->getMessageID(), "VCDirty")) { // P2m: a saved setting of this instance changed: tell the host that the project needs saving
        // VERDANDI_DIRTY=set (IComponentHandler2::setDirty only), param (a hidden parameter edit only), both (the default)
        const char *how = std::getenv("VERDANDI_DIRTY");
        bool useSet = !how || !*how || !std::strcmp(how, "set") || !std::strcmp(how, "both");
        bool useParam = !how || !*how || !std::strcmp(how, "param") || !std::strcmp(how, "both");
        std::string said;
        if (useSet) {
            if (componentHandler2) {
                tresult r = componentHandler2->setDirty(true);
                said += std::string("setDirty(true) answered ") + (r == kResultOk || r == kResultTrue ? "OK" : "not OK");
                if (info_ && (r == kResultOk || r == kResultTrue)) info_->dirtySetDirtyOk.fetch_add(1);
            } else said += "the host gave no IComponentHandler2 (no setDirty)";
        }
        if (useParam) {
            rev_ = rev_ > 0.5 ? 0.0 : 1.0;
            if (beginEdit(kParamRevision) == kResultOk) {
                setParamNormalized(kParamRevision, rev_);
                performEdit(kParamRevision, rev_);
                endEdit(kParamRevision);
                if (info_) info_->dirtyParamEdits.fetch_add(1);
                said += std::string(said.empty() ? "" : "; ") + "a hidden parameter was edited";
            } else said += std::string(said.empty() ? "" : "; ") + "the host refused the parameter edit";
        }
        if (info_ && info_->logTag) logText(info_->logTag, "project marked as changed for the host: " + said);
        return kResultOk;
    }
    return EditController::notify(message);
}

tresult PLUGIN_API CompanionController::getMidiControllerAssignment(int32 busIndex, int16 channel, CtrlNumber midiControllerNumber, ParamID &id) {
    (void)channel; // the channel of a controller is not kept (hidden parameters have no channel); notes carry their channel
    if (busIndex != 0 || midiControllerNumber < 0 || midiControllerNumber >= kMidiCtrlCount) return kResultFalse;
    id = (ParamID)(kParamMidiBase + midiControllerNumber);
    return kResultTrue;
}

IPlugView *PLUGIN_API CompanionController::createView(FIDString name) {
#ifdef _WIN32
    if (name && FIDStringsEqual(name, ViewType::kEditor)) return createCompanionView(this);
#else
    (void)name;
#endif
    return nullptr;
}

} // namespace companion
