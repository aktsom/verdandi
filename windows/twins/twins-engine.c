/* twins-engine.c: the small program that decides, before sclang starts, whether the engine of the script twins is there for this script (windows/twins/twins_engine.h), and starts the build on the owner's own PC
 * when it is not. Called by the launcher (standalone) and by the companion (plug-in) on every start, and by the twins screen ("try again"). It never fails the caller: the answer is the status file and the exit code.
 *   twins-engine sync <home> <app> <state>         the pair in place (or taken away), the status written, the build started when needed. exit: 0 ok, 10 a build runs or was started, 11 failed, 12 built, but the old engine file is in use by a running program: restart (the next start puts the files in), 1 no twins here
 *   twins-engine start <script> <app> <state>      (the screen's "try again") start the build now, also after a failure of the same source
 *   twins-engine hash <script>                     the hash of the engine source
 *   twins-engine prepare <script> <outdir>         the sources of the recipe in <outdir> (keys.h made, the .symver line taken out); prints the compiler's -D options
 *   twins-engine publish <state> <scx> <hash>      a finished build goes into the pack (the manifest last)
 *   twins-engine status <state>                    the status file
 * Tested on Linux (linux/tests/twins_engine_test.c; TWINS_ENGINE_WORKER_CMD replaces the worker there). docs/port/phase-twins.md */
#include "twins_engine.h"

static void say(const char *state_dir, const char *fmt, ...);
#include <stdarg.h>

static char g_log[TW_MAXP];
static void say(const char *state_dir, const char *fmt, ...) {
    char line[800], t[64];
    va_list ap;
    FILE *f;
    time_t now = time(NULL);
    struct tm *tmv = localtime(&now);
    (void)state_dir;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    strftime(t, sizeof t, "%Y-%m-%d %H:%M:%S", tmv);
    fprintf(stdout, "twins-engine: %s\n", line);
    if (!g_log[0]) return;
    {   /* a log that cannot grow: over 200 KB it starts again */
        size_t n = 0;
        char *old = tw_slurp(g_log, &n);
        free(old);
        if (n > 200000) tw_unlink(g_log);
    }
    f = tw_fopen(g_log, "ab");
    if (f) { fprintf(f, "%s %s\n", t, line); fclose(f); }
}

/* is a build running? its lock file is held open without sharing by the worker */
static int lock_held(const char *state_dir) {
    char p[TW_MAXP];
    tw_join(p, sizeof p, state_dir, "build.lock");
    if (!tw_exists(p)) return 0;
#ifdef _WIN32
    {
        wchar_t w[TW_MAXP];
        HANDLE h;
        tw_wide(p, w, TW_MAXP);
        h = CreateFileW(w, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_SHARING_VIOLATION;
        CloseHandle(h);
        return 0;
    }
#else
    {   /* the tests: a lock file that says "held" */
        char *t = tw_slurp(p, NULL);
        int held = t && !strncmp(t, "held", 4);
        free(t);
        return held;
    }
#endif
}

/* start the worker (the recipe) as a separate background process at low priority. 1 = started */
static int start_worker(const char *script, const char *app, const char *state_dir) {
#ifdef _WIN32
    wchar_t ws[TW_MAXP], wa[TW_MAXP], wst[TW_MAXP], cmd[4 * TW_MAXP], wd[TW_MAXP], sysroot[TW_MAXP];
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    DWORD flags;
    tw_wide(script, ws, TW_MAXP);
    tw_wide(app, wa, TW_MAXP);
    tw_wide(state_dir, wst, TW_MAXP);
    _snwprintf(wd, TW_MAXP, L"%ls", wa);
    if (GetEnvironmentVariableW(L"SystemRoot", sysroot, TW_MAXP) == 0) wcscpy(sysroot, L"C:\\Windows");
    _snwprintf(cmd, 4 * TW_MAXP, L"\"%ls\\System32\\WindowsPowerShell\\v1.0\\powershell.exe\" -NoProfile -NonInteractive -ExecutionPolicy Bypass -File \"%ls\\twins\\twins-build.ps1\" -Script \"%ls\" -App \"%ls\" -State \"%ls\"", sysroot, wa, ws, wa, wst);
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    memset(&pi, 0, sizeof pi);
    flags = IDLE_PRIORITY_CLASS | CREATE_NO_WINDOW | CREATE_NEW_PROCESS_GROUP; /* (not DETACHED_PROCESS: powershell.exe without any console ends at once) */
    /* out of the job of the program that called us, when that is allowed: the build must not end with a restart of norns */
    if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, flags | CREATE_BREAKAWAY_FROM_JOB, NULL, wd, &si, &pi)) {
        say(state_dir, "the build worker could not leave the job of the calling program (error %lu: the job does not allow it): it runs inside that job and ends with it", (unsigned long)GetLastError());
        memset(&pi, 0, sizeof pi);
        if (!CreateProcessW(NULL, cmd, NULL, NULL, FALSE, flags, NULL, wd, &si, &pi)) { say(state_dir, "CreateProcess for the worker failed (error %lu)", (unsigned long)GetLastError()); return 0; }
    }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return 1;
