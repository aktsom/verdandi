/* comp_share.c (plugin stage P2e): see comp_share.h */
#include "comp_share.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <windows.h>

static void to_wide(const char *u8, wchar_t *w, size_t n) {
    int k = MultiByteToWideChar(CP_UTF8, 0, u8, -1, w, (int)n);
    if (k <= 0) w[0] = 0;
    for (wchar_t *p = w; *p; p++) if (*p == L'/') *p = L'\\';
}
static void to_utf8(const wchar_t *w, char *u8, size_t n) {
    int k = WideCharToMultiByte(CP_UTF8, 0, w, -1, u8, (int)n, NULL, NULL);
    if (k <= 0) u8[0] = 0;
    for (char *p = u8; *p; p++) if (*p == '\\') *p = '/';
}
static int create_new(const wchar_t *path) {
    HANDLE h = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) return 0;
    CloseHandle(h);
    return 1;
}

int cshare_claim(const char *path, char *out, size_t out_n) {
    wchar_t w[1200], cand[1300], stamp[48], num[16];
    snprintf(out, out_n, "%s", path);
    to_wide(path, w, 1200);
    if (!w[0]) return 0;
    if (create_new(w)) return 1;
    if (GetLastError() == ERROR_PATH_NOT_FOUND) { /* the folder is not there (yet): made, and the name is tried once more */
        wchar_t *sl0 = wcsrchr(w, L'\\');
        if (sl0) {
            *sl0 = 0;
            char dirn[1200];
            to_utf8(w, dirn, sizeof dirn);
            cshare_mkdirs(dirn);
            *sl0 = L'\\';
            if (create_new(w)) return 1;
        }
    }
    wchar_t ext[64] = L"";
    wchar_t *dot = wcsrchr(w, L'.'), *sl = wcsrchr(w, L'\\');
    if (dot && (!sl || dot > sl) && wcslen(dot) < 60) {
        wcscpy(ext, dot);
        *dot = 0;
    }
    SYSTEMTIME t;
    GetLocalTime(&t);
    _snwprintf(stamp, 48, L"-%04d%02d%02d-%02d%02d%02d-", t.wYear, t.wMonth, t.wDay, t.wHour, t.wMinute, t.wSecond);
    for (int n = 1; n < 10000; n++) {
        _snwprintf(num, 16, L"%d", n);
        _snwprintf(cand, 1300, L"%ls%ls%ls%ls", w, stamp, num, ext);
        if (create_new(cand)) {
            to_utf8(cand, out, out_n);
            return 2;
        }
    }
    return 0;
}

