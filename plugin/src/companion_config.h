// Verdandi Companion, stage P0 (tone-only test plug-in): every number you may want to change is in this file.
//
// The plug-in has one stereo main output and auxiliary output buses. The test variants of the release are made by the build (CMakeLists.txt) with
//   "Verdandi Companion Test 6 mono"    : COMPANION_AUX_COUNT 6, COMPANION_AUX_CHANNELS 1   (six mono buses)
//   "Verdandi Companion Test 3 stereo"  : COMPANION_AUX_COUNT 3, COMPANION_AUX_CHANNELS 2   (three stereo buses)
//   "Verdandi Companion Test SINGLE"    : COMPANION_SINGLE 1 (option A of the owner): COMPANION_SINGLE_STEREO_BUSES stereo buses first (3), then COMPANION_SINGLE_MONO_BUSES mono buses (6)
// To drop the stereo buses of the single plug-in and keep only the six mono ones: configure with -DCOMPANION_SINGLE_STEREO_BUSES=0 (plugin/CMakeLists.txt); nothing else changes.
// A further layout is made by adding one line to the variants table in CMakeLists.txt (and one block of class ids in ids.h).
#pragma once

#ifndef COMPANION_AUX_COUNT
#define COMPANION_AUX_COUNT 6
#endif
#ifndef COMPANION_AUX_CHANNELS
#define COMPANION_AUX_CHANNELS 1
#endif
#ifndef COMPANION_SINGLE
#define COMPANION_SINGLE 0 // 1: the single plug-in (stereo buses first, then mono buses; the buses carry their kind in their names)
#endif
#ifndef COMPANION_SINGLE_STEREO_BUSES
#define COMPANION_SINGLE_STEREO_BUSES 3
#endif
#ifndef COMPANION_SINGLE_MONO_BUSES
#define COMPANION_SINGLE_MONO_BUSES 6
#endif

// 0: the auxiliary buses start switched off and the host switches on the ones that are used (what Steinberg recommends and what most multi-out
// plug-ins do). 1: they start switched on. If a host does not offer the outputs with 0, try 1 (the owner can compare both in one go this way).
#ifndef COMPANION_AUX_DEFAULT_ACTIVE
#define COMPANION_AUX_DEFAULT_ACTIVE 0
#endif

#ifndef COMPANION_VARIANT
#define COMPANION_VARIANT 1 // selects the class ids in ids.h (1 = 6 mono, 2 = 3 stereo, 3 = single)
#endif
#ifndef COMPANION_PLUGIN_NAME
#define COMPANION_PLUGIN_NAME "Verdandi Companion Test 6 mono"
#endif
#ifndef COMPANION_BUILD
#define COMPANION_BUILD "dev" // the commit, set by CI
#endif

namespace companion {

#if COMPANION_SINGLE
constexpr int kStereoAux = COMPANION_SINGLE_STEREO_BUSES; // the first kStereoAux aux buses are stereo, the rest mono
constexpr int kMonoAux = COMPANION_SINGLE_MONO_BUSES;
constexpr bool kTaggedNames = true; // "Voices 1+2 (stereo)", "Voice 1 (mono)"
#else
static_assert(COMPANION_AUX_CHANNELS == 1 || COMPANION_AUX_CHANNELS == 2, "aux buses are mono or stereo");
constexpr int kStereoAux = COMPANION_AUX_CHANNELS == 2 ? COMPANION_AUX_COUNT : 0;
constexpr int kMonoAux = COMPANION_AUX_CHANNELS == 1 ? COMPANION_AUX_COUNT : 0;
constexpr bool kTaggedNames = false; // "Voices 1+2", "Voice 1" (the two variants as released before the single plug-in)
#endif
constexpr int kAuxCount = kStereoAux + kMonoAux;
constexpr int kMainChannels = 2;
constexpr int kAuxChannelTotal = 2 * kStereoAux + kMonoAux;
constexpr int kBusCount = 1 + kAuxCount;                              // main + aux buses
constexpr int kTotalChannels = kMainChannels + kAuxChannelTotal;      // every output channel of the plug-in
constexpr int kMaxChannels = 64;                                      // size of the fixed arrays (no allocation while playing)
static_assert(kTotalChannels <= kMaxChannels, "raise kMaxChannels");
static_assert(kBusCount <= 32, "busActiveMask is 32 bits");
constexpr int auxChannelsOf(int aux) { return aux < kStereoAux ? 2 : 1; } // channels of aux bus `aux` (0 based)
// the voice a test tone belongs to, from the position `p` of a channel among the aux channels (0 based, buses in order) and the number of stereo aux buses: voice 1 = left of the first stereo bus. In the single plug-in
// the mono bus "Voice n" has the same pitch as voice n in the stereo pairs, so the two kinds can be compared by ear.
// version 11: softcut's voices go on the extra outputs (the SINGLE plug-in only; the two older plug-ins and the standalone know nothing of it)
constexpr bool kVoiceOutputs = COMPANION_SINGLE != 0;
// version 13: LIVE MAP (norns parameters as host parameters "Slot 001" .. "Slot 128"): the SINGLE plug-in only; the two older plug-ins and the standalone know nothing of it (their parameter list does not change)
constexpr bool kLiveMap = COMPANION_SINGLE != 0;
// the bus (aux index, 0 = the first extra bus) and channel that carry voice v (0..5) as a mono bus, and the stereo bus that carries it in a pair; -1 = this plug-in has no such bus
constexpr int voiceMonoAux(int v) { return v < kMonoAux ? kStereoAux + v : -1; }
constexpr int voicePairAux(int v) { return v / 2 < kStereoAux ? v / 2 : -1; }
constexpr int toneVoice(int p, int stereoAux) { return p < 2 * stereoAux ? p : p - 2 * stereoAux; }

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