#else
    const char *c = getenv("TWINS_ENGINE_WORKER_CMD");
    (void)script; (void)app; (void)state_dir;
    if (!c || !*c) return 0;
    return system(c) == 0;
#endif
}

static int cmd_sync(const char *home, const char *app, const char *state_dir) {
    char script[TW_MAXP], probe[TW_MAXP], h[65], b[65], err[300];
    tw_status st, prev;
    tw_join(script, sizeof script, home, "dust/code/twins");
    tw_join(probe, sizeof probe, script, "lib/plugin/Twins.cpp");
    tw_mkdirs(state_dir);
    tw_join(g_log, sizeof g_log, state_dir, "twins-engine.log");
    if (!tw_exists(probe)) return 1; /* no twins (or an older one without the engine): nothing to do, nothing written */
    tw_status_read(state_dir, &prev);
    memset(&st, 0, sizeof st);
    if (tw_source_hash(script, h, err, sizeof err) != 0) {
        snprintf(st.state, sizeof st.state, "failed");
        snprintf(st.detail, sizeof st.detail, "the engine source of twins cannot be read: %s", err);
        snprintf(st.fail_kind, sizeof st.fail_kind, "source");
        tw_pair_remove(home);
        tw_status_write(state_dir, &st);
        say(state_dir, "%s", st.detail);
        return 11;
    }
    snprintf(st.src, sizeof st.src, "%s", h);
    tw_pack_hash(state_dir, b);
    if (b[0] && !strcmp(b, h)) {
        int r = tw_pair_install(home, state_dir, script);
        if (r == -2) {   /* the engine is built; a running scsynth still has the old engine file loaded (Windows does not let a loaded DLL be replaced): not a failure, the next start puts the files in */
            snprintf(st.state, sizeof st.state, "built-restart");
            snprintf(st.detail, sizeof st.detail, "the engine is built; the old one is still in use by a running program: restart norns (the files are put in at the next start)");
            snprintf(st.built, sizeof st.built, "%s", b);
            tw_status_write(state_dir, &st);
            say(state_dir, "the engine matches the script (%.12s), but a file in %s is in use by a running program: built, restart needed; the next start puts the files in", h, home);
            return 12;
        }
        if (r < 0) {
            snprintf(st.state, sizeof st.state, "failed");
            snprintf(st.detail, sizeof st.detail, "the engine could not be copied into %s (a file is in use or the folder is read-only)", home);
            snprintf(st.fail_kind, sizeof st.fail_kind, "copy");
            tw_status_write(state_dir, &st);
            say(state_dir, "%s", st.detail);
            return 11;
        }
        snprintf(st.state, sizeof st.state, "ok");
        snprintf(st.built, sizeof st.built, "%s", b);
        tw_status_write(state_dir, &st);
        say(state_dir, "the engine matches the script (%.12s): in place%s", h, r ? " (copied)" : "");
        return 0;
    }
    /* the engine is missing or was built from another source: the class file must not be loaded with it */
    {
        int rm = tw_pair_remove(home);
        if (rm == 1) say(state_dir, "an engine of another source (%.12s, the script is %.12s) was taken away from %s", b[0] ? b : "none", h, home);
        else if (rm == 2) say(state_dir, "an engine of another source (%.12s, the script is %.12s) could not be taken away from %s completely: a file is in use by a running program (the class file is gone, so the old engine is not used; the next start puts the new files in)", b[0] ? b : "none", h, home);
    }
    snprintf(st.built, sizeof st.built, "%s", b);
    if (lock_held(state_dir)) {
        snprintf(st.state, sizeof st.state, "building");
        snprintf(st.step, sizeof st.step, "%s", prev.state[0] && !strcmp(prev.state, "building") && prev.step[0] ? prev.step : "a build is running");
        tw_status_write(state_dir, &st);
        say(state_dir, "a build of the engine is running already");
        return 10;
    }
    if (!strcmp(prev.state, "failed") && !strcmp(prev.fail_kind, "compile") && !strcmp(prev.fail_src, h)) {
        st = prev;
        snprintf(st.src, sizeof st.src, "%s", h);
        tw_status_write(state_dir, &st);
        say(state_dir, "the last build of this source failed to compile: not started again by itself (%s)", prev.detail);
        return 11;
    }
    snprintf(st.state, sizeof st.state, "needs-build");
    snprintf(st.step, sizeof st.step, "starting the build");
    tw_status_write(state_dir, &st);
    if (start_worker(script, app, state_dir)) {
        say(state_dir, "the engine of twins (%.12s) is not built on this PC yet: the build was started in the background", h);
        return 10;
    }
    snprintf(st.state, sizeof st.state, "failed");
    snprintf(st.detail, sizeof st.detail, "the build could not be started (PowerShell is missing or blocked)");
    snprintf(st.fail_kind, sizeof st.fail_kind, "tools");
    tw_status_write(state_dir, &st);
    say(state_dir, "%s", st.detail);
    return 11;
}

