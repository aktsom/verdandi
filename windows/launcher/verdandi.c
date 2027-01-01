/*
 * Verdandi.exe: the Windows launcher (milestone M1). double-click it. plain Win32 C, no dependencies, no admin rights.
 * what it does, in order:
 *   1. one copy at a time (a named mutex); a second start brings the window of the first to the front instead.
 *   2. the user's folder: %USERPROFILE%\Verdandi (VERDANDI_HOME or --home= name another): dust, logs, logs\crash, cache, .config\SuperCollider. the program folder is linked into it as
 *      "norns" (a directory junction, which needs no rights), because norns reads $HOME/norns/lua and $HOME/norns/resources.
 *   3. checks that the pieces are there and says in plain words what is missing (a dialog, and the same text in logs\launcher.log).
 *   4. writes sclang's configuration, starts norns.exe, then sclang.exe (the sound engines) in the background, both with their output in logs\ (the previous logs are kept as .1 .2 .3).
 *      sclang gets only RELATIVE ASCII arguments and its own folder as the working directory: it reads its command line in the ANSI code page (M0 finding).
 *      no sound device is used in M1: scsynth runs on Verdandi's null audio driver (VERDANDI_NULL_AUDIO=1).
 *   5. waits for norns.exe; when it ends, everything it started ends (a job object). a crash is reported with the place of the crash report.
 * options: --headless (no windows: SDL dummy video driver, messages only in the log; for tests), --null-audio (no sound card), --no-sclang, --no-norns (prepare and stop), --home=DIR, --exit-after=SECONDS, --version.
 */
#ifndef UNICODE
#define UNICODE
#endif
#ifndef _UNICODE
#define _UNICODE
#endif
#include <winsock2.h> /* (before windows.h) */
#include <windows.h>
#include <iphlpapi.h>

#include <shellapi.h>
#include <tlhelp32.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

#include "plugin_heal.h"
#include "pack_refresh.h"
#include "maiden_port.h"
#include "console_port.h"
#include "dup_heal.h"
#include "sc_fail.h"
#include "server_watch.h"
#include "../twins/twins_hook.h" /* the script twins: its engine is built on this PC (plugin/docs/phase-twins-engine.md) */

#define VERDANDI_LAUNCHER_VERSION "0.2 (M2)"

static wchar_t g_app[MAX_PATH * 2];  /* program folder, no trailing backslash */
static wchar_t g_home[MAX_PATH * 2]; /* user's folder */
static int g_headless;
static HANDLE g_job;
static FILE *g_log;

/* ---------- helpers ---------- */

static void utf8(const wchar_t *w, char *out, size_t n) {
    int r = WideCharToMultiByte(CP_UTF8, 0, w, -1, out, (int)n, NULL, NULL);
    if (r <= 0) {
        out[0] = 0;
    }
}

static void say(const wchar_t *fmt, ...) {
    wchar_t msg[8192];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(msg, 8191, fmt, ap);
    va_end(ap);
    msg[8191] = 0;
    char u[16384];
    utf8(msg, u, sizeof u);
    SYSTEMTIME t;
    GetLocalTime(&t);
    static ULONGLONG t0;
    if (t0 == 0) {
        t0 = GetTickCount64();
    }
    if (g_log) {
        /* the time of day with milliseconds, and the seconds since the launcher's first line: where the time of a start or restart goes */
        fprintf(g_log, "%04d-%02d-%02d %02d:%02d:%02d.%03d launcher: [+%.1f s] %s\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, (double)(GetTickCount64() - t0) / 1000.0, u);
        fflush(g_log);
    }
    fprintf(stderr, "launcher: %s\n", u);
}

/* a message for the person: a dialog (the same words go to the log). headless: log only */
static void tell_user(const wchar_t *title, UINT icon, const wchar_t *fmt, ...) {
    wchar_t msg[2048];
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf(msg, 2047, fmt, ap);
    va_end(ap);
    msg[2047] = 0;
    say(L"%ls: %ls", title, msg);
    if (!g_headless) {
        MessageBoxW(NULL, msg, title, MB_OK | icon | MB_SETFOREGROUND);
    }
}

static int exists(const wchar_t *p) { return GetFileAttributesW(p) != INVALID_FILE_ATTRIBUTES; }
static int is_dir(const wchar_t *p) {
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY);
}

static void join(wchar_t *out, size_t n, const wchar_t *a, const wchar_t *b) { _snwprintf(out, n, L"%ls\\%ls", a, b); out[n - 1] = 0; }

static int make_dirs(const wchar_t *path) {
    wchar_t p[MAX_PATH * 2];
    wcsncpy(p, path, MAX_PATH * 2 - 1);
    p[MAX_PATH * 2 - 1] = 0;
    for (wchar_t *c = p + 3; *c; c++) {
        if (*c == L'\\') {
            *c = 0;
            CreateDirectoryW(p, NULL);
            *c = L'\\';
        }
    }
    CreateDirectoryW(p, NULL);
    return is_dir(p);
}

/* C:\Users\me\Verdandi -> C:/Users/me/Verdandi (what norns and Lua expect in HOME) */
static void fwd(const wchar_t *in, wchar_t *out, size_t n) {
    wcsncpy(out, in, n - 1);
    out[n - 1] = 0;
    for (wchar_t *c = out; *c; c++) {
        if (*c == L'\\') {
            *c = L'/';
        }
    }
}

#define VERDANDI_EXIT_RESTART 42 /* norns.exe: SYSTEM > RESTART (matron/src/system_cmd.cc) */
static void set_env(const wchar_t *k, const wchar_t *v) { SetEnvironmentVariableW(k, v); }

/* keep the last logs: name.log -> name.1.log -> name.2.log -> name.3.log */
static void rotate(const wchar_t *dir, const wchar_t *name) {
    wchar_t a[MAX_PATH * 2], b[MAX_PATH * 2];
    for (int i = 3; i >= 1; i--) {
        if (i == 3) {
            _snwprintf(a, MAX_PATH * 2, L"%ls\\%ls.%d.log", dir, name, i);
            DeleteFileW(a);
        }
        if (i == 1) {
            _snwprintf(a, MAX_PATH * 2, L"%ls\\%ls.log", dir, name);
        } else {
            _snwprintf(a, MAX_PATH * 2, L"%ls\\%ls.%d.log", dir, name, i - 1);
        }
        _snwprintf(b, MAX_PATH * 2, L"%ls\\%ls.%d.log", dir, name, i);
        if (i < 3) {
            DeleteFileW(b);
        }
        MoveFileW(a, b);
    }
}

