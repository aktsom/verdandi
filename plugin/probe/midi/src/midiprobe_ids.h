// class ids of the MIDI output probe: made once with a random generator, never reused (one pair per variant module)
#pragma once
#include "pluginterfaces/base/funknown.h"

namespace midiprobe {
// PROBE_VARIANT 0 = A (16 event output buses), 1 = B (1 main bus + 15 extra buses, off by default), 2 = C (1 main bus + 15 auxiliary buses)
#if PROBE_VARIANT == 0
static const Steinberg::FUID kProcessorUID(0x0D864FF7, 0xAB3E4D01, 0xBDB4D6A5, 0x5AD5BF2A);
static const Steinberg::FUID kControllerUID(0x62A83457, 0x4A8445FC, 0x8D8F33C3, 0x6ACF0B21);
#define MIDIPROBE_NAME "Verdandi MIDI Probe A 16 buses"
#define MIDIPROBE_LETTER "A"
#define MIDIPROBE_WHAT "16 event output buses, all of them on by default"
#elif PROBE_VARIANT == 1
static const Steinberg::FUID kProcessorUID(0x33956250, 0xE33548C5, 0x94B99BA1, 0xA30E7803);
static const Steinberg::FUID kControllerUID(0xD640E15E, 0x4FE04697, 0xA8C4B320, 0x9C5B9FF2);
#define MIDIPROBE_NAME "Verdandi MIDI Probe B 1 main plus 15 off"
#define MIDIPROBE_LETTER "B"
#define MIDIPROBE_WHAT "1 main event output bus (on) plus 15 more of type main that are OFF by default"
#else
static const Steinberg::FUID kProcessorUID(0xDFDE514D, 0x10464CEE, 0xAE8D22D4, 0x35A9D1DE);
static const Steinberg::FUID kControllerUID(0x0F659972, 0x707C4DCA, 0x9FBA728C, 0x0BD50ACA);
#define MIDIPROBE_NAME "Verdandi MIDI Probe C 15 aux"
#define MIDIPROBE_LETTER "C"
#define MIDIPROBE_WHAT "1 main event output bus (on) plus 15 buses of type auxiliary (on by default)"
#endif
} // namespace midiprobe
