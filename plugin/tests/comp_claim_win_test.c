/* comp_claim_win_test.c (plugin stage P2b): the claim object on a real Windows (CI: windows-2022). Two PROCESSES: the parent claims, a child finds it held, the parent releases, the child gets it, the child
 * ends WITHOUT releasing and the parent can claim again (the kernel freed it: a crash or a kill leaves no claim). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "platform/windows/companion/comp_claim.h"

static int failed, checks;
#define CHECK(c, what) do { checks++; if (!(c)) { failed++; printf("FAIL: %s\n", what); } } while (0)

static int run_child(const char *self, const char *mode, const char *key, char *out, size_t on) {
    char cmd[600];
    snprintf(cmd, sizeof cmd, "\"%s\" child %s %s", self, mode, key);
    SECURITY_ATTRIBUTES sa = {sizeof sa, NULL, TRUE};
    HANDLE rd, wr;
    CreatePipe(&rd, &wr, &sa, 0);
    SetHandleInformation(rd, HANDLE_FLAG_INHERIT, 0);
    STARTUPINFOA si;
    memset(&si, 0, sizeof si);
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = wr;
    si.hStdError = wr;
    PROCESS_INFORMATION pi;
    if (!CreateProcessA(NULL, cmd, NULL, NULL, TRUE, 0, NULL, NULL, &si, &pi)) return -1;
    CloseHandle(wr);
    WaitForSingleObject(pi.hProcess, 20000);
    DWORD code = 99, got = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    out[0] = 0;
    ReadFile(rd, out, (DWORD)on - 1, &got, NULL);
    out[got] = 0;
    CloseHandle(rd);
    CloseHandle(pi.hProcess);
    CloseHandle(pi.hThread);
    return (int)code;
}

int main(int argc, char **argv) {
    if (argc >= 5 && strcmp(argv[1], "child") == 0 && strcmp(argv[2], "hold") == 0) { /* child hold <key> <seconds>: claims as "instance 7" and keeps it (CI: another instance that holds a grid) */
        char holder[160] = "";
        ccl_init(7, GetCurrentProcessId());
        int r = ccl_claim(NULL, argv[3], holder, sizeof holder);
        printf("hold %s: %s\n", argv[3], r == 0 ? "claimed" : holder);
        fflush(stdout);
        Sleep((DWORD)atoi(argv[4]) * 1000u);
        return r;
    }
    if (argc >= 4 && strcmp(argv[1], "child") == 0) { /* child <claim|peek> <key>: exit 0 = claimed / free, 1 = held */
        char holder[160] = "";
        ccl_init(7, GetCurrentProcessId());
        int r = strcmp(argv[2], "claim") == 0 ? ccl_claim(NULL, argv[3], holder, sizeof holder) : ccl_peek(NULL, argv[3], holder, sizeof holder);
        printf("%s", holder);
        return r; /* a claim that succeeds ends the process WITHOUT releasing */
    }
    ccl_init(2, GetCurrentProcessId());
    char key[64], holder[200], out[300];
    snprintf(key, sizeof key, "mtest%lu", (unsigned long)GetCurrentProcessId());
    CHECK(ccl_peek(NULL, key, holder, sizeof holder) == 0, "a new key is free");
    CHECK(ccl_claim(NULL, key, holder, sizeof holder) == 0, "the parent claims it");
    CHECK(ccl_claim(NULL, key, holder, sizeof holder) == 0, "claiming again what is mine is fine");
    CHECK(ccl_peek(NULL, key, holder, sizeof holder) == 0, "my own claim is not 'held by another'");
    int r = run_child(argv[0], "claim", key, out, sizeof out);
    CHECK(r == 1, "the child finds it held");
    CHECK(strstr(out, "instance 2") != NULL, "and is told who holds it (instance 2)");
    printf("child said: %s\n", out);
    r = run_child(argv[0], "peek", key, out, sizeof out);
    CHECK(r == 1, "the child sees it as held by another (peek)");
    ccl_release(NULL, key);
    r = run_child(argv[0], "peek", key, out, sizeof out);
    CHECK(r == 0, "released: free again (peek)");
    r = run_child(argv[0], "claim", key, out, sizeof out);
    CHECK(r == 0, "released: the child gets it");
    /* the child ended without releasing: the kernel closed its object */
    CHECK(ccl_claim(NULL, key, holder, sizeof holder) == 0, "the child ended: the claim is free again (no stale claim)");
    ccl_release(NULL, key);
    printf("comp_claim_win_test: %d checks, %d failed\n", checks, failed);
    return failed ? 1 : 0;
}
