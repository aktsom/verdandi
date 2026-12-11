/* M66: pane_pos.c: a saved window place that no screen shows moves back onto a screen; a visible one stays */
#include <stdio.h>
#include "pane_pos.h"

static int fails = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL " __VA_ARGS__); printf("\n"); } } while (0)

int main(void) {
    pp_screen_t one[1] = {{0, 0, 1920, 1080}};
    pp_screen_t two[2] = {{0, 0, 1920, 1080}, {1920, 0, 1280, 1024}};
    int x, y;
    // visible places stay
    x = 100; y = 200;
    CHECK(pp_fit(&x, &y, 300, 200, 28, one, 1) == 0 && x == 100 && y == 200, "a place on the screen stays");
    x = 1800; y = 900; // half off the right and bottom edge, still 120 x 180 on the screen
    CHECK(pp_fit(&x, &y, 300, 200, 28, one, 1) == 0 && x == 1800 && y == 900, "a window partly over the edge stays where it was left");
    // off all screens
    x = 5000; y = 300;
    CHECK(pp_fit(&x, &y, 300, 200, 28, one, 1) == 1 && x == 1620 && y == 300, "far to the right: moved back so that it fits (x=%d y=%d)", x, y);
    x = -900; y = -500;
    CHECK(pp_fit(&x, &y, 300, 200, 28, one, 1) == 1 && x == 0 && y == 28, "far up left: top left of the screen, the title bar below its edge (x=%d y=%d)", x, y);
    x = 100; y = 5000;
    CHECK(pp_fit(&x, &y, 300, 200, 28, one, 1) == 1 && x == 100 && y == 880, "far down (x=%d y=%d)", x, y);
    // the title bar above the screen: moved down
    x = 100; y = 10;
    CHECK(pp_fit(&x, &y, 300, 200, 28, one, 1) == 1 && x == 100 && y == 28, "the title bar would be above the screen (y=%d)", y);
    // a second screen that is gone: the window was at x = 2500
    x = 2500; y = 100;
    CHECK(pp_fit(&x, &y, 300, 200, 28, one, 1) == 1 && x == 1620, "the second screen is gone: back on the first (x=%d)", x);
    // and when it is there, it stays
    x = 2500; y = 100;
    CHECK(pp_fit(&x, &y, 300, 200, 28, two, 2) == 0 && x == 2500, "the second screen is there: it stays");
    // between two screens' areas the one it overlaps most
    x = 3300; y = 100;
    CHECK(pp_fit(&x, &y, 300, 200, 28, two, 2) == 1 && x == 2900, "off the right of the second screen: back on it (x=%d)", x);
    // bigger than the screen: the top left corner
    x = 9000; y = 9000;
    CHECK(pp_fit(&x, &y, 3000, 2000, 28, one, 1) == 1 && x == 0 && y == 28, "bigger than the screen: top left (x=%d y=%d)", x, y);
    // no screens known: nothing changes
    x = 9000; y = 9000;
    CHECK(pp_fit(&x, &y, 300, 200, 28, one, 0) == 0 && x == 9000, "no screens: unchanged");
    CHECK(pp_visible(0, 28, 100, 100, 28, one, 1) == 1 && pp_visible(-80, 100, 100, 100, 28, one, 1) == 0, "visible: 40 x 40 on the screen");
    printf(fails ? "%d failures\n" : "pane_pos: all passed\n", fails);
    return fails != 0;
}
