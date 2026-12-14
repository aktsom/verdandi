// the plug-in factory: ONE processor and its controller per module (each variant of the release is a module of its own)
#include "public.sdk/source/main/pluginfactory.h"
#include "pluginterfaces/vst/ivstaudioprocessor.h"

#include "companion_config.h"
#include "controller.h"
#include "ids.h"
#include "processor.h"
#include "version.h"

bool InitModule() { return true; }   // nothing is started when the host loads or scans the plug-in
bool DeinitModule() { return true; }

using namespace Steinberg;
using namespace Steinberg::Vst;

BEGIN_FACTORY_DEF("Verdandi project", "", "")

DEF_CLASS2(INLINE_UID_FROM_FUID(companion::kProcessorUID), PClassInfo::kManyInstances, kVstAudioEffectClass, COMPANION_PLUGIN_NAME, 0, PlugType::kInstrumentSynth,
           "0.2.0", kVstVersionString, companion::CompanionProcessor::createInstance)

DEF_CLASS2(INLINE_UID_FROM_FUID(companion::kControllerUID), PClassInfo::kManyInstances, kVstComponentControllerClass, COMPANION_PLUGIN_NAME " Controller", 0, "",
           "0.2.0", kVstVersionString, companion::CompanionController::createInstance)

END_FACTORY
