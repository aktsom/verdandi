/* msg_dedupe.h (Windows and Linux desktop builds, not the Mac): the same error message again and again is written once, then "repeated N more times" when something else is written (the log of 0.4.0 had one error several hundred times).
 * M51: also while it goes on, the count is said at most every 10 seconds ("... so far"), so a flood that just stops is counted too.
 * header only so that linux/tests/dedupe_test.c can run it. not thread safe: the Lua thread is the only caller. */
#ifndef VERDANDI_MSG_DEDUPE_H
#define VERDANDI_MSG_DEDUPE_H
#include <string.h>

typedef struct {
    char last[1024];
    unsigned repeats;
    unsigned shown;         /* the repeats already said "so far" */
    long long shown_at_s;   /* when the line, or the last "so far", was written (0: not yet known) */
} vmsg_dedupe;

/* returns 1: write the message (and, when *skipped_before > 0, first say that the one before it was repeated that many times), 0: do not write it */
static inline int vmsg_dedupe_check(vmsg_dedupe *d, const char *msg, unsigned *skipped_before) {
    *skipped_before = 0;
    if (d->last[0] && strncmp(msg, d->last, sizeof d->last - 1) == 0) {
        d->repeats++;
        return 0;
    }
    *skipped_before = d->repeats - d->shown;
    d->repeats = 0;
    d->shown = 0;
    d->shown_at_s = 0;
    strncpy(d->last, msg, sizeof d->last - 1);
    d->last[sizeof d->last - 1] = 0;
    return 1;
}

/* called after vmsg_dedupe_check returned 0 (a repeat), with the clock in seconds. returns the number of repeats not yet said when 10 seconds have passed since the line or the last report, else 0 */
static inline unsigned vmsg_dedupe_progress(vmsg_dedupe *d, long long now_s) {
    if (d->shown_at_s == 0) {
        d->shown_at_s = now_s;
        return 0;
    }
    if (now_s - d->shown_at_s < 10 || d->repeats == d->shown) return 0;
    unsigned n = d->repeats - d->shown;
    d->shown = d->repeats;
    d->shown_at_s = now_s;
    return n;
}
#endif
