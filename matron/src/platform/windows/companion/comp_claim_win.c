/* comp_claim_win.c (plugin stage P2b): see comp_claim.h */
#include "comp_claim.h"

#include <stdio.h>
#include <string.h>
#include <windows.h>

#define CCL_MAGIC 0x4c43564cu /* "LVCL" */
#define CCL_MAX 16

typedef struct {
    unsigned magic, instance, pid;
    char text[52];
} ccl_record;

typedef struct {
    char key[96];
    HANDLE h;
    ccl_record *view;
} ccl_held;

static ccl_held HELD[CCL_MAX];
static unsigned ME_INSTANCE, ME_PID;
static CRITICAL_SECTION CS;
static LONG CS_READY;

static void cs_enter(void) {
    if (InterlockedCompareExchange(&CS_READY, 1, 0) == 0) InitializeCriticalSection(&CS);
    EnterCriticalSection(&CS);
}
static void cs_leave(void) { LeaveCriticalSection(&CS); }

void ccl_init(unsigned instance, unsigned pid) {
    ME_INSTANCE = instance;
    ME_PID = pid;
}

static void object_name(const char *key, char *out, size_t n) {
    size_t o = snprintf(out, n, "Local\\VerdandiDevice-");
    for (const char *p = key; *p && o + 1 < n; p++) out[o++] = (char)(((*p >= '0' && *p <= '9') || (*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || *p == '-' || *p == '_') ? *p : '_');
    out[o] = 0;
}

static ccl_held *mine(const char *key) {
    for (int i = 0; i < CCL_MAX; i++) if (HELD[i].h && strcmp(HELD[i].key, key) == 0) return &HELD[i];
    return NULL;
}

static void holder_text(HANDLE h, char *holder, size_t n) {
    ccl_record *r = (ccl_record *)MapViewOfFile(h, FILE_MAP_READ, 0, 0, sizeof(ccl_record));
    if (r && r->magic == CCL_MAGIC) snprintf(holder, n, "instance %u (process %u)", r->instance, r->pid);
    else snprintf(holder, n, "another instance");
    if (r) UnmapViewOfFile(r);
}

int ccl_claim(void *user, const char *key, char *holder, size_t holder_n) {
    (void)user;
    char name[160];
    object_name(key, name, sizeof name);
    cs_enter();
    if (mine(key)) {
        cs_leave();
        return 0;
    }
    HANDLE h = CreateFileMappingA(INVALID_HANDLE_VALUE, NULL, PAGE_READWRITE, 0, sizeof(ccl_record), name);
    DWORD err = GetLastError();
    if (h == NULL) {
        cs_leave();
        if (err == ERROR_ACCESS_DENIED) { /* made by a process with other rights (an elevated Live?): it is there, we cannot read it */
            snprintf(holder, holder_n, "another instance (in a program with other rights)");
            return 1;
        }
        snprintf(holder, holder_n, "Windows error %lu", (unsigned long)err);
        return 2;
    }
    if (err == ERROR_ALREADY_EXISTS) {
        holder_text(h, holder, holder_n);
        CloseHandle(h);
        cs_leave();
        return 1;
    }
    ccl_held *slot = NULL;
    for (int i = 0; i < CCL_MAX && !slot; i++) if (!HELD[i].h) slot = &HELD[i];
    ccl_record *r = (ccl_record *)MapViewOfFile(h, FILE_MAP_WRITE, 0, 0, sizeof(ccl_record));
    if (!slot || !r) {
        if (r) UnmapViewOfFile(r);
        CloseHandle(h);
        cs_leave();
        snprintf(holder, holder_n, "%s", slot ? "the claim record cannot be written" : "too many claims");
        return 2;
    }
    r->instance = ME_INSTANCE;
    r->pid = ME_PID;
    snprintf(r->text, sizeof r->text, "%s", key);
    r->magic = CCL_MAGIC; /* last: a reader that sees the magic sees the rest */
    snprintf(slot->key, sizeof slot->key, "%s", key);
    slot->h = h;
    slot->view = r;
    cs_leave();
    return 0;
}

int ccl_peek(void *user, const char *key, char *holder, size_t holder_n) {
    (void)user;
    char name[160];
    object_name(key, name, sizeof name);
    cs_enter();
    if (mine(key)) {
        cs_leave();
        return 0;
    }
    HANDLE h = OpenFileMappingA(FILE_MAP_READ, FALSE, name);
    if (h == NULL) {
        DWORD err = GetLastError();
        cs_leave();
        if (err == ERROR_ACCESS_DENIED) {
            snprintf(holder, holder_n, "another instance (in a program with other rights)");
            return 1;
        }
        return 0;
    }
    holder_text(h, holder, holder_n);
    CloseHandle(h);
    cs_leave();
    return 1;
}

void ccl_release(void *user, const char *key) {
    (void)user;
    cs_enter();
    ccl_held *h = mine(key);
    if (h) {
        if (h->view) UnmapViewOfFile(h->view);
        CloseHandle(h->h);
        memset(h, 0, sizeof *h);
    }
    cs_leave();
}
