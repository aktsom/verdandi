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
#include <io.h>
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
#include "pack_refresh.h" /* windows/launcher: the rules of the standalone launcher for the plug-in packs (the same file, not a copy) */
#include "plugin_heal.h"
#include "twins_hook.h" /* windows/twins: the script twins, its engine is built on this PC (plugin/docs/phase-twins-engine.md) */
#include "comp_snap.h" /* P2c: the snapshot of the settings (a plain C++ file next to this one) */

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
static void log_cap_init(void);
static DWORD WINAPI log_cap_watcher(LPVOID p);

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
    { /* the check class of the companion's runtime (plugin/sc): only when the folder is there */
        wchar_t cc[MAX_PATH * 2];
        join(cc, MAX_PATH * 2, g_app, L"sc\\companion-check");
        if (exists(cc)) fprintf(f, "    - \"%s/sc/companion-check\"\n", a);
    }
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
static int is_link(const wchar_t *p);
static int dir_has_entries(const wchar_t *dir);
static void link_folder(const wchar_t *standalone, const wchar_t *mine) {
    /* an empty real folder that an earlier start made would keep the link from ever being made (P1 fix round 2): it is replaced when the standalone has the folder */
    if (exists(mine) && !is_link(mine) && exists(standalone) && !dir_has_entries(mine)) RemoveDirectoryW(mine);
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


/* ---- the plug-in packs (SuperCollider extensions) and the first-start scripts: the same seeding the standalone's launcher does (windows/launcher/verdandi.c: seed_extensions, heal_plugins, seed_scripts), ------------------------
 * with the same rules (pack_refresh.h, plugin_heal.h). The standalone does it in ITS home; the companion used to have nothing of the kind and only linked to the standalone's folders when they existed (P1 fix round 2:
 * on a PC where the standalone had never run, or only after the companion's own folder was made, the engine had no mi-UGens and sclang stopped at the class that needs them).
 * Where: ONE copy per user, %USERPROFILE%\Verdandi\companion\shared\{extensions,user-extensions} (D-P1-13). Every instance's home links to it, so two instances cost no second copy, and nothing depends on the standalone. */
static unsigned long long g_cp_bytes;
static unsigned g_cp_files;

static void twins_say_c(const char *t) { say("%s", t); }

static int is_link(const wchar_t *p) {
    DWORD a = GetFileAttributesW(p);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_REPARSE_POINT);
}

static void make_parent(const wchar_t *path) {
    wchar_t tmp[MAX_PATH * 2];
    wcsncpy(tmp, path, MAX_PATH * 2 - 1);
    tmp[MAX_PATH * 2 - 1] = 0;
    wchar_t *sl = wcsrchr(tmp, L'\\');
    if (sl) {
        *sl = 0;
        make_dirs(tmp);
    }
}

static int dir_has_entries(const wchar_t *dir) {
    wchar_t pat[MAX_PATH * 2];
    WIN32_FIND_DATAW fd;
    join(pat, MAX_PATH * 2, dir, L"*");
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    int any = 0;
    do {
        if (wcscmp(fd.cFileName, L".") && wcscmp(fd.cFileName, L"..")) any = 1;
    } while (!any && FindNextFileW(h, &fd));
    FindClose(h);
    return any;
}