static void owner_file(const char *path, const wchar_t *dir, wchar_t *out, size_t n) { /* one small file per tape name: <hash of the full path>.txt */
    unsigned long long h = 1469598103934665603ull;
    for (const char *c = path; *c; c++) h = (h ^ (unsigned char)tolower((unsigned char)(*c == '\\' ? '/' : *c))) * 1099511628211ull;
    _snwprintf(out, n, L"%ls\\%016llx.txt", dir, h);
}
static void owner_write(const wchar_t *file, const char *owner, const char *path) {
    HANDLE f = CreateFileW(file, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (f == INVALID_HANDLE_VALUE) return;
    char t[1500];
    DWORD w;
    int k = snprintf(t, sizeof t, "%s\r\n%s\r\n", owner, path);
    WriteFile(f, t, (DWORD)k, &w, NULL);
    CloseHandle(f);
}
int cshare_claim_tape(const char *path, const char *owner, const wchar_t *owners_dir, char *out, size_t out_n) {
    wchar_t of[1300], w[1200];
    snprintf(out, out_n, "%s", path);
    if (!owner || !*owner || !owners_dir || !*owners_dir) return cshare_claim(path, out, out_n);
    CreateDirectoryW(owners_dir, NULL);
    to_wide(path, w, 1200);
    int r;
    if (GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES) {
        char who[64] = "";
        owner_file(path, owners_dir, of, 1300);
        FILE *f = _wfopen(of, L"rb");
        if (f) {
            if (fgets(who, sizeof who, f)) who[strcspn(who, "\r\n")] = 0;
            fclose(f);
        }
        if (!strcmp(who, owner)) return 3; /* this instance's own file: the same name, as on norns */
    }
    r = cshare_claim(path, out, out_n);
    if (r) {
        owner_file(out, owners_dir, of, 1300);
        owner_write(of, owner, out);
    }
    return r;
}

int cshare_mkdirs(const char *path) {
    wchar_t w[1200];
    to_wide(path, w, 1200);
    for (wchar_t *p = w + 3; *p; p++) {
        if (*p == L'\\') {
            *p = 0;
            CreateDirectoryW(w, NULL);
            *p = L'\\';
        }
    }
    CreateDirectoryW(w, NULL);
    DWORD a = GetFileAttributesW(w);
    return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
}

int cshare_replace(const char *from, const char *to) {
    wchar_t a[1200], b[1200];
    to_wide(from, a, 1200);
    to_wide(to, b, 1200);
    for (int i = 0; i < 100; i++) { /* the target is open at this moment (another instance reads it, a virus scanner looks at it): the replace waits a moment and tries again, up to 2 s */
        if (MoveFileExW(a, b, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) return 1;
        DWORD e = GetLastError();
        if (e != ERROR_ACCESS_DENIED && e != ERROR_SHARING_VIOLATION && e != ERROR_LOCK_VIOLATION) break;
        Sleep(20);
    }
    /* still refused: the new content is copied over the old (a pset is never lost), and the temporary file goes */
    if (CopyFileW(a, b, FALSE)) {
        DeleteFileW(a);
        return 1;
    }
    return 0;
}

/* P2f: is the program whose number is in a registry file still the one that wrote it? A file of a program that ended without the system removing it (a power cut, a copied folder) must not be counted for ever. A number that another program has taken since is told by the time: the program started AFTER the file was made. */
static int run_file_alive(const wchar_t *fname, const FILETIME *created) {
    const wchar_t *us = wcsrchr(fname, L'_');
    if (!us || us == fname || us[-1] != L'_') return 1; /* not a name of ours: counted as it was */
    unsigned long pid = wcstoul(us + 1, NULL, 10);
    if (pid == 0) return 1;
    HANDLE h = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, (DWORD)pid);
    if (!h) return GetLastError() == ERROR_ACCESS_DENIED ? 1 : 0; /* no such program */
    int alive = WaitForSingleObject(h, 0) == WAIT_TIMEOUT;
    if (alive) {
        FILETIME c, e, k, u;
        if (GetProcessTimes(h, &c, &e, &k, &u)) {
            ULONGLONG pc = ((ULONGLONG)c.dwHighDateTime << 32) | c.dwLowDateTime, fc = ((ULONGLONG)created->dwHighDateTime << 32) | created->dwLowDateTime;
            if (pc > fc + 20000000ULL) alive = 0; /* started more than 2 s after the file was made: the number was used again */
        }
    }
    CloseHandle(h);
    return alive;
}

int cshare_running(const wchar_t *dir, const char *name) {
    static HANDLE mine = INVALID_HANDLE_VALUE;
    if (!dir || !*dir) return -1;
    if (mine != INVALID_HANDLE_VALUE) {
        CloseHandle(mine); /* delete-on-close: the file of the script that ran before goes */
        mine = INVALID_HANDLE_VALUE;
    }
    if (!name || !*name) return 0; /* P2f: no script runs any more in this instance (it failed to load): only the registration goes */
    wchar_t safe[80], pid[24], me[1300], pat[1300], mine_name[200];
    size_t k = 0;
    for (const char *c = name; *c && k < 60; c++) safe[k++] = (isalnum((unsigned char)*c) || *c == '_' || *c == '-') ? (wchar_t)*c : L'_';
    safe[k] = 0;
    _snwprintf(pid, 24, L"%lu", (unsigned long)GetCurrentProcessId());
    CreateDirectoryW(dir, NULL);
    _snwprintf(mine_name, 200, L"%ls__%ls.run", safe, pid);
    _snwprintf(me, 1300, L"%ls\\%ls", dir, mine_name);
    mine = CreateFileW(me, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL | FILE_FLAG_DELETE_ON_CLOSE, NULL);
    _snwprintf(pat, 1300, L"%ls\\%ls__*.run", dir, safe);
    WIN32_FIND_DATAW fd;
    int others = 0;
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(fd.cFileName, mine_name) == 0) continue;
            if (run_file_alive(fd.cFileName, &fd.ftCreationTime)) {
                others++;
            } else {
                wchar_t dead[1300];
                _snwprintf(dead, 1300, L"%ls\\%ls", dir, fd.cFileName);
                DeleteFileW(dead); /* the registry never stays stuck */
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    return others;
}
