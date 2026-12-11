/*
 * vgrid_skin_colours_test.c (M66, docs/port/phase-m66.md): GRID LEDS and GRID tint the virtual grid's skin on the Linux desktop and Windows (VGRID_WINDOW). the default colours draw exactly the picture without the
 * call (lit keys at several levels too); a plate colour and a lit colour show in the picture; the bevel and the 16 levels stay (a darker level is darker).
 *   cc -std=gnu11 -Wall -Wextra -DNORNS_LINUX_DESKTOP -I matron/src/platform/macos $(pkg-config --cflags cairo) linux/tests/vgrid_skin_colours_test.c matron/src/platform/macos/vgrid_skin.c -lm $(pkg-config --libs cairo) -o /tmp/vsc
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

static int fails = 0;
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

static void px(cairo_surface_t *sf, int x, int y, int *r, int *g, int *b) {
    unsigned char *d = cairo_image_surface_get_data(sf);
    int st = cairo_image_surface_get_stride(sf);
    unsigned v = *(unsigned *)(d + y * st + x * 4);
    *r = (v >> 16) & 255;
    *g = (v >> 8) & 255;
    *b = v & 255;
}

int main(void) {
    uint8_t level[VGRID_MAX][VGRID_MAX];
    memset(level, 0, sizeof level);
    for (int i = 0; i < 8; i++) {
        level[i][i] = (uint8_t)(i * 2 + 1); // levels 1, 3, ... 15 on the diagonal
    }
    level[0][5] = 15;
    int w, h;
    cairo_surface_t *a = render(&w, &h, level); // no call: the colours the file starts with
    vgrid_skin_set_colours(0xFF, 0xC2, 0x1A, 0xDE, 0xDF, 0xE1); // the defaults the settings send
    cairo_surface_t *b = render(&w, &h, level);
    int st = cairo_image_surface_get_stride(a);
    CHECK(memcmp(cairo_image_surface_get_data(a), cairo_image_surface_get_data(b), (size_t)st * h) == 0, "the default colours draw exactly the picture without the call");
    cairo_surface_destroy(b);

    // a plate and a lit colour
    vgrid_skin_set_colours(0x00, 0xFF, 0x40, 0x30, 0x50, 0xA0);
    cairo_surface_t *c = render(&w, &h, level);
    int r, g, bl;
    px(c, 31, 214, &r, &g, &bl); // the strip of plate left of the keys, the middle of the gradient
    CHECK(abs(r - 0x30) <= 3 && abs(g - 0x50) <= 3 && abs(bl - 0xA0) <= 3, "the plate is the GRID colour (%d %d %d)", r, g, bl);
    px(c, 60, 60, &r, &g, &bl); // key (1,1), level 1: dim; key (8,8) level 15 below
    int r15, g15, b15;
    px(c, 18 + 26 + 7 * 44 + 15, 18 + 26 + 7 * 44 + 15, &r15, &g15, &b15); // key (8,8)... 8 columns on a 16 x 8: the 8th row, 8th column: level 15
    CHECK(g15 >= 200 && r15 <= 140 && r15 < g15 - 90, "a level 15 key is the GRID LEDS colour with a lighter core (M67: a whiter core, still green) (%d %d %d)", r15, g15, b15);
    int r3, g3, b3;
    px(c, 18 + 26 + 2 * 44 + 15, 18 + 26 + 2 * 44 + 15, &r3, &g3, &b3); // key (3,3), level 5
    CHECK(g3 < g15 && g3 > 60, "a lower level is darker but lit (%d against %d)", g3, g15);
    // the bevel: the picture is not flat (the plate edge gradient is lighter at the top than the bottom)
    int rt, gt, bt, rb, gb, bb;
    px(c, 31, 30, &rt, &gt, &bt);
    px(c, 31, 400, &rb, &gb, &bb);
    CHECK(rt > rb || gt > gb || bt > bb, "the plate keeps its gradient (%d,%d,%d above %d,%d,%d)", rt, gt, bt, rb, gb, bb);
    cairo_surface_destroy(c);

    // a black plate and white leds are fine (nothing negative, nothing over 255): no crash, the plate is dark
    vgrid_skin_set_colours(255, 255, 255, 0, 0, 0);
    cairo_surface_t *d = render(&w, &h, level);
    px(d, 31, 214, &r, &g, &bl);
    CHECK(r <= 40 && g <= 40 && bl <= 40, "a black plate is dark (%d %d %d)", r, g, bl);
    cairo_surface_destroy(d);
    vgrid_skin_set_colours(0xFF, 0xC2, 0x1A, 0xDE, 0xDF, 0xE1);
    cairo_surface_destroy(a);
    printf(fails ? "%d failures\n" : "vgrid_skin_colours: all passed\n", fails);
    return fails != 0;
}
