/* P2c: the snapshot of one plug-in instance's settings (docs: plugin/docs/phase-p2c.md).
 * The text the companion makes (Lua: lua/core/companion_snapshot.lua) and the plug-in keeps in the project:
 *   "VSNAP1\n" then, for every file, "@@ <length> <relative path>\n" + <length> bytes + "\n".
 * Only settings: dust/data/system.* , the data folder of the loaded script (*.pset, pset-last.txt), audio.conf, ui.conf of the instance home. The text is kept as it is (norns writes the virtual path /home/we, the same on every computer).
 * csn_restore writes back the files that are MISSING in the instance home (a file that is there is never overwritten: it is newer than the project). Plain C interface, no dependency: it is tested on Linux. */
#ifndef COMP_SNAP_H
#define COMP_SNAP_H
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
/* home_utf8: the instance home (the folder norns calls HOME), UTF-8, any slashes. returns the number of files written (>= 0), or -1 when the text is not a snapshot. report: one line of words (may be NULL) */
int csn_restore(const char *snapshot, const char *home_utf8, char *report, size_t report_n);
/* P2d: the two entries that are the project's own state, not a setting of the folder: project-params.txt (the saved params of the running script) and project-window.txt (the window's PIN). They sit in the instance
 * home itself and are ALWAYS written (norns reads and deletes the first one when it resumes the script; the window reads the second one when it opens) */
int csn_is_project_entry(const char *rel);
/* is this relative path one a snapshot may hold (and so one csn_restore may write)? */
int csn_path_ok(const char *rel);
#ifdef __cplusplus
}
#endif
#endif
