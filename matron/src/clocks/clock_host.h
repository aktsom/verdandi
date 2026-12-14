// clock_host (plugin stage P1): the clock source of the companion. The plug-in hands over the host's tempo, beat position and play state with every block; Verdandi follows them.
// Compiled only into norns-companion (VERDANDI_COMPANION); the standalone never links it.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

void clock_host_init(void);
// one host block: tempo in BPM (0 = unknown), ppq at the start of the block, flags VCOMP_F_* (companion_host.h). Called from the pump thread.
void clock_host_feed(double tempo, double ppq, uint32_t flags);
double clock_host_get_beat(void);
double clock_host_get_tempo(void);
// for the tests and the window: how many times the reference was re-set, and how many transport events were sent
void clock_host_counters(uint64_t *resets, uint64_t *starts, uint64_t *continues, uint64_t *stops);

#ifdef __cplusplus
}
#endif