static int run_hidden(const wchar_t *cmdline, DWORD *code) {
    STARTUPINFOW si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    wchar_t buf[2048];
    wcsncpy(buf, cmdline, 2047);
    buf[2047] = 0;
    if (!CreateProcessW(NULL, buf, NULL, NULL, FALSE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        return 0;
    }
    WaitForSingleObject(pi.hProcess, 15000);
    if (code) {
        GetExitCodeProcess(pi.hProcess, code);
    }
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return 1;
}

/* ---------- the pieces ---------- */

/* <home>\norns must lead to the program folder: a junction (no rights needed). 1 = ok */
static int link_program_folder(void) {
    if (GetEnvironmentVariableW(L"VERDANDI_NO_LINK", NULL, 0) > 0) { /* tests under Wine, which cannot make junctions */
        say(L"VERDANDI_NO_LINK is set: the program folder is not linked into the user folder");
        return 1;
    }
    wchar_t link[MAX_PATH * 2];
    join(link, MAX_PATH * 2, g_home, L"norns");
    DWORD a = GetFileAttributesW(link);
    if (a != INVALID_FILE_ATTRIBUTES) {
        if (a & FILE_ATTRIBUTE_REPARSE_POINT) {
            RemoveDirectoryW(link); /* removes the link only; made again below, in case the program folder moved */
        } else {
            tell_user(L"Verdandi", MB_ICONERROR, L"The folder %ls already exists and is not a link to the Verdandi program folder.\n\nRename or move it (it may hold files of yours), then start Verdandi again.", link);
            return 0;
        }
    }
    wchar_t cmd[MAX_PATH * 5];
    _snwprintf(cmd, MAX_PATH * 5, L"cmd.exe /d /c mklink /J \"%ls\" \"%ls\"", link, g_app);
    DWORD code = 1;
    if (!run_hidden(cmd, &code) || code != 0 || !exists(link)) {
        tell_user(L"Verdandi", MB_ICONERROR, L"Verdandi could not link its program folder into %ls (mklink /J failed).\n\nIs the folder on a drive that does not allow links (a network drive, FAT)? Unpack Verdandi on a normal local drive.", g_home);
        return 0;
    }
    return 1;
}

static void write_sclang_conf(const wchar_t *dir) {
    wchar_t path[MAX_PATH * 2], app[MAX_PATH * 2], home[MAX_PATH * 2];
    join(path, MAX_PATH * 2, dir, L"sclang_conf.yaml");
    fwd(g_app, app, MAX_PATH * 2);
    fwd(g_home, home, MAX_PATH * 2);
    FILE *f = _wfopen(path, L"wb");
    if (!f) {
        say(L"cannot write %ls", path);
        return;
    }
    char a[MAX_PATH * 4], h[MAX_PATH * 4];
    utf8(app, a, sizeof a);
    utf8(home, h, sizeof h);
    fprintf(f, "includePaths:\n    - \"%s/sc/core\"\n    - \"%s/sc/engines\"\n", a, a);
    fprintf(f, "    - \"%s/sc/linux\"\n    - \"%s/sc/linux-compat\"\n    - \"%s/sc/desktop-safe\"\n    - \"%s/dust\"\n", a, a, a, h); /* sc/desktop-safe (not "windows": sclang skips folders named after a platform it is not running on): a failing extension does not stop the start-up (VerdandiSafeInit.sc), the pack check */
    fprintf(f, "    - \"%s/.local/share/SuperCollider/Extensions\"\n", h); /* M7 round 3: the per-user extensions folder of a real norns, where scripts install engines and quarks (docs/port/phase-m7.md section 8) */
    fprintf(f, "    - \"%s/extensions\"\n", h); /* M6: plug-in packs seeded from extensions-seed (mi-UGens, NamAmp) and what a script installs there */
    fprintf(f, "excludePaths:\n    []\npostInlineWarnings: false\n");
    fclose(f);
}

/* the output of a program goes through a pipe to a thread of the launcher that writes the log: a line that repeats (a message every few milliseconds when something is wrong)
 * is written once with a note "(repeated N more times)", so the log stays readable and small. what comes after a crash is still written (the pipe is read to its end). */
typedef struct {
    HANDLE read;
    HANDLE file;
    HANDLE thread;
} pump_t;
static pump_t g_pumps[4];
static int g_npumps;

static void pump_write(HANDLE file, const char *text, size_t n) {
    DWORD done;
    WriteFile(file, text, (DWORD)n, &done, NULL);
}

static void pump_flush_repeat(HANDLE file, unsigned long repeats) {
    if (repeats > 0) {
        char note[96];
        int n = snprintf(note, sizeof note, "   (the line above repeated %lu more times)\n", repeats);
        pump_write(file, note, (size_t)n);
    }
}

static DWORD WINAPI pump_thread(LPVOID arg) {
    pump_t *pt = (pump_t *)arg;
    char buf[4096];
    char line[2048], last[2048];
    size_t len = 0, lastlen = 0;
    unsigned long repeats = 0;
    DWORD got;
    last[0] = 0;
    for (;;) {
        BOOL ok = ReadFile(pt->read, buf, sizeof buf, &got, NULL);
        if (!ok || got == 0) {
            break;
        }
        for (DWORD i = 0; i < got; i++) {
            char c = buf[i];
            if (c != '\n' && len < sizeof line - 2) {
                line[len++] = c;
            }
            if (c == '\n') {
                line[len++] = '\n';
                if (len == lastlen && memcmp(line, last, len) == 0) {
                    repeats++;
                } else {
                    pump_flush_repeat(pt->file, repeats);
                    repeats = 0;
                    pump_write(pt->file, line, len);
                    memcpy(last, line, len);
                    lastlen = len;
                }
                len = 0;
            }
        }
    }
    pump_flush_repeat(pt->file, repeats);
    if (len > 0) {
        pump_write(pt->file, line, len); /* the last line without a newline */
    }
    CloseHandle(pt->read);
    CloseHandle(pt->file);
    return 0;
}

/* the write end of a pipe for a child (inheritable); the read end goes to a pump thread that writes name.log */
static HANDLE open_log_for_child(const wchar_t *dir, const wchar_t *name) {
    wchar_t p[MAX_PATH * 2];
    _snwprintf(p, MAX_PATH * 2, L"%ls\\%ls.log", dir, name);
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE file = CreateFileW(p, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    HANDLE rd = NULL, wr = NULL;
    if (file == INVALID_HANDLE_VALUE || g_npumps >= 4 || !CreatePipe(&rd, &wr, &sa, 0)) {
        if (file != INVALID_HANDLE_VALUE) {
            /* no pipe: the child writes the file itself, as before */
            HANDLE dup = INVALID_HANDLE_VALUE;
            DuplicateHandle(GetCurrentProcess(), file, GetCurrentProcess(), &dup, 0, TRUE, DUPLICATE_SAME_ACCESS);
            CloseHandle(file);
            return dup;
        }
        return INVALID_HANDLE_VALUE;
    }
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    pump_t *pt = &g_pumps[g_npumps];
    pt->read = rd;
    pt->file = file;
    pt->thread = CreateThread(NULL, 0, pump_thread, pt, 0, NULL);
    if (!pt->thread) {
        CloseHandle(rd);
        CloseHandle(file);
        CloseHandle(wr);
        return INVALID_HANDLE_VALUE;
    }
    g_npumps++;
    return wr;
}

/* after the children are gone: the pumps have read their pipes to the end; waits a moment for the last lines to be written */
static void pumps_finish(void) {
    for (int i = 0; i < g_npumps; i++) {
        WaitForSingleObject(g_pumps[i].thread, 3000);
        CloseHandle(g_pumps[i].thread);
    }
    g_npumps = 0;
}

/* starts a program in the job object with its output in a log. cwd is the working folder; cmdline uses relative names when the program is sclang */
static HANDLE start_child(const wchar_t *exe, const wchar_t *args, const wchar_t *cwd, const wchar_t *logdir, const wchar_t *logname, DWORD *err) {
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE out = open_log_for_child(logdir, logname);
    HANDLE nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa, OPEN_EXISTING, 0, NULL);
    STARTUPINFOW si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = out;
    si.hStdError = out;
    wchar_t cmd[MAX_PATH * 5];
    _snwprintf(cmd, MAX_PATH * 5, L"\"%ls\" %ls", exe, args);
    PROCESS_INFORMATION pi;
    memset(&pi, 0, sizeof pi);
    DWORD flags = CREATE_NO_WINDOW | CREATE_SUSPENDED;
    BOOL ok = CreateProcessW(NULL, cmd, NULL, NULL, TRUE, flags, NULL, cwd, &si, &pi);
    *err = ok ? 0 : GetLastError();
    if (out != INVALID_HANDLE_VALUE) {
        CloseHandle(out);
    }
    if (nul != INVALID_HANDLE_VALUE) {
        CloseHandle(nul);
    }
    if (!ok) {
        return NULL;
    }
    if (g_job) {
        AssignProcessToJobObject(g_job, pi.hProcess);
    }
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

static int g_copy_over = 0; /* 1: copy_tree replaces files that are there (the patched copy of maiden's page) */
/* copy a folder tree (the seeded scripts); existing files are left alone */
static void copy_tree(const wchar_t *from, const wchar_t *to) {
    wchar_t pat[MAX_PATH * 2];
    join(pat, MAX_PATH * 2, from, L"*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) {
        return;
    }
    make_dirs(to);
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) {
            continue;
        }
        wchar_t a[MAX_PATH * 2], b[MAX_PATH * 2];
        join(a, MAX_PATH * 2, from, fd.cFileName);
        join(b, MAX_PATH * 2, to, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            copy_tree(a, b);
        } else {
            CopyFileW(a, b, !g_copy_over);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

/* first start: dust\code is empty and the program folder has dust-seed\code, so SELECT has something to show. a folder with anything in it is never touched */
static void seed_scripts(const wchar_t *dust) {
    wchar_t seed[MAX_PATH * 2], code[MAX_PATH * 2], pat[MAX_PATH * 2];
    join(seed, MAX_PATH * 2, g_app, L"dust-seed\\code");
    join(code, MAX_PATH * 2, dust, L"code");
    if (!exists(seed)) {
        return;
    }
    join(pat, MAX_PATH * 2, code, L"*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        int any = 0;
        do {
            if (wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L"..")) {
                any = 1;
            }
        } while (!any && FindNextFileW(h, &fd));
        FindClose(h);
        if (any) {
            return;
        }
    }
    copy_tree(seed, code);
    say(L"first start: the scripts of dust-seed were copied to %ls", code);
}

/* ---- M6: plug-ins, the extensions folder, maiden ---- */
static void append_manifest(const wchar_t *line) {
    wchar_t dir[MAX_PATH * 2], path[MAX_PATH * 2];
    join(dir, MAX_PATH * 2, g_home, L"disabled");
    make_dirs(dir);
    join(path, MAX_PATH * 2, dir, L"MANIFEST.txt");
    FILE *f = _wfopen(path, L"ab");
    if (!f) return;
    char u[2048];
    utf8(line, u, sizeof u);
    fprintf(f, "%s\r\n", u);
    fclose(f);
}

/* a plug-in (.scx) of the wrong kind (Raspberry Pi, Mac, ARM) is moved to <home>\disabled with a line in MANIFEST.txt: sclang would stop at it. root is walked; rel is the path below `base` */
static int heal_tree(const wchar_t *base, const wchar_t *dir, int depth) {
    wchar_t pat[MAX_PATH * 2];
    join(pat, MAX_PATH * 2, dir, L"*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int moved = 0;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        wchar_t full[MAX_PATH * 2];
        join(full, MAX_PATH * 2, dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth < 8 && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) moved += heal_tree(base, full, depth + 1);
            continue;
        }
        size_t n = wcslen(fd.cFileName);
        if (n < 5 || _wcsicmp(fd.cFileName + n - 4, L".scx") != 0) continue;
        unsigned char buf[4096];
        size_t got = 0;
        FILE *f = _wfopen(full, L"rb");
        if (f) { got = fread(buf, 1, sizeof buf, f); fclose(f); }
        ph_kind k = ph_classify(buf, got);
        if (k == PH_PE_X64) continue;
        wchar_t to[MAX_PATH * 2], todir[MAX_PATH * 2], line[MAX_PATH * 4];
        const wchar_t *rel = full + wcslen(base) + 1;
        join(todir, MAX_PATH * 2, g_home, L"disabled");
        join(to, MAX_PATH * 2, todir, rel);
        wchar_t *slash = wcsrchr(to, L'\\');
        if (slash) { *slash = 0; make_dirs(to); *slash = L'\\'; }
        if (MoveFileExW(full, to, MOVEFILE_COPY_ALLOWED | MOVEFILE_REPLACE_EXISTING)) {
            wchar_t what[160];
            MultiByteToWideChar(CP_UTF8, 0, ph_words(k), -1, what, 160);
            _snwprintf(line, MAX_PATH * 4, L"%ls  moved from %ls to disabled\\%ls: %ls", L"plug-in heal", full, rel, what);
            say(L"plug-in heal: %ls is %ls: moved to disabled\\%ls (sclang would stop at it)", full, what, rel);
            append_manifest(line);
            moved++;
        } else {
            say(L"plug-in heal: %ls is not a Windows x86-64 plug-in and could not be moved (error %lu)", full, (unsigned long)GetLastError());
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return moved;
}

static void heal_plugins(void) {
    wchar_t a[MAX_PATH * 2];
    join(a, MAX_PATH * 2, g_home, L"dust\\code");
    if (exists(a)) heal_tree(a, a, 0);
    join(a, MAX_PATH * 2, g_home, L"extensions");
    if (exists(a)) heal_tree(a, a, 0);
    join(a, MAX_PATH * 2, g_home, L".local\\share\\SuperCollider\\Extensions");
    if (exists(a)) heal_tree(a, a, 0);
}

/* plug-in packs shipped in the program folder (extensions-seed\<pack>\...: mi-UGens, NamAmp for Windows) are copied to <home>\extensions when the pack is not there yet; nothing is ever overwritten */
/* the first line of a small text file (a pack marker) as UTF-8-ish text, cleaned; "" when it is not there */
static void read_marker(const wchar_t *dir, const wchar_t *name, char *out, size_t n) {
    wchar_t p[MAX_PATH * 2];
    char buf[256];
    out[0] = 0;
    join(p, MAX_PATH * 2, dir, name);
    FILE *f = _wfopen(p, L"rb");
    if (!f) return;
    size_t got = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[got] = 0;
    pack_id_clean(buf, out, n);
}

/* how many Windows x86-64 and how many other plug-ins (.scx) are below dir (depth-limited) */
static void count_scx(const wchar_t *dir, int depth, int *x64, int *other) {
    wchar_t pat[MAX_PATH * 2];
    join(pat, MAX_PATH * 2, dir, L"*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        wchar_t full[MAX_PATH * 2];
        join(full, MAX_PATH * 2, dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth < 6) count_scx(full, depth + 1, x64, other);
        } else {
            size_t n = wcslen(fd.cFileName);
            if (n > 4 && !_wcsicmp(fd.cFileName + n - 4, L".scx")) {
                unsigned char b[4096];
                size_t got = 0;
                FILE *f = _wfopen(full, L"rb");
                if (f) {
                    got = fread(b, 1, sizeof b, f);
                    fclose(f);
                }
                if (ph_classify(b, got) == PH_PE_X64) (*x64)++;
                else (*other)++;
            }
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

/* a folder of the extensions moved to <home>\disabled\<name>[-n]: never deleted. returns 1 when moved; old receives the new place */
static int move_to_disabled(const wchar_t *from, const wchar_t *name, const wchar_t *suffix, wchar_t *old) {
    wchar_t dis[MAX_PATH * 2], nm[MAX_PATH];
    join(dis, MAX_PATH * 2, g_home, L"disabled");
    make_dirs(dis);
    for (int k = 0; k < 100; k++) {
        if (k == 0) _snwprintf(nm, MAX_PATH, L"%ls-%ls", name, suffix);
        else _snwprintf(nm, MAX_PATH, L"%ls-%ls-%d", name, suffix, k + 1);
        join(old, MAX_PATH * 2, dis, nm);
        if (!exists(old) && MoveFileExW(from, old, MOVEFILE_COPY_ALLOWED)) return 1;
    }
    return 0;
}

/* plug-in packs of extensions-seed (docs/port/phase-m7.md sections 3 and 9). WHERE a pack goes is in its PACK-TARGET.txt: "user" = <home>\.local\share\SuperCollider\Extensions (the folder a norns script or mod looks
 * in: the emplaitress mod searches it for MiPlaits.sc and downloads and unpacks a Linux copy when it is not there), anything else = <home>\extensions. a pack that is not in its place yet is copied; one of ours that sits in
 * the other place (an earlier build seeded it there) is moved to <home>\disabled; a pack of ours that carries another PACK-ID.txt, or the pack of the first release (none), or a copy that cannot work here (the
 * Linux build that a mod unpacked: no Windows x86-64 plug-in in it) is REPLACED: the old folder is moved to <home>\disabled first (never deleted), then the new one is copied. nothing else is touched (pack_refresh.h) */
static void seed_extensions(void) {
    wchar_t seed[MAX_PATH * 2], pat[MAX_PATH * 2], dst_ext[MAX_PATH * 2], dst_user[MAX_PATH * 2];
    join(seed, MAX_PATH * 2, g_app, L"extensions-seed");
    join(dst_ext, MAX_PATH * 2, g_home, L"extensions");
    join(dst_user, MAX_PATH * 2, g_home, L".local\\share\\SuperCollider\\Extensions");
    make_dirs(dst_ext);
    make_dirs(dst_user);
    if (!exists(seed)) return;
    join(pat, MAX_PATH * 2, seed, L"*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        wchar_t from[MAX_PATH * 2], to[MAX_PATH * 2], alt[MAX_PATH * 2], t[MAX_PATH * 2], old[MAX_PATH * 2];
        char seed_id[128], inst_id[128], alt_id[128], tgt[32];
        join(from, MAX_PATH * 2, seed, fd.cFileName);
        read_marker(from, L"PACK-ID.txt", seed_id, sizeof seed_id);
        read_marker(from, L"PACK-TARGET.txt", tgt, sizeof tgt);
        int to_user = pack_target_of(tgt) == PACK_IN_USER;
        join(to, MAX_PATH * 2, to_user ? dst_user : dst_ext, fd.cFileName);
        join(alt, MAX_PATH * 2, to_user ? dst_ext : dst_user, fd.cFileName);
        /* an earlier build seeded it into the other place */
        if (seed_id[0] && exists(alt)) {
            read_marker(alt, L"PACK-ID.txt", alt_id, sizeof alt_id);
            join(t, MAX_PATH * 2, alt, L"SOURCE-REVISION.txt");
            int first = exists(t);
            join(t, MAX_PATH * 2, alt, L"plugins");
            first = first && exists(t);
            if (pack_legacy_place(1, alt_id, first)) {
                if (move_to_disabled(alt, fd.cFileName, L"moved", old)) say(L"plug-in pack %ls: the copy in %ls (seeded there by an earlier build) was moved to %ls: the pack now lives in %ls", fd.cFileName, to_user ? L"extensions" : L"the per-user folder", old, to_user ? L"the per-user folder (.local\\share\\SuperCollider\\Extensions): that is where scripts and mods look for it" : L"extensions");
                else say(L"plug-in pack %ls: the copy in the other place could not be moved to disabled\\ (in use?)", fd.cFileName);
            }
        }
        read_marker(to, L"PACK-ID.txt", inst_id, sizeof inst_id);
        int there = exists(to);
        join(t, MAX_PATH * 2, to, L"SOURCE-REVISION.txt");
        int first_release = there && exists(t);
        join(t, MAX_PATH * 2, to, L"plugins");
        first_release = first_release && exists(t);
        int x64 = 0, other = 0;
        if (there && !inst_id[0]) count_scx(to, 0, &x64, &other);
        pack_action act = pack_decide(there, seed_id, inst_id, first_release, there && !inst_id[0] && x64 == 0);
        if (act == PACK_REPLACE) {
            if (!move_to_disabled(to, fd.cFileName, L"replaced", old)) {
                say(L"plug-in pack %ls: the old copy could not be moved to disabled\\ (is a program using it?): it stays as it is", fd.cFileName);
                continue;
            }
            say(L"plug-in pack %ls: the old copy (marker '%hs'%ls) was moved to %ls, the new one (marker '%hs') is copied", fd.cFileName, inst_id[0] ? inst_id : "none", (!inst_id[0] && !first_release) ? L", no Windows plug-in in it: a Linux build that a script or mod unpacked" : L"", old, seed_id);
            there = 0;
        }
        if (!there) {
            copy_tree(from, to);
            say(L"plug-in pack %ls was copied to %ls", fd.cFileName, to);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

/* ---- the duplicate guard (dup_heal.h) on Windows: the file system behind its table ---- */
static void dh_wide(const char *u, wchar_t *w, size_t n) {
    MultiByteToWideChar(CP_UTF8, 0, u, -1, w, (int)n);
    for (wchar_t *q = w; *q; q++) if (*q == L'/') *q = L'\\';
}
static int dh_win_listdir(const char *dir, void (*cb)(const char *, int, void *), void *ud) {
    wchar_t wd[MAX_PATH * 2], pat[MAX_PATH * 2 + 4];
    dh_wide(dir, wd, MAX_PATH * 2);
    join(pat, MAX_PATH * 2 + 4, wd, L"*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return -1;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue; /* no junction loops */
        char u[MAX_PATH * 4];
        utf8(fd.cFileName, u, sizeof u);
        cb(u, (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0, ud);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return 0;
}
static char *dh_win_readfile(const char *path) {
    wchar_t w[MAX_PATH * 2];
    dh_wide(path, w, MAX_PATH * 2);
    FILE *f = _wfopen(w, L"rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 2000000) {
        fclose(f);
        return NULL;
    }
    char *b = (char *)malloc((size_t)n + 1);
    if (!b) {
        fclose(f);
        return NULL;
    }
    size_t got = fread(b, 1, (size_t)n, f);
    b[got] = 0;
    fclose(f);
    return b;
}
static int dh_win_exists(const char *path) {
    wchar_t w[MAX_PATH * 2];
    dh_wide(path, w, MAX_PATH * 2);
    return exists(w);
}
static int dh_win_move(const char *from, const char *to) {
    wchar_t a[MAX_PATH * 2], b[MAX_PATH * 2];
    dh_wide(from, a, MAX_PATH * 2);
    dh_wide(to, b, MAX_PATH * 2);
    return MoveFileExW(a, b, MOVEFILE_COPY_ALLOWED) ? 0 : -1;
}
static void dh_win_mkdirs(const char *path) {
    wchar_t w[MAX_PATH * 2];
    dh_wide(path, w, MAX_PATH * 2);
    make_dirs(w);
}
static void dh_win_log(const char *line) {
    wchar_t w[8192];
    MultiByteToWideChar(CP_UTF8, 0, line, -1, w, 8192);
    say(L"%ls", w);
}
static void dh_win_manifest(const char *line) {
    wchar_t w[8192];
    MultiByteToWideChar(CP_UTF8, 0, line, -1, w, 8192);
    append_manifest(w);
}
static const dh_ops g_dh_ops = {dh_win_listdir, dh_win_readfile, dh_win_exists, dh_win_move, dh_win_mkdirs, dh_win_log, dh_win_manifest};

static void dh_root_utf8(const wchar_t *w, char *out, size_t n) {
    utf8(w, out, n);
    for (char *q = out; *q; q++) if (*q == '\\') *q = '/';
}

/* before every start of sclang: the same class in two files, the same plug-in file in two folders. a finding that was left alone goes to norns's screen through VERDANDI_LAUNCH_NOTE */
static void run_dup_heal(void) {
    wchar_t w[MAX_PATH * 2];
    char ext[MAX_PATH * 4], usr[MAX_PATH * 4], dust[MAX_PATH * 4], dis[MAX_PATH * 4], core[MAX_PATH * 4], eng[MAX_PATH * 4], comp[MAX_PATH * 4], safe[MAX_PATH * 4];
    join(w, MAX_PATH * 2, g_home, L"extensions"); dh_root_utf8(w, ext, sizeof ext);
    join(w, MAX_PATH * 2, g_home, L".local\\share\\SuperCollider\\Extensions"); dh_root_utf8(w, usr, sizeof usr);
    join(w, MAX_PATH * 2, g_home, L"dust"); dh_root_utf8(w, dust, sizeof dust);
    join(w, MAX_PATH * 2, g_home, L"disabled"); dh_root_utf8(w, dis, sizeof dis);
    join(w, MAX_PATH * 2, g_app, L"sc\\core"); dh_root_utf8(w, core, sizeof core);
    join(w, MAX_PATH * 2, g_app, L"sc\\engines"); dh_root_utf8(w, eng, sizeof eng);
    join(w, MAX_PATH * 2, g_app, L"sc\\linux-compat"); dh_root_utf8(w, comp, sizeof comp);
    join(w, MAX_PATH * 2, g_app, L"sc\\desktop-safe"); dh_root_utf8(w, safe, sizeof safe);
    dh_root roots[8];
    int n = 0;
    roots[n++] = (dh_root){ext, DH_EXT_ROOT};
    roots[n++] = (dh_root){usr, DH_EXT_ROOT};
    roots[n++] = (dh_root){dust, DH_DUST_ROOT};
    roots[n++] = (dh_root){core, DH_PROGRAM_ROOT};
    roots[n++] = (dh_root){eng, DH_PROGRAM_ROOT};
    roots[n++] = (dh_root){comp, DH_PROGRAM_ROOT};
    roots[n++] = (dh_root){safe, DH_PROGRAM_ROOT};
    dh_result r = dh_run(&g_dh_ops, roots, n, dis);
    set_env(L"VERDANDI_LAUNCH_NOTE", NULL);
    if (r.note[0]) {
        wchar_t nw[500];
        MultiByteToWideChar(CP_UTF8, 0, r.note, -1, nw, 500);
        set_env(L"VERDANDI_LAUNCH_NOTE", nw);
    }
    if (r.moved_units || r.unresolved_pairs) say(L"duplicate check: %d copy(ies) moved to disabled, %d finding(s) left alone", r.moved_units, r.unresolved_pairs);
}

/* every start (a restart is a new start): packs first (so that a Linux copy is still recognisable), then the plug-in heal (the wrong-system files), then the duplicate guard */
static void twins_say(const char *t) { say(L"%hs", t); }
static void prepare_extensions(void) {
    seed_extensions();
    heal_plugins();
    run_dup_heal();
    twins_hook(g_app, g_home, g_home, twins_say, set_env); /* the engine of the script twins: in place, or the build on this PC is started (no effect without twins-engine.exe / twins) */
}

/* is something listening on this TCP port of the loopback address? (maiden's port) */
static int port_in_use_tcp(unsigned short port) {
    WSADATA wd;
    if (WSAStartup(MAKEWORD(2, 2), &wd) != 0) return 0;
    SOCKET sk = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    int busy = 0;
    if (sk != INVALID_SOCKET) {
        struct sockaddr_in a;
        memset(&a, 0, sizeof a);
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        a.sin_port = htons(port);
        if (connect(sk, (struct sockaddr *)&a, sizeof a) == 0) busy = 1;
        closesocket(sk);
    }
    WSACleanup();
    return busy;
}

static int g_maiden_port = 5000;

/* size of a file, 0 when it is not there */
static ULONGLONG file_size_of(const wchar_t *path) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &a)) return 0;
    return ((ULONGLONG)a.nFileSizeHigh << 32) | a.nFileSizeLow;
}

/* the end of a round: when sclang's class library did not compile in this round (sclang.log from `from` on), one plain line says what failed and what to do (the norns screen says it too; M7 round 4) */
static void explain_sclang_failure(const wchar_t *logs, ULONGLONG from) {
    wchar_t p[MAX_PATH * 2];
    join(p, MAX_PATH * 2, logs, L"sclang.log");
    ULONGLONG size = file_size_of(p);
    if (size <= from) return;
    ULONGLONG start = size - from > 262144 ? size - 262144 : from;
    FILE *f = _wfopen(p, L"rb");
    if (!f) return;
    _fseeki64(f, (long long)start, SEEK_SET);
    char *buf = (char *)malloc(262145);
    if (!buf) {
        fclose(f);
        return;
    }
    size_t got = fread(buf, 1, 262144, f);
    buf[got] = 0;
    fclose(f);
    char out[2400];
    if (scf_explain(buf, out, sizeof out)) {
        wchar_t w[2400];
        MultiByteToWideChar(CP_UTF8, 0, out, -1, w, 2400);
        say(L"%ls", w);
    }
    free(buf);
}

/* M10 (docs/port/phase-m10.md): the server stopped on its own. sclang.log from `from` on is read for sclang's own line "Server 'localhost' exited with exit code N." (0 = nothing found) */
static int server_exit_since(const wchar_t *logs, ULONGLONG from, unsigned long *code) {
    wchar_t p[MAX_PATH * 2];
    join(p, MAX_PATH * 2, logs, L"sclang.log");
    ULONGLONG size = file_size_of(p);
    if (size <= from) return 0;
    ULONGLONG start = size - from > 131072 ? size - 131072 : from;
    FILE *f = _wfopen(p, L"rb");
    if (!f) return 0;
    _fseeki64(f, (long long)start, SEEK_SET);
    char *buf = (char *)malloc(131073);
    if (!buf) {
        fclose(f);
        return 0;
    }
    size_t got = fread(buf, 1, 131072, f);
    buf[got] = 0;
    fclose(f);
    int r = sw_find_exit(buf, code);
    free(buf);
    return r;
}

/* a plain line for the norns screen: <home>\.verdandi-note (norns shows it within a few seconds and deletes the file: lua/core/menu.lua) */
static void write_note(const char *text) {
    wchar_t p[MAX_PATH * 2];
    join(p, MAX_PATH * 2, g_home, L".verdandi-note");
    FILE *f = _wfopen(p, L"wb");
    if (!f) return;
    fputs(text, f);
    fclose(f);
}

/* <home>\.norns-request-restart: norns takes the request itself (lua/core/menu.lua: _norns.restart(), which saves the state and ends with exit code 42) */
static void request_norns_restart(void) {
    wchar_t p[MAX_PATH * 2];
    join(p, MAX_PATH * 2, g_home, L".norns-request-restart");
    FILE *f = _wfopen(p, L"wb");
    if (f) fclose(f);
}

/* the quit request: a named event that norns.exe waits on (VERDANDI_QUIT_EVENT, it reaches norns.exe through ws-wrapper.exe). when it is set norns.exe switches the LEDs of every grid and arc off, writes them out and ends by itself.
 * every way this launcher has to stop norns.exe (the end of --exit-after, a restart request norns did not answer, a close of a console) asks first and ends the program only when it does not answer: TerminateProcess skips every cleanup */
static HANDLE g_quit_event = NULL;
static HANDLE g_norns_now = NULL; /* the program of this round (what the launcher waits for), for the console handler */

/* 1 when the program ended within ms after the request */
static int ask_norns_to_end(HANDLE pn, DWORD ms) {
    if (!g_quit_event || !pn) {
        return 0;
    }
    say(L"asking norns.exe to end (grids and arcs off first, at most %lu ms)", (unsigned long)ms);
    SetEvent(g_quit_event);
    return WaitForSingleObject(pn, ms) == WAIT_OBJECT_0;
}

/* a console that closes, Ctrl+C, a log off or a shutdown (only when the launcher has a console: it is started from one) */
static BOOL WINAPI console_ctrl(DWORD type) {
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT || type == CTRL_CLOSE_EVENT || type == CTRL_LOGOFF_EVENT || type == CTRL_SHUTDOWN_EVENT) {
        ask_norns_to_end(g_norns_now, 3500);
        return type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT;
    }
    return FALSE;
}

static int g_server_restarts = 0;       /* automatic restarts after a server stop, in a row */
static ULONGLONG g_server_stop_tick = 0; /* when the last one was */

/* the process that listens on a TCP port of this computer (any local address). returns 1 and its id when there is one */
static int tcp_listener_of(unsigned short port, DWORD *pid) {
    ULONG sz = 0;
    GetExtendedTcpTable(NULL, &sz, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0);
    if (sz == 0) return 0;
    MIB_TCPTABLE_OWNER_PID *t = (MIB_TCPTABLE_OWNER_PID *)malloc(sz);
    if (!t) return 0;
    int found = 0;
    if (GetExtendedTcpTable(t, &sz, FALSE, AF_INET, TCP_TABLE_OWNER_PID_LISTENER, 0) == NO_ERROR) {
        for (DWORD i = 0; i < t->dwNumEntries; i++) {
            if ((unsigned short)(((t->table[i].dwLocalPort & 0xff) << 8) | ((t->table[i].dwLocalPort >> 8) & 0xff)) == port) {
                *pid = t->table[i].dwOwningPid;
                found = 1;
                break;
            }
        }
    }
    free(t);
    return found;
}

/* the file name (without folder) of a process, from the process list (needs no rights) */
static void process_name_of(DWORD pid, wchar_t *out, size_t n) {
    out[0] = 0;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return;
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof pe;
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        if (pe.th32ProcessID == pid) {
            _snwprintf(out, n, L"%ls", pe.szExeFile);
            break;
        }
    }
    CloseHandle(snap);
}

/* M22 (docs/port/phase-m22.md): the console websockets of maiden. the default ports are 5555 (norns) and 5556 (sclang). when another program holds one, the launcher takes a free port instead and maiden's page is
 * told (a patched copy of repl-endpoints.json, start_maiden); with no free port that console is off (port 0: the program is started without the wrapper). a busy port never stops norns, SuperCollider or the audio. */
static int g_norns_ws = 5555, g_sclang_ws = 5556;

static int cp_free_cb(int port, void *ctx) { DWORD pid; (void)ctx; return !port_in_use_tcp((unsigned short)port) && !tcp_listener_of((unsigned short)port, &pid); }

/* the file name (UTF-8) of the program that holds a port, and its process id (0 when unknown) */
static void port_holder(int port, char *name8, size_t n, unsigned long *pid_out) {
    DWORD pid = 0;
    wchar_t nm[MAX_PATH];
    nm[0] = 0;
    name8[0] = 0;
    *pid_out = 0;
    if (tcp_listener_of((unsigned short)port, &pid)) {
        process_name_of(pid, nm, MAX_PATH);
        *pid_out = (unsigned long)pid;
    }
    WideCharToMultiByte(CP_UTF8, 0, nm, -1, name8, (int)n, NULL, NULL);
}

static void console_ports_prepare(void) {
    char name8[MAX_PATH], why[300], note[900];
    unsigned long pid;
    wchar_t w16[300];
    int def[2] = {5555, 5556}, got[2] = {5555, 5556};
    const char *what[2] = {"norns", "sclang"};
    note[0] = 0;
    for (int i = 0; i < 2; i++) {
        got[i] = cp_choose(def[i], i ? got[0] : 0, cp_free_cb, NULL);
        if (got[i] == def[i]) continue;
        port_holder(def[i], name8, sizeof name8, &pid);
        cp_why(why, sizeof why, what[i], def[i], got[i], name8, pid);
        MultiByteToWideChar(CP_UTF8, 0, why, -1, w16, 300);
        say(L"console: %ls", w16);
        if (note[0]) strncat(note, " ", sizeof note - strlen(note) - 1);
        strncat(note, why, sizeof note - strlen(note) - 1);
    }
    g_norns_ws = got[0];
    g_sclang_ws = got[1];
    if (note[0]) write_note(note);
}

static int g_maiden_ok = 0; /* maiden is part of this build and its port is ours (set per round by maiden_prepare) */
static HANDLE g_maiden_proc = NULL;

/* M7 round 3 (docs/port/phase-m7.md section 8): before every start, who holds maiden's port? a maiden.exe of ANY program folder (an earlier build, a copy left running) serves other files (the MAIDEN button then
 * gave "404 not found") and is stopped; any other program is left alone, maiden is not started and the MAIDEN button says why (VERDANDI_MAIDEN_WHY: maiden_port.h) */
static void maiden_prepare(void) {
    wchar_t mx[MAX_PATH * 2], pv[16];
    char name8[MAX_PATH], why[200];
    g_maiden_ok = 0;
    join(mx, MAX_PATH * 2, g_app, L"maiden\\maiden.exe");
    set_env(L"VERDANDI_MAIDEN", NULL);
    set_env(L"VERDANDI_MAIDEN_WHY", NULL);
    if (!exists(mx)) return; /* no maiden in this build: the window says so (button 9) */
    int port = GetEnvironmentVariableW(L"NORNS_MAIDEN_PORT", pv, 16) > 0 && _wtoi(pv) > 0 && _wtoi(pv) < 65536 ? _wtoi(pv) : 5000;
    for (int attempt = 0; attempt < 2; attempt++) {
        DWORD pid = 0;
        wchar_t nm[MAX_PATH];
        nm[0] = 0;
        int held = tcp_listener_of((unsigned short)port, &pid);
        if (held) process_name_of(pid, nm, MAX_PATH);
        WideCharToMultiByte(CP_UTF8, 0, nm, -1, name8, sizeof name8, NULL, NULL);
        mp_action act = mp_decide(held, name8);
        if (act == MP_FREE) {
            g_maiden_ok = 1;
            break;
        }
        if (act == MP_STOP_STALE && attempt == 0) {
            wchar_t image[MAX_PATH * 2];
            image[0] = 0;
            HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pid);
            if (h) {
                DWORD n = MAX_PATH * 2;
                if (!QueryFullProcessImageNameW(h, 0, image, &n)) image[0] = 0;
                say(L"maiden: a maiden.exe (process %lu, %ls) holds port %d: it is not this program's maiden (an earlier program folder or a copy left running): stopping it", (unsigned long)pid, image[0] ? image : L"folder unknown", port);
                TerminateProcess(h, 1);
                WaitForSingleObject(h, 5000);
                CloseHandle(h);
                for (int i = 0; i < 30 && port_in_use_tcp((unsigned short)port); i++) Sleep(100);
                continue; /* look again: the port has to be free now */
            }
            say(L"maiden: a maiden.exe (process %lu) holds port %d and cannot be opened to stop it (another user or an elevated program?)", (unsigned long)pid, port);
        }
        /* another program (or a maiden.exe that could not be stopped) */
        mp_why(why, sizeof why, port, name8);
        wchar_t why16[200];
        MultiByteToWideChar(CP_UTF8, 0, why, -1, why16, 200);
        say(L"%ls (another port: set NORNS_MAIDEN_PORT)", why16);
        set_env(L"VERDANDI_MAIDEN_WHY", why16);
        return;
    }
    if (g_maiden_ok) set_env(L"VERDANDI_MAIDEN", L"1"); /* the MAIDEN button of the window opens maiden (sdl_bridge.cc) */
}

/* maiden (the web editor and script catalog): maiden\maiden.exe in the program folder, on 127.0.0.1 only (a loopback listener does not ask Windows Firewall). its catalog sources are copied to dust\data\sources the
 * first time. returns the process, or NULL (not part of this build, or the port is taken) */
static HANDLE start_maiden(const wchar_t *logs) {
    wchar_t dir[MAX_PATH * 2], exe[MAX_PATH * 2], src[MAX_PATH * 2], dst[MAX_PATH * 2];
    join(dir, MAX_PATH * 2, g_app, L"maiden");
    join(exe, MAX_PATH * 2, dir, L"maiden.exe");
    if (!exists(exe)) return NULL;
    wchar_t pv[16];
    if (GetEnvironmentVariableW(L"NORNS_MAIDEN_PORT", pv, 16) > 0 && _wtoi(pv) > 0 && _wtoi(pv) < 65536) g_maiden_port = _wtoi(pv);
    if (!g_maiden_ok) return NULL; /* maiden_prepare said why (launcher.log, and the MAIDEN button) */
    if (port_in_use_tcp((unsigned short)g_maiden_port)) {
        say(L"maiden: port %d is in use by another program: maiden is not started (another port: set NORNS_MAIDEN_PORT)", g_maiden_port);
        return NULL;
    }
    join(src, MAX_PATH * 2, dir, L"dist\\sources");
    join(dst, MAX_PATH * 2, g_home, L"dust\\data\\sources");
    if (exists(src) && !exists(dst)) {
        copy_tree(src, dst);
        say(L"maiden: the catalog sources were copied to %ls", dst);
    }
    {
        /* the folders maiden writes to (the catalogs it fetches, the scripts it installs): they must exist */
        wchar_t d[MAX_PATH * 2];
        join(d, MAX_PATH * 2, g_home, L"dust\\data\\catalogs");
        make_dirs(d);
        join(d, MAX_PATH * 2, g_home, L"dust\\code");
        make_dirs(d);
    }
    wchar_t dustf[MAX_PATH * 2], homef[MAX_PATH * 2], appf[MAX_PATH * 2], args[MAX_PATH * 6];
    fwd(g_home, homef, MAX_PATH * 2);
    fwd(g_app, appf, MAX_PATH * 2);
    _snwprintf(dustf, MAX_PATH * 2, L"%ls/dust", homef);
    wchar_t appdir[MAX_PATH * 2];
    wcscpy(appdir, L"app\\build");
    if (g_norns_ws != 5555 || g_sclang_ws != 5556) {
        /* a console port had to move: maiden's page reads its console ports from repl-endpoints.json, so it is served from a copy (<home>\.maiden-app) with the ports in use; a console that is off keeps its default */
        wchar_t from[MAX_PATH * 2], ep[MAX_PATH * 2];
        join(from, MAX_PATH * 2, dir, L"app\\build");
        join(appdir, MAX_PATH * 2, g_home, L".maiden-app");
        g_copy_over = 1;
        copy_tree(from, appdir);
        g_copy_over = 0;
        join(ep, MAX_PATH * 2, appdir, L"repl-endpoints.json");
        FILE *ef = _wfopen(ep, L"wb");
        if (ef) {
            fprintf(ef, "{\n    \"norns\": \"ws://maiden_app_location:%d\",\n    \"supercollider\": \"ws://maiden_app_location:%d\"\n}\n", g_norns_ws ? g_norns_ws : 5555, g_sclang_ws ? g_sclang_ws : 5556);
            fclose(ef);
        }
        say(L"maiden: the console ports are norns %d, sclang %d (page served from %ls)", g_norns_ws, g_sclang_ws, appdir);
    }
    wchar_t appq[MAX_PATH * 2 + 4];
    _snwprintf(appq, MAX_PATH * 2 + 4, L"\"%ls\"", appdir);
    _snwprintf(args, MAX_PATH * 6, L"server --host 127.0.0.1 --port %d --app %ls --data \"%ls\" --doc \"%ls/doc\" --config maiden.yaml", g_maiden_port, appq, dustf, appf);
    DWORD err = 0;
    rotate(logs, L"maiden");
    HANDLE p = start_child(exe, args, dir, logs, L"maiden", &err);
    g_maiden_proc = p;
    if (!p) {
        say(L"maiden could not be started (error %lu)", (unsigned long)err);
        return NULL;
    }
    say(L"maiden started: http://127.0.0.1:%d/maiden (log: %ls\\maiden.log)", g_maiden_port, logs);
    return p;
}

/* norns.exe and sclang get their standard input and output on a websocket (maiden's consoles, ports 5555 and 5556) through ws-wrapper.exe when it is in the program folder (and VERDANDI_NO_WRAPPER is not set):
 * the wrapper's exit code is the program's. otherwise the program is started directly, as before M6 */
static HANDLE start_program(const wchar_t *exe, const wchar_t *args, const wchar_t *cwd, const wchar_t *logdir, const wchar_t *logname, int ws_port, const wchar_t *wrapped_args, DWORD *err) {
    wchar_t w[MAX_PATH * 2], off[8];
    join(w, MAX_PATH * 2, g_app, L"ws-wrapper.exe");
    if (ws_port > 0 && exists(w) && GetEnvironmentVariableW(L"VERDANDI_NO_WRAPPER", off, 8) == 0) {
        wchar_t a[MAX_PATH * 6];
        _snwprintf(a, MAX_PATH * 6, L"ws://127.0.0.1:%d \"%ls\" %ls", ws_port, exe, wrapped_args ? wrapped_args : args);
        return start_child(w, a, cwd, logdir, logname, err);
    }
    return start_child(exe, args, cwd, logdir, logname, err);
}

/* ---- the start order and the clean ends of every round (M2) ----
 * a stale norns.exe, sclang.exe or scsynth.exe of this program folder (an earlier launcher that was killed, a copy that hung while it crashed) holds the OSC ports, the audio bridge and the sound device and made the
 * next start fail in odd ways. before every round: stop them, wait until the ports are free. between norns.exe and sclang: wait until norns.exe has made the audio bridge (scsynth needs it). after every round:
 * wait until the job is empty. */
static int is_our_program(const wchar_t *exe_name) {
    return !_wcsicmp(exe_name, L"norns.exe") || !_wcsicmp(exe_name, L"sclang.exe") || !_wcsicmp(exe_name, L"scsynth.exe") || !_wcsicmp(exe_name, L"ws-wrapper.exe") || !_wcsicmp(exe_name, L"maiden.exe");
}

static int kill_stale_programs(void) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return 0;
    }
    int killed = 0;
    size_t applen = wcslen(g_app);
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof pe;
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        if (!is_our_program(pe.szExeFile) || pe.th32ProcessID == GetCurrentProcessId()) {
            continue;
        }
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | PROCESS_TERMINATE | SYNCHRONIZE, FALSE, pe.th32ProcessID);
        if (!h) {
            continue;
        }
        wchar_t image[MAX_PATH * 2];
        DWORD n = MAX_PATH * 2;
        if (QueryFullProcessImageNameW(h, 0, image, &n) && n > applen && !_wcsnicmp(image, g_app, applen)) {
            say(L"stopping %ls (process %lu) of an earlier start that is still there", pe.szExeFile, (unsigned long)pe.th32ProcessID);
            TerminateProcess(h, 1);
            if (WaitForSingleObject(h, 5000) != WAIT_OBJECT_0) {
                say(L"  it did not end within 5 s");
            }
            killed++;
        }
        CloseHandle(h);
    }
    CloseHandle(snap);
    return killed;
}

