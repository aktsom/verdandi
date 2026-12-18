/*
 * comp_share.h (plugin stage P2e): what the plug-in instances share (tape and script data in companion\tape and companion\data) is written so that two instances never clash.
 *   cshare_claim    the name of a recording is claimed with "create, it must not exist" in ONE step; a taken name gets date, time and a counter.
 *   cshare_replace  a file written under a temporary name replaces the real one in one step (a half-written file is never seen).
 *   cshare_running  this program registers the script it runs (a small file that is gone when the program ends, however it ends) and learns how many OTHER programs run the same script.
 * All paths are UTF-8 with / or \ . Windows only.
 */
#ifndef VERDANDI_COMP_SHARE_H
#define VERDANDI_COMP_SHARE_H

#include <stddef.h>
#include <wchar.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 1 = the path itself was free and is claimed (an empty file now exists), 2 = it was taken: out is the claimed path with -YYYYMMDD-HHMMSS-N before the extension, 0 = no name could be claimed (out = path) */
int cshare_claim(const char *path, char *out, size_t out_n);
/* 1 = done (the target is replaced even when it exists) */
int cshare_replace(const char *from, const char *to);
/* others = number of other programs that run <name>; -1 = no registry folder. dir = the registry folder (made when missing) */
int cshare_running(const wchar_t *dir, const char *name);

#ifdef __cplusplus
}
#endif
#endif
