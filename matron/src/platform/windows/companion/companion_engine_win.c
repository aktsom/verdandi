/*
 * companion_engine_win.c (plugin stage P1): the start-up of norns-companion.exe that the standalone gets from Verdandi.exe (the launcher): the companion's own HOME, its ports, the SuperCollider
 * engine. Only compiled into the companion (VERDANDI_COMPANION). It does NOT replace the launcher: the launcher stays as it is, and it is never started here (it keeps a one-per-session mutex
 * and kills stale programs of ITS folder: the companion lives in another folder and beside it).
 *
 *   vcomp_engine_prepare(): before anything else in main(): ports (VERDANDI_PORT_* from --port-base), HOME, dust, the folder of the program as the working directory, the environment sclang needs.
 *   vcomp_engine_start():   after the audio boot (the bridge to scsynth exists then): sclang in a job object (kill on close) with its own log. scsynth is started by sclang, with the null/bridge audio driver
 *                           of the standalone's patch: no sound card.
 *
 * Ports (base B = --port-base, 20000 + 16 * instance): matron B, sclang B+1, crone B+2, user OSC B+3, scsynth B+4, MIDI-over-OSC B+5.
 */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>

#include "../audio/companion_host.h"
#include "companion_engine_win.h"

static wchar_t g_app[MAX_PATH * 2], g_home[MAX_PATH * 2], g_logs[MAX_PATH * 2];
static HANDLE g_job;

static void say(const char *fmt, ...) {
    char line[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    fprintf(stderr, "companion: %s\n", line);
    fflush(stderr);
    vcomp_set_text(line);
}

static void join(wchar_t *out, size_t n, const wchar_t *a, const wchar_t *b) { _snwprintf(out, n, L"%ls\\%ls", a, b); }

static int make_dirs(const wchar_t *path) {
    wchar_t tmp[MAX_PATH * 2];
    wcsncpy(tmp, path, MAX_PATH * 2 - 1);
    tmp[MAX_PATH * 2 - 1] = 0;
    for (wchar_t *p = tmp + 3; *p; p++) {
        if (*p == L'\\' || *p == L'/') {
            wchar_t c = *p;
            *p = 0;
            CreateDirectoryW(tmp, NULL);
            *p = c;
        }
    }
    CreateDirectoryW(tmp, NULL);
    return GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES;
}

static int exists(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }

/* the environment for the programs we start AND for this process's own getenv(): the C runtime keeps a copy that SetEnvironmentVariable does not update (crone reads its port with getenv) */
static void venvA(const char *name, const char *v) {
    SetEnvironmentVariableA(name, v);
    _putenv_s(name, v ? v : "");
}
static void venvW(const wchar_t *name, const wchar_t *v) {
    SetEnvironmentVariableW(name, v);
    _wputenv_s(name, v ? v : L"");
}

static void set_env_port(const char *name, unsigned port) {
    char v[16];
    snprintf(v, sizeof v, "%u", port);
    venvA(name, v);
}

static void fwd(const wchar_t *in, wchar_t *out, size_t n) {
    size_t i = 0;
    for (; in[i] && i + 1 < n; i++) out[i] = in[i] == L'\\' ? L'/' : in[i];
    out[i] = 0;
}

static void utf8(const wchar_t *w, char *out, size_t n) { WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)n, NULL, NULL); }

/* the same sclang configuration as the launcher writes (include paths of the program folder and the home) */
static void write_sclang_conf(const wchar_t *dir) {
    wchar_t path[MAX_PATH * 2], app[MAX_PATH * 2], home[MAX_PATH * 2];
    join(path, MAX_PATH * 2, dir, L"sclang_conf.yaml");
    fwd(g_app, app, MAX_PATH * 2);
    fwd(g_home, home, MAX_PATH * 2);
    FILE *f = _wfopen(path, L"wb");
    if (!f) {
        say("cannot write %s", "sclang_conf.yaml");
        return;
    }
    char a[MAX_PATH * 4], h[MAX_PATH * 4];
    utf8(app, a, sizeof a);
    utf8(home, h, sizeof h);
    fprintf(f, "includePaths:\n    - \"%s/sc/core\"\n    - \"%s/sc/engines\"\n", a, a);
    fprintf(f, "    - \"%s/sc/linux\"\n    - \"%s/sc/linux-compat\"\n    - \"%s/sc/desktop-safe\"\n    - \"%s/dust\"\n", a, a, a, h);
    fprintf(f, "    - \"%s/.local/share/SuperCollider/Extensions\"\n    - \"%s/extensions\"\n", h, h);
    fprintf(f, "excludePaths:\n    []\npostInlineWarnings: false\n");
    fclose(f);
}

