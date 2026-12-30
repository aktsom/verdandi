// class ids of the probe: made once with a random generator, never reused (one pair per module)
#pragma once
#include "pluginterfaces/base/funknown.h"

namespace probe {
#if PROBE_UNITS
static const Steinberg::FUID kProcessorUID(0xC0A3CEC8, 0x8C50441C, 0x86C1BFE6, 0x85D481A3);
static const Steinberg::FUID kControllerUID(0xA2C5F579, 0x0E834E68, 0xB05D14DB, 0x9DDC2DDF);
#define PROBE_NAME "Verdandi Probe Params Units"
#define PROBE_KIND "units: yes"
#else
static const Steinberg::FUID kProcessorUID(0xD8B55CF1, 0x12CC4429, 0x8FB71553, 0x0BDE0DF4);
static const Steinberg::FUID kControllerUID(0xE8AF092A, 0x68294D73, 0x83C6C602, 0xA21615CB);
#define PROBE_NAME "Verdandi Probe Params"
#define PROBE_KIND "units: no"
#endif
} // namespace probe
