/*
 * vgrid_skin_levels_test.c (M67, docs/port/phase-m67.md): the virtual grid's unlit key and its top levels, on the Linux desktop and Windows (VGRID_WINDOW).
 *  - the unlit key is a light milky grey, with a slight tint of the GRID LEDS colour, and does not depend on the GRID (plate) colour; the default colours draw the same unlit key as before M67;
 *  - the mid levels (1 .. 11) are drawn exactly as before M67 (goldens measured on the M66 build), the top levels (12 .. 15) are stronger (a whiter core, a bigger and stronger glow) and the colour stays the LED colour.
 *   cc -std=gnu11 -Wall -Wextra -DNORNS_LINUX_DESKTOP -I matron/src/platform/macos $(pkg-config --cflags cairo) linux/tests/vgrid_skin_levels_test.c matron/src/platform/macos/vgrid_skin.c -lm $(pkg-config --libs cairo) -o /tmp/vsl
 * with MEASURE=1 in the environment the program prints the numbers it checks instead of checking them.
 */
#include <cairo.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>

#include "vgrid_skin.h"
#ifndef VGRID_WINDOW
#error "needs the Linux desktop build"
#endif

static int fails = 0, measure = 0;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: " __VA_ARGS__); printf("\n"); } } while (0)

static cairo_surface_t *render(int *w, int *h, const uint8_t level[VGRID_MAX][VGRID_MAX]) {
    uint8_t held[VGRID_MAX][VGRID_MAX];
    memset(held, 0, sizeof held);
    vgrid_geom_t g;
    vgrid_skin_units_rot(16, 8, 0, w, h);
    cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_RGB24, *w, *h);
    cairo_t *cr = cairo_create(sf);
    vgrid_skin_geom_rot(*w, *h, 16, 8, 0, &g);
    vgrid_skin_draw(cr, &g, *w, *h, level, 15, held, 2);
    cairo_destroy(cr);
    cairo_surface_flush(sf);
    return sf;
}
static void px(cairo_surface_t *sf, int x, int y, int rgb[3]) {
    unsigned char *d = cairo_image_surface_get_data(sf);
    int st = cairo_image_surface_get_stride(sf);
    unsigned v = *(unsigned *)(d + y * st + x * 4);
    rgb[0] = (v >> 16) & 255;
    rgb[1] = (v >> 8) & 255;
    rgb[2] = v & 255;
}
#define KX(c) (18 + 26 + (c) * 44 + 15) // the middle of key column c (the same as vgrid_skin_colours_test)

// one lit key (3,3) at a level: its middle, and two points in the gap beside it (6 and 11 pixels from its edge: the glow)
static void sample(int lv, int mid[3], int near_[3], int far_[3]) {
    uint8_t level[VGRID_MAX][VGRID_MAX];
    memset(level, 0, sizeof level);
    level[3][3] = (uint8_t)lv;
    int w, h;
    cairo_surface_t *s = render(&w, &h, level);
    px(s, KX(3), KX(3), mid);
    px(s, KX(3) + 16 + 6, KX(3), near_);
    px(s, KX(3) + 16 + 11, KX(3), far_);
    cairo_surface_destroy(s);
}
static void unlit(int *out) { // the key (0,0), nothing lit anywhere
    uint8_t level[VGRID_MAX][VGRID_MAX];
    memset(level, 0, sizeof level);
    int w, h;
    cairo_surface_t *s = render(&w, &h, level);
    px(s, KX(0), KX(0), out);
    cairo_surface_destroy(s);
}

