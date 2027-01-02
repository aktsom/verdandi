/* twins_engine.h: the script twins carries its own SuperCollider engine (lib/plugin: Twins.cpp, headers, the class file Twins.sc.in) that has to be COMPILED for the machine it runs on. twins has no licence, so
 * Verdandi never ships a compiled copy: on Windows it is built on the owner's own PC from the script's own source (windows/twins/twins-build.ps1, the recipe), and this file is the part that decides WHETHER a
 * build is needed and puts the pair (class file from the script, compiled engine) in place before sclang starts. Portable C (stdio, directory listing, a little Windows for the paths), tested on Linux
 * (linux/tests/twins_engine_test.c). docs/port/phase-twins.md, DECISIONS.md D-TWINS-1.
 *
 *   the hash: SHA-256 of what the engine is compiled from: Twins.cpp, Twins.sc.in, build.sh, every header of lib/plugin except the generated keys.h, and the vk / gk / VOX / MEM part of lib/engine_twins.sc (the
 *   lists that keys.h is made of and the two sizes build.sh passes to the compiler), plus the version of the recipe (TW_RECIPE: a change of the flags or of the patch below is a change of the engine). Line ends
 *   do not count (a checkout with CRLF gives the same hash).
 *   the state folder (one per user, %USERPROFILE%\Verdandi\twins-engine): TwinsEngine\{Twins.scx, twins-engine.txt (hash=...), PACK-ID.txt, PACK-TARGET.txt} = the pack (the same layout a shipped build would have),
 *   status.txt (what the twins screen reads), build.lock (held while a build runs), build.log, tmp-* (a build in progress, deleted when it ends).
 *   in a home: <home>\extensions\TwinsEngine\ (the pack) and <home>\.local\share\SuperCollider\Extensions\twins\Twins.sc (copy of the script's own Twins.sc.in). Both are only ever placed as a PAIR whose
 *   hash equals the script's; on a mismatch both are taken away (ours only) before sclang starts, so that a class file that does not match the compiled engine is never loaded. */
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <direct.h>
#include <io.h>
#include <windows.h>
#else
#include <dirent.h>
#include <unistd.h>
#endif

#define TW_RECIPE "1"
#define TW_PACK_ID "verdandi-twins-engine-1"
#define TW_MAXP 1024

