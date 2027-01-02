/* sidecar_job.h: the limit flags of the job object that the sidecar puts every shell command in (sidecar_shell_win.cpp), in one place so that the CI test that runs the twins tool inside such a job
 * (windows/twins/ci/jobrun.c) uses exactly the same flags. Windows only.
 * KILL_ON_JOB_CLOSE: when the command ends, everything it left running goes with it ("kill" ends the whole tree).
 * BREAKAWAY_OK: a program may leave the job on purpose by asking for it (CREATE_BREAKAWAY_FROM_JOB). twins-engine.exe does so for the background build of the twins engine (plugin/docs/phase-twins-engine.md, D-TWINS-5):
 * without the flag the build worker that the twins screen starts after "Install" was killed a moment after it started. Nothing else asks for breakaway, so nothing else changes. */
#pragma once
#include <windows.h>
#define SIDECAR_JOB_LIMIT_FLAGS (JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_BREAKAWAY_OK)
