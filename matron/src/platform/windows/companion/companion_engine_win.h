/* companion_engine_win.h (plugin stage P1): see companion_engine_win.c */
#ifndef VERDANDI_COMPANION_ENGINE_WIN_H
#define VERDANDI_COMPANION_ENGINE_WIN_H
#ifdef __cplusplus
extern "C" {
#endif
int vcomp_engine_prepare(void); /* ports, home, dust, environment: first thing in main(). 0 = ok */
int vcomp_engine_start(void);   /* sclang (and so scsynth), after the audio boot. 0 = started */
void vcomp_engine_ready(void);   /* matron: SuperCollider answered */
void vcomp_engine_timeout(void); /* matron: the wait for SuperCollider ran out (or sclang ended): the reason goes to the log, the screen and the plug-in */
#ifdef __cplusplus
}
#endif
#endif
