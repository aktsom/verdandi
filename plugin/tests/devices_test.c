/* plugin stage P2a: the per-instance device table (comp_devices.c): virtual grid and arc, counters, the claim check that real devices (P2b) will use. Plain C, runs on Linux. */
#include <stdio.h>
#include <string.h>

#include "../../matron/src/platform/windows/companion/comp_devices.h"

static int fails, checks;
#define CHECK(c, what) do { checks++; if (!(c)) { fails++; printf("FAIL %s\n", what); } } while (0)

static int deny_all(cdev_kind k, const char *serial, void *u) { (void)k; (void)serial; (*(int *)u)++; return 0; }
static int allow_one(cdev_kind k, const char *serial, void *u) { (void)k; (void)u; return strcmp(serial, "m0001234") == 0; }

int main(void) {
    cdev_stats st;
    char buf[512];
    cdev_reset_for_test();
    cdev_snapshot(&st);
    CHECK(st.virt_grid_size == 0 && st.virt_arc_rings == 0 && st.real_grids == 0, "nothing at the start");
    cdev_describe(buf, sizeof buf);
    CHECK(strcmp(buf, "none") == 0, "describe says none");

    int g = cdev_add(CDEV_GRID, CDEV_VIRTUAL, "pipe\\verdandi-grid-1-1-m0000001", "virtual grid", "", 16, 8);
    int a = cdev_add(CDEV_ARC, CDEV_VIRTUAL, "pipe\\verdandi-arc-1-2-m0000002", "monome arc virtual", "", 4, 0);
    CHECK(g >= 0 && a >= 0 && g != a, "virtual grid and arc get slots");
    cdev_snapshot(&st);
    CHECK(st.virt_grid_size == 128, "the virtual grid is 128 keys");
    CHECK(st.virt_arc_rings == 4, "the virtual arc has 4 rings");
    cdev_describe(buf, sizeof buf);
    CHECK(strstr(buf, "virtual grid 'virtual grid' 16x8 (128 keys)") != NULL, "describe names the grid");
    CHECK(strstr(buf, "virtual arc 'monome arc virtual' (4 rings)") != NULL, "describe names the arc");

    /* a size change: the window closes the grid and opens it again with 256 keys on a new path */
    CHECK(cdev_remove("pipe\\verdandi-grid-1-1-m0000001") == 1, "the old grid goes");
    CHECK(cdev_remove("pipe\\verdandi-grid-1-1-m0000001") == 0, "gone twice is not an error");
    cdev_add(CDEV_GRID, CDEV_VIRTUAL, "pipe\\verdandi-grid-1-3-m0000001", "virtual grid", "", 16, 16);
    cdev_snapshot(&st);
    CHECK(st.virt_grid_size == 256, "256 keys after the change");

    cdev_note_in(CDEV_GRID, 3);
    cdev_note_in(CDEV_ARC, 2);
    cdev_note_in(CDEV_ARC, 0);
    cdev_note_leds(CDEV_GRID);
    cdev_note_leds(CDEV_GRID);
    cdev_note_leds(CDEV_ARC);
    cdev_snapshot(&st);
    CHECK(st.grid_in == 3 && st.arc_in == 2 && st.grid_leds == 2 && st.arc_leds == 1, "counters");

    /* the same path again is the same slot (a re-plug), not a second device */
    int s1 = cdev_add(CDEV_ARC, CDEV_VIRTUAL, "pipe\\verdandi-arc-1-2-m0000002", "monome arc virtual", "", 4, 0);
    CHECK(s1 == a, "re-plug keeps the slot");

    /* the claim check (P2b): refuses a real device, never asked for a virtual one */
    int asked = 0;
    cdev_set_claim_check(deny_all, &asked);
    CHECK(cdev_add(CDEV_GRID, CDEV_REAL, "COM7", "monome 128", "m0001234", 16, 8) == -1, "a real grid that is held is refused");
    CHECK(asked == 1, "the check was asked once");
    CHECK(cdev_add(CDEV_GRID, CDEV_VIRTUAL, "pipe\\verdandi-grid-1-4-m0000001", "virtual grid", "", 8, 8) >= 0, "a virtual grid is never asked");
    CHECK(asked == 1, "still once");
    cdev_set_claim_check(allow_one, NULL);
    CHECK(cdev_add(CDEV_GRID, CDEV_REAL, "COM8", "monome 256", "m9999999", 16, 16) == -1, "another serial is refused");
    CHECK(cdev_add(CDEV_ARC, CDEV_REAL, "COM7", "monome arc 4", "m0001234", 4, 0) >= 0, "the claimed serial is taken");
    cdev_snapshot(&st);
    CHECK(st.real_arcs == 1 && st.real_grids == 0, "one real arc");

    /* the table has a limit and says so instead of failing silently */
    cdev_reset_for_test();
    int ok = 0;
    for (int i = 0; i < CDEV_MAX + 3; i++) {
        char p[40];
        snprintf(p, sizeof p, "pipe\\x%d", i);
        if (cdev_add(CDEV_GRID, CDEV_VIRTUAL, p, "g", "", 8, 8) >= 0) ok++;
    }
    CHECK(ok == CDEV_MAX, "no more than CDEV_MAX devices");
    cdev_describe(buf, sizeof buf);
    CHECK(strlen(buf) > 10, "describe still works when full");

    printf("devices_test: %d checks, %d failed\n", checks, fails);
    return fails ? 1 : 0;
}