/* a folder tree copied; what is there is left alone */
static void copy_tree(const wchar_t *from, const wchar_t *to) {
    wchar_t pat[MAX_PATH * 2];
    WIN32_FIND_DATAW fd;
    join(pat, MAX_PATH * 2, from, L"*");
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    make_dirs(to);
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        wchar_t a[MAX_PATH * 2], b[MAX_PATH * 2];
        join(a, MAX_PATH * 2, from, fd.cFileName);
        join(b, MAX_PATH * 2, to, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) copy_tree(a, b);
        else if (CopyFileW(a, b, TRUE)) {
            g_cp_files++;
            g_cp_bytes += ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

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

static void count_scx(const wchar_t *dir, int depth, int *x64, int *other) {
    wchar_t pat[MAX_PATH * 2];
    WIN32_FIND_DATAW fd;
    join(pat, MAX_PATH * 2, dir, L"*");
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

/* a folder moved to <dir>\<name>-<suffix>[-n] (never deleted); old receives the new place */
static int move_aside(const wchar_t *from, const wchar_t *dir, const wchar_t *name, const wchar_t *suffix, wchar_t *old) {
    wchar_t nm[MAX_PATH];
    make_dirs(dir);
    for (int k = 0; k < 100; k++) {
        if (k == 0) _snwprintf(nm, MAX_PATH, L"%ls-%ls", name, suffix);
        else _snwprintf(nm, MAX_PATH, L"%ls-%ls-%d", name, suffix, k + 1);
        join(old, MAX_PATH * 2, dir, nm);
        if (!exists(old) && MoveFileExW(from, old, MOVEFILE_COPY_ALLOWED)) return 1;
    }
    return 0;
}

/* a plug-in (.scx) that is not a Windows x86-64 one is moved to <disabled>\<path below base> (sclang would stop at it), as the launcher's heal_plugins does */
static void heal_tree(const wchar_t *base, const wchar_t *dir, int depth, const wchar_t *disabled) {
    wchar_t pat[MAX_PATH * 2];
    WIN32_FIND_DATAW fd;
    join(pat, MAX_PATH * 2, dir, L"*");
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        wchar_t full[MAX_PATH * 2];
        join(full, MAX_PATH * 2, dir, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth < 8 && !(fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) heal_tree(base, full, depth + 1, disabled);
            continue;
        }
        size_t n = wcslen(fd.cFileName);
        if (n < 5 || _wcsicmp(fd.cFileName + n - 4, L".scx") != 0) continue;
        unsigned char buf[4096];
        size_t got = 0;
        FILE *f = _wfopen(full, L"rb");
        if (f) {
            got = fread(buf, 1, sizeof buf, f);
            fclose(f);
        }
        ph_kind k = ph_classify(buf, got);
        if (k == PH_PE_X64) continue;
        wchar_t to[MAX_PATH * 2];
        const wchar_t *rel = full + wcslen(base) + 1;
        join(to, MAX_PATH * 2, disabled, rel);
        make_parent(to);
        if (MoveFileExW(full, to, MOVEFILE_COPY_ALLOWED | MOVEFILE_REPLACE_EXISTING)) say("plug-in heal: %ls is %s: moved to %ls (sclang would stop at it)", full, ph_words(k), to);
        else say("plug-in heal: %ls is not a Windows x86-64 plug-in and could not be moved (error %lu)", full, (unsigned long)GetLastError());
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

/* extensions-seed\<pack> of the program folder -> dst_ext, or dst_user when the pack's PACK-TARGET.txt says "user" (mi-UGens: where a norns script or mod looks for it). The decision per pack is pack_decide(),
 * the launcher's own: not there = copy, another PACK-ID.txt = the old folder is moved to <old_dir> and the new one copied, anything else is kept. Returns the number of packs copied. */
static int seed_packs(const wchar_t *dst_ext, const wchar_t *dst_user, const wchar_t *old_dir) {
    wchar_t seed[MAX_PATH * 2], pat[MAX_PATH * 2];
    int copied = 0, seen = 0;
    join(seed, MAX_PATH * 2, g_app, L"extensions-seed");
    if (!exists(seed)) {
        say("this program folder has no extensions-seed: no SuperCollider plug-in packs to install");
        return 0;
    }
    join(pat, MAX_PATH * 2, seed, L"*");
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || !wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        wchar_t from[MAX_PATH * 2], to[MAX_PATH * 2], t[MAX_PATH * 2], old[MAX_PATH * 2];
        char seed_id[128], inst_id[128], tgt[32];
        seen++;
        join(from, MAX_PATH * 2, seed, fd.cFileName);
        read_marker(from, L"PACK-ID.txt", seed_id, sizeof seed_id);
        read_marker(from, L"PACK-TARGET.txt", tgt, sizeof tgt);
        join(to, MAX_PATH * 2, pack_target_of(tgt) == PACK_IN_USER ? dst_user : dst_ext, fd.cFileName);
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
            if (!move_aside(to, old_dir, fd.cFileName, L"replaced", old)) {
                say("plug-in pack %ls: the old copy could not be moved aside (is a program using it?): it stays as it is", fd.cFileName);
                continue;
            }
            say("plug-in pack %ls: the old copy (marker '%s') was moved to %ls, the new one is copied", fd.cFileName, inst_id[0] ? inst_id : "none", old);
            there = 0;
        }
        if (!there) {
            ULONGLONG t1 = GetTickCount64();
            unsigned long long b0 = g_cp_bytes;
            copy_tree(from, to);
            copied++;
            say("plug-in pack %ls copied to %ls (%.1f MB, %.1f s)", fd.cFileName, to, (double)(g_cp_bytes - b0) / 1048576.0, (double)(GetTickCount64() - t1) / 1000.0);
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    say("plug-in packs: %d in extensions-seed, %d copied now (the others were there)", seen, copied);
    return copied;
}

/* the companion's home folder `link` must lead to `target` (the shared folder). A link that is not there is made; a link that leads elsewhere (the old ones to the standalone's folders) is made again;
 * an empty real folder is replaced; a real folder with something in it is moved to <old_dir> (never deleted). 1 = the link is there */
static int link_to(const wchar_t *target, const wchar_t *link, const wchar_t *old_dir, const wchar_t *tag) {
    DWORD a = GetFileAttributesW(link);
    if (a != INVALID_FILE_ATTRIBUTES) {
        if (a & FILE_ATTRIBUTE_REPARSE_POINT) {
            RemoveDirectoryW(link); /* only the link goes, never what it leads to */
        } else if (!RemoveDirectoryW(link)) { /* not empty: it holds something (a script put it there) */
            wchar_t old[MAX_PATH * 2];
            if (move_aside(link, old_dir, tag, L"home", old)) say("%ls in the companion's home was a real folder with files in it: moved to %ls, the shared one is linked", link, old);
            else say("%ls in the companion's home is a real folder with files in it and could not be moved", link);
        }
    }
    make_parent(link);
    if (!make_junction(target, link)) {
        wchar_t cmd[MAX_PATH * 5];
        _snwprintf(cmd, MAX_PATH * 5, L"cmd.exe /c mklink /J \"%ls\" \"%ls\"", link, target);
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
    return is_link(link);
}

/* first start of a PC without a standalone: dust-seed\code of the program folder goes into the companion's own (empty, not linked) dust\code, so SELECT has something to show (the launcher's seed_scripts) */
static void seed_scripts(const wchar_t *code) {
    wchar_t seed[MAX_PATH * 2];
    join(seed, MAX_PATH * 2, g_app, L"dust-seed\\code");
    if (!exists(seed) || is_link(code) || dir_has_entries(code)) return;
    copy_tree(seed, code);
    say("first start: the scripts of dust-seed were copied to %ls", code);
}

/* the built-in test script "verdandi plug-in test" (it shows MIDI, pressure, controllers and the MIDI clock on the norns screen, needs no grid and no mods) is put into dust\code at every start, also when that folder
 * is the standalone's (a junction): one folder is added, nothing else is touched. A folder the owner made or edited is left alone: it is only refreshed when it carries our marker file. */
static void ensure_test_script(const wchar_t *code) {
    wchar_t seed[MAX_PATH * 2], dst[MAX_PATH * 2], sl[MAX_PATH * 2], dl[MAX_PATH * 2], mk[MAX_PATH * 2];
    wchar_t sub[MAX_PATH * 2];
    join(sub, MAX_PATH * 2, g_app, L"dust-seed\\code");
    join(seed, MAX_PATH * 2, sub, L"verdandi plug-in test");
    if (!exists(seed)) return;
    join(dst, MAX_PATH * 2, code, L"verdandi plug-in test");
    join(mk, MAX_PATH * 2, dst, L"verdandi-plugin-seed.txt");
    if (!exists(dst)) {
        copy_tree(seed, dst);
        say("the test script 'verdandi plug-in test' was put into %ls", code);
    } else if (exists(mk)) {
        join(sl, MAX_PATH * 2, seed, L"verdandi plug-in test.lua");
        join(dl, MAX_PATH * 2, dst, L"verdandi plug-in test.lua");
        CopyFileW(sl, dl, FALSE);
    }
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


/* ---- P2e: the pool of working folders (docs: plugin/docs/phase-p2e.md) --------------------------------------------------------------------------------------------------------------------------------
 * %USERPROFILE%\Verdandi\companion\instances\norns 01, norns 02, ... Each running instance BORROWS the first free one; a new one is made only when all are in use, so the number of folders is the most instances that ever ran at once.
 * "In use" is a lock the operating system holds for the program: <folder>\.lock is opened with no sharing and the handle is kept until the program ends. When the program ends in ANY way (closed, crashed, killed) the system
 * closes the handle, so the folder is free again at once and no file says "in use" for ever. Nothing in a folder is the owner's data: the project holds an instance's state (it is written back at every start).
 * What the previous tenant left (the files of its settings) is moved into <folder>\previous-state (one generation), never deleted. */
static char g_early[3][700]; /* what the pool said before norns.log is open: said again when it is */
static HANDLE g_pool_lock = INVALID_HANDLE_VALUE;
static wchar_t g_pool_name[40];

static int pool_try_lock(const wchar_t *dir) {
    wchar_t lk[MAX_PATH * 2];
    join(lk, MAX_PATH * 2, dir, L".lock");
    HANDLE h = INVALID_HANDLE_VALUE;
    for (int i = 0; i < 4 && h == INVALID_HANDLE_VALUE; i++) { /* a virus scanner that looks at the new file at this very moment would make a free folder look busy: tried again a few times (another program that holds it keeps it) */
        h = CreateFileW(lk, GENERIC_READ | GENERIC_WRITE, 0, NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (h == INVALID_HANDLE_VALUE) {
            if (GetLastError() != ERROR_SHARING_VIOLATION && GetLastError() != ERROR_ACCESS_DENIED) break;
            Sleep(60);
        }
    }
    if (h == INVALID_HANDLE_VALUE) return 0;
    g_pool_lock = h;
    return 1;
}

/* takes the first free working folder; root = its path. 1 = got one */
static int pool_borrow(const wchar_t *comp, wchar_t *root, size_t n) {
    wchar_t inst_dir[MAX_PATH * 2];
    join(inst_dir, MAX_PATH * 2, comp, L"instances");
    make_dirs(inst_dir);
    for (int k = 1; k < 10000; k++) {
        _snwprintf(g_pool_name, 40, L"norns %02d", k);
        join(root, n, inst_dir, g_pool_name);
        if (!exists(root)) CreateDirectoryW(root, NULL);
        if (pool_try_lock(root)) return 1;
    }
    return 0;
}

/* files (not folders, not links) of <dir> go into <prev>: a file of the same name there is replaced (one generation). Nothing is deleted and no folder is entered, so no link can lead this anywhere */
static int move_files_aside(const wchar_t *dir, const wchar_t *prev) {
    wchar_t pat[MAX_PATH * 2];
    WIN32_FIND_DATAW fd;
    int moved = 0;
    join(pat, MAX_PATH * 2, dir, L"*");
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (fd.dwFileAttributes & (FILE_ATTRIBUTE_DIRECTORY | FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        wchar_t a[MAX_PATH * 2], b[MAX_PATH * 2];
        join(a, MAX_PATH * 2, dir, fd.cFileName);
        make_dirs(prev);
        join(b, MAX_PATH * 2, prev, fd.cFileName);
        if (MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_COPY_ALLOWED)) moved++;
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return moved;
}

/* the script data of an old folder is COPIED into the shared data folder where the name is still free (the old files stay where they are). Links are not entered, a file over 256 MB stays in old */
static unsigned g_mg_files, g_mg_skipped_big;
static void merge_tree(const wchar_t *from, const wchar_t *to, int depth) {
    wchar_t pat[MAX_PATH * 2];
    WIN32_FIND_DATAW fd;
    join(pat, MAX_PATH * 2, from, L"*");
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        wchar_t a[MAX_PATH * 2], b[MAX_PATH * 2];
        join(a, MAX_PATH * 2, from, fd.cFileName);
        join(b, MAX_PATH * 2, to, fd.cFileName);
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (depth < 12) {
                make_dirs(b);
                merge_tree(a, b, depth + 1);
            }
        } else {
            if (depth == 0 && !_wcsnicmp(fd.cFileName, L"system.", 7)) continue; /* the system's files belong to one instance (they stay in old) */
            unsigned long long sz = ((unsigned long long)fd.nFileSizeHigh << 32) | fd.nFileSizeLow;
            if (sz > 256ull * 1024 * 1024) {
                g_mg_skipped_big++;
                continue;
            }
            if (!exists(b) && CopyFileW(a, b, TRUE)) g_mg_files++;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
}

typedef struct { wchar_t name[MAX_PATH]; FILETIME t; } mig_item;
static int mig_cmp(const void *x, const void *y) { /* newest first */
    const mig_item *a = (const mig_item *)x, *b = (const mig_item *)y;
    return CompareFileTime(&b->t, &a->t);
}

/* the folders of the earlier layout (companion\id-XXXXXXXX, companion\instance-N) go into companion\old (a rename, nothing is deleted); the script data in them is copied into the shared data folder where the name is free,
 * the newest folder first. A folder that is in use by a program of the earlier build cannot be moved: it is left and tried again at the next start */
static void pool_migrate(const wchar_t *comp, const wchar_t *shared_data) {
    wchar_t pat[MAX_PATH * 2], old_dir[MAX_PATH * 2];
    WIN32_FIND_DATAW fd;
    static mig_item items[2000];
    int n = 0;
    join(pat, MAX_PATH * 2, comp, L"*");
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) || (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) continue;
        if ((!wcsncmp(fd.cFileName, L"id-", 3) || !wcsncmp(fd.cFileName, L"instance-", 9)) && n < 2000) {
            wcsncpy(items[n].name, fd.cFileName, MAX_PATH - 1);
            items[n].name[MAX_PATH - 1] = 0;
            items[n].t = fd.ftLastWriteTime;
            n++;
        }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    if (!n) return;
    qsort(items, (size_t)n, sizeof items[0], mig_cmp);
    join(old_dir, MAX_PATH * 2, comp, L"old");
    make_dirs(old_dir);
    int moved = 0, stuck = 0;
    ULONGLONG t1 = GetTickCount64();
    g_mg_files = 0;
    g_mg_skipped_big = 0;
    for (int i = 0; i < n; i++) {
        wchar_t src[MAX_PATH * 2], dst[MAX_PATH * 2], dh[MAX_PATH * 2];
        join(src, MAX_PATH * 2, comp, items[i].name);
        join(dst, MAX_PATH * 2, old_dir, items[i].name);
        for (int k = 2; exists(dst) && k < 1000; k++) _snwprintf(dst, MAX_PATH * 2, L"%ls\\%ls-%d", old_dir, items[i].name, k);
        if (MoveFileExW(src, dst, 0)) {
            moved++;
            join(dh, MAX_PATH * 2, dst, L"home\\dust\\data");
            if (exists(dh) && !is_link(dh)) merge_tree(dh, shared_data, 0);
        } else stuck++;
    }
    snprintf(g_early[0], sizeof g_early[0], "folders of the earlier layout: %d moved into %ls (nothing deleted), %d could not be moved (in use); script data copied into %ls where the name was free: %u file(s), %u over 256 MB left in old; %.1f s", moved, old_dir, stuck, shared_data, g_mg_files, g_mg_skipped_big, (double)(GetTickCount64() - t1) / 1000.0);
    say("%s", g_early[0]);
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
    wchar_t comp[MAX_PATH * 2], shared_data[MAX_PATH * 2], shared_tape[MAX_PATH * 2], old_dir[MAX_PATH * 2], running_dir[MAX_PATH * 2];
    join(comp, MAX_PATH * 2, standalone_home, L"companion");
    join(shared_data, MAX_PATH * 2, comp, L"data");
    join(shared_tape, MAX_PATH * 2, comp, L"tape");
    join(old_dir, MAX_PATH * 2, comp, L"old");
    join(running_dir, MAX_PATH * 2, comp, L"running");
    make_dirs(shared_data);
    make_dirs(shared_tape);
    {   /* P2e: a working folder is BORROWED from the pool (see pool_borrow). The earlier layout's folders are moved into old first (the same lock keeps two programs from doing it at once) */
        HANDLE pmx = CreateMutexW(NULL, FALSE, L"Local\\VerdandiCompanionPool");
        if (pmx) WaitForSingleObject(pmx, 60000);
        pool_migrate(comp, shared_data);
        int got = pool_borrow(comp, root, MAX_PATH * 2);
        if (pmx) {
            ReleaseMutex(pmx);
            CloseHandle(pmx);
        }
        if (!got) {
            say("no working folder could be taken in %ls\\instances", comp);
            return 1;
        }
    }
    join(g_home, MAX_PATH * 2, root, L"home");
    join(g_logs, MAX_PATH * 2, root, L"logs");
    int folder_was_there = exists(g_home);
    {   /* what the previous tenant left of its settings (the files in the home and in home\system) goes into previous-state: the project writes this instance's state back (csn_restore) */
        wchar_t prev[MAX_PATH * 2], p1[MAX_PATH * 2], p2[MAX_PATH * 2], sy[MAX_PATH * 2];
        join(prev, MAX_PATH * 2, root, L"previous-state");
        join(p1, MAX_PATH * 2, prev, L"home");
        join(p2, MAX_PATH * 2, prev, L"system");
        join(sy, MAX_PATH * 2, g_home, L"system");
        int a1 = move_files_aside(g_home, p1), a2 = move_files_aside(sy, p2);
        snprintf(g_early[1], sizeof g_early[1], "working folder %ls taken (%ls); it had %d file(s) of a previous tenant: moved to %ls", g_pool_name, root, a1 + a2, prev);
        say("%s", g_early[1]);
    }
    make_dirs(g_home);
    {
        wchar_t sy[MAX_PATH * 2];
        join(sy, MAX_PATH * 2, g_home, L"system"); /* this instance's own system files (system.state, system.mods, ...): lua/core/config.lua _path.system */
        make_dirs(sy);
        wchar_t seed[MAX_PATH * 2];
        if (GetEnvironmentVariableW(L"VERDANDI_P2E_SYSTEM_SEED", seed, MAX_PATH * 2) > 0) { /* CI only: system files (system.mods) that a test wants this instance to start with, as if a person had set them up in SYSTEM > MODS before */
            WIN32_FIND_DATAW fd;
            wchar_t pat[MAX_PATH * 2];
            join(pat, MAX_PATH * 2, seed, L"*");
            HANDLE h = FindFirstFileW(pat, &fd);
            if (h != INVALID_HANDLE_VALUE) {
                do {
                    if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                    wchar_t f1[MAX_PATH * 2], f2[MAX_PATH * 2];
                    join(f1, MAX_PATH * 2, seed, fd.cFileName);
                    join(f2, MAX_PATH * 2, sy, fd.cFileName);
                    CopyFileW(f1, f2, FALSE);
                } while (FindNextFileW(h, &fd));
                FindClose(h);
            }
            say("VERDANDI_P2E_SYSTEM_SEED is set: system files copied from %ls (a test)", seed);
        }
    }
    {   /* when this working folder was last used, and by which instance id (a person can tell which is which) */
        wchar_t lu[MAX_PATH * 2];
        SYSTEMTIME t;
        GetLocalTime(&t);
        join(lu, MAX_PATH * 2, root, L"last-used.txt");
        FILE *f = _wfopen(lu, L"wb");
        if (f) {
            fprintf(f, "%04d-%02d-%02d %02d:%02d:%02d\r\nid=%08x\r\nThe working folder %ls of a Verdandi plug-in instance. It is lent to one running instance at a time; the instance's own state is kept in its project.\r\n", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond, vcomp_id(), g_pool_name);
            fclose(f);
        }
    }
    {   /* who wrote a tape recording (lua/core/audio.lua): this instance's id, and the folder with one small record file per tape name */
        wchar_t od[MAX_PATH * 2];
        char idt[16];
        join(od, MAX_PATH * 2, comp, L"tape-owners");
        SetEnvironmentVariableW(L"VERDANDI_COMPANION_OWNERS_DIR", od);
        snprintf(idt, sizeof idt, "%08x", vcomp_id());
        SetEnvironmentVariableA("VERDANDI_COMPANION_INSTANCE_ID", idt);
    }
    SetEnvironmentVariableW(L"VERDANDI_COMPANION_RUNNING_DIR", running_dir); /* lua/core: which other instances run the same script (a file per script and program, gone when the program ends) */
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
        for (int i = 0; i < 2; i++) if (g_early[i][0]) say("%s", g_early[i]); /* (said before this log was open) */
        log_cap_init();
        { HANDLE lt = CreateThread(NULL, 0, log_cap_watcher, NULL, 0, NULL); if (lt) CloseHandle(lt); }
    }
    {   /* P2c: the project's snapshot of this instance's settings: every file that is missing in this folder is written back (a fresh folder, a project moved to another computer or restored from a backup) */
        const char *snap = vcomp_snap_wanted();
        char home8[MAX_PATH * 4], rep[400];
        WideCharToMultiByte(CP_UTF8, 0, g_home, -1, home8, (int)sizeof home8, NULL, NULL);
        say("settings folder %ls (%s)", g_home, folder_was_there ? "was there" : "new");
        if (snap && *snap) {
            csn_restore(snap, home8, rep, sizeof rep);
            say("%s", rep);
        } else say("settings snapshot: the project handed none over");
    }
    {   /* <home>\logs leads to this instance's logs: norns reads logs\sclang.log and engine-reason.txt there to tell WHY the engine is missing (the standalone's home has its logs in <home>\logs) */
        wchar_t ll[MAX_PATH * 2];
        join(ll, MAX_PATH * 2, g_home, L"logs");
        link_to(g_logs, ll, old_dir, L"logs"); /* (a borrowed folder: the link is made again every start, so a program folder that moved is followed) */
    }
    {   /* <home>\norns leads to the program folder (norns reads $HOME/norns/lua, matronrc.lua and resources there), as the launcher makes it for the standalone */
        wchar_t nl[MAX_PATH * 2];
        join(nl, MAX_PATH * 2, g_home, L"norns");
        link_to(g_app, nl, old_dir, L"norns");
    }
    join(inst, MAX_PATH * 2, g_home, L"dust");
    make_dirs(inst);
    join(standalone_dust, MAX_PATH * 2, standalone_home, L"dust");
    wchar_t a[MAX_PATH * 2], b[MAX_PATH * 2], shared_code[MAX_PATH * 2], shared_audio[MAX_PATH * 2];
    join(shared_code, MAX_PATH * 2, comp, L"shared\\code");
    join(shared_audio, MAX_PATH * 2, comp, L"shared\\audio");
    /* P2e: the home is borrowed and holds no data of its own: dust\code, dust\audio, dust\data and dust\tape are links, made again at every start
     *   dust\code   the standalone's scripts when it has them (the owner's scripts), else companion\shared\code (seeded with the example scripts)
     *   dust\audio  the standalone's samples when it has them, else companion\shared\audio
     *   dust\data   companion\data   script data and psets, one folder for every instance (system.state and the like are per instance: <home>\system)
     *   dust\tape   companion\tape   recordings of every instance (the name of each is claimed atomically, lua/core/audio.lua)  */
    {
        wchar_t code_t[MAX_PATH * 2], audio_t[MAX_PATH * 2];
        join(a, MAX_PATH * 2, standalone_dust, L"code");
        if (exists(a)) wcsncpy(code_t, a, MAX_PATH * 2);
        else {
            wcsncpy(code_t, shared_code, MAX_PATH * 2);
            make_dirs(shared_code);
        }
        code_t[MAX_PATH * 2 - 1] = 0;
        join(a, MAX_PATH * 2, standalone_dust, L"audio");
        if (exists(a)) wcsncpy(audio_t, a, MAX_PATH * 2);
        else {
            wcsncpy(audio_t, shared_audio, MAX_PATH * 2);
            make_dirs(shared_audio);
        }
        audio_t[MAX_PATH * 2 - 1] = 0;
        int lc = link_to(code_t, (join(b, MAX_PATH * 2, inst, L"code"), b), old_dir, L"code");
        wchar_t code_dir[MAX_PATH * 2];
        wcsncpy(code_dir, b, MAX_PATH * 2);
        int la = link_to(audio_t, (join(b, MAX_PATH * 2, inst, L"audio"), b), old_dir, L"audio");
        int ld = link_to(shared_data, (join(b, MAX_PATH * 2, inst, L"data"), b), old_dir, L"data");
        int lt = link_to(shared_tape, (join(b, MAX_PATH * 2, inst, L"tape"), b), old_dir, L"tape");
        if (!wcscmp(code_t, shared_code)) seed_scripts(code_t); /* (the real folder: the standalone's is left alone when it has scripts, shared\code is seeded once) */
        ensure_test_script(code_dir);
        say("working folder %ls: code -> %ls (%s), samples -> %ls (%s), data -> %ls (%s), tape -> %ls (%s)", g_pool_name, code_t, lc ? "linked" : "NOT linked", audio_t, la ? "linked" : "NOT linked", shared_data, ld ? "linked" : "NOT linked", shared_tape, lt ? "linked" : "NOT linked");
        if (!ld || !lt) { /* no junction possible (a drive that does not allow them): this folder gets real folders, and the instance then keeps data and tape of its own */
            say("cannot link data or tape: this working folder keeps its own dust\\data and dust\\tape (they are not shared with other instances)");
            join(b, MAX_PATH * 2, inst, L"data");
            make_dirs(b);
            join(b, MAX_PATH * 2, inst, L"tape");
            make_dirs(b);
        }
    }
    {   /* P2g: the MIDI MAP presets are the standalone's own folder <standalone home>\midimap-presets, linked into this instance's home. One place that both read and write: the owner's "push 2" (MIDI MAP > SAVE AS PUSH 2) is
         * seen by the standalone and by every instance at once, nothing is copied and nothing can differ. The standalone is not changed: it keeps its presets where it always did. The folder is made if it is not there
         * (an empty folder: the built-in presets are in the program). This instance's midimap.conf stays in its own home (it is per instance and not part of the project) */
        wchar_t presets[MAX_PATH * 2], plink[MAX_PATH * 2];
        join(presets, MAX_PATH * 2, standalone_home, L"midimap-presets");
        make_dirs(presets);
        join(plink, MAX_PATH * 2, g_home, L"midimap-presets");
        int lp = link_to(presets, plink, old_dir, L"midimap-presets");
        say("MIDI MAP presets: %ls -> %ls (%s)", plink, presets, lp ? "linked: shared with the standalone and every instance" : "NOT linked: this instance keeps its own presets folder");
    }
    {
        wchar_t po[40];
        if (GetEnvironmentVariableW(L"VERDANDI_P2E_POOL_ONLY", po, 40) > 0) { /* CI only: the working-folder pool and the links, no norns: hold the folder for the given seconds, then end (the test of the pool, the migration and a crash) */
            say("VERDANDI_P2E_POOL_ONLY: holding %ls for %ls s", g_pool_name, po);
            Sleep((DWORD)(_wtoi(po) * 1000));
            ExitProcess(0);
        }
    }
    {   /* the SuperCollider extensions: seeded from extensions-seed into ONE shared folder per user, linked into this instance's home (see the comment above seed_packs) */
        wchar_t shared[MAX_PATH * 2], sh_ext[MAX_PATH * 2], sh_user[MAX_PATH * 2], sh_dis[MAX_PATH * 2], h_ext[MAX_PATH * 2], h_user[MAX_PATH * 2];
        join(shared, MAX_PATH * 2, standalone_home, L"companion\\shared");
        join(sh_ext, MAX_PATH * 2, shared, L"extensions");
        join(sh_user, MAX_PATH * 2, shared, L"user-extensions");
        join(sh_dis, MAX_PATH * 2, shared, L"disabled");
        join(h_ext, MAX_PATH * 2, g_home, L"extensions");
        join(h_user, MAX_PATH * 2, g_home, L".local\\share\\SuperCollider\\Extensions");
        make_dirs(sh_ext);
        make_dirs(sh_user);
        HANDLE mx = CreateMutexW(NULL, FALSE, L"Local\\VerdandiCompanionSeed"); /* two instances that start together do not copy into the same folder at once */
        if (mx) WaitForSingleObject(mx, 180000);
        ULONGLONG t1 = GetTickCount64();
        int no_seed = GetEnvironmentVariableW(L"VERDANDI_COMPANION_NO_SEED", NULL, 0) > 0; /* CI only: the engine without its packs, to see the failure reported fast */
        if (no_seed) say("VERDANDI_COMPANION_NO_SEED is set: no plug-in packs are installed (a test)");
        else {
            seed_packs(sh_ext, sh_user, old_dir);
            heal_tree(sh_ext, sh_ext, 0, sh_dis);
            heal_tree(sh_user, sh_user, 0, sh_dis);
        }
        int l1 = link_to(sh_ext, h_ext, old_dir, L"extensions");
        int l2 = link_to(sh_user, h_user, old_dir, L"user-extensions");
        if (!l1 || !l2) { /* no junction possible (a drive that does not allow them): this instance gets its own copy */
            say("cannot link %ls to the shared folders: this instance's home gets its own copy of the packs", g_home);
            make_dirs(h_ext);
            make_dirs(h_user);
            if (!no_seed) seed_packs(h_ext, h_user, old_dir);
        }
        {   /* the engine of the script twins: the compiled engine and its class file as a pair that matches the script, or both taken away and the build on this PC started (one build per PC, whatever the number of instances) */
            int tw = twins_hook(g_app, g_home, standalone_home, twins_say_c, venvW);
            if (tw >= 0) say("twins engine: %s", tw == 0 ? "in place" : tw == 10 ? "not built for this twins yet: the build runs in the background" : tw == 12 ? "built, but the old engine file is in use by a running program: restart needed" : "not available (see twins-engine.log)");
        }
        if (mx) {
            ReleaseMutex(mx);
            CloseHandle(mx);
        }
        say("extensions ready in %.1f s: %ls (user-extensions %ls), linked into the home: %s", (double)(GetTickCount64() - t1) / 1000.0, sh_ext, sh_user, l1 && l2 ? "yes" : "NO");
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
    {   /* HOME for norns and its scripts must not have a blank in it that the folder name "norns 01" brings: scripts run shell commands on /home/we/... (mkdir -p, cp, rm) and mlre's session folder was not made. So norns gets
         * HOME through a link without a blank, companion\h\n01, that leads to <working folder>\home (a junction: only a name, the files are in the working folder) */
        wchar_t alias[MAX_PATH * 2], hdir[MAX_PATH * 2], an[24];
        int num = 0;
        swscanf(g_pool_name, L"norns %d", &num);
        _snwprintf(an, 24, L"n%02d", num);
        join(hdir, MAX_PATH * 2, comp, L"h");
        make_dirs(hdir);
        join(alias, MAX_PATH * 2, hdir, an);
        if (link_to(g_home, alias, old_dir, L"home-alias")) {
            wcsncpy(home_f, alias, MAX_PATH * 2);
            home_f[MAX_PATH * 2 - 1] = 0;
            fwd(home_f, home_f, MAX_PATH * 2);
            say("norns home is %ls (a link without a blank to %ls)", alias, g_home);
        } else {
            fwd(g_home, home_f, MAX_PATH * 2);
            say("could not make the link %ls: norns home is %ls", alias, g_home);
        }
    }
    venvW(L"HOME", home_f);
    venvW(L"NORNS_HOME", home_f);
    venvW(L"NORNS_PLATFORM", L"windows");
    venvW(L"NORNS_HARDWARE_KEYS", L"1"); /* P2f: the computer keyboard acts as the norns keys and encoders, the same code and the same keys as the standalone's launcher gives (lua/core/keyboard.lua: 1 2 3 = K1-K3, Q W / A S / Z X = E1-E3, arrows, enter, space, esc, backspace) */
    {   /* each instance names its windows (norns, grid, arc, keys) with its number: "Verdandi plug-in 2" */
        wchar_t nm[48];
        char nma[48];
        _snwprintf(nm, 48, L"Verdandi plug-in %u", vcomp_instance());
        snprintf(nma, sizeof nma, "Verdandi plug-in %u", vcomp_instance());
        venvW(L"NORNS_DISPLAY_NAME", nm);
        venvA("VERDANDI_PANE_TITLE_PREFIX", nma);
    }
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
        venvA("VERDANDI_COMPANION_ACTIVE", "1"); /* lua: the clock source is "midi" (lua/core/state.lua) */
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
static char g_missing[80];              /* the first class sclang said it could not find ("Class 'MiPlaits' not found"), and when (ms since the start) */
static volatile LONG64 g_missing_ms = -1;
static char g_initerr[200];             /* the first ERROR line of a class that failed in its initClass */
static volatile LONG64 g_initerr_ms = -1;
static LONG64 g_error_ms = -1;          /* when the last ERROR line was seen (a class-init line right after it belongs to it) */
static char g_fast_reason[500];         /* set once: sclang cannot reach norns' start-up and the reason is known already */
static volatile LONG g_fast_done;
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
    {   /* a class that is not found, and an error inside a class initialiser: the two lines that stopped the owner's engine (Class 'MiPlaits' not found, then ERROR in Meta_Emplaitress:initClass) */
        LONG64 now = (LONG64)(GetTickCount64() - g_t0);
        const char *c = strstr(l, "Class '");
        if (c && strstr(c, "' not found") && !g_missing[0]) {
            const char *q = c + 7, *e = strchr(q, '\'');
            size_t k = e ? (size_t)(e - q) : 0;
            if (k > 0 && k < sizeof g_missing) {
                memcpy(g_missing, q, k);
                g_missing[k] = 0;
                g_missing_ms = now;
            }
        }
        if (strstr(l, "ERROR")) g_error_ms = now;
        if (strstr(l, "initClass") && g_error_ms >= 0 && now - g_error_ms < 3000 && !g_initerr[0]) {
            snprintf(g_initerr, sizeof g_initerr, "%s", l);
            g_initerr_ms = now;
        }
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

/* LOG CAP (P2g): no log of this program grows without limit. A log that reaches the cap (5 MB; VERDANDI_LOG_CAP_BYTES, at least 1000, is for the CI test) moves to name.1.log (the older .1 is replaced) and a new
 * one starts. norns.log (stderr), norns-out.log (stdout) and sclang.log: three logs, three .1 files, so six files and 6 x cap at most (30 MB; a little more for what is written between two checks) per instance. */
static unsigned long long g_log_cap = 5ull << 20;
static void log_cap_init(void) {
    const char *e = getenv("VERDANDI_LOG_CAP_BYTES");
    if (e && *e) {
        unsigned long long v = strtoull(e, NULL, 10);
        if (v >= 1000) g_log_cap = v;
    }
}
static unsigned long long file_size_h(HANDLE h) {
    LARGE_INTEGER sz;
    if (h == INVALID_HANDLE_VALUE || !h || !GetFileSizeEx(h, &sz)) return 0;
    return (unsigned long long)sz.QuadPart;
}
/* stderr or stdout goes to a file of this program (_wfreopen): at the cap it is closed (freopen to NUL), moved to .1 and opened again, all under the stream's own lock so no line is split */
/* name -> old (the older .1 is replaced). A move fails while another program (the plug-in reading the log, an antivirus) has the file open without the delete share: then the file is copied instead, and the caller starts the
 * new file with truncation, so the log is cut either way. Returns 0 = moved, 1 = copied, 2 = neither (the older part is lost, the log is cut) */
static int rotate_or_copy(const wchar_t *name, const wchar_t *old, DWORD *err) {
    wchar_t a[MAX_PATH * 2], b[MAX_PATH * 2];
    join(a, MAX_PATH * 2, g_logs, name);
    join(b, MAX_PATH * 2, g_logs, old);
    if (MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING)) return 0;
    *err = GetLastError();
    if (CopyFileW(a, b, FALSE)) return 1;
    return 2;
}
static void cap_stdio(FILE *f, const wchar_t *name, const wchar_t *old) {
    intptr_t h = _get_osfhandle(_fileno(f));
    if (h == -1 || file_size_h((HANDLE)h) < g_log_cap) return;
    wchar_t lp[MAX_PATH * 2];
    join(lp, MAX_PATH * 2, g_logs, name);
    _lock_file(f);
    fflush(f);
    _wfreopen(L"NUL", L"wb", f);
    DWORD err = 0;
    int how = rotate_or_copy(name, old, &err);
    _wfreopen(lp, L"wb", f);
    setvbuf(f, NULL, _IONBF, 0);
    _unlock_file(f);
    say("log cap: %ls reached %llu bytes, the older part is in %ls (%s, move error %lu)", name, g_log_cap, old, how == 0 ? "moved" : (how == 1 ? "copied" : "NOT kept"), (unsigned long)err);
}
static DWORD WINAPI log_cap_watcher(LPVOID p) {
    (void)p;
    for (;;) {
        Sleep(g_log_cap < (1ull << 20) ? 500 : 5000);
        cap_stdio(stderr, L"norns.log", L"norns.1.log");
        cap_stdio(stdout, L"norns-out.log", L"norns-out.1.log");
    }
    return 0;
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
            if (file_size_h(g_logfile) >= g_log_cap) { /* the cap: sclang.log moves to sclang.1.log (only this thread writes it) */
                wchar_t sp[MAX_PATH * 2];
                DWORD merr = 0;
                CloseHandle(g_logfile);
                int how = rotate_or_copy(L"sclang.log", L"sclang.1.log", &merr);
                join(sp, MAX_PATH * 2, g_logs, L"sclang.log");
                g_logfile = CreateFileW(sp, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
                say("log cap: sclang.log reached %llu bytes, the older part is in sclang.1.log (%s, move error %lu)", g_log_cap, how == 0 ? "moved" : (how == 1 ? "copied" : "NOT kept"), (unsigned long)merr);
            }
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

/* sclang reported a class it cannot find (or a class that failed in its initialiser) and has not reached norns' start-up 6 s later: it will not (it stops there). The reason names the class, the folders sclang
 * compiled and the first error, in plain words; the lead (the first 160 characters) is what the plug-in's window shows */
static void build_fast_reason(char *out, size_t n) {
    char home[MAX_PATH * 3], missing[80], err[200], init[200];
    WideCharToMultiByte(CP_UTF8, 0, g_home, -1, home, sizeof home, NULL, NULL);
    EnterCriticalSection(&g_lock);
    snprintf(missing, sizeof missing, "%s", g_missing);
    snprintf(err, sizeof err, "%s", g_err_n ? g_err[0] : "");
    snprintf(init, sizeof init, "%s", g_initerr);
    LeaveCriticalSection(&g_lock);
    if (missing[0])
        snprintf(out, n, "SuperCollider class '%s' not found: an extension did not load, so sclang stopped before norns' start-up. sclang looked in %s\\extensions and %s\\.local\\share\\SuperCollider\\Extensions (shared copy: Verdandi\\companion\\shared). First error: %s",
                 missing, home, home, err[0] ? err : (init[0] ? init : "see sclang.log"));
    else
        snprintf(out, n, "a SuperCollider class failed to initialise, so sclang stopped before norns' start-up: %s (see sclang.log)", init[0] ? init : err);
}


/* CI self-test (VERDANDI_COMPANION_SELFTEST_LOG=<file>): the lines of a real sclang.log go through the same reader code, and the program says whether it would have called the engine failed and what the reason is.
 * The fixture is the log of the owner's PC (Class 'MiPlaits' not found, then the error in Emplaitress' initClass). Ends the program: exit 0 = detected, 1 = not. Nothing else is touched. */
static int selftest_fastfail(const wchar_t *file) {
    lock_init();
    g_t0 = GetTickCount64();
    wcscpy(g_home, L"C:\\Users\\someone\\Verdandi\\companion\\instance-1\\home");
    FILE *f = _wfopen(file, L"rb");
    if (!f) {
        fprintf(stderr, "SELFTEST: cannot read the log\n");
        return 1;
    }
    char line[512];
    int n = 0;
    while (fgets(line, sizeof line, f)) {
        note_line(line);
        n++;
    }
    fclose(f);
    char reason[500];
    int would = !g_saw_startup && (g_missing[0] || g_initerr[0]);
    build_fast_reason(reason, sizeof reason);
    printf("SELFTEST: %d lines read; missing class '%s'; class-init error line: %s; norns start-up reached: %ld\nSELFTEST: the engine would be called failed: %s\nSELFTEST: reason: %s\n", n, g_missing, g_initerr[0] ? g_initerr : "(none)", (long)g_saw_startup, would ? "YES" : "NO", reason);
    fflush(stdout);
    return would && strstr(reason, "MiPlaits") && strstr(reason, "sclang stopped before norns' start-up") ? 0 : 1;
}

void vcomp_engine_selftest(void) {
    wchar_t st[MAX_PATH * 2];
    if (GetEnvironmentVariableW(L"VERDANDI_COMPANION_SELFTEST_LOG", st, MAX_PATH * 2) > 0) ExitProcess((UINT)selftest_fastfail(st));
}

/* every 10 s, when something came: what the pump did with the host's MIDI and clock, and whether a device takes them (norns.log). The plug-in's own counters are in companion-test.log; the two together show
 * at which hop a note or a clock tick was lost */
static DWORD WINAPI midi_stats_logger(LPVOID unused) {
    (void)unused;
    vcomp_midi_stats last;
    memset(&last, 0, sizeof last);
    int told_dev = -1;
    for (;;) {
        Sleep(10000);
        vcomp_midi_stats m;
        vcomp_get_midi_stats(&m);
        int dev = m.midi_cb + 2 * m.clock_cb;
        if (m.note_on != last.note_on || m.note_off != last.note_off || m.pressure != last.pressure || m.ctrl != last.ctrl || m.ticks != last.ticks || m.starts != last.starts || m.stops != last.stops ||
            m.spps != last.spps || dev != told_dev) {
            fprintf(stderr,
                    "companion: [+%.1f s] host MIDI in the last 10 s: note on %llu, off %llu, pressure %llu, controllers %llu, other %llu; delivered to the device %llu, found no device %llu (a device takes MIDI: %s, clock: %s); "
                    "clock: ticks %llu, start %llu, continue %llu, stop %llu, song position %llu, resyncs %llu, found no device %llu\n",
                    since(), (unsigned long long)(m.note_on - last.note_on), (unsigned long long)(m.note_off - last.note_off), (unsigned long long)(m.pressure - last.pressure), (unsigned long long)(m.ctrl - last.ctrl),
                    (unsigned long long)(m.other - last.other), (unsigned long long)(m.delivered - last.delivered), (unsigned long long)(m.nodev - last.nodev), m.midi_cb ? "yes" : "NO", m.clock_cb ? "yes" : "NO",
                    (unsigned long long)(m.ticks - last.ticks), (unsigned long long)(m.starts - last.starts), (unsigned long long)(m.continues - last.continues), (unsigned long long)(m.stops - last.stops),
                    (unsigned long long)(m.spps - last.spps), (unsigned long long)(m.resyncs - last.resyncs), (unsigned long long)(m.clock_nodev - last.clock_nodev));
            fflush(stderr);
            last = m;
            told_dev = dev;
        }
    }
    return 0;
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
        if (!g_fast_done && !g_saw_startup && (g_missing[0] || g_initerr[0])) {
            LONG64 since_ms = (LONG64)(GetTickCount64() - g_t0) - (g_missing_ms >= 0 ? g_missing_ms : g_initerr_ms);
            if (since_ms > 6000) {
                g_fast_done = 1;
                build_fast_reason(g_fast_reason, sizeof g_fast_reason);
                say("the sound engine cannot start: %s", g_fast_reason);
                snapshot("a SuperCollider class is missing");
                g_engine_failed = 1;
                set_reason(1, g_fast_reason);
            }
        }
        if (!g_engine_failed && ((t > 20 && !shown20) || (t > 45 && !shown45) || (t > 90 && !shown90))) {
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
    char why[500];
    DWORD code = 0;
    int ended = g_sclang && WaitForSingleObject(g_sclang, 0) == WAIT_OBJECT_0;
    if (g_fast_done) { /* the reason was found (and written) when it happened */
        say("the sound engine did not answer: %s", g_fast_reason);
        return;
    }
    if (ended) GetExitCodeProcess(g_sclang, &code);
    build_reason(why, sizeof why, ended, code);
    say("the sound engine did not answer: %s", why);
    snapshot("norns gave up waiting for SuperCollider");
    g_engine_failed = 1;
    set_reason(1, why);
}

/* the engine has failed for a reason that is known already (sclang ended, a class is missing): matron stops waiting for it */
int vcomp_engine_failed(void) { return g_engine_failed && !g_engine_up; }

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
    t = CreateThread(NULL, 0, midi_stats_logger, NULL, 0, NULL);
    if (t) CloseHandle(t);
    t = CreateThread(NULL, 0, engine_watcher, NULL, 0, NULL);
    if (t) CloseHandle(t);
    say("sclang started (pid %lu, port %u), log %ls", (unsigned long)g_sclang_pid, base ? base + 1 : 57120, g_logs);
    return 0;
}
