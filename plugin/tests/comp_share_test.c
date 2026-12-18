/* comp_share_test.c (plugin stage P2e): the writes that plug-in instances share, on a real Windows (CI: windows-2022), with TWO PROCESSES at once.
 *   claim    two programs claim 300 recording names each in ONE folder, at the same time, all starting with the same name: every name is different, every file exists.
 *   replace  two programs replace one file 300 times each with a whole new text while this program reads it all the time: it never reads half a file.
 *   running  two programs run the same script: each learns about the other; one is killed and the registry is clean again (the file goes with the program). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "platform/windows/companion/comp_share.h"

static int failed, checks;
#define CHECK(c, what) do { checks++; if (!(c)) { failed++; printf("FAIL: %s\n", what); } } while (0)

static HANDLE spawn(const char *self, const char *args) {
    char cmd[1200];
    snprintf(cmd, sizeof cmd, "\"%s\" %s", self, args);
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, NULL, &si, &pi)) return NULL;
    CloseHandle(pi.hThread);
    return pi.hProcess;
}

static int is_whole(const char *path) { /* "BEGIN <n> ... END" */
    FILE *f = NULL;
    for (int i = 0; i < 10 && !f; i++) { /* (a read that meets the very moment of a replace may be refused by the system once or twice: it is tried again; a file that is NOT THERE or HALF there is what is counted) */
        f = fopen(path, "rb");
        if (!f) Sleep(1);
    }
    if (!f) return -1;
    char buf[4096];
    size_t n = fread(buf, 1, sizeof buf - 1, f);
    fclose(f);
    buf[n] = 0;
    return n > 8 && !strncmp(buf, "BEGIN ", 6) && strstr(buf, " END") && strstr(buf, " END")[4] == 0;
}

