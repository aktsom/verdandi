// Verdandi Companion, stage P0 (tone-only test plug-in): every number you may want to change is in this file.
//
// The plug-in has one stereo main output and COMPANION_AUX_COUNT auxiliary output buses. Each bus has COMPANION_AUX_CHANNELS channels
// (1 = mono buses, 2 = stereo buses). The two test variants of the release are made by the build (CMakeLists.txt) with
//   "Verdandi Companion Test 6 mono"    : COMPANION_AUX_COUNT 6, COMPANION_AUX_CHANNELS 1
//   "Verdandi Companion Test 3 stereo"  : COMPANION_AUX_COUNT 3, COMPANION_AUX_CHANNELS 2
// A third layout is made by adding one line to the variants table in CMakeLists.txt (and one block of class ids in ids.h).
#pragma once

#ifndef COMPANION_AUX_COUNT
#define COMPANION_AUX_COUNT 6
#endif
#ifndef COMPANION_AUX_CHANNELS
#define COMPANION_AUX_CHANNELS 1
#endif

// 0: the auxiliary buses start switched off and the host switches on the ones that are used (what Steinberg recommends and what most multi-out
// plug-ins do). 1: they start switched on. If a host does not offer the outputs with 0, try 1 (the owner can compare both in one go this way).
#ifndef COMPANION_AUX_DEFAULT_ACTIVE
#define COMPANION_AUX_DEFAULT_ACTIVE 0
#endif

#ifndef COMPANION_VARIANT
#define COMPANION_VARIANT 1 // selects the class ids in ids.h (1 = 6 mono, 2 = 3 stereo)
#endif
#ifndef COMPANION_PLUGIN_NAME
#define COMPANION_PLUGIN_NAME "Verdandi Companion Test 6 mono"
#endif
#ifndef COMPANION_BUILD
#define COMPANION_BUILD "dev" // the commit, set by CI
#endif

namespace companion {

constexpr int kAuxCount = COMPANION_AUX_COUNT;
constexpr int kAuxChannels = COMPANION_AUX_CHANNELS;
constexpr int kMainChannels = 2;
constexpr int kBusCount = 1 + kAuxCount;                              // main + aux buses
constexpr int kTotalChannels = kMainChannels + kAuxCount * kAuxChannels; // every output channel of the plug-in
constexpr int kMaxChannels = 64;                                      // size of the fixed arrays (no allocation while playing)
static_assert(kTotalChannels <= kMaxChannels, "raise kMaxChannels");
static_assert(kAuxChannels == 1 || kAuxChannels == 2, "aux buses are mono or stereo");

// the test tones. main left and right: C3 and E3. aux channel k (0 based over all aux channels, so with 3 stereo buses the left channel of
// bus 1 is voice 1 and its right channel voice 2, the same tone for the same voice in both variants): C4 plus 5 semitones per step
// (C4 F4 A#4 D#5 G#5 C#6 ...): every channel has its own, steadily rising pitch.
constexpr double kMainLeftHz = 130.8128;
constexpr double kMainRightHz = 164.8138;
constexpr double kAuxBaseHz = 261.6256;
constexpr int kAuxSemitoneStep = 5;

constexpr double kDefaultGainDb = -24.0; // low level
constexpr double kMinGainDb = -60.0;
constexpr double kMaxGainDb = 0.0;

constexpr int kTestValueMax = 999;

// P1: how long the companion (Verdandi) is kept after the host deactivates the plug-in. A host that activates, deactivates and activates again while it loads a set (Ableton does, within seconds)
// would otherwise stop and start the whole of Verdandi each time. When the host activates again within this time with the same sample rate and block size, the same companion goes on.
constexpr int kKeepSeconds = 30;

} // namespace companion