int main(void) {
    measure = getenv("MEASURE") != NULL;
    vgrid_skin_set_colours(0xFF, 0xC2, 0x1A, 0xDE, 0xDF, 0xE1); // the defaults
    int m[3], n[3], f[3];
    if (measure) {
        int u[3];
        unlit(u);
        printf("unlit default %d %d %d\n", u[0], u[1], u[2]);
        for (int lv = 1; lv <= 15; lv++) {
            sample(lv, m, n, f);
            printf("level %2d mid %3d %3d %3d near %3d %3d %3d far %3d %3d %3d\n", lv, m[0], m[1], m[2], n[0], n[1], n[2], f[0], f[1], f[2]);
        }
        vgrid_skin_set_colours(0xFF, 0xC2, 0x1A, 0x10, 0x10, 0x14);
        unlit(u);
        printf("unlit dark plate %d %d %d\n", u[0], u[1], u[2]);
        return 0;
    }
    // 1. the unlit key. the default colours: the grey the grid always had (measured on the M66 build: 198 200 202)
    int u[3], u2[3];
    unlit(u);
    CHECK(abs(u[0] - 198) <= 1 && abs(u[1] - 200) <= 1 && abs(u[2] - 202) <= 1, "the default unlit key is as before M67 (%d %d %d, was 198 200 202)", u[0], u[1], u[2]);
    // a dark plate (the owner's case): the unlit key stays light and milky, the same grey
    vgrid_skin_set_colours(0xFF, 0xC2, 0x1A, 0x10, 0x10, 0x14);
    unlit(u2);
    CHECK(abs(u2[0] - u[0]) <= 1 && abs(u2[1] - u[1]) <= 1 && abs(u2[2] - u[2]) <= 1, "a dark plate does not darken the unlit key (%d %d %d against %d %d %d)", u2[0], u2[1], u2[2], u[0], u[1], u[2]);
    CHECK(u2[0] >= 170 && u2[1] >= 170 && u2[2] >= 170, "the unlit key on a dark plate is light (%d %d %d)", u2[0], u2[1], u2[2]);
    // the plate colour makes no difference to it: a black plate, a white plate, a saturated one
    static const int plates[4][3] = {{0, 0, 0}, {255, 255, 255}, {200, 30, 30}, {20, 40, 200}};
    for (int i = 0; i < 4; i++) {
        vgrid_skin_set_colours(0xFF, 0xC2, 0x1A, plates[i][0], plates[i][1], plates[i][2]);
        unlit(u2);
        CHECK(abs(u2[0] - u[0]) <= 1 && abs(u2[1] - u[1]) <= 1 && abs(u2[2] - u[2]) <= 1, "the GRID colour %d %d %d does not change the unlit key (%d %d %d against %d %d %d)", plates[i][0], plates[i][1], plates[i][2], u2[0], u2[1], u2[2], u[0], u[1], u[2]);
    }
    // a slight tint of the GRID LEDS colour: blue LEDs give a bluer key (and not by much), green LEDs a greener one; the key stays light for any LED colour
    static const int leds[5][3] = {{0x20, 0x60, 0xFF}, {0x20, 0xFF, 0x40}, {0xFF, 0x20, 0x20}, {255, 255, 255}, {1, 1, 1}};
    for (int i = 0; i < 5; i++) {
        vgrid_skin_set_colours(leds[i][0], leds[i][1], leds[i][2], 0x10, 0x10, 0x14);
        unlit(u2);
        CHECK(u2[0] >= 160 && u2[1] >= 160 && u2[2] >= 160, "the unlit key is light for the LEDs %02X%02X%02X (%d %d %d)", leds[i][0], leds[i][1], leds[i][2], u2[0], u2[1], u2[2]);
        int dr = u2[0] - u[0], dg = u2[1] - u[1], db = u2[2] - u[2];
        CHECK(abs(dr) <= 45 && abs(dg) <= 45 && abs(db) <= 45, "and only slightly tinted (%d %d %d from the default grey)", dr, dg, db);
    }
    vgrid_skin_set_colours(0x20, 0x60, 0xFF, 0x10, 0x10, 0x14); // blue LEDs: bluer, less red than the amber's grey
    unlit(u2);
    CHECK(u2[2] - u2[0] > u[2] - u[0] + 8, "blue LEDs tint the unlit key blue (%d %d %d against %d %d %d)", u2[0], u2[1], u2[2], u[0], u[1], u[2]);
    vgrid_skin_set_colours(0xFF, 0xC2, 0x1A, 0xDE, 0xDF, 0xE1);

    // 2. the levels, default colours. mid levels as on the M66 build (measured there: the key's middle, a point in the gap 6 and 11 pixels from its edge), top levels stronger
    static const int gold[15][9] = {
        {205, 202, 190, 224, 223, 221, 224, 224, 222}, {211, 206, 178, 225, 223, 215, 224, 222, 218}, {217, 208, 168, 226, 221, 209, 225, 222, 214},
        {223, 211, 158, 227, 221, 203, 226, 221, 210}, {228, 214, 151, 228, 219, 198, 226, 222, 207}, {232, 216, 144, 228, 219, 192, 227, 221, 203},
        {236, 220, 139, 229, 218, 187, 227, 220, 199}, {240, 223, 134, 230, 218, 181, 228, 220, 195}, {244, 225, 131, 231, 216, 174, 229, 218, 191},
        {247, 228, 128, 232, 216, 169, 229, 218, 188}, {249, 230, 128, 233, 215, 164, 230, 218, 183}, {251, 233, 128, 234, 213, 159, 230, 217, 180},
        {253, 234, 129, 235, 213, 153, 231, 216, 175}, {254, 237, 131, 236, 212, 147, 232, 216, 173}, {254, 239, 136, 237, 211, 141, 232, 216, 168}};
    int prev_b = 999, prev_n = 999;
    for (int lv = 1; lv <= 15; lv++) {
        sample(lv, m, n, f);
        const int *gd = gold[lv - 1];
        if (lv <= 11) {
            CHECK(abs(m[0] - gd[0]) <= 1 && abs(m[1] - gd[1]) <= 1 && abs(m[2] - gd[2]) <= 1, "level %d: the key is as on the M66 build (%d %d %d, was %d %d %d)", lv, m[0], m[1], m[2], gd[0], gd[1], gd[2]);
            CHECK(abs(n[0] - gd[3]) <= 1 && abs(n[1] - gd[4]) <= 1 && abs(n[2] - gd[5]) <= 1 && abs(f[0] - gd[6]) <= 1 && abs(f[2] - gd[8]) <= 1, "level %d: the glow is as on the M66 build (%d %d %d / %d %d %d)", lv, n[0], n[1], n[2], f[0], f[1], f[2]);
        } else {
            CHECK(m[2] >= gd[2] + 3 && n[2] <= gd[5] - 10 && f[2] <= gd[8] - 10, "level %d: a whiter core and a stronger glow than on the M66 build (core blue %d was %d, glow blue %d was %d)", lv, m[2], gd[2], n[2], gd[5]);
            CHECK(n[2] < prev_n && m[2] > prev_b, "level %d: the top levels still rise step by step (glow blue %d after %d, core blue %d after %d)", lv, n[2], prev_n, m[2], prev_b);
            CHECK(m[0] >= 250 && m[1] < 255 && m[2] < 230, "level %d: the core is still the amber LED colour, not a white blob (%d %d %d)", lv, m[0], m[1], m[2]);
        }
        if (lv >= 11) {
            prev_b = m[2];
            prev_n = n[2];
        }
    }
    sample(15, m, n, f);
    CHECK(m[2] >= 190 && n[2] <= 100, "level 15 is clearly stronger (core blue %d against 136, glow blue %d against 141)", m[2], n[2]);
    printf(fails ? "%d failures\n" : "vgrid_skin_levels: all passed\n", fails);
    return fails != 0;
}