/* a folder of the standalone's home (scripts, audio files, extensions) shown inside the companion's home as a junction (no copy, no admin rights). Only when the standalone's folder exists and the
 * companion's does not: otherwise an empty folder is made. mklink /J is cmd.exe's own built-in; this is the only other program the companion starts besides sclang. */
static void link_folder(const wchar_t *standalone, const wchar_t *mine) {
    if (exists(mine)) return;
    if (exists(standalone)) {
        wchar_t cmd[MAX_PATH * 5];
        _snwprintf(cmd, MAX_PATH * 5, L"cmd.exe /c mklink /J \"%ls\" \"%ls\"", mine, standalone);
        STARTUPINFOW si;
        PROCESS_INFORMATION pi;
        memset(&si, 0, sizeof si);
        si.cb = sizeof si;
        memset(&pi, 0, sizeof pi);
        if (CreateProcessW(NULL, cmd, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
            WaitForSingleObject(pi.hProcess, 10000);
            CloseHandle(pi.hProcess);
            CloseHandle(pi.hThread);
        }
    }
    if (!exists(mine)) make_dirs(mine);
}

int vcomp_engine_prepare(void) {
    unsigned base = vcomp_port_base();
    GetModuleFileNameW(NULL, g_app, MAX_PATH * 2);
    wchar_t *slash = wcsrchr(g_app, L'\\');
    if (slash) *slash = 0;
    SetCurrentDirectoryW(g_app); /* norns finds lua\ and sc\ from the program folder, as the launcher's working directory does */

    wchar_t prof[MAX_PATH * 2], root[MAX_PATH * 2], inst[MAX_PATH * 2], standalone_dust[MAX_PATH * 2], standalone_home[MAX_PATH * 2];
    wchar_t env[MAX_PATH * 2];
    if (GetEnvironmentVariableW(L"VERDANDI_HOME", standalone_home, MAX_PATH * 2) == 0) {
        if (GetEnvironmentVariableW(L"USERPROFILE", prof, MAX_PATH * 2) == 0) {
            say("Windows did not tell where the user folder is (USERPROFILE)");
            return 1;
        }
        join(standalone_home, MAX_PATH * 2, prof, L"Verdandi");
    }
    (void)env;
    wchar_t sub[64];
    _snwprintf(sub, 64, L"companion\\instance-%u", vcomp_instance());
    join(root, MAX_PATH * 2, standalone_home, sub);
    join(g_home, MAX_PATH * 2, root, L"home");
    join(g_logs, MAX_PATH * 2, root, L"logs");
    make_dirs(g_home);
    make_dirs(g_logs);
    { /* norns's own messages (stderr, stdout) go to the log of this instance: the plug-in starts this program without a console */
        wchar_t lp[MAX_PATH * 2];
        join(lp, MAX_PATH * 2, g_logs, L"norns.log");
        _wfreopen(lp, L"wb", stderr);
        join(lp, MAX_PATH * 2, g_logs, L"norns-out.log");
        _wfreopen(lp, L"wb", stdout);
        setvbuf(stderr, NULL, _IONBF, 0);
    }
    {   /* <home>\norns leads to the program folder (norns reads $HOME/norns/lua, matronrc.lua and resources there), as the launcher makes it for the standalone */
        wchar_t nl[MAX_PATH * 2];
        join(nl, MAX_PATH * 2, g_home, L"norns");
        link_folder(g_app, nl);
    }
    join(inst, MAX_PATH * 2, g_home, L"dust");
    make_dirs(inst);
    join(standalone_dust, MAX_PATH * 2, standalone_home, L"dust");
    wchar_t a[MAX_PATH * 2], b[MAX_PATH * 2];
    join(a, MAX_PATH * 2, standalone_dust, L"code");
    join(b, MAX_PATH * 2, inst, L"code");
    link_folder(a, b);
    join(a, MAX_PATH * 2, standalone_dust, L"audio");
    join(b, MAX_PATH * 2, inst, L"audio");
    link_folder(a, b);
    join(b, MAX_PATH * 2, inst, L"data"); /* the data of scripts (their saved parameters) is the companion's own: it never writes into the standalone's */
    make_dirs(b);
    join(a, MAX_PATH * 2, standalone_home, L"extensions");
    join(b, MAX_PATH * 2, g_home, L"extensions");
    link_folder(a, b);
    join(a, MAX_PATH * 2, standalone_home, L".local\\share\\SuperCollider\\Extensions");
    join(b, MAX_PATH * 2, g_home, L".local\\share\\SuperCollider\\Extensions");
    if (!exists(b)) {
        link_folder(a, b);
    }
    {
        wchar_t from[MAX_PATH * 2], to[MAX_PATH * 2];
        join(from, MAX_PATH * 2, g_app, L"update\\version.txt");
        join(to, MAX_PATH * 2, g_home, L"version.txt");
        if (exists(from)) CopyFileW(from, to, FALSE);
    }
    wchar_t scconf[MAX_PATH * 2];
    join(scconf, MAX_PATH * 2, g_home, L".config\\SuperCollider");
    make_dirs(scconf);
    write_sclang_conf(scconf);

    wchar_t home_f[MAX_PATH * 2];
    fwd(g_home, home_f, MAX_PATH * 2);
    venvW(L"HOME", home_f);
    venvW(L"NORNS_HOME", home_f);
    venvW(L"NORNS_PLATFORM", L"windows");
    venvW(L"NORNS_DISPLAY_NAME", L"Verdandi plug-in");
    venvW(L"SDL_NO_SIGNAL_HANDLERS", L"1");
    venvW(L"VERDANDI_NULL_AUDIO", L"1"); /* scsynth never opens a sound device: its driver takes the bridge */
    /* the norns window is the companion's own window (as the standalone's): that is where a script is chosen and played. VERDANDI_COMPANION_HEADLESS=1 (the CI) shows none */
    if (GetEnvironmentVariableW(L"VERDANDI_COMPANION_HEADLESS", NULL, 0) > 0) venvW(L"SDL_VIDEODRIVER", L"dummy");
    wchar_t oldpath[32000], path[32768];
    GetEnvironmentVariableW(L"PATH", oldpath, 32000);
    _snwprintf(path, 32767, L"%ls;%ls\\supercollider;%ls\\tools\\mingit\\cmd;%ls", g_app, g_app, g_app, oldpath);
    venvW(L"PATH", path);
    {
        wchar_t ex[MAX_PATH * 2], ud[MAX_PATH * 2], pp[MAX_PATH * 6];
        join(ex, MAX_PATH * 2, g_home, L"extensions");
        join(ud, MAX_PATH * 2, g_home, L".local\\share\\SuperCollider\\Extensions");
        _snwprintf(pp, MAX_PATH * 6, L"%ls;%ls", ex, ud);
        venvW(L"SC_PLUGIN_PATH", pp);
    }
    if (base) {
        set_env_port("VERDANDI_PORT_MATRON", base);
        set_env_port("VERDANDI_PORT_SC", base + 1);
        set_env_port("VERDANDI_PORT_CRONE", base + 2);
        set_env_port("VERDANDI_PORT_REMOTE", base + 3);
        set_env_port("VERDANDI_PORT_SCSYNTH", base + 4);
        set_env_port("VERDANDI_PORT_MIDI", base + 5);
        venvA("NORNS_MAIDEN_PORT", "0");
    }
    char bridge[96];
    snprintf(bridge, sizeof bridge, "VerdandiBridge-companion-%lu-%u", (unsigned long)GetCurrentProcessId(), vcomp_instance());
    venvA("VERDANDI_BRIDGE", bridge);
    say("home %ls, ports from %u", g_home, base);
    return 0;
}

int vcomp_engine_start(void) {
    wchar_t sclang[MAX_PATH * 2], scconf[MAX_PATH * 2];
    join(sclang, MAX_PATH * 2, g_app, L"supercollider\\sclang.exe");
    join(scconf, MAX_PATH * 2, g_home, L".config\\SuperCollider");
    if (!exists(sclang)) {
        say("the sound engine (SuperCollider) is missing in the program folder: Verdandi starts without engines");
        return 1;
    }
    g_job = CreateJobObjectW(NULL, NULL);
    if (g_job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info;
        memset(&info, 0, sizeof info);
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &info, sizeof info);
    }
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    wchar_t lp[MAX_PATH * 2];
    join(lp, MAX_PATH * 2, g_logs, L"sclang.log");
    HANDLE out = CreateFileW(lp, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
    STARTUPINFOW si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = out;
    si.hStdError = out;
    wchar_t cmd[MAX_PATH * 5];
    unsigned base = vcomp_port_base();
    if (base) _snwprintf(cmd, MAX_PATH * 5, L"\"%ls\" -D -u %u -l sclang_conf.yaml", sclang, base + 1); /* -u: sclang's own UDP port (matron sends to it) */
    else _snwprintf(cmd, MAX_PATH * 5, L"\"%ls\" -D -l sclang_conf.yaml", sclang);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof pi);
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, scconf, &si, &pi);
    DWORD err = ok ? 0 : GetLastError();
    if (out != INVALID_HANDLE_VALUE) CloseHandle(out);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) {
        say("sclang did not start (error %lu)", (unsigned long)err);
        return 2;
    }
    if (g_job) AssignProcessToJobObject(g_job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    say("sclang started (port %u), log %ls", base ? base + 1 : 57120, g_logs);
    return 0;
}
