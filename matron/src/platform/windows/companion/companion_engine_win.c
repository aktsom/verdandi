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
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <winsock2.h>
#include <windows.h>
#include <tlhelp32.h>

#include "companion_ipc.h"
#include "../audio/companion_host.h"
#include "companion_engine_win.h"

static wchar_t g_app[MAX_PATH * 2], g_home[MAX_PATH * 2], g_logs[MAX_PATH * 2];
static HANDLE g_job;
static ULONGLONG g_t0; /* GetTickCount64() at the start of the companion: every line shows the time since */

static double since(void) { return (double)(GetTickCount64() - g_t0) / 1000.0; }

static void say(const char *fmt, ...) {
    char line[600];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(line, sizeof line, fmt, ap);
    va_end(ap);
    fprintf(stderr, "companion: [+%.1f s] %s\n", since(), line);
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
static void rotate_log(const wchar_t *dir, const wchar_t *name, const wchar_t *old);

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

/* a directory junction made without cmd.exe: the same reparse point mklink /J makes (no admin rights). Every cmd.exe the companion started cost a process start (and a virus scan) on the first start of an instance */
typedef struct {
    ULONG ReparseTag;
    USHORT ReparseDataLength;
    USHORT Reserved;
    USHORT SubstituteNameOffset, SubstituteNameLength, PrintNameOffset, PrintNameLength;
    WCHAR PathBuffer[1];
} vc_reparse_mount;

static int make_junction(const wchar_t *target, const wchar_t *link) {
    if (!CreateDirectoryW(link, NULL)) return 0;
    HANDLE h = CreateFileW(link, GENERIC_WRITE, 0, NULL, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        RemoveDirectoryW(link);
        return 0;
    }
    wchar_t sub[MAX_PATH * 2];
    _snwprintf(sub, MAX_PATH * 2, L"\\??\\%ls", target);
    size_t sl = wcslen(sub) * sizeof(WCHAR);
    size_t total = offsetof(vc_reparse_mount, PathBuffer) + sl + sizeof(WCHAR) + sizeof(WCHAR);
    vc_reparse_mount *r = (vc_reparse_mount *)calloc(1, total + 16);
    r->ReparseTag = 0xA0000003; /* IO_REPARSE_TAG_MOUNT_POINT */
    r->ReparseDataLength = (USHORT)(total - 8);
    r->SubstituteNameOffset = 0;
    r->SubstituteNameLength = (USHORT)sl;
    r->PrintNameOffset = (USHORT)(sl + sizeof(WCHAR));
    r->PrintNameLength = 0;
    memcpy(r->PathBuffer, sub, sl);
    DWORD got = 0;
    BOOL ok = DeviceIoControl(h, 0x000900A4 /* FSCTL_SET_REPARSE_POINT */, r, (DWORD)total, NULL, 0, &got, NULL);
    free(r);
    CloseHandle(h);
    if (!ok) {
        RemoveDirectoryW(link);
        return 0;
    }
    return 1;
}

/* a folder of the standalone's home (scripts, audio files, extensions) shown inside the companion's home as a junction (no copy, no admin rights). Only when the standalone's folder exists and the
 * companion's does not: otherwise an empty folder is made. Made directly; cmd.exe's mklink /J is the fallback */
static void link_folder(const wchar_t *standalone, const wchar_t *mine) {
    if (exists(mine)) return;
    if (exists(standalone)) {
        if (!make_junction(standalone, mine)) {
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
    }
    if (!exists(mine)) make_dirs(mine);
}

/* the plug-in asked to stop (or is gone) while this program is still starting (before the audio pump runs and looks at it itself): end now. Started first thing in main() */
static DWORD WINAPI early_guard(LPVOID unused) {
    (void)unused;
    cipc_t c;
    const char *name = vcomp_shm_name();
    if (!name || !*name || cipc_guest_open(&c, name, 20000) != 0) return 0;
    HANDLE plug = c.sh->plugin_pid ? OpenProcess(SYNCHRONIZE, FALSE, (DWORD)c.sh->plugin_pid) : NULL;
    for (;;) {
        if (cipc_load(&c.sh->plug_stop) || (plug && WaitForSingleObject(plug, 0) == WAIT_OBJECT_0)) {
            fprintf(stderr, "companion: [+%.1f s] the plug-in asked to stop (or is gone): ending\n", since());
            fflush(stderr);
            ExitProcess(0);
        }
        if (cipc_load(&c.sh->comp_state) >= CIPC_ST_READY) return 0; /* the pump runs: it looks at the stop flag itself */
        Sleep(100);
    }
}

int vcomp_engine_prepare(void) {
    g_t0 = GetTickCount64();
    {
        HANDLE g = CreateThread(NULL, 0, early_guard, NULL, 0, NULL);
        if (g) CloseHandle(g);
    }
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
        rotate_log(g_logs, L"norns.log", L"norns.1.log"); /* the previous start's log stays beside the new one (a start that was ended early is no longer lost) */
        rotate_log(g_logs, L"norns-out.log", L"norns-out.1.log");
        join(lp, MAX_PATH * 2, g_logs, L"norns.log");
        _wfreopen(lp, L"wb", stderr);
        join(lp, MAX_PATH * 2, g_logs, L"norns-out.log");
        _wfreopen(lp, L"wb", stdout);
        setvbuf(stderr, NULL, _IONBF, 0);
        setvbuf(stdout, NULL, _IONBF, 0); /* (a file is written in blocks of 4 KB otherwise, and the log looks empty while the program runs) */
    }
    {   /* <home>\logs leads to this instance's logs: norns reads logs\sclang.log and engine-reason.txt there to tell WHY the engine is missing (the standalone's home has its logs in <home>\logs) */
        wchar_t ll[MAX_PATH * 2];
        join(ll, MAX_PATH * 2, g_home, L"logs");
        link_folder(g_logs, ll);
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


/* ---- the sound engine: sclang (and the scsynth it starts), watched ---------------------------------------------------------------------------------------------------------------------------------
 * sclang's output comes through a pipe that this program reads (so "sclang printed nothing" is a fact, not a file that was never flushed), goes into sclang.log at once, and is searched for the lines
 * that tell how far sclang got. A watcher thread looks once a second: did sclang end, did it start scsynth, how long has it been silent. When the engine has not answered after 20, 45 and 90 s a snapshot of
 * what sclang is doing (CPU, disk, threads, ports, folders) goes into norns.log and engine-diagnosis.txt, and the reason in plain words into engine-reason.txt (norns shows it on its screen) and into the
 * shared memory (the plug-in's window). */
static HANDLE g_sclang;        /* process handle of sclang (in the job) */
static DWORD g_sclang_pid;
static HANDLE g_logfile;
static volatile LONG g_engine_up, g_engine_failed, g_out_bytes, g_saw_compiling, g_saw_compile_done, g_saw_startup, g_saw_server_ready, g_saw_exited;
static volatile LONG64 g_first_out_ms = -1, g_last_out_ms = -1;
static DWORD g_scsynth_pid;
static LONG64 g_scsynth_ms = -1;
static char g_tail[6][200]; /* the last lines of sclang, and ERROR lines kept apart */
static int g_tail_n;
static char g_err[3][200];
static int g_err_n;
static CRITICAL_SECTION g_lock;
static wchar_t g_reason_path[MAX_PATH * 2], g_diag_path[MAX_PATH * 2];

static void lock_init(void) {
    static int done;
    if (!done) {
        done = 1;
        InitializeCriticalSection(&g_lock);
    }
}

static void write_text_file(const wchar_t *path, const char *text, int append) {
    HANDLE h = CreateFileW(path, append ? FILE_APPEND_DATA : GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, append ? OPEN_ALWAYS : CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return;
    DWORD n;
    WriteFile(h, text, (DWORD)strlen(text), &n, NULL);
    CloseHandle(h);
}

static void note_line(const char *line) {
    char l[200];
    snprintf(l, sizeof l, "%.*s", 190, line);
    size_t n = strlen(l);
    while (n && (l[n - 1] == '\r' || l[n - 1] == '\n')) l[--n] = 0;
    if (!n) return;
    EnterCriticalSection(&g_lock);
    if (g_tail_n < 6) strcpy(g_tail[g_tail_n++], l);
    else {
        memmove(g_tail[0], g_tail[1], 5 * 200);
        strcpy(g_tail[5], l);
    }
    if (strstr(l, "ERROR") || strstr(l, "not found") || strstr(l, "duplicate Class")) {
        if (g_err_n < 3) strcpy(g_err[g_err_n++], l);
    }
    LeaveCriticalSection(&g_lock);
    if (strstr(l, "compiling class library")) {
        if (!g_saw_compiling) say("sclang is compiling its class library");
        g_saw_compiling = 1;
    } else if (strstr(l, "compile done")) {
        if (!g_saw_compile_done) say("sclang compiled its class library");
        g_saw_compile_done = 1;
    } else if (strstr(l, "Norns startup")) {
        if (!g_saw_startup) say("sclang reached norns' start-up");
        g_saw_startup = 1;
    } else if (strstr(l, "server ready") || strstr(l, "Server 'localhost' running")) {
        if (!g_saw_server_ready) say("scsynth answered to sclang (the server is ready)");
        g_saw_server_ready = 1;
    } else if (strstr(l, "exited with exit code")) {
        say("%s", l);
    }
}

static DWORD WINAPI sclang_pipe_reader(LPVOID p) {
    HANDLE rd = (HANDLE)p;
    char buf[2048], line[512];
    size_t ln = 0;
    DWORD n;
    while (ReadFile(rd, buf, sizeof buf, &n, NULL) && n) {
        LONG64 ms = (LONG64)(GetTickCount64() - g_t0);
        if (g_first_out_ms < 0) {
            g_first_out_ms = ms;
            say("sclang printed its first line");
        }
        g_last_out_ms = ms;
        g_out_bytes += (LONG)n;
        if (g_logfile != INVALID_HANDLE_VALUE) {
            DWORD w;
            WriteFile(g_logfile, buf, n, &w, NULL);
        }
        for (DWORD i = 0; i < n; i++) {
            if (buf[i] == '\n') {
                line[ln] = 0;
                note_line(line);
                ln = 0;
            } else if (ln + 1 < sizeof line) line[ln++] = buf[i];
        }
    }
    CloseHandle(rd);
    return 0;
}

static const char *join_tail(char *out, size_t n) {
    out[0] = 0;
    EnterCriticalSection(&g_lock);
    for (int i = 0; i < g_tail_n; i++) {
        size_t u = strlen(out);
        snprintf(out + u, n - u, "%s%s", i ? " | " : "", g_tail[i]);
    }
    LeaveCriticalSection(&g_lock);
    return out;
}

static int port_is_held(unsigned port) { /* UDP on the loopback address (no firewall question) */
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET) return -1;
    struct sockaddr_in a;
    memset(&a, 0, sizeof a);
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    int r = bind(s, (struct sockaddr *)&a, sizeof a);
    int held = r != 0 && WSAGetLastError() == WSAEADDRINUSE;
    closesocket(s);
    return held;
}

static double ft_s(FILETIME f) { return (double)(((ULONGLONG)f.dwHighDateTime << 32) | f.dwLowDateTime) / 1e7; }

/* the scsynth.exe of THIS program folder (0 = none): sclang starts it, but not necessarily as its direct child (a standalone Verdandi has its own scsynth.exe beside, in another folder). also the number of threads of sclang */
static DWORD find_scsynth(DWORD *sclang_threads) {
    DWORD found = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return 0;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof pe;
    size_t applen = wcslen(g_app);
    if (Process32FirstW(snap, &pe)) {
        do {
            if (pe.th32ProcessID == g_sclang_pid && sclang_threads) *sclang_threads = pe.cntThreads;
            if (!found && !_wcsicmp(pe.szExeFile, L"scsynth.exe")) {
                HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
                if (h) {
                    wchar_t path[MAX_PATH * 2];
                    DWORD n = MAX_PATH * 2;
                    if (QueryFullProcessImageNameW(h, 0, path, &n) && n > applen && !_wcsnicmp(path, g_app, applen)) found = pe.th32ProcessID;
                    CloseHandle(h);
                }
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

static void set_reason(int failed, const char *text) {
    char line[CIPC_TEXT];
    snprintf(line, sizeof line, "%s", text);
    vcomp_set_engine(failed ? CIPC_EN_FAILED : CIPC_EN_STARTING, line, 0);
    if (failed) write_text_file(g_reason_path, text, 0);
}

static void snapshot(const char *why) {
    char b[3000], tail[1500];
    FILETIME c, e, k, u;
    IO_COUNTERS io;
    DWORD handles = 0, threads = 0;
    double cpu = -1;
    memset(&io, 0, sizeof io);
    if (g_sclang && GetProcessTimes(g_sclang, &c, &e, &k, &u)) cpu = ft_s(k) + ft_s(u);
    if (g_sclang) {
        GetProcessIoCounters(g_sclang, &io);
        GetProcessHandleCount(g_sclang, &handles);
    }
    find_scsynth(&threads);
    unsigned base = vcomp_port_base();
    DWORD ec = STILL_ACTIVE;
    if (g_sclang) GetExitCodeProcess(g_sclang, &ec);
    join_tail(tail, sizeof tail);
    snprintf(b, sizeof b,
             "--- engine snapshot at +%.1f s (%s)\r\n  sclang: pid %lu, %s, CPU %.2f s, threads %lu, handles %lu, disk read %llu bytes (%llu reads), written %llu bytes\r\n  sclang output: %ld bytes, first line at %s, last at %s; compiling %ld, compiled %ld, norns start-up %ld, server ready %ld\r\n"
             "  scsynth.exe below sclang: %s (pid %lu, first seen +%.1f s)\r\n  ports held (127.0.0.1 UDP): sclang %d crone %d scsynth %d matron %d\r\n  last lines: %s\r\n",
             since(), why, (unsigned long)g_sclang_pid, ec == STILL_ACTIVE ? "running" : "ENDED", cpu, (unsigned long)threads, (unsigned long)handles, (unsigned long long)io.ReadTransferCount, (unsigned long long)io.ReadOperationCount,
             (unsigned long long)io.WriteTransferCount, (long)g_out_bytes, g_first_out_ms < 0 ? "never" : "yes", g_last_out_ms < 0 ? "never" : "yes", (long)g_saw_compiling, (long)g_saw_compile_done, (long)g_saw_startup, (long)g_saw_server_ready,
             g_scsynth_pid ? "yes" : "NO", (unsigned long)g_scsynth_pid, g_scsynth_ms < 0 ? -1.0 : g_scsynth_ms / 1000.0, base ? port_is_held(base + 1) : -1, base ? port_is_held(base + 2) : -1, base ? port_is_held(base + 4) : -1,
             base ? port_is_held(base) : -1, tail[0] ? tail : "(none)");
    fputs(b, stderr);
    fflush(stderr);
    write_text_file(g_diag_path, b, 1);
}

/* the reason, in plain words, why the engine is not there. called when the engine's wait ran out or sclang ended */
static void build_reason(char *out, size_t n, int sclang_ended, DWORD code) {
    char tail[400];
    join_tail(tail, sizeof tail);
    FILETIME c, e, k, u;
    double cpu = -1;
    if (g_sclang && GetProcessTimes(g_sclang, &c, &e, &k, &u)) cpu = ft_s(k) + ft_s(u);
    if (sclang_ended) snprintf(out, n, "sclang ended by itself (exit code 0x%08lx) after %.0f s%s%s", (unsigned long)code, since(), g_err_n ? ": " : "", g_err_n ? g_err[0] : "");
    else if (g_first_out_ms < 0) snprintf(out, n, "sclang has run for %.0f s and printed nothing (CPU %.1f s): it is blocked or very slow before its first line (virus scanner, firewall question, disk). See engine-diagnosis.txt", since(), cpu);
    else if (!g_saw_compile_done) snprintf(out, n, "sclang did not finish compiling its class library (last line: %s)", tail);
    else if (!g_saw_startup) snprintf(out, n, "sclang compiled its classes but did not reach norns' start-up code%s%s", g_err_n ? ": " : "", g_err_n ? g_err[0] : "");
    else if (!g_scsynth_pid) snprintf(out, n, "sclang started norns' engine code but scsynth.exe was never started%s%s", g_err_n ? ": " : "", g_err_n ? g_err[0] : (tail[0] ? tail : ""));
    else snprintf(out, n, "scsynth.exe runs (pid %lu) but the engine did not answer to norns", (unsigned long)g_scsynth_pid);
}

static void rotate_log(const wchar_t *dir, const wchar_t *name, const wchar_t *old) {
    wchar_t a[MAX_PATH * 2], b[MAX_PATH * 2];
    join(a, MAX_PATH * 2, dir, name);
    join(b, MAX_PATH * 2, dir, old);
    MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING);
}

static DWORD WINAPI engine_watcher(LPVOID unused) {
    (void)unused;
    int shown20 = 0, shown45 = 0, shown90 = 0;
    for (;;) {
        Sleep(500);
        if (g_engine_up) return 0;
        double t = since();
        if (!g_scsynth_pid) {
            DWORD pid = find_scsynth(NULL);
            if (pid) {
                g_scsynth_pid = pid;
                g_scsynth_ms = (LONG64)(GetTickCount64() - g_t0);
                say("scsynth.exe started (pid %lu, port %u)", (unsigned long)pid, vcomp_port_base() ? vcomp_port_base() + 4 : 57110);
            }
        }
        if (g_sclang && WaitForSingleObject(g_sclang, 0) == WAIT_OBJECT_0 && !g_saw_exited) {
            DWORD code = 0;
            GetExitCodeProcess(g_sclang, &code);
            g_saw_exited = 1;
            char why[400];
            build_reason(why, sizeof why, 1, code);
            say("%s", why);
            snapshot("sclang ended");
            g_engine_failed = 1;
            set_reason(1, why);
            return 0;
        }
        if ((t > 20 && !shown20) || (t > 45 && !shown45) || (t > 90 && !shown90)) {
            if (t > 90) shown90 = 1;
            else if (t > 45) shown45 = 1;
            else shown20 = 1;
            char why[400];
            build_reason(why, sizeof why, 0, 0);
            snapshot("the engine has not answered yet");
            char msg[CIPC_TEXT];
            snprintf(msg, sizeof msg, "the sound engine is still starting: %.100s", why);
            vcomp_set_engine(CIPC_EN_STARTING, msg, 0);
        }
    }
}

/* matron says SuperCollider answered (oracle.cc: /crone/ready) */
void vcomp_engine_ready(void) {
    if (g_engine_up) return;
    g_engine_up = 1;
    g_engine_failed = 0;
    if (!g_scsynth_pid) {
        DWORD pid = find_scsynth(NULL);
        if (pid) {
            g_scsynth_pid = pid;
            g_scsynth_ms = (LONG64)(GetTickCount64() - g_t0);
            say("scsynth.exe started (pid %lu, port %u)", (unsigned long)pid, vcomp_port_base() ? vcomp_port_base() + 4 : 57110);
        }
    }
    char msg[CIPC_TEXT];
    snprintf(msg, sizeof msg, "the sound engine is up (after %.1f s)", since());
    say("%s", msg);
    vcomp_set_engine(CIPC_EN_UP, msg, (unsigned)(GetTickCount64() - g_t0));
    DeleteFileW(g_reason_path);
}

/* matron's wait for SuperCollider ran out (hello.cc): the reason goes to the log, the screen (engine-reason.txt) and the plug-in */
void vcomp_engine_timeout(void) {
    if (g_engine_up) return;
    char why[400];
    DWORD code = 0;
    int ended = g_sclang && WaitForSingleObject(g_sclang, 0) == WAIT_OBJECT_0;
    if (ended) GetExitCodeProcess(g_sclang, &code);
    build_reason(why, sizeof why, ended, code);
    say("the sound engine did not answer: %s", why);
    snapshot("norns gave up waiting for SuperCollider");
    g_engine_failed = 1;
    set_reason(1, why);
}

int vcomp_engine_start(void) {
    wchar_t sclang[MAX_PATH * 2], scconf[MAX_PATH * 2];
    lock_init();
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
    join(g_reason_path, MAX_PATH * 2, g_logs, L"engine-reason.txt");
    join(g_diag_path, MAX_PATH * 2, g_logs, L"engine-diagnosis.txt");
    DeleteFileW(g_reason_path);
    DeleteFileW(g_diag_path);
    join(sclang, MAX_PATH * 2, g_app, L"supercollider\\sclang.exe");
    join(scconf, MAX_PATH * 2, g_home, L".config\\SuperCollider");
    vcomp_set_engine(CIPC_EN_STARTING, "starting the sound engine (SuperCollider)", 0);
    if (!exists(sclang)) {
        say("the sound engine (SuperCollider) is missing in the program folder: Verdandi starts without engines");
        g_engine_failed = 1;
        set_reason(1, "SuperCollider (supercollider\\sclang.exe) is missing in the program folder");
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
    rotate_log(g_logs, L"sclang.log", L"sclang.1.log");
    join(lp, MAX_PATH * 2, g_logs, L"sclang.log");
    g_logfile = CreateFileW(lp, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    HANDLE rd = NULL, wr = NULL;
    if (!CreatePipe(&rd, &wr, &sa, 0)) {
        say("cannot make the pipe for sclang's output (error %lu)", (unsigned long)GetLastError());
        set_reason(1, "cannot make the pipe for sclang's output");
        return 2;
    }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
    STARTUPINFOW si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = wr;
    si.hStdError = wr;
    wchar_t cmd[MAX_PATH * 5];
    unsigned base = vcomp_port_base();
    if (base) _snwprintf(cmd, MAX_PATH * 5, L"\"%ls\" -D -u %u -l sclang_conf.yaml", sclang, base + 1); /* -u: sclang's own UDP port (matron sends to it) */
    else _snwprintf(cmd, MAX_PATH * 5, L"\"%ls\" -D -l sclang_conf.yaml", sclang);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof pi);
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, CREATE_NO_WINDOW | CREATE_SUSPENDED, NULL, scconf, &si, &pi);
    DWORD err = ok ? 0 : GetLastError();
    if (wr) CloseHandle(wr);
    if (nul != INVALID_HANDLE_VALUE) CloseHandle(nul);
    if (!ok) {
        CloseHandle(rd);
        say("sclang did not start (error %lu)", (unsigned long)err);
        g_engine_failed = 1;
        char m[200];
        snprintf(m, sizeof m, "Windows could not start sclang.exe (error %lu); an antivirus program may have blocked it", (unsigned long)err);
        set_reason(1, m);
        return 2;
    }
    if (g_job) AssignProcessToJobObject(g_job, pi.hProcess);
    g_sclang_pid = pi.dwProcessId;
    g_sclang = pi.hProcess; /* kept: the watcher asks it whether sclang is alive */
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    HANDLE t = CreateThread(NULL, 0, sclang_pipe_reader, rd, 0, NULL);
    if (t) CloseHandle(t);
    t = CreateThread(NULL, 0, engine_watcher, NULL, 0, NULL);
    if (t) CloseHandle(t);
    say("sclang started (pid %lu, port %u), log %ls", (unsigned long)g_sclang_pid, base ? base + 1 : 57120, g_logs);
    return 0;
}