/* the UDP ports of norns (matron 10111, crone 9999, sclang 57120, scsynth 57110) can be bound again: tried on the loopback address (no firewall question). waits up to `ms` */
static void wait_ports_free(DWORD ms) {
    static const unsigned short ports[] = {10111, 9999, 57120, 57110};
    WSADATA wd;
    if (WSAStartup(MAKEWORD(2, 2), &wd) != 0) {
        return;
    }
    DWORD waited = 0;
    for (;;) {
        int busy = 0;
        unsigned short which = 0;
        for (size_t i = 0; i < sizeof ports / sizeof ports[0]; i++) {
            SOCKET sk = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
            if (sk == INVALID_SOCKET) {
                continue;
            }
            struct sockaddr_in a;
            memset(&a, 0, sizeof a);
            a.sin_family = AF_INET;
            a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            a.sin_port = htons(ports[i]);
            if (bind(sk, (struct sockaddr *)&a, sizeof a) != 0 && WSAGetLastError() == WSAEADDRINUSE) {
                busy = 1;
                which = ports[i];
            }
            closesocket(sk);
        }
        if (!busy) {
            if (waited > 0) {
                say(L"the ports are free after %lu ms", (unsigned long)waited);
            }
            break;
        }
        if (waited >= ms) {
            say(L"port %u is still in use by another program after %lu ms: starting anyway (it may need that program to be closed)", (unsigned)which, (unsigned long)waited);
            break;
        }
        Sleep(100);
        waited += 100;
    }
    WSACleanup();
}

