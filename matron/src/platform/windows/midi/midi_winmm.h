// midi_winmm.h: the WinMM (midiIn / midiOut) backend of the Windows MIDI layer. docs/port/phase-m4.md, "Why WinMM".
#pragma once
#include "midi_port.h"

#ifdef __cplusplus
extern "C" {
#endif

extern const vmidi_backend vmidi_winmm_backend;

/* the calling thread joins MMCSS ("Pro Audio"); 1 = done */
int vmidi_mmcss_enter(void);

/* a hidden window on its own thread hears WM_DEVICECHANGE (a USB MIDI device was plugged or pulled) and calls poke(). 0 = ok */
/* MIDI PANIC (the plug-in only): with retry on, a short message that the driver refuses (a virtual port's buffer is full) is tried again up to 40 times, 1 ms apart, instead of being lost. Off (the default): as before, the standalone is unchanged.
 * vmidi_winmm_refused() counts the short messages that were refused for good (always counted, it changes nothing) */
void vmidi_winmm_set_retry(int on);
unsigned long vmidi_winmm_refused(void);
unsigned long vmidi_winmm_retried(void);
int vmidi_winmm_watch(void (*poke)(void));
void vmidi_winmm_watch_stop(void);

#ifdef __cplusplus
}
#endif