int main(int argc, char **argv) {
    if (argc >= 5 && !strcmp(argv[1], "child")) {
        const char *mode = argv[2], *dir = argv[3];
        int n = atoi(argv[4]);
        char path[1000], got[1100], tmp[1100];
        if (!strcmp(mode, "hold")) { /* P2f: a program that only lives for n seconds */
            Sleep(n * 1000);
            return 0;
        }
        if (!strcmp(mode, "claim")) {
            snprintf(path, sizeof path, "%s/0001.wav", dir);
            char list[1000];
            snprintf(list, sizeof list, "%s/names-%lu.txt", dir, (unsigned long)GetCurrentProcessId());
            FILE *f = fopen(list, "wb");
            for (int i = 0; i < n; i++) {
                int r = cshare_claim(path, got, sizeof got);
                if (r) fprintf(f, "%s\n", got);
            }
            fclose(f);
            return 0;
        }
        if (!strcmp(mode, "replace")) {
            snprintf(path, sizeof path, "%s/shared.pset", dir);
            for (int i = 0; i < n; i++) {
                snprintf(tmp, sizeof tmp, "%s/shared.pset.tmp", dir);
                cshare_claim(tmp, got, sizeof got); /* a temporary name no other program has */
                FILE *f = fopen(got, "wb");
                fprintf(f, "BEGIN %lu-%d ", (unsigned long)GetCurrentProcessId(), i);
                for (int k = 0; k < 300; k++) fputs("0123456789", f);
                fprintf(f, " END");
                fclose(f);
                cshare_replace(got, path);
            }
            return 0;
        }
        if (!strcmp(mode, "running")) {
            wchar_t wd[1000];
            MultiByteToWideChar(CP_UTF8, 0, dir, -1, wd, 1000);
            int others = -2;
            for (int i = 0; i < 100 && others < 1; i++) { /* the other program registers within a moment: look again */
                others = cshare_running(wd, "mlre");
                if (others < 1) Sleep(100);
            }
            printf("others=%d\n", others);
            fflush(stdout);
            if (n > 0) Sleep(n * 1000); /* held: this is the one that is killed */
            return others >= 1 ? 0 : 3;
        }
        return 2;
    }
    if (argc < 2) return 2;
    const char *dir = argv[1];
    char self[800];
    GetModuleFileNameA(NULL, self, sizeof self);
    char cmd[1200];
    CreateDirectoryA(dir, NULL);

    { /* claim */
        char d[900];
        snprintf(d, sizeof d, "%s/claim", dir);
        CreateDirectoryA(d, NULL);
        snprintf(cmd, sizeof cmd, "child claim %s 300", d);
        HANDLE a = spawn(self, cmd), b = spawn(self, cmd);
        CHECK(a && b, "two programs started");
        WaitForSingleObject(a, 60000);
        WaitForSingleObject(b, 60000);
        char *names[700];
        int cnt = 0;
        WIN32_FIND_DATAA fd;
        char pat[1000];
        snprintf(pat, sizeof pat, "%s/names-*.txt", d);
        HANDLE h = FindFirstFileA(pat, &fd);
        if (h != INVALID_HANDLE_VALUE) {
            do {
                char p[1100];
                snprintf(p, sizeof p, "%s/%s", d, fd.cFileName);
                FILE *f = fopen(p, "rb");
                char line[1200];
                while (f && fgets(line, sizeof line, f) && cnt < 700) {
                    line[strcspn(line, "\r\n")] = 0;
                    names[cnt++] = _strdup(line);
                }
                if (f) fclose(f);
            } while (FindNextFileA(h, &fd));
            FindClose(h);
        }
        CHECK(cnt == 600, "600 names were claimed by two programs at once");
        int dup = 0, missing = 0, plain = 0;
        for (int i = 0; i < cnt; i++) {
            for (int j = i + 1; j < cnt; j++) if (!strcmp(names[i], names[j])) dup++;
            if (GetFileAttributesA(names[i]) == INVALID_FILE_ATTRIBUTES) missing++;
            if (!strstr(names[i], "-20")) plain++; /* the name as asked for (no date) */
        }
        CHECK(dup == 0, "no name was claimed twice");
        CHECK(missing == 0, "every claimed name is a file");
        CHECK(plain == 1, "exactly one program got the name as asked for, the others got a date, a time and a counter");
        printf("claim: %d names, %d duplicates, %d plain; for example %s\n", cnt, dup, plain, cnt > 5 ? names[5] : "-");
    }
    { /* replace */
        char d[900], target[1000];
        snprintf(d, sizeof d, "%s/replace", dir);
        CreateDirectoryA(d, NULL);
        snprintf(target, sizeof target, "%s/shared.pset", d);
        FILE *f = fopen(target, "wb");
        fprintf(f, "BEGIN 0-0 END");
        fclose(f);
        snprintf(cmd, sizeof cmd, "child replace %s 300", d);
        HANDLE a = spawn(self, cmd), b = spawn(self, cmd);
        int bad = 0, reads = 0;
        while (WaitForSingleObject(a, 0) == WAIT_TIMEOUT || WaitForSingleObject(b, 0) == WAIT_TIMEOUT) {
            int w = is_whole(target);
            reads++;
            if (w != 1) bad++;
        }
        CHECK(reads > 20, "the file was read many times while it was replaced");
        CHECK(bad == 0, "the file was never seen half written or missing");
        printf("replace: %d reads while two programs replaced the file 600 times, %d not whole\n", reads, bad);
    }
    { /* running */
        char d[900];
        wchar_t wd[1000];
        snprintf(d, sizeof d, "%s/running", dir);
        MultiByteToWideChar(CP_UTF8, 0, d, -1, wd, 1000);
        CHECK(cshare_running(wd, "mlre") == 0, "alone: no other instance runs the script");
        snprintf(cmd, sizeof cmd, "child running %s 5", d);
        HANDLE a = spawn(self, cmd);
        int others = 0;
        for (int i = 0; i < 100 && !others; i++) {
            Sleep(100);
            others = cshare_running(wd, "mlre");
        }
        CHECK(others == 1, "a second program that runs the same script is seen");
        CHECK(cshare_running(wd, "awake") == 0, "another script is not reported");
        TerminateProcess(a, 1); /* a crash */
        WaitForSingleObject(a, 5000);
        CloseHandle(a);
        int after = cshare_running(wd, "mlre");
        CHECK(after == 0, "the program that was killed is not in the registry any more");
        printf("running: others seen %d, after the kill %d\n", others, after);
        /* P2f: a file that a program left (a power cut, a copied folder) is not counted and goes; a number that was used again by another program is told by the time; unloading takes the registration away */
        char stale[1000];
        wchar_t ws[1100];
        snprintf(stale, sizeof stale, "%s/mlre__4000000.run", d);
        FILE *sf = fopen(stale, "wb");
        if (sf) { fputs("x", sf); fclose(sf); }
        CHECK(cshare_running(wd, "mlre") == 0, "a registry file of a program that is not there is not counted");
        CHECK(GetFileAttributesA(stale) == INVALID_FILE_ATTRIBUTES, "and it is removed (the registry never stays stuck)");
        HANDLE sleeper = spawn(self, "child hold x 20");
        Sleep(300);
        char reused[1100];
        snprintf(reused, sizeof reused, "%s/mlre__%lu.run", d, (unsigned long)GetProcessId(sleeper));
        sf = fopen(reused, "wb");
        if (sf) { fputs("x", sf); fclose(sf); }
        CHECK(cshare_running(wd, "mlre") == 1, "a file of a program that is running counts");
        HANDLE fh = CreateFileA(reused, FILE_WRITE_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (fh != INVALID_HANDLE_VALUE) {
            FILETIME old; ULARGE_INTEGER u; GetSystemTimeAsFileTime(&old); u.LowPart = old.dwLowDateTime; u.HighPart = old.dwHighDateTime; u.QuadPart -= 864000000000ULL; old.dwLowDateTime = u.LowPart; old.dwHighDateTime = u.HighPart;
            SetFileTime(fh, &old, NULL, NULL);
            CloseHandle(fh);
        }
        CHECK(cshare_running(wd, "mlre") == 0, "a file made long BEFORE its program started (the number was used again) is not counted");
        TerminateProcess(sleeper, 1);
        CloseHandle(sleeper);
        DeleteFileA(reused);
        CHECK(cshare_running(wd, "mlre") == 0, "alone again");
        CHECK(cshare_running(wd, "") == 0, "no script (the load failed): only the registration goes");
        snprintf(cmd, sizeof cmd, "child running %s 5", d);
        HANDLE b = spawn(self, cmd);
        int seen = 0;
        for (int i = 0; i < 100 && !seen; i++) { Sleep(100); seen = cshare_running(wd, "mlre"); }
        CHECK(seen == 1, "again: the other program is seen");
        CHECK(cshare_running(wd, "mlre") == 1, "the same script loaded again in the same instance does not count itself");
        TerminateProcess(b, 1);
        WaitForSingleObject(b, 5000);
        CloseHandle(b);
        (void)ws;
    }
    { /* tape: a file of this instance keeps its name, a file of another instance (or of an unknown writer) never */
        char d[900], own[1000], got[1100];
        wchar_t wd[1000];
        snprintf(d, sizeof d, "%s/tape", dir);
        CreateDirectoryA(d, NULL);
        MultiByteToWideChar(CP_UTF8, 0, d, -1, wd, 1000);
        wchar_t wo[1000];
        _snwprintf(wo, 1000, L"%ls\\owners", wd);
        snprintf(own, sizeof own, "%s/0001.wav", d);
        CHECK(cshare_claim_tape(own, "aaaa0001", wo, got, sizeof got) == 1 && !strcmp(got, own), "tape: a free name is claimed as asked");
        CHECK(cshare_claim_tape(own, "aaaa0001", wo, got, sizeof got) == 3 && !strcmp(got, own), "tape: the same instance asks again: its own file keeps the name");
        CHECK(cshare_claim_tape(own, "bbbb0002", wo, got, sizeof got) == 2 && strstr(got, "-20") && strcmp(got, own), "tape: another instance gets a dated name");
        char other[1100];
        snprintf(other, sizeof other, "%s", got);
        CHECK(cshare_claim_tape(other, "bbbb0002", wo, got, sizeof got) == 3, "tape: the dated file is that instance's own");
        char stray[1000];
        snprintf(stray, sizeof stray, "%s/0002.wav", d);
        FILE *f = fopen(stray, "wb");
        if (f) fclose(f);
        CHECK(cshare_claim_tape(stray, "aaaa0001", wo, got, sizeof got) == 2, "tape: a file with no record of its writer is never overwritten");
    }
    printf("comp_share_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