static void wait_job_empty(HANDLE job, DWORD ms) {
    if (!job) {
        return;
    }
    for (DWORD waited = 0;; waited += 50) {
        JOBOBJECT_BASIC_ACCOUNTING_INFORMATION info;
        memset(&info, 0, sizeof info);
        if (!QueryInformationJobObject(job, JobObjectBasicAccountingInformation, &info, sizeof info, NULL) || info.ActiveProcesses == 0) {
            return;
        }
        if (waited >= ms) {
            say(L"%lu program(s) of the round are still running after %lu ms", (unsigned long)info.ActiveProcesses, (unsigned long)waited);
            return;
        }
        Sleep(50);
    }
}

/* norns.exe makes the audio bridge (a named shared memory) before crone starts: the signal that it is ready for scsynth. 0 = there, 1 = not within `ms`, 2 = norns.exe ended */
static int wait_for_bridge(const wchar_t *name, HANDLE norns, DWORD ms) {
    wchar_t full[128];
    char narrow[256];
    _snwprintf(full, 128, L"Local\\%ls", name);
    WideCharToMultiByte(CP_UTF8, 0, full, -1, narrow, sizeof narrow, NULL, NULL);
    for (DWORD waited = 0; waited <= ms; waited += 50) {
        HANDLE m = OpenFileMappingA(FILE_MAP_READ, FALSE, narrow);
        if (m) {
            CloseHandle(m);
            say(L"the audio bridge of norns.exe is ready after %lu ms", (unsigned long)waited);
            return 0;
        }
        if (WaitForSingleObject(norns, 50) != WAIT_TIMEOUT) {
            return 2;
        }
    }
    return 1;
}