/* ---------------------------------------------------------------- SHA-256 */
typedef struct { uint32_t h[8]; uint64_t len; uint8_t buf[64]; size_t n; } tw_sha;
static const uint32_t tw_k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
#define TW_ROR(x, n) (((x) >> (n)) | ((x) << (32 - (n))))
static void tw_sha_block(tw_sha *s, const uint8_t *p) {
    uint32_t w[64], a, b, c, d, e, f, g, h, t1, t2;
    int i;
    for (i = 0; i < 16; i++) w[i] = ((uint32_t)p[i * 4] << 24) | ((uint32_t)p[i * 4 + 1] << 16) | ((uint32_t)p[i * 4 + 2] << 8) | p[i * 4 + 3];
    for (i = 16; i < 64; i++) {
        uint32_t s0 = TW_ROR(w[i - 15], 7) ^ TW_ROR(w[i - 15], 18) ^ (w[i - 15] >> 3), s1 = TW_ROR(w[i - 2], 17) ^ TW_ROR(w[i - 2], 19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16] + s0 + w[i - 7] + s1;
    }
    a = s->h[0]; b = s->h[1]; c = s->h[2]; d = s->h[3]; e = s->h[4]; f = s->h[5]; g = s->h[6]; h = s->h[7];
    for (i = 0; i < 64; i++) {
        t1 = h + (TW_ROR(e, 6) ^ TW_ROR(e, 11) ^ TW_ROR(e, 25)) + ((e & f) ^ (~e & g)) + tw_k[i] + w[i];
        t2 = (TW_ROR(a, 2) ^ TW_ROR(a, 13) ^ TW_ROR(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    s->h[0] += a; s->h[1] += b; s->h[2] += c; s->h[3] += d; s->h[4] += e; s->h[5] += f; s->h[6] += g; s->h[7] += h;
}
static void tw_sha_init(tw_sha *s) {
    static const uint32_t iv[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    memcpy(s->h, iv, sizeof iv);
    s->len = 0;
    s->n = 0;
}
static void tw_sha_add(tw_sha *s, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    s->len += len;
    while (len > 0) {
        size_t k = 64 - s->n;
        if (k > len) k = len;
        memcpy(s->buf + s->n, p, k);
        s->n += k; p += k; len -= k;
        if (s->n == 64) { tw_sha_block(s, s->buf); s->n = 0; }
    }
}
static void tw_sha_hex(tw_sha *s, char out[65]) {
    uint64_t bits = s->len * 8;
    uint8_t pad = 0x80, z = 0, lenb[8];
    int i;
    tw_sha_add(s, &pad, 1);
    while (s->n != 56) tw_sha_add(s, &z, 1);
    for (i = 0; i < 8; i++) lenb[i] = (uint8_t)(bits >> (56 - 8 * i));
    tw_sha_add(s, lenb, 8);
    for (i = 0; i < 8; i++) snprintf(out + i * 8, 9, "%08x", s->h[i]);
}

/* ---------------------------------------------------------------- files (UTF-8 paths) */
#ifdef _WIN32
static void tw_wide(const char *u, wchar_t *w, int n) {
    MultiByteToWideChar(CP_UTF8, 0, u, -1, w, n);
    for (wchar_t *q = w; *q; q++) if (*q == L'/') *q = L'\\';
}
static FILE *tw_fopen(const char *p, const char *m) {
    wchar_t w[TW_MAXP], wm[8];
    tw_wide(p, w, TW_MAXP);
    MultiByteToWideChar(CP_UTF8, 0, m, -1, wm, 8);
    return _wfopen(w, wm);
}
static int tw_exists(const char *p) { wchar_t w[TW_MAXP]; tw_wide(p, w, TW_MAXP); return GetFileAttributesW(w) != INVALID_FILE_ATTRIBUTES; }
static int tw_isdir(const char *p) { wchar_t w[TW_MAXP]; tw_wide(p, w, TW_MAXP); DWORD a = GetFileAttributesW(w); return a != INVALID_FILE_ATTRIBUTES && (a & FILE_ATTRIBUTE_DIRECTORY); }
static int tw_mkdir1(const char *p) { wchar_t w[TW_MAXP]; tw_wide(p, w, TW_MAXP); return CreateDirectoryW(w, NULL) || GetLastError() == ERROR_ALREADY_EXISTS ? 0 : -1; }
/* set when a remove or a rename failed because another program holds the file (a running scsynth has the engine file loaded; Windows does not allow to replace or delete a loaded DLL) */
static int g_tw_in_use;
static void tw_note_in_use(DWORD e) { if (e == ERROR_SHARING_VIOLATION || e == ERROR_ACCESS_DENIED || e == ERROR_LOCK_VIOLATION) g_tw_in_use = 1; }
static int tw_unlink(const char *p) { wchar_t w[TW_MAXP]; tw_wide(p, w, TW_MAXP); if (DeleteFileW(w)) return 0; tw_note_in_use(GetLastError()); return -1; }
static int tw_rmdir(const char *p) { wchar_t w[TW_MAXP]; tw_wide(p, w, TW_MAXP); return RemoveDirectoryW(w) ? 0 : -1; }
static int tw_rename(const char *a, const char *b) { wchar_t wa[TW_MAXP], wb[TW_MAXP]; tw_wide(a, wa, TW_MAXP); tw_wide(b, wb, TW_MAXP); if (MoveFileExW(wa, wb, MOVEFILE_REPLACE_EXISTING)) return 0; tw_note_in_use(GetLastError()); return -1; }
/* names of the entries of a folder (files and folders, not . and ..), sorted; returns the count */
static int tw_listdir(const char *dir, char names[][128], int max) {
    wchar_t w[TW_MAXP], pat[TW_MAXP + 4];
    WIN32_FIND_DATAW fd;
    int n = 0, i, j;
    tw_wide(dir, w, TW_MAXP);
    _snwprintf(pat, TW_MAXP + 4, L"%ls\\*", w);
    HANDLE h = FindFirstFileW(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (!wcscmp(fd.cFileName, L".") || !wcscmp(fd.cFileName, L"..")) continue;
        if (n < max) { WideCharToMultiByte(CP_UTF8, 0, fd.cFileName, -1, names[n], 128, NULL, NULL); n++; }
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    for (i = 0; i < n; i++) for (j = i + 1; j < n; j++) if (strcmp(names[i], names[j]) > 0) { char t[128]; strcpy(t, names[i]); strcpy(names[i], names[j]); strcpy(names[j], t); }
    return n;
}
#else
#define tw_fopen fopen
static int tw_exists(const char *p) { struct stat st; return stat(p, &st) == 0; }
static int tw_isdir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }
static int tw_mkdir1(const char *p) { return mkdir(p, 0755) == 0 || tw_isdir(p) ? 0 : -1; }
/* the tests (Linux only, never in the Windows program): TW_TEST_INUSE=<file name> makes a remove or a rename of a file with that name fail as "in use" */
static int g_tw_in_use;
static int tw_test_inuse(const char *p) {
    const char *n = getenv("TW_TEST_INUSE"), *b = strrchr(p, '/');
    b = b ? b + 1 : p;
    if (n && *n && !strcmp(b, n)) { g_tw_in_use = 1; return 1; }
    return 0;
}
static int tw_unlink(const char *p) { if (tw_test_inuse(p)) return -1; return unlink(p); }
static int tw_rmdir(const char *p) { return rmdir(p); }
static int tw_rename(const char *a, const char *b) { if (tw_test_inuse(b)) return -1; return rename(a, b); }
static int tw_listdir(const char *dir, char names[][128], int max) {
    DIR *d = opendir(dir);
    struct dirent *e;
    int n = 0, i, j;
    if (!d) return 0;
    while ((e = readdir(d))) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        if (n < max && strlen(e->d_name) < 128) { strcpy(names[n], e->d_name); n++; }
    }
    closedir(d);
    for (i = 0; i < n; i++) for (j = i + 1; j < n; j++) if (strcmp(names[i], names[j]) > 0) { char t[128]; strcpy(t, names[i]); strcpy(names[i], names[j]); strcpy(names[j], t); }
    return n;
}
#endif

static void tw_join(char *out, size_t n, const char *a, const char *b) {
    size_t l = strlen(a);
    snprintf(out, n, "%s%s%s", a, (l && (a[l - 1] == '/' || a[l - 1] == '\\')) ? "" : "/", b);
}
static int tw_mkdirs(const char *path) {
    char t[TW_MAXP];
    size_t i;
    snprintf(t, sizeof t, "%s", path);
    for (i = 1; t[i]; i++) {
        if ((t[i] == '/' || t[i] == '\\') && t[i - 1] != ':') { char c = t[i]; t[i] = 0; tw_mkdir1(t); t[i] = c; }
    }
    return tw_mkdir1(t);
}
/* whole file, NUL-terminated (caller frees); NULL when it cannot be read */
static char *tw_slurp(const char *path, size_t *len) {
    FILE *f = tw_fopen(path, "rb");
    long n;
    char *b;
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (n < 0 || n > 64 * 1024 * 1024) { fclose(f); return NULL; }
    b = (char *)malloc((size_t)n + 1);
    if (!b) { fclose(f); return NULL; }
    if (fread(b, 1, (size_t)n, f) != (size_t)n) { fclose(f); free(b); return NULL; }
    fclose(f);
    b[n] = 0;
    if (len) *len = (size_t)n;
    return b;
}
static long tw_pid(void) {
#ifdef _WIN32
    return (long)GetCurrentProcessId();
#else
    return (long)getpid();
#endif
}
/* write next to the target and rename over it: a reader never sees half a file */
static int tw_write_atomic(const char *path, const void *data, size_t len) {
    char t[TW_MAXP];
    FILE *f;
    snprintf(t, sizeof t, "%s.tmp%ld", path, tw_pid());
    f = tw_fopen(t, "wb");
    if (!f) return -1;
    if (len && fwrite(data, 1, len, f) != len) { fclose(f); tw_unlink(t); return -1; }
    if (fclose(f) != 0) { tw_unlink(t); return -1; }
    if (tw_rename(t, path) != 0) { tw_unlink(t); return -1; }
    return 0;
}
/* 1 = written (it was not there or differed), 0 = the same already, -1 = error */
static int tw_copy_if_differs(const char *src, const char *dst) {
    size_t a = 0, b = 0;
    char *x = tw_slurp(src, &a), *y;
    int r;
    if (!x) return -1;
    y = tw_slurp(dst, &b);
    if (y && a == b && !memcmp(x, y, a)) { free(x); free(y); return 0; }
    free(y);
    r = tw_write_atomic(dst, x, a) == 0 ? 1 : -1;
    free(x);
    return r;
}
/* remove a folder that holds only files (our pack folders); never follows into sub folders */
static int tw_rmtree_flat(const char *dir) {
    static char names[64][128];
    char p[TW_MAXP];
    int n = tw_listdir(dir, names, 64), i, left = 0;
    for (i = 0; i < n; i++) { tw_join(p, sizeof p, dir, names[i]); if (!tw_isdir(p) && tw_unlink(p) != 0) left++; }
    if (tw_rmdir(dir) != 0) left++;
    return left; /* how many things are still there (a file that is in use cannot be deleted) */
}

/* ---------------------------------------------------------------- the source of the engine */
typedef struct { char vox[24], mem[24]; char *vk, *gk; } tw_keys; /* vk, gk: the names, comma separated, no blanks */
static void tw_keys_free(tw_keys *k) { free(k->vk); free(k->gk); k->vk = k->gk = NULL; }

/* without carriage returns (a checkout with CRLF is the same source) */
static char *tw_lf(const char *s, size_t n, size_t *out) {
    char *r = (char *)malloc(n + 1);
    size_t i, j = 0;
    if (!r) return NULL;
    for (i = 0; i < n; i++) if (s[i] != '\r') r[j++] = s[i];
    r[j] = 0;
    if (out) *out = j;
    return r;
}
/* the names inside `<id>=#[ ... ]` of the engine, the LAST occurrence (what build.sh's greedy sed takes), blanks, tabs and new lines removed */
static char *tw_list_of(const char *text, const char *id) {
    size_t n = strlen(text), j = 0, i;
    char *st = (char *)malloc(n + 1), *key, *p, *end, *last = NULL, *r;
    if (!st) return NULL;
    for (i = 0; i < n; i++) if (text[i] != '\n' && text[i] != '\t' && text[i] != ' ' && text[i] != '\r') st[j++] = text[i];
    st[j] = 0;
    key = (char *)malloc(strlen(id) + 4);
    sprintf(key, "%s=#[", id);
    for (p = st; (p = strstr(p, key)); p++) last = p + strlen(key);
    free(key);
    if (!last || !(end = strchr(last, ']'))) { free(st); return NULL; }
    r = (char *)malloc((size_t)(end - last) + 1);
    memcpy(r, last, (size_t)(end - last));
    r[end - last] = 0;
    free(st);
    return r;
}
/* VOX and MEM: the first and the third number of `[a, b, c][i]` in the engine (what the sed line of build.sh takes) */
static int tw_vox_mem(const char *text, tw_keys *k) {
    const char *q = text;
    while ((q = strstr(q, "][i]"))) {
        const char *b = q;
        unsigned long a, m, c;
        while (b > text && *b != '[' && *b != '\n') b--;
        if (*b == '[' && sscanf(b + 1, "%lu, %lu, %lu]", &a, &m, &c) == 3) {
            snprintf(k->vox, sizeof k->vox, "%lu", a);
            snprintf(k->mem, sizeof k->mem, "%lu", c);
            return 1;
        }
        q++;
    }
    return 0;
}
static int tw_keys_read(const char *script, tw_keys *k, char *err, size_t en) {
    char p[TW_MAXP];
    size_t n = 0;
    char *raw, *t;
    memset(k, 0, sizeof *k);
    tw_join(p, sizeof p, script, "lib/engine_twins.sc");
    raw = tw_slurp(p, &n);
    if (!raw) { snprintf(err, en, "lib/engine_twins.sc cannot be read"); return -1; }
    t = tw_lf(raw, n, NULL);
    free(raw);
    k->vk = tw_list_of(t, "vk");
    k->gk = tw_list_of(t, "gk");
    if (!k->vk || !k->gk) { snprintf(err, en, "the lists vk and gk are not found in lib/engine_twins.sc (its layout changed)"); free(t); tw_keys_free(k); return -1; }
    if (!tw_vox_mem(t, k)) { snprintf(err, en, "the sizes [voice, .., mem][i] are not found in lib/engine_twins.sc (its layout changed)"); free(t); tw_keys_free(k); return -1; }
    free(t);
    return 0;
}

static int tw_ends(const char *s, const char *suffix) { size_t a = strlen(s), b = strlen(suffix); return a >= b && !strcmp(s + a - b, suffix); }

static void tw_hash_file(tw_sha *sh, const char *dir, const char *name) {
    char p[TW_MAXP], hdr[200];
    size_t n = 0, m = 0;
    char *raw, *t;
    tw_join(p, sizeof p, dir, name);
    raw = tw_slurp(p, &n);
    t = raw ? tw_lf(raw, n, &m) : NULL;
    snprintf(hdr, sizeof hdr, "file %s %lu\n", name, (unsigned long)(t ? m : 0));
    tw_sha_add(sh, hdr, strlen(hdr));
    if (t) tw_sha_add(sh, t, m);
    tw_sha_add(sh, "\n", 1);
    free(raw);
    free(t);
}

/* the hash of the engine source of a script folder; -1 with a reason when it is not a twins engine source */
static int tw_source_hash(const char *script, char hex[65], char *err, size_t en) {
    static char names[128][128];
    char plug[TW_MAXP], p[TW_MAXP], line[400];
    tw_keys k;
    tw_sha sh;
    int n, i;
    tw_join(plug, sizeof plug, script, "lib/plugin");
    tw_join(p, sizeof p, plug, "Twins.cpp");
    if (!tw_exists(p)) { snprintf(err, en, "lib/plugin/Twins.cpp is not there"); return -1; }
    tw_join(p, sizeof p, plug, "Twins.sc.in");
    if (!tw_exists(p)) { snprintf(err, en, "lib/plugin/Twins.sc.in is not there"); return -1; }
    if (tw_keys_read(script, &k, err, en) != 0) return -1;
    tw_sha_init(&sh);
    snprintf(line, sizeof line, "recipe=%s\n", TW_RECIPE);
    tw_sha_add(&sh, line, strlen(line));
    tw_hash_file(&sh, plug, "Twins.cpp");
    tw_hash_file(&sh, plug, "Twins.sc.in");
    tw_hash_file(&sh, plug, "build.sh");
    n = tw_listdir(plug, names, 128);
    for (i = 0; i < n; i++) if (tw_ends(names[i], ".h") && strcmp(names[i], "keys.h") != 0) tw_hash_file(&sh, plug, names[i]);
    {
        size_t need = strlen(k.vk) + strlen(k.gk) + 120;
        char *kl = (char *)malloc(need);
        snprintf(kl, need, "keys VOX=%s MEM=%s vk=%s gk=%s\n", k.vox, k.mem, k.vk, k.gk);
        tw_sha_add(&sh, kl, strlen(kl));
        free(kl);
    }
    tw_keys_free(&k);
    tw_sha_hex(&sh, hex);
    return 0;
}

/* the sources the recipe compiles, in a folder of their own: the script's files are never written. keys.h is made (as build.sh makes it), and the one line of dsp.h that only the Linux build can use (the
 * .symver that pins the glibc version of the prebuilt file) is taken out. prints the compiler's own definitions in defs. returns the number of patched lines, -1 on error */
static int tw_prepare(const char *script, const char *out, char *defs, size_t dn, char *err, size_t en) {
    static char names[128][128];
    char plug[TW_MAXP], src[TW_MAXP], dst[TW_MAXP];
    tw_keys k;
    int n, i, patched = 0;
    tw_join(plug, sizeof plug, script, "lib/plugin");
    if (tw_keys_read(script, &k, err, en) != 0) return -1;
    tw_mkdirs(out);
    n = tw_listdir(plug, names, 128);
    for (i = 0; i < n; i++) {
        size_t len = 0, m = 0;
        char *raw, *t, *o, *ln, *nx;
        if (!(tw_ends(names[i], ".h") || !strcmp(names[i], "Twins.cpp")) || !strcmp(names[i], "keys.h")) continue;
        tw_join(src, sizeof src, plug, names[i]);
        raw = tw_slurp(src, &len);
        if (!raw) { snprintf(err, en, "%.100s cannot be read", names[i]); tw_keys_free(&k); return -1; }
        t = tw_lf(raw, len, &m);
        free(raw);
        o = (char *)malloc(m + 64);
        o[0] = 0;
        for (ln = t; ln && *ln; ln = nx) {
            char *e = strchr(ln, '\n');
            size_t l = e ? (size_t)(e - ln) : strlen(ln);
            nx = e ? e + 1 : NULL;
            if (!strncmp(ln, "#define OLD(f)", 14)) { strcat(o, "#define OLD(f)\n"); patched++; }
            else { strncat(o, ln, l); strcat(o, "\n"); }
        }
        tw_join(dst, sizeof dst, out, names[i]);
        {
            FILE *f = tw_fopen(dst, "wb");
            if (!f) { snprintf(err, en, "%.200s cannot be written", dst); free(t); free(o); tw_keys_free(&k); return -1; }
            fwrite(o, 1, strlen(o), f);
            fclose(f);
        }
        free(t);
        free(o);
    }
    {   /* keys.h, exactly the text build.sh's pipeline makes */
        char *txt = (char *)malloc((strlen(k.vk) + strlen(k.gk)) * 6 + 256), *c;
        FILE *f;
        char name[128];
        const char *lists[2] = {k.vk, k.gk}, *pre[2] = {"V", "G"};
        int li;
        strcpy(txt, "#pragma once\n");
        for (li = 0; li < 2; li++) {
            strcat(txt, "enum {\n");
            for (c = (char *)lists[li]; c && *c;) {
                char *e = strchr(c, ',');
                size_t l = e ? (size_t)(e - c) : strlen(c);
                memcpy(name, c, l < 120 ? l : 120);
                name[l < 120 ? l : 120] = 0;
                strcat(txt, pre[li]); strcat(txt, "_"); strcat(txt, name); strcat(txt, ",\n");
                c = e ? e + 1 : NULL;
            }
            strcat(txt, "N"); strcat(txt, pre[li]); strcat(txt, "};\n");
        }
        tw_join(dst, sizeof dst, out, "keys.h");
        f = tw_fopen(dst, "wb");
        if (!f) { snprintf(err, en, "keys.h cannot be written"); free(txt); tw_keys_free(&k); return -1; }
        fwrite(txt, 1, strlen(txt), f);
        fclose(f);
        free(txt);
    }
    snprintf(defs, dn, "-DVOX=%s -DMEM=%s", k.vox, k.mem);
    tw_keys_free(&k);
    return patched;
}

/* ---------------------------------------------------------------- the state folder and the pack */
/* key=value lines */
static int tw_kv_get(const char *text, const char *key, char *out, size_t n) {
    size_t kl = strlen(key);
    const char *p = text;
    out[0] = 0;
    while (p && *p) {
        const char *e = strchr(p, '\n');
        if (!strncmp(p, key, kl) && p[kl] == '=') {
            size_t l = e ? (size_t)(e - p) - kl - 1 : strlen(p + kl + 1);
            if (l >= n) l = n - 1;
            memcpy(out, p + kl + 1, l);
            out[l] = 0;
            if (l && out[l - 1] == '\r') out[l - 1] = 0;
            return 1;
        }
        p = e ? e + 1 : NULL;
    }
    return 0;
}

typedef struct { char state[24], src[65], built[65], step[160], detail[400], fail_kind[16], fail_src[65]; long stamp; } tw_status;
static void tw_status_read(const char *state_dir, tw_status *s) {
    char p[TW_MAXP], v[32];
    char *t;
    memset(s, 0, sizeof *s);
    tw_join(p, sizeof p, state_dir, "status.txt");
    t = tw_slurp(p, NULL);
    if (!t) return;
    tw_kv_get(t, "state", s->state, sizeof s->state);
    tw_kv_get(t, "src", s->src, sizeof s->src);
    tw_kv_get(t, "built", s->built, sizeof s->built);
    tw_kv_get(t, "step", s->step, sizeof s->step);
    tw_kv_get(t, "detail", s->detail, sizeof s->detail);
    tw_kv_get(t, "fail_kind", s->fail_kind, sizeof s->fail_kind);
    tw_kv_get(t, "fail_src", s->fail_src, sizeof s->fail_src);
    if (tw_kv_get(t, "time", v, sizeof v)) s->stamp = atol(v);
    free(t);
}
static void tw_status_write(const char *state_dir, const tw_status *s) {
    char p[TW_MAXP], t[2400];
    tw_mkdirs(state_dir);
    tw_join(p, sizeof p, state_dir, "status.txt");
    snprintf(t, sizeof t, "state=%s\nsrc=%s\nbuilt=%s\nstep=%s\ndetail=%s\nfail_kind=%s\nfail_src=%s\ntime=%ld\n", s->state, s->src, s->built, s->step, s->detail, s->fail_kind, s->fail_src, (long)time(NULL));
    tw_write_atomic(p, t, strlen(t));
}

/* what the pack of the state folder was built from ("" when there is none) and whether its file is there */
static int tw_pack_hash(const char *state_dir, char hex[65]) {
    char p[TW_MAXP], q[TW_MAXP];
    char *t;
    hex[0] = 0;
    tw_join(q, sizeof q, state_dir, "TwinsEngine");
    tw_join(p, sizeof p, q, "twins-engine.txt");
    t = tw_slurp(p, NULL);
    if (!t) return 0;
    tw_kv_get(t, "hash", hex, 65);
    free(t);
    tw_join(p, sizeof p, q, "Twins.scx");
    return hex[0] && tw_exists(p);
}
/* a finished build: the compiled file goes into the pack (the layout a shipped build would have) with the hash of its source; the manifest is written LAST, so a pack without manifest is no pack */
static int tw_publish(const char *state_dir, const char *scx, const char *hash) {
    char q[TW_MAXP], p[TW_MAXP], t[400];
    tw_join(q, sizeof q, state_dir, "TwinsEngine");
    tw_mkdirs(q);
    tw_join(p, sizeof p, q, "twins-engine.txt");
    tw_unlink(p); /* (the old manifest goes first: while the file is replaced there is no pack) */
    tw_join(p, sizeof p, q, "Twins.scx");
    if (tw_copy_if_differs(scx, p) < 0) return -1;
    tw_join(p, sizeof p, q, "PACK-ID.txt");
    tw_write_atomic(p, TW_PACK_ID "\n", strlen(TW_PACK_ID) + 1);
    tw_join(p, sizeof p, q, "PACK-TARGET.txt");
    tw_write_atomic(p, "extensions\n", 11);
    snprintf(t, sizeof t, "hash=%s\nrecipe=%s\nbuilt_at=%ld\n", hash, TW_RECIPE, (long)time(NULL));
    tw_join(p, sizeof p, q, "twins-engine.txt");
    return tw_write_atomic(p, t, strlen(t));
}

/* the pair in a home. install: both files in place (1 = something was written); remove: both taken away (ours only, by their marker) */
static void tw_home_paths(const char *home, char *pack, size_t pn, char *cls_dir, size_t cn) {
    char t[TW_MAXP];
    tw_join(t, sizeof t, home, "extensions");
    tw_join(pack, pn, t, "TwinsEngine");
    tw_join(t, sizeof t, home, ".local/share/SuperCollider/Extensions");
    tw_join(cls_dir, cn, t, "twins");
}
static int tw_pair_install(const char *home, const char *state_dir, const char *script) {
    char pack[TW_MAXP], cdir[TW_MAXP], from[TW_MAXP], to[TW_MAXP], st[TW_MAXP];
    int changed = 0, r;
    tw_home_paths(home, pack, sizeof pack, cdir, sizeof cdir);
    tw_mkdirs(pack);
    tw_mkdirs(cdir);
    tw_join(st, sizeof st, state_dir, "TwinsEngine");
    {
        static const char *files[4] = {"Twins.scx", "twins-engine.txt", "PACK-ID.txt", "PACK-TARGET.txt"};
        int i;
        for (i = 0; i < 4; i++) {
            tw_join(from, sizeof from, st, files[i]);
            tw_join(to, sizeof to, pack, files[i]);
            g_tw_in_use = 0;
            r = tw_copy_if_differs(from, to);
            if (r < 0) return g_tw_in_use ? -2 : -1;
            changed += r;
        }
    }
    tw_join(from, sizeof from, script, "lib/plugin/Twins.sc.in");
    tw_join(to, sizeof to, cdir, "Twins.sc");
    g_tw_in_use = 0;
    r = tw_copy_if_differs(from, to);
    if (r < 0) return g_tw_in_use ? -2 : -1;
    changed += r;
    tw_join(to, sizeof to, cdir, "PACK-ID.txt");
    r = tw_write_atomic(to, TW_PACK_ID "\n", strlen(TW_PACK_ID) + 1);
    return r == 0 ? changed : -1;
}
/* 0 = nothing of ours there, 1 = removed, 2 = something could NOT be removed (a file that a running program holds: the engine file of a scsynth that is still running) */
static int tw_pair_remove(const char *home) {
    char pack[TW_MAXP], cdir[TW_MAXP], m[TW_MAXP];
    char *id;
    int gone = 0;
    tw_home_paths(home, pack, sizeof pack, cdir, sizeof cdir);
    tw_join(m, sizeof m, pack, "PACK-ID.txt");
    id = tw_slurp(m, NULL);
    if (id && !strncmp(id, TW_PACK_ID, strlen(TW_PACK_ID))) { gone = tw_rmtree_flat(pack) ? 2 : (gone ? gone : 1); }
    free(id);
    tw_join(m, sizeof m, cdir, "PACK-ID.txt");
    id = tw_slurp(m, NULL);
    if (id && !strncmp(id, TW_PACK_ID, strlen(TW_PACK_ID))) { if (tw_rmtree_flat(cdir)) gone = 2; else if (!gone) gone = 1; }
    free(id);
    return gone;
}
