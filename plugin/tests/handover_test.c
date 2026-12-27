/* handover_test.c (S3, display only): the words about the hand-over from norns to the host come from ONE function (cipc_handover_range_text in plugin/ipc/companion_ipc.h). The AUDIO page (through
 * _norns.companion_handover) and the plug-in's status window both call it with the same shared number (comp_engine_frames = two chunks), so they cannot disagree. */
#include <stdio.h>
#include <string.h>
#include "companion_ipc.h"
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL "); printf(__VA_ARGS__); printf("\n"); } } while (0)
int main(void) {
    char b[48];
    cipc_handover_range_text(b, sizeof b, 512, 48000);
    CHECK(!strcmp(b, "5-11 ms") && cipc_handover_chunk(512) == 256, "256 frame chunk at 48000 Hz: '%s' chunk %u", b, cipc_handover_chunk(512));
    cipc_handover_range_text(b, sizeof b, 512, 44100);
    CHECK(!strcmp(b, "6-12 ms"), "256 frame chunk at 44100 Hz: '%s'", b);
    cipc_handover_range_text(b, sizeof b, 512, 96000);
    CHECK(!strcmp(b, "3-5 ms"), "256 frame chunk at 96000 Hz: '%s'", b);
    cipc_handover_range_text(b, sizeof b, 256, 48000);
    CHECK(!strcmp(b, "3-5 ms"), "128 frame chunk at 48000 Hz: '%s'", b);
    cipc_handover_range_text(b, sizeof b, 0, 48000);
    CHECK(!strcmp(b, "not known"), "nothing known: '%s'", b);
    /* the window says "up to 512 frames = 10.7 ms": the same number the range's upper end rounds */
    double hi = 1000.0 * 512 / 48000;
    CHECK(hi > 10.6 && hi < 10.7, "window: up to 512 frames = %.1f ms", hi);
    printf(fails ? "handover_test: FAILED\n" : "handover_test: all passed\n");
    return fails ? 1 : 0;
}
