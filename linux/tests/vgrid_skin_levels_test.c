/*
 * vgrid_skin_levels_test.c (M67, M68, M69; docs/port/phase-m69.md): the virtual grid's empty key and its levels, on the Linux desktop and Windows (VGRID_WINDOW).
 *  - M69: the empty key is plain neutral milky grey (no tint of the GRID LEDS colour, none of the GRID plate), flat and matte with an inset shadow at its top, and clearly not level 1 (a minimum contrast, silver and
 *    dark plate, amber and pink LEDs);
 *  - the levels 1 .. 15: the level curve and the outer glow (a point 6 and 11 pixels outside the key) are as on the M66 build (goldens measured there, M68); the key's face is glossier with an inner light since
 *    M69, so its middle has new goldens (measured on the M69 look; the middle of the face is the only number that moved).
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
#define CONTRAST_MIN 24 // the least RGB distance between an empty key and a level 1 key (measured at 29 to 38 with the M69 look)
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
    // 1. the empty key (M69): plain neutral milky grey, flat and matte, a little pressed in. the default is #C6C8CA mixed 18 % towards #8A8C90 = 187 189 192 at its middle
    int u[3], u2[3];
    unlit(u);
    CHECK(abs(u[0] - 187) <= 2 && abs(u[1] - 189) <= 2 && abs(u[2] - 192) <= 2, "the default empty key is the neutral grey (%d %d %d, wanted 187 189 192)", u[0], u[1], u[2]);
    CHECK(abs(u[0] - u[1]) <= 4 && abs(u[1] - u[2]) <= 6, "and neutral: no colour in it (%d %d %d)", u[0], u[1], u[2]);
    // the plate colour makes no difference to it: a dark plate (the owner's), a black plate, a white plate, a saturated one
    static const int plates[5][3] = {{0x10, 0x10, 0x14}, {0, 0, 0}, {255, 255, 255}, {200, 30, 30}, {20, 40, 200}};
    for (int i = 0; i < 5; i++) {
        vgrid_skin_set_colours(0xFF, 0xC2, 0x1A, plates[i][0], plates[i][1], plates[i][2]);
        unlit(u2);
        CHECK(abs(u2[0] - u[0]) <= 1 && abs(u2[1] - u[1]) <= 1 && abs(u2[2] - u[2]) <= 1, "the GRID colour %d %d %d does not change the empty key (%d %d %d against %d %d %d)", plates[i][0], plates[i][1], plates[i][2], u2[0], u2[1], u2[2], u[0], u[1], u[2]);
    }
    // no tint of the GRID LEDS colour (M67's slight tint is gone): any LED colour, the same empty key
    static const int leds[6][3] = {{0x20, 0x60, 0xFF}, {0x20, 0xFF, 0x40}, {0xFF, 0x20, 0x20}, {255, 255, 255}, {1, 1, 1}, {0xFF, 0x7F, 0xB0}};
    for (int i = 0; i < 6; i++) {
        vgrid_skin_set_colours(leds[i][0], leds[i][1], leds[i][2], 0x10, 0x10, 0x14);
        unlit(u2);
        CHECK(abs(u2[0] - u[0]) <= 1 && abs(u2[1] - u[1]) <= 1 && abs(u2[2] - u[2]) <= 1, "the LEDs %02X%02X%02X do not tint the empty key (%d %d %d against %d %d %d)", leds[i][0], leds[i][1], leds[i][2], u2[0], u2[1], u2[2], u[0], u[1], u[2]);
    }
    vgrid_skin_set_colours(0xFF, 0xC2, 0x1A, 0xDE, 0xDF, 0xE1);
    // flat and matte, a little pressed in: the face is one colour from its middle to its bottom (a lit key has a gradient), the top edge is darker (the inset shadow)
    {
        uint8_t level[VGRID_MAX][VGRID_MAX];
        memset(level, 0, sizeof level);
        int w, h, e_mid[3], e_bot[3], e_top[3], l_mid[3], l_bot[3];
        cairo_surface_t *s = render(&w, &h, level);
        px(s, KX(0), KX(0), e_mid);
        px(s, KX(0), KX(0) + 12, e_bot);
        px(s, KX(0), KX(0) - 14, e_top);
        cairo_surface_destroy(s);
        level[3][3] = 1;
        s = render(&w, &h, level);
        px(s, KX(3), KX(3), l_mid);
        px(s, KX(3), KX(3) + 12, l_bot);
        cairo_surface_destroy(s);
        CHECK(abs(e_mid[0] - e_bot[0]) <= 1 && abs(e_mid[2] - e_bot[2]) <= 1, "the empty key is flat: no gradient down the face (%d %d %d in the middle, %d %d %d near the bottom)", e_mid[0], e_mid[1], e_mid[2], e_bot[0], e_bot[1], e_bot[2]);
        CHECK(e_top[0] <= e_mid[0] - 20, "the empty key is pressed in: its top edge is darker (%d against %d)", e_top[0], e_mid[0]);
        CHECK(l_mid[0] - l_bot[0] >= 4, "a lit key has a face with a gradient (%d in the middle, %d near the bottom)", l_mid[0], l_bot[0]);
    }
    // the empty key against level 1, on a silver and on a dark plate, with the default amber LEDs and with pink: a minimum contrast (the distance in RGB) at the face's middle and 12 units to its left (the inner light)
    {
        static const int led2[2][3] = {{0xFF, 0xC2, 0x1A}, {0xFF, 0x7F, 0xB0}}, pl2[2][3] = {{0xDE, 0xDF, 0xE1}, {0x10, 0x10, 0x14}};
        for (int a = 0; a < 2; a++) {
            for (int b = 0; b < 2; b++) {
                vgrid_skin_set_colours(led2[a][0], led2[a][1], led2[a][2], pl2[b][0], pl2[b][1], pl2[b][2]);
                uint8_t level[VGRID_MAX][VGRID_MAX];
                memset(level, 0, sizeof level);
                int w, h, e1[3], e2[3], l1[3], l2[3];
                cairo_surface_t *s = render(&w, &h, level);
                px(s, KX(3), KX(3), e1);
                px(s, KX(3) - 12, KX(3), e2);
                cairo_surface_destroy(s);
                level[3][3] = 1;
                s = render(&w, &h, level);
                px(s, KX(3), KX(3), l1);
                px(s, KX(3) - 12, KX(3), l2);
                cairo_surface_destroy(s);
                double dm = sqrt(pow(e1[0] - l1[0], 2) + pow(e1[1] - l1[1], 2) + pow(e1[2] - l1[2], 2)), de = sqrt(pow(e2[0] - l2[0], 2) + pow(e2[1] - l2[1], 2) + pow(e2[2] - l2[2], 2));
                CHECK(dm >= CONTRAST_MIN && de >= CONTRAST_MIN, "the empty key is clearly not level 1 (%s LEDs, %s plate): contrast %.0f in the middle, %.0f at the edge (minimum %d)", a ? "pink" : "amber", b ? "dark" : "silver", dm, de, CONTRAST_MIN);
            }
        }
        vgrid_skin_set_colours(0xFF, 0xC2, 0x1A, 0xDE, 0xDF, 0xE1);
    }

    // 2. the levels, default colours: the key's middle (M69 look), a point in the gap 6 and 11 pixels from its edge (as on the M66 build)
    static const int gold[15][9] = {{210, 207, 196, 224, 223, 221, 224, 224, 222}, {215, 210, 185, 225, 223, 215, 224, 222, 218}, {221, 212, 176, 226, 221, 209, 225, 222, 214}, {225, 216, 167, 227, 221, 203, 226, 221, 210}, {230, 217, 161, 228, 219, 198, 226, 222, 207}, {234, 220, 154, 228, 219, 192, 227, 221, 203}, {237, 223, 150, 229, 218, 187, 227, 220, 199}, {241, 225, 145, 230, 218, 181, 228, 220, 195}, {244, 227, 142, 231, 216, 174, 229, 218, 191}, {246, 230, 139, 232, 216, 169, 229, 218, 188}, {249, 232, 138, 233, 215, 164, 230, 218, 183}, {251, 234, 137, 234, 213, 159, 230, 217, 180}, {252, 236, 137, 235, 213, 153, 231, 216, 175}, {254, 238, 138, 236, 212, 147, 232, 216, 173}, {254, 240, 141, 237, 211, 141, 232, 216, 168}};
    for (int lv = 1; lv <= 15; lv++) {
        sample(lv, m, n, f);
        const int *gd = gold[lv - 1];
        CHECK(abs(m[0] - gd[0]) <= 1 && abs(m[1] - gd[1]) <= 1 && abs(m[2] - gd[2]) <= 1, "level %d: the key face is as measured on the M69 look (%d %d %d, was %d %d %d)", lv, m[0], m[1], m[2], gd[0], gd[1], gd[2]);
        CHECK(abs(n[0] - gd[3]) <= 1 && abs(n[1] - gd[4]) <= 1 && abs(n[2] - gd[5]) <= 1, "level %d: the glow 6 pixels out is as on the M66 build (%d %d %d, was %d %d %d)", lv, n[0], n[1], n[2], gd[3], gd[4], gd[5]);
        CHECK(abs(f[0] - gd[6]) <= 1 && abs(f[1] - gd[7]) <= 1 && abs(f[2] - gd[8]) <= 1, "level %d: the glow 11 pixels out is as on the M66 build (%d %d %d, was %d %d %d)", lv, f[0], f[1], f[2], gd[6], gd[7], gd[8]);
    }
    // M68: the top levels are the M66 ones, not stronger: the outer glow of level 15 is the M66 one (blue 141 at 6 pixels), the core stays amber (blue under 150)
    sample(15, m, n, f);
    CHECK(m[2] <= 150 && n[2] >= 136 && n[2] <= 146, "level 15 is not stronger than on the M66 build (core blue %d, glow blue %d)", m[2], n[2]);
    printf(fails ? "%d failures\n" : "vgrid_skin_levels: all passed\n", fails);
    return fails != 0;
}
