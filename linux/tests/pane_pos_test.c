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
    // M68: the size a window opens at
    int w, h;
    CHECK(pp_size(0, 0, 0, 0, 780, 478, 28, one, &w, &h) == 0, "nothing saved: no size");
    w = 1; h = 2;
    CHECK(pp_size(0, 0, 0, 0, 780, 478, 28, one, &w, &h) == 0 && w == 1 && h == 2, "nothing saved: the numbers are not touched");
    CHECK(pp_size(1000, 700, 780, 478, 780, 478, 28, one, &w, &h) == 1 && w == 1000 && h == 700, "the same shape: the size as the owner left it (%dx%d)", w, h);
    // another shape: the owner's scale (the smaller of the two) on the new units. 936 x 574 is 1.2 times 780 x 478 (574 / 478 = 1.2008)
    CHECK(pp_size(936, 574, 780, 478, 460, 780, 28, one, &w, &h) == 1 && w == 552 && h == 936, "a turned window keeps the scale 1.2 (%dx%d)", w, h);
    // a dragged window that is not in the shape of the units: the smaller scale
    CHECK(pp_size(1560, 717, 780, 478, 780, 478, 28, one, &w, &h) == 1 && w == 1560 && h == 717, "the same shape keeps even a window that is wider than its units");
    CHECK(pp_size(1560, 717, 780, 478, 1000, 478, 28, one, &w, &h) == 1 && w == 1500 && h == 717, "a new shape takes the smaller scale 1.5 (%dx%d)", w, h);
    // larger than the screen: clamped to the usable area, the title bar inside, the shape kept
    CHECK(pp_size(4000, 2000, 780, 478, 780, 478, 28, one, &w, &h) == 1 && w == 1920 && h == 960, "a size larger than the screen is clamped and keeps its shape (%dx%d)", w, h);
    CHECK(pp_size(4000, 500, 780, 478, 780, 478, 28, one, &w, &h) == 1 && w == 1920 && h == 240, "too wide only: the width is the screen's, the shape is kept (%dx%d)", w, h);
    // a tiny saved window is lifted to a third of the units
    CHECK(pp_size(100, 60, 780, 478, 780, 478, 28, one, &w, &h) == 1 && w >= 260 && h >= 159, "under the minimum: lifted to a third of the units (%dx%d)", w, h);
    // no screen known: nothing to clamp to
    CHECK(pp_size(5000, 3000, 780, 478, 780, 478, 28, NULL, &w, &h) == 1 && w == 5000 && h == 3000, "no screen: as saved");
    CHECK(pp_screen_of(10, 10, two, 2) == 0 && pp_screen_of(2500, 10, two, 2) == 1 && pp_screen_of(-300, 10, two, 2) == 0 && pp_screen_of(9000, 10, two, 2) == 1 && pp_screen_of(1, 1, one, 0) == -1, "the screen a corner is on, else the nearest");
    printf(fails ? "%d failures\n" : "pane_pos: all passed\n", fails);
    return fails != 0;
}