static int cmd_start(const char *script, const char *app, const char *state_dir) {
    tw_status st;
    char h[65], err[300];
    tw_join(g_log, sizeof g_log, state_dir, "twins-engine.log");
    tw_mkdirs(state_dir);
    if (lock_held(state_dir)) { say(state_dir, "a build is running already"); return 10; }
    if (tw_source_hash(script, h, err, sizeof err) != 0) { say(state_dir, "no engine source: %s", err); return 11; }
    memset(&st, 0, sizeof st);
    snprintf(st.state, sizeof st.state, "needs-build");
    snprintf(st.src, sizeof st.src, "%s", h);
    snprintf(st.step, sizeof st.step, "starting the build");
    tw_status_write(state_dir, &st);
    if (start_worker(script, app, state_dir)) { say(state_dir, "the build was started (asked for)"); return 10; }
    snprintf(st.state, sizeof st.state, "failed");
    snprintf(st.detail, sizeof st.detail, "the build could not be started (PowerShell is missing or blocked)");
    snprintf(st.fail_kind, sizeof st.fail_kind, "tools");
    tw_status_write(state_dir, &st);
    return 11;
}

int main(int argc, char **argv) {
    if (argc >= 5 && !strcmp(argv[1], "sync")) return cmd_sync(argv[2], argv[3], argv[4]);
    if (argc >= 5 && !strcmp(argv[1], "start")) return cmd_start(argv[2], argv[3], argv[4]);
    if (argc >= 3 && !strcmp(argv[1], "hash")) {
        char h[65], err[300];
        if (tw_source_hash(argv[2], h, err, sizeof err) != 0) { fprintf(stderr, "%s\n", err); return 2; }
        printf("%s\n", h);
        return 0;
    }
    if (argc >= 4 && !strcmp(argv[1], "prepare")) {
        char defs[200], err[300];
        int n = tw_prepare(argv[2], argv[3], defs, sizeof defs, err, sizeof err);
        if (n < 0) { fprintf(stderr, "%s\n", err); return 2; }
        printf("%s\npatched=%d\n", defs, n);
        return 0;
    }
    if (argc >= 5 && !strcmp(argv[1], "publish")) {
        if (tw_publish(argv[2], argv[3], argv[4]) != 0) { fprintf(stderr, "the pack could not be written\n"); return 2; }
        return 0;
    }
    if (argc >= 3 && !strcmp(argv[1], "status")) {
        char p[TW_MAXP];
        char *t;
        tw_join(p, sizeof p, argv[2], "status.txt");
        t = tw_slurp(p, NULL);
        if (t) { fputs(t, stdout); free(t); }
        return 0;
    }
    fprintf(stderr, "usage: twins-engine sync <home> <app> <state> | start <script> <app> <state> | hash <script> | prepare <script> <outdir> | publish <state> <scx> <hash> | status <state>\n");
    return 2;
}
