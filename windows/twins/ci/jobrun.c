/* jobrun.c (CI, Windows): runs a command inside a job object made the way the sidecar makes it for every shell command of norns (matron/src/platform/windows/sidecar_shell_win.cpp, flags from sidecar_job.h),
 * waits for the command, then closes the job: everything that is still in the job is killed, as happens when a shell command of norns ends.
 *   jobrun.exe [--no-breakaway] "<command line>"
 * --no-breakaway uses the flags the sidecar had BEFORE the fix (kill on close only): the control that shows the test can fail. exit code: the one of the command. */
#include "../../../matron/src/platform/windows/sidecar_job.h"
#include <stdio.h>
#include <string.h>
#include <wchar.h>

int wmain(int argc, wchar_t **argv) {
    int i = 1, no_breakaway = 0;
    wchar_t cmd[32768];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD code = 1;
    HANDLE job;
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION info;
    if (i < argc && !wcscmp(argv[i], L"--no-breakaway")) { no_breakaway = 1; i++; }
    if (i >= argc) { fprintf(stderr, "usage: jobrun [--no-breakaway] \"<command line>\"\n"); return 2; }
    wcsncpy(cmd, argv[i], 32767);
    cmd[32767] = 0;
    job = CreateJobObjectW(NULL, NULL);
    if (!job) { fprintf(stderr, "jobrun: no job object (%lu)\n", GetLastError()); return 2; }
    memset(&info, 0, sizeof info);
    info.BasicLimitInformation.LimitFlags = no_breakaway ? JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE : SIDECAR_JOB_LIMIT_FLAGS;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &info, sizeof info);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    memset(&pi, 0, sizeof pi);
    if (!CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, NULL, &si, &pi)) { fprintf(stderr, "jobrun: cannot start the command (%lu)\n", GetLastError()); return 2; }
    AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    WaitForSingleObject(pi.hProcess, INFINITE);
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    CloseHandle(job); /* kill on close: what the command left running in the job ends here */
    return (int)code;
}
