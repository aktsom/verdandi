/* companion_engine_win.h (plugin stage P1): see companion_engine_win.c */
#ifndef VERDANDI_COMPANION_ENGINE_WIN_H
#define VERDANDI_COMPANION_ENGINE_WIN_H
#ifdef __cplusplus
extern "C" {
#endif
void vcomp_engine_selftest(void); /* CI: VERDANDI_COMPANION_SELFTEST_LOG=<sclang.log> replays a log through the failure detection and ends the program (inert otherwise) */
int vcomp_engine_prepare(void); /* ports, home, dust, environment: first thing in main(). 0 = ok */
int vcomp_engine_start(void);   /* sclang (and so scsynth), after the audio boot. 0 = started */
void vcomp_engine_ready(void);   /* matron: SuperCollider answered */
int vcomp_engine_failed(void);   /* the engine failed for a reason that is known already (sclang ended, a class is missing): matron stops waiting */
void vcomp_engine_timeout(void); /* matron: the wait for SuperCollider ran out (or sclang ended): the reason goes to the log, the screen and the plug-in */
#ifdef __cplusplus
}
#endif
#endif