/* is a process of this program folder with this image name running? (the process of sclang.exe itself, which ws-wrapper.exe started: its wrapper is what the launcher holds a handle of) */
static int our_process_running(const wchar_t *name) {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) {
        return 1; /* (cannot tell: not a reason to say it ended) */
    }
    int found = 0;
    size_t applen = wcslen(g_app);
    PROCESSENTRY32W pe;
    pe.dwSize = sizeof pe;
    for (BOOL ok = Process32FirstW(snap, &pe); ok && !found; ok = Process32NextW(snap, &pe)) {
        if (_wcsicmp(pe.szExeFile, name) != 0) {
            continue;
        }
        HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        if (!h) {
            found = 1; /* (a process of that name that we cannot look into: count it) */
            continue;
        }
        wchar_t image[MAX_PATH * 2];
        DWORD n = MAX_PATH * 2;
        if (QueryFullProcessImageNameW(h, 0, image, &n) && n > applen && !_wcsnicmp(image, g_app, applen)) {
            found = 1;
        }
        CloseHandle(h);
    }
    CloseHandle(snap);
    return found;
}

static void bring_running_copy_forward(void) {
    HWND w = FindWindowW(NULL, L"Verdandi Windows");
    if (w) {
        if (IsIconic(w)) {
            ShowWindow(w, SW_RESTORE);
        }
        SetForegroundWindow(w);
        say(L"Verdandi is already running: its window was brought to the front");
    } else {
        tell_user(L"Verdandi", MB_ICONINFORMATION, L"Verdandi is already running (it may still be starting). Only one copy can run at a time.");
    }
}

