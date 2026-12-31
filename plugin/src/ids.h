// parameter ids and class ids of Verdandi Companion (stage P0)
#pragma once
#include "companion_config.h"
#include "pluginterfaces/base/funknown.h"

namespace companion {

enum ParamIds : Steinberg::uint32 {
    kParamGain = 100,   // dB, -60 .. 0
    kParamTest = 101,   // the test value (0 .. 999): saved in the host's state blob
    kParamTones = 102,  // 0 = tones off, 1 = on
    kParamRevision = 103, // hidden (P2m): changed by the plug-in when a saved setting changed, so that a host that ignores setDirty still sees "a parameter changed"
    kParamPanic = 104,    // version 15 (MIDI panic, the SINGLE plug-in): a visible button parameter (0 / 1): the change from 0 to 1 silences every MIDI output of norns; not a LIVE MAP slot (the 128 slots stay free); not saved
    kParamLiveBase = 200,  // version 13 (LIVE MAP, the SINGLE plug-in): slot n (1..128) is the visible parameter kParamLiveBase + n - 1 (ids 200 .. 327; the MIDI controllers start at 1000)
    kParamMidiBase = 1000 // hidden: MIDI controller n (0..127), 128 = after touch, 129 = pitch bend, 130 = program change: kParamMidiBase + n
};
constexpr int kMidiCtrlCount = 131;

// class ids: one pair (processor, controller) for every variant. made once with a random generator, never change them after a release
// (a host knows a plug-in by its id).
#if COMPANION_VARIANT == 1
static const Steinberg::FUID kProcessorUID(0xD37500AE, 0x92344192, 0x930568B7, 0x6948595C);
static const Steinberg::FUID kControllerUID(0x2CA4104F, 0x6DAC4A38, 0x923DB699, 0xDF8C6B62);
#elif COMPANION_VARIANT == 2
static const Steinberg::FUID kProcessorUID(0xDE615785, 0xD6904068, 0xB40FAA83, 0x0D0C412B);
static const Steinberg::FUID kControllerUID(0x2E76FE48, 0xEFAC4278, 0x90B9C65E, 0x6B3C186C);
#elif COMPANION_VARIANT == 3
static const Steinberg::FUID kProcessorUID(0x72FFC5CC, 0x9650B23C, 0x21A242E3, 0xC51A625E);
static const Steinberg::FUID kControllerUID(0xFB7EB069, 0xB693D9BB, 0x2CC74DF3, 0x29B19D87);
#else
#error "add the class ids of the new variant here (random numbers, never reused)"
#endif

} // namespace companion
