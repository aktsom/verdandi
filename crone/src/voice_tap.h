/* voice_tap.h: softcut's six voices handed to the plug-in's extra outputs (SINGLE plug-in, protocol version 11; docs: plugin/docs/phase-voice-outputs.md).
 * ONLY the plug-in's companion (norns-companion, built with VERDANDI_COMPANION) defines and uses this; every other build compiles none of it.
 * crone (SoftcutClient::process) writes the tap and reads mode / post / inuse; the pump (audio_backend_pump.c) runs in the same thread (the card callback runs the engine block) */
#ifndef VERDANDI_VOICE_TAP_H
#define VERDANDI_VOICE_TAP_H
#define VTAP_VOICES 6
#define VTAP_MAX 4096
typedef struct {
    float buf[VTAP_VOICES][VTAP_MAX]; /* crone's last engine block of each voice (mono): zeros for a voice that does not play */
    volatile unsigned frames;         /* frames written in that block (the card layer takes them and sets this back to 0) */
    float out[VTAP_VOICES][VTAP_MAX]; /* what the card layer (audio_device.c) hands over for the callback's frames: the voices go through the same re-blocking fifo as the main pair, so they stay in step with it */
    volatile unsigned out_frames;     /* frames of `out` that are valid (the callback's frame count), 0 = none */
    volatile int active;              /* set by the pump: this plug-in has voice outputs (the SINGLE plug-in). 0 = crone does exactly what it always did */
    volatile int mode;                /* 0 main mix, 1 separate, 2 main + out (Lua: _norns.companion_voice_outputs) */
    volatile int post;                /* 1 = after the voice's level (default), 0 = before it */
    volatile unsigned inuse;          /* bit v: the output of voice v+1 is in use in the host (set by the pump from the plug-in's mask) */
    volatile unsigned taken;          /* bit v: voice v+1 is taken out of the main mix (written by crone) */
} vtap_t;
#ifdef __cplusplus
extern "C" {
#endif
extern vtap_t g_vtap;
#ifdef __cplusplus
}
#endif
#endif