static const wchar_t *crash_hint(DWORD code) {
    switch (code) {
    case 0xC0000135: return L"Windows could not load a file that Verdandi needs (a DLL next to norns.exe is missing). Unpack the whole zip again into a new folder and start Verdandi from there.";
    case 0xC000007B: return L"Windows could not load a file that Verdandi needs (it is the wrong kind: 32 bit instead of 64 bit). Unpack the whole zip again into a new folder.";
    case 0xC0000005: return L"Verdandi crashed (access violation).";
    case 0xC00000FD: return L"Verdandi crashed (stack overflow).";
    default: return L"Verdandi ended with an error.";
    }
}

int wmain(int argc, wchar_t **argv) {
    int no_sclang = 0, no_norns = 0, exit_after = 0, null_audio = 0;
    wchar_t home_arg[MAX_PATH * 2] = L"";
    for (int i = 1; i < argc; i++) {
        if (!wcscmp(argv[i], L"--headless")) {
            g_headless = 1;
        } else if (!wcscmp(argv[i], L"--no-sclang")) {
            no_sclang = 1;
        } else if (!wcscmp(argv[i], L"--null-audio")) {
            null_audio = 1;
        } else if (!wcscmp(argv[i], L"--no-norns")) {
            no_norns = 1;
        } else if (!wcsncmp(argv[i], L"--home=", 7)) {
            wcsncpy(home_arg, argv[i] + 7, MAX_PATH * 2 - 1);
        } else if (!wcsncmp(argv[i], L"--exit-after=", 13)) {
            exit_after = _wtoi(argv[i] + 13);
        } else if (!wcscmp(argv[i], L"--version")) {
            printf("Verdandi launcher %s\n", VERDANDI_LAUNCHER_VERSION);
            return 0;
        }
    }
    if (GetEnvironmentVariableW(L"VERDANDI_HEADLESS", NULL, 0) > 0) {
        g_headless = 1;
    }

    /* program folder */
    GetModuleFileNameW(NULL, g_app, MAX_PATH * 2);
    wchar_t *slash = wcsrchr(g_app, L'\\');
    if (slash) {
        *slash = 0;
    }

    /* user's folder */
    if (home_arg[0]) {
        wcsncpy(g_home, home_arg, MAX_PATH * 2 - 1);
    } else if (GetEnvironmentVariableW(L"VERDANDI_HOME", g_home, MAX_PATH * 2) == 0) {
        wchar_t prof[MAX_PATH * 2];
        if (GetEnvironmentVariableW(L"USERPROFILE", prof, MAX_PATH * 2) == 0) {
            tell_user(L"Verdandi", MB_ICONERROR, L"Windows did not tell Verdandi where your user folder is (USERPROFILE). Set VERDANDI_HOME to a folder for Verdandi's files and start again.");
            return 2;
        }
        join(g_home, MAX_PATH * 2, prof, L"Verdandi");
    }
    if (!make_dirs(g_home)) {
        tell_user(L"Verdandi", MB_ICONERROR, L"Verdandi cannot create its folder %ls.\n\nIs the drive full or write-protected? Set VERDANDI_HOME to another folder.", g_home);
        return 2;
    }
    /* one copy (M21: this is checked FIRST. a second copy used to rotate launcher.log before it found out it was the second one, and pushed the log of the running copy out of the way, one start after another) */
    HANDLE mutex = CreateMutexW(NULL, TRUE, L"Local\\VerdandiLauncher");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        wchar_t lp0[MAX_PATH * 2];
        join(lp0, MAX_PATH * 2, g_home, L"logs\\launcher.log");
        g_log = _wfopen(lp0, L"ab"); /* (appended to the log of the running copy: nothing is rotated, no other log is touched) */
        say(L"a second copy of Verdandi was started: it brought the running one forward and ended; no log was rotated");
        bring_running_copy_forward();
        if (g_log) {
            fclose(g_log);
            g_log = NULL;
        }
        return 3;
    }
    wchar_t logs[MAX_PATH * 2], crash[MAX_PATH * 2], dust[MAX_PATH * 2], cache[MAX_PATH * 2], scconf[MAX_PATH * 2];
    join(logs, MAX_PATH * 2, g_home, L"logs");
    join(crash, MAX_PATH * 2, logs, L"crash");
    join(dust, MAX_PATH * 2, g_home, L"dust");
    join(cache, MAX_PATH * 2, g_home, L"cache");
    join(scconf, MAX_PATH * 2, g_home, L".config\\SuperCollider");
    make_dirs(logs);
    make_dirs(crash);
    make_dirs(dust);
    {
        wchar_t sub[MAX_PATH * 2];
        join(sub, MAX_PATH * 2, dust, L"code");
        make_dirs(sub);
        join(sub, MAX_PATH * 2, dust, L"audio");
        make_dirs(sub);
        join(sub, MAX_PATH * 2, dust, L"data");
        make_dirs(sub);
        /* version.txt in the home (lua/core/norns.lua reads $HOME/version.txt) */
        wchar_t from[MAX_PATH * 2], to[MAX_PATH * 2];
        join(from, MAX_PATH * 2, g_app, L"update\\version.txt");
        join(to, MAX_PATH * 2, g_home, L"version.txt");
        if (exists(from)) {
            CopyFileW(from, to, FALSE);
        }
    }
    seed_scripts(dust);
    make_dirs(cache);
    make_dirs(scconf);

    rotate(logs, L"launcher");
    wchar_t lp[MAX_PATH * 2];
    join(lp, MAX_PATH * 2, logs, L"launcher.log");
    g_log = _wfopen(lp, L"ab");
    say(L"Verdandi launcher %hs, program folder %ls, user folder %ls%ls", VERDANDI_LAUNCHER_VERSION, g_app, g_home, g_headless ? L", headless" : L"");
    /* which build is this: the first line of BUILD.txt next to the program ("0.2.0 4c82066"), written when the zip was made. in the log (first lines), in norns.log, and on the pages of norns */
    {
        wchar_t bp[MAX_PATH * 2];
        join(bp, MAX_PATH * 2, g_app, L"BUILD.txt");
        wchar_t build[200];
        build[0] = 0;
        FILE *bf = _wfopen(bp, L"rb");
        if (bf) {
            char line[200];
            if (fgets(line, sizeof line, bf)) {
                line[strcspn(line, "\r\n")] = 0;
                MultiByteToWideChar(CP_UTF8, 0, line, -1, build, 199);
            }
            fclose(bf);
        }
        if (!build[0]) {
            wcscpy(build, L"unknown (no BUILD.txt next to Verdandi.exe)");
        }
        say(L"Verdandi build %ls", build);
        SetEnvironmentVariableW(L"VERDANDI_BUILD", build);
    }

    /* the pieces */
    wchar_t norns[MAX_PATH * 2], sclang[MAX_PATH * 2], lua[MAX_PATH * 2];
    join(norns, MAX_PATH * 2, g_app, L"norns.exe");
    join(sclang, MAX_PATH * 2, g_app, L"supercollider\\sclang.exe");
    join(lua, MAX_PATH * 2, g_app, L"lua\\core\\config.lua");
    if (!exists(norns) || !exists(lua)) {
        tell_user(L"Verdandi", MB_ICONERROR,
             L"Verdandi cannot start: a part of the program is missing (%ls).\n\nUnpack the whole zip file into a folder of its own (do not start Verdandi.exe from inside the zip), then start it again.",
             !exists(norns) ? norns : lua);
        return 4;
    }
    int have_sclang = exists(sclang) && !no_sclang;
    if (!exists(sclang) && !no_sclang) {
        tell_user(L"Verdandi", MB_ICONWARNING,
             L"The sound engine part of Verdandi (SuperCollider) is missing: %ls.\n\nVerdandi starts without engines. Scripts that need an engine will say so. Unpack the whole zip again to get it back.",
             sclang);
    }

    if (!link_program_folder()) {
        return 5;
    }

    /* environment of norns and sclang */
    wchar_t home_f[MAX_PATH * 2], path[32768], oldpath[32000];
    fwd(g_home, home_f, MAX_PATH * 2);
    set_env(L"HOME", home_f);
    set_env(L"NORNS_HOME", home_f);
    set_env(L"NORNS_PLATFORM", L"windows");
    set_env(L"NORNS_HARDWARE_KEYS", L"1");
    set_env(L"NORNS_DISPLAY_NAME", L"Verdandi Windows");
    set_env(L"SDL_NO_SIGNAL_HANDLERS", L"1");
    /* scsynth never opens a sound device (norns.exe owns the card, M2): its driver takes the audio bridge (VERDANDI_BRIDGE, set for every round below), or, without it, the null clock */
    set_env(L"VERDANDI_NULL_AUDIO", L"1");
    if (null_audio) {
        set_env(L"VERDANDI_AUDIO", L"null"); /* --null-audio: no sound card either (tests, a machine with a problem card) */
    }
    if (g_headless) {
        set_env(L"SDL_VIDEODRIVER", L"dummy");
    }
    GetEnvironmentVariableW(L"PATH", oldpath, 32000);
    /* M6: git (MinGit, portable) and busybox (cp, cmp, unzip, wget ... for the scripts that fetch things) are found through the program's own PATH; nothing is installed on the computer */
    _snwprintf(path, 32767, L"%ls;%ls\\supercollider;%ls\\tools\\mingit\\cmd;%ls", g_app, g_app, g_app, oldpath);
    set_env(L"PATH", path);
    {
        wchar_t mx[MAX_PATH * 2], pv[16];
        join(mx, MAX_PATH * 2, g_app, L"maiden\\maiden.exe");
        if (exists(mx)) {
            /* (VERDANDI_MAIDEN itself is set per round by maiden_prepare: it says that maiden is really ours and running) */
            int port = GetEnvironmentVariableW(L"NORNS_MAIDEN_PORT", pv, 16) > 0 && _wtoi(pv) > 0 && _wtoi(pv) < 65536 ? _wtoi(pv) : 5000;
            wchar_t origins[160];
            /* the REPL websockets only talk to a browser page that maiden served */
            _snwprintf(origins, 160, L"http://127.0.0.1:%d,http://localhost:%d", port, port);
            set_env(L"WS_WRAPPER_ALLOWED_ORIGINS", origins);
        }
    }
    {
        /* M7 round 3: the folders scsynth loads plug-ins (.scx) from besides its own: sclang's include path only gives the server the classes. SC_PLUGIN_PATH is searched recursively and
         * errors are reported; the standard folders stay. the per-user folder of a real norns is made here: scripts run `find` and `tar` on it */
        wchar_t ud[MAX_PATH * 2], ex[MAX_PATH * 2], pp[MAX_PATH * 6], old[MAX_PATH * 4];
        join(ud, MAX_PATH * 2, g_home, L".local\\share\\SuperCollider\\Extensions");
        make_dirs(ud);
        join(ex, MAX_PATH * 2, g_home, L"extensions");
        make_dirs(ex);
        if (GetEnvironmentVariableW(L"SC_PLUGIN_PATH", old, MAX_PATH * 4) > 0) _snwprintf(pp, MAX_PATH * 6, L"%ls;%ls;%ls", ex, ud, old);
        else _snwprintf(pp, MAX_PATH * 6, L"%ls;%ls", ex, ud);
        set_env(L"SC_PLUGIN_PATH", pp);
        say(L"scsynth plug-in folders besides its own (SC_PLUGIN_PATH): %ls", pp);
    }
    write_sclang_conf(scconf);

    if (no_norns) {
        say(L"--no-norns: prepared, stopping here");
        return 0;
    }

    DWORD code = 0, w = 0;
    DWORD err = 0;
    HANDLE pn = NULL, ps = NULL;
    ULONGLONG sclang_started_at = 0; /* M21 */
    ULONGLONG sclang_log_from = 0;
    for (int round = 1;; round++) {
    /* one round = norns.exe and sclang from the start to the end of norns.exe. SYSTEM > RESTART (and a changed audio device) ends norns.exe with exit code 42: another round */
    wchar_t bridge[64];
    _snwprintf(bridge, 64, L"VerdandiBridge-%lu-%d", (unsigned long)GetCurrentProcessId(), round);
    set_env(L"VERDANDI_BRIDGE", bridge); /* M2: the name of the audio bridge between norns.exe (it owns the sound card) and scsynth */
    {
        wchar_t rn[16];
        _snwprintf(rn, 16, L"%d", round);
        set_env(L"VERDANDI_ROUND", rn); /* the number of this start (1, 2, ...): the start/restart cycle test of the CI uses it (lua/core/test_cycles.lua) */
    }
    if (!g_quit_event) {
        wchar_t qn[64];
        _snwprintf(qn, 64, L"Local\\VerdandiQuit-%lu", (unsigned long)GetCurrentProcessId());
        g_quit_event = CreateEventW(NULL, TRUE, FALSE, qn);
        if (g_quit_event) {
            set_env(L"VERDANDI_QUIT_EVENT", qn);
        }
        SetConsoleCtrlHandler(console_ctrl, TRUE);
    }
    if (g_quit_event) {
        ResetEvent(g_quit_event);
    }
    g_job = CreateJobObjectW(NULL, NULL);
    if (g_job) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION info;
        memset(&info, 0, sizeof info);
        info.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(g_job, JobObjectExtendedLimitInformation, &info, sizeof info);
    }

    if (round == 1) {
        rotate(logs, L"norns");
        rotate(logs, L"sclang");
    }

    /* norns.exe first (matron, crone, softcut) */
    {
        int stale = kill_stale_programs();
        if (stale || round > 1) {
            ULONGLONG pw0 = GetTickCount64();
            wait_ports_free(8000);
            say(L"the ports of the earlier start are free (waited %lu ms)", (unsigned long)(GetTickCount64() - pw0));
        }
        prepare_extensions(); /* M7 round 4: every start, not only the first: a script copies things between two starts */
        maiden_prepare();
        console_ports_prepare();
        {
            wchar_t sp[MAX_PATH * 2];
            join(sp, MAX_PATH * 2, logs, L"sclang.log");
            sclang_log_from = file_size_of(sp);
        }
    }
    pn = start_program(norns, L"", g_app, logs, L"norns", g_norns_ws, NULL, &err);
    if (!pn) {
        tell_user(L"Verdandi", MB_ICONERROR, L"Windows could not start norns.exe (error %lu).\n\nAn antivirus program may have blocked it: allow the Verdandi folder and start again.", (unsigned long)err);
        return 6;
    }
    g_norns_now = pn;
    say(L"norns.exe started");

    /* then sclang, from inside its own folder with relative ASCII arguments. norns.exe has had a moment to start crone */
    ps = NULL;
    if (have_sclang) {
        int ready = wait_for_bridge(bridge, pn, 30000);
        if (ready == 1) {
            say(L"norns.exe has not made its audio bridge within 30 s: starting sclang anyway (scsynth then runs on its own clock until the bridge appears)");
        }
        if (WaitForSingleObject(pn, 0) == WAIT_TIMEOUT) {
            ps = start_program(sclang, L"-D -l sclang_conf.yaml", scconf, logs, L"sclang", g_sclang_ws, L"-l sclang_conf.yaml -i maiden", &err);
            /* the working folder is the SuperCollider config folder, so the configuration file is named by a plain relative name */
            if (!ps) {
                tell_user(L"Verdandi", MB_ICONWARNING, L"Windows could not start sclang.exe (error %lu). Verdandi goes on without engines.", (unsigned long)err);
            } else {
                say(L"sclang.exe started");
                sclang_started_at = GetTickCount64();
            }
        }
    }

    /* M6: maiden next to norns (ends with the round: it is in the job) */
    start_maiden(logs);

    /* wait for norns. once a second the log of sclang is read: when its server stopped on its own (a crash), the round is started again (norns.exe, sclang, scsynth: the script and its engine load again), twice in a row at most;
     * then one plain line and nothing more is tried. a loading screen never waits for ever on a dead server (docs/port/phase-m10.md) */
    ULONGLONG wait_start = GetTickCount64(), exit_at = exit_after > 0 ? wait_start + (ULONGLONG)exit_after * 1000 : 0;
    int forced_restart = 0, gave_up = (_wgetenv(L"VERDANDI_NO_SERVER_RESTART") != NULL); /* (the CI measures a crash without the answer to it) */
    int sclang_gone = 0; /* M21: the process of sclang.exe itself ended (a crash prints nothing in sclang.log): its handle is waited on as well */
    if (g_server_stop_tick && wait_start - g_server_stop_tick > SW_QUIET_RESET_MS) g_server_restarts = 0;
    for (;;) {
        DWORD step = 1000;
        if (exit_at) {
            ULONGLONG now = GetTickCount64();
            if (now >= exit_at) { w = WAIT_TIMEOUT; break; }
            if (exit_at - now < step) step = (DWORD)(exit_at - now);
        }
        HANDLE hs[2] = {pn, ps};
        int sclang_ended = 0;
        w = WaitForMultipleObjects(ps && !sclang_gone ? 2 : 1, hs, FALSE, step);
        if (w == WAIT_OBJECT_0 + 1) {
            sclang_ended = 1;
            sclang_gone = 1;
        } else if (w != WAIT_TIMEOUT) {
            break;
        }
        /* the process we hold is the wrapper (ws-wrapper.exe) of sclang: it ends with its child. should it not (a console connection that does not let go), the process of sclang.exe is looked for by name: gone for two looks
         * in a row, 3 s apart, 15 s after the start = ended */
        if (!sclang_ended && ps && !sclang_gone && sclang_started_at && GetTickCount64() - sclang_started_at > 15000) {
            static ULONGLONG next_look;
            static int missing;
            ULONGLONG nowt = GetTickCount64();
            if (nowt >= next_look) {
                next_look = nowt + 3000;
                missing = our_process_running(L"sclang.exe") ? 0 : missing + 1;
                if (missing >= 2) {
                    missing = 0;
                    sclang_ended = 1;
                    sclang_gone = 1;
                    say(L"sclang.exe is not running, though its wrapper has not ended");
                }
            }
        }
        unsigned long scode = 0;
        if (sclang_ended) {
            DWORD sc = 1;
            if (WaitForSingleObject(ps, 0) == WAIT_OBJECT_0) {
                GetExitCodeProcess(ps, &sc);
            }
            scode = (unsigned long)sc;
            say(L"sclang.exe itself ended on its own, exit code 0x%08lx (round %d)", scode, round);
        }
        w = WAIT_TIMEOUT;
        if (ps && !gave_up && (sclang_ended || server_exit_since(logs, sclang_log_from, &scode))) {
            int what = sw_decide(scode, g_server_restarts);
            char msg[400];
            if (what == 0) {
                {
                    wchar_t lp[MAX_PATH * 2];
                    join(lp, MAX_PATH * 2, logs, L"sclang.log");
                    sclang_log_from = file_size_of(lp); /* a normal end of the server (exit code 0): not a stop to answer */
                }
                continue;
            }
            g_server_stop_tick = GetTickCount64();
            if (_wgetenv(L"VERDANDI_SERVER_WATCH_LOG_ONLY") != NULL) {
                /* the CI looks at the older start-up checks without the answer to a stop: it is only said */
                sw_message_who(what == 1 ? 1 : 2, sclang_ended, scode, g_server_restarts + 1, msg, sizeof msg);
                say(L"%ls stopped on its own, exit code 0x%08lx (round %d): only logged, nothing is restarted (VERDANDI_SERVER_WATCH_LOG_ONLY)", sclang_ended ? L"sclang.exe" : L"scsynth.exe", scode, round);
                gave_up = 1;
                continue;
            }
            if (what == 1) {
                g_server_restarts++;
                sw_message_who(1, sclang_ended, scode, g_server_restarts, msg, sizeof msg);
                say(L"%ls stopped on its own, exit code 0x%08lx (round %d): %hs", sclang_ended ? L"sclang.exe" : L"scsynth.exe", scode, round, msg);
                write_note(msg);
                request_norns_restart();
                /* norns takes the request within a few seconds and ends with exit code 42; if it does not, it is ended here */
                if (WaitForSingleObject(pn, 20000) == WAIT_TIMEOUT) {
                    say(L"norns.exe did not answer the restart request within 20 s: ending it");
                    if (!ask_norns_to_end(pn, 4000)) {
                        TerminateProcess(pn, 0);
                        WaitForSingleObject(pn, 5000);
                    }
                    forced_restart = 1;
                }
                w = WAIT_OBJECT_0;
                break;
            }
            gave_up = 1;
            sw_message_who(2, sclang_ended, scode, g_server_restarts, msg, sizeof msg);
            say(L"%ls stopped on its own again, exit code 0x%08lx: %hs", sclang_ended ? L"sclang.exe" : L"scsynth.exe", scode, msg);
            write_note(msg);
        }
    }
    if (w == WAIT_TIMEOUT) {
        say(L"--exit-after=%d: stopping norns.exe", exit_after);
        if (!ask_norns_to_end(pn, 4000)) {
            say(L"norns.exe did not end within 4 s: ending it");
            TerminateProcess(pn, 0);
            WaitForSingleObject(pn, 5000);
        }
    }
    GetExitCodeProcess(pn, &code);
    say(L"norns.exe ended with exit code 0x%08lx", (unsigned long)code);
    if (g_job) {
        ULONGLONG stop0 = GetTickCount64();
        TerminateJobObject(g_job, 0); /* sclang, scsynth and anything else started from here */
        wait_job_empty(g_job, 10000);
        say(L"sclang and scsynth stopped (%lu ms)", (unsigned long)(GetTickCount64() - stop0));
        if (g_maiden_proc) {
            /* (TerminateJobObject ends the processes asynchronously: give maiden a moment before saying it is still there) */
            say(L"maiden %ls with the round", WaitForSingleObject(g_maiden_proc, 5000) == WAIT_OBJECT_0 ? L"stopped" : L"is STILL RUNNING (it should have ended with the job)");
            g_maiden_proc = NULL;
        }
    }
    if (ps) {
        CloseHandle(ps);
    }
    CloseHandle(pn);
    pumps_finish();
    explain_sclang_failure(logs, sclang_log_from);
    if (g_job) {
        CloseHandle(g_job);
        g_job = NULL;
    }
    if (forced_restart) code = VERDANDI_EXIT_RESTART;
    if (code == VERDANDI_EXIT_RESTART && w != WAIT_TIMEOUT && round < 50) {
        say(L"norns.exe asked for a restart (exit code %d): starting everything again (round %d)", VERDANDI_EXIT_RESTART, round + 1);
        continue;
    }
    break;
    }

    int ret = 0;
    if (code != 0 && w != WAIT_TIMEOUT) {
        tell_user(L"Verdandi", MB_ICONERROR, L"%ls\n\nThe log is %ls\\norns.log. A crash report, if one was made, is in %ls.", crash_hint(code), logs, crash);
        ret = 7;
    }
    CloseHandle(mutex);
    if (g_log) {
        fclose(g_log);
    }
    return ret;
}
