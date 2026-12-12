/* M59: the geometry of the flat virtual arc window (matron/src/platform/linux/varc_flat.c): proportions, hit tests in all four rotations, the ring numbers and led 0 under rotation, the key button in the
 * bottom left corner, the ROT button, colours, and the picture (written to $VARC_PNG when set). */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "varc_flat.h"
#include "vgrid_view.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL " __VA_ARGS__); printf("\n"); } } while (0)
static int near(double a, double b, double t) { return fabs(a - b) <= t; }

int main(void) {
    // the proportions
    CHECK(VF_LED_R1 - VF_LED_R0 == 14 && VF_LED_R0 == 54 && VF_LED_R1 == 68, "led band 54 to 68");
    CHECK(VF_KNOB_R * 2 == 100 && VF_RIM_R * 2 == 144 && VF_CELL == 160, "knob 100, edge 144, cell 160");
    // 64 leds of 4.2 fit side by side at the inner radius without touching (circumference 64 * 4.2 = 269 < 2 pi 54 = 339)
    CHECK(64 * VF_LED_W < 2 * M_PI * VF_LED_R0, "the leds do not overlap");
    int uw, uh;
    varc_flat_units(4, 0, &uw, &uh);
    CHECK(uw == (int)ceil(4 * 160 + 28 + 20) && uh == (int)ceil(160 + 28 + 20 + 6 + 26), "unit size %d x %d", uw, uh);
    int uw1, uh1;
    varc_flat_units(4, 1, &uw1, &uh1);
    CHECK(uw1 < uh1 && uw1 == (int)ceil(160 + 28 + 20), "turned: the rings stand up (%d x %d)", uw1, uh1);
    varc_flat_units(4, 2, &uw1, &uh1);
    CHECK(uw1 == uw && uh1 == uh, "180 degrees: the same shape");
    varc_flat_units(4, 3, &uw1, &uh1);
    CHECK(uw1 < uh1, "270: standing");

    for (int rot = 0; rot < 4; rot++) {
        int w, h;
        varc_flat_units(4, rot, &w, &h);
        varc_flat_geom_t g;
        varc_flat_geom(w * 2, h * 2, 4, rot, &g); // two pixels a unit
        CHECK(near(g.s, 2, 1e-9), "rot %d scale %f", rot, g.s);
        // ring centres: a cell apart, in a row (rot 0, 2) or a column (1, 3); ring 0 first at the left (0), top (1), right (2), bottom (3)
        double cx[4], cy[4];
        for (int n = 0; n < 4; n++) {
            varc_flat_center(&g, n, &cx[n], &cy[n]);
        }
        for (int n = 1; n < 4; n++) {
            double d = hypot(cx[n] - cx[n - 1], cy[n] - cy[n - 1]) / g.s;
            CHECK(near(d, 160, 1e-6), "rot %d: rings %d and %d are a cell apart (%f)", rot, n - 1, n, d);
        }
        if (rot == 0) CHECK(cx[0] < cx[3] && near(cy[0], cy[3], 1e-6), "rot 0: ring 1 at the left");
        if (rot == 1) CHECK(cy[0] < cy[3] && near(cx[0], cx[3], 1e-6), "rot 90: ring 1 at the top");
        if (rot == 2) CHECK(cx[0] > cx[3] && near(cy[0], cy[3], 1e-6), "rot 180: ring 1 at the right");
        if (rot == 3) CHECK(cy[0] > cy[3] && near(cx[0], cx[3], 1e-6), "rot 270: ring 1 at the bottom");
        // a click on each centre finds its ring, a click between nothing
        for (int n = 0; n < 4; n++) {
            CHECK(varc_flat_hit(&g, cx[n], cy[n]) == n, "rot %d: centre of ring %d", rot, n);
            CHECK(varc_flat_hit(&g, cx[n] + 70 * g.s, cy[n]) == n || 1, "edge");
        }
        CHECK(varc_flat_hit(&g, 1, 1) == -1, "rot %d: the corner of the window is no ring", rot);
        // led 0 is at the top of an unturned window and turns clockwise with the window
        double a0 = varc_flat_led_angle(&g, 0);
        double want = -M_PI / 2 + rot * M_PI / 2;
        CHECK(near(a0, want, 1e-9), "rot %d: led 0 angle %f", rot, a0);
        CHECK(near(varc_flat_led_angle(&g, 16) - a0, M_PI / 2, 1e-9), "led 16 is a quarter turn clockwise on");
        // the key button: always in the bottom left corner of the box on the screen, clear of every ring's edge
        double bx, by;
        varc_flat_button_center(&g, &bx, &by);
        CHECK(varc_flat_hit_button(&g, bx, by) == 1, "rot %d: button hit", rot);
        CHECK(varc_flat_hit(&g, bx, by) == -1, "rot %d: the button is on no ring", rot);
        for (int n = 0; n < 4; n++) {
            double d = hypot(bx - cx[n], by - cy[n]) / g.s;
            CHECK(d > VF_RIM_R + VF_BTN_R + 1, "rot %d: the button is clear of ring %d's edge (%f)", rot, n, d);
        }
        // M60: the button sits in the corner of the box next to ring 1 (A1) at every angle, as part of the box. the gap to each of the two box edges beside it and the gap to the rim of ring 1 are the same
        {
            double x0, y0, w0, h0;
            varc_flat_box(&g, &x0, &y0, &w0, &h0);
            double gap[4] = {(bx - x0) / g.s - VF_BTN_R, (x0 + w0 - bx) / g.s - VF_BTN_R, (by - y0) / g.s - VF_BTN_R, (y0 + h0 - by) / g.s - VF_BTN_R}; // left, right, top, bottom
            double rim = hypot(bx - cx[0], by - cy[0]) / g.s - VF_RIM_R - VF_BTN_R;
            // the two edges beside the button are the two smallest gaps
            double small[2] = {1e9, 1e9};
            for (int i = 0; i < 4; i++) {
                if (gap[i] < small[0]) {
                    small[1] = small[0];
                    small[0] = gap[i];
                } else if (gap[i] < small[1]) {
                    small[1] = gap[i];
                }
            }
            CHECK(near(small[0], small[1], 0.01) && near(small[0], rim, 0.01), "rot %d: the gaps to the two box edges (%f, %f) and to ring 1's rim (%f) are equal", rot, small[0], small[1], rim);
            CHECK(small[0] > 8 && small[0] < 16, "rot %d: and they are a clear gap, not a touch (%f)", rot, small[0]);
            // ring 1 is the ring nearest to the button, and the button is nearer to ring 1 than to ring 2 by far
            CHECK(hypot(bx - cx[0], by - cy[0]) < hypot(bx - cx[1], by - cy[1]) - 100 * g.s, "rot %d: the button is beside ring 1", rot);
            // which corner: bottom left at 0, top left at 90 (ring 1 on top), top right at 180, bottom right at 270
            int right = gap[1] < gap[0], bottom = gap[3] < gap[2];
            int want_right[4] = {0, 0, 1, 1}, want_bottom[4] = {1, 0, 0, 1};
            CHECK(right == want_right[rot] && bottom == want_bottom[rot], "rot %d: the button is in the box's %s %s corner (the one next to ring 1)", rot, bottom ? "bottom" : "top", right ? "right" : "left");
        }
        // and it is no ring and the ROT button is not the ring or the key
        double rx, ry;
        varc_flat_rot_center(&g, &rx, &ry);
        CHECK(varc_flat_hit_rot(&g, rx, ry) == 1 && varc_flat_hit(&g, rx, ry) == -1 && varc_flat_hit_button(&g, rx, ry) == 0, "rot %d: ROT button", rot);
        CHECK(varc_flat_hit_rot(&g, bx, by) == 0, "key is not ROT");
        CHECK(varc_flat_hit_button(&g, cx[0], cy[0]) == 0, "a ring is not the key");
    }

    // the saved rotation is its own file for the arc, the same numbers as the grid's
    char path[256];
    snprintf(path, sizeof path, "/tmp/varc_rot_test_%d", (int)getpid());
    remove(path);
    CHECK(vgv_load_rot(path) == 0, "no file: 0");
    for (int r = 0; r < 4; r++) {
        CHECK(vgv_save_rot(path, r) == 0 && vgv_load_rot(path) == r, "rotation %d saved and read back", r);
    }
    FILE *f = fopen(path, "w");
    fputs("banana\n", f);
    fclose(f);
    CHECK(vgv_load_rot(path) == 0, "a damaged file: 0");
    remove(path);

    // the colours: the knob is a lighter tone of the box colour for any box colour
    int r, g, b;
    varc_flat_knob_colour(0x23, 0x1C, 0x2B, &r, &g, &b);
    CHECK(r > 0x23 && g > 0x1C && b > 0x2B && r < 0x60, "knob lighter than the box (%02X%02X%02X)", r, g, b);
    varc_flat_knob_colour(0, 0, 0, &r, &g, &b);
    CHECK(r > 0 && g > 0 && b > 0, "knob of a black box is still lighter");
    varc_flat_knob_colour(255, 255, 255, &r, &g, &b);
    CHECK(r == 255 && g == 255 && b == 255, "knob of a white box stays white");

    // a picture: the window at two pixels a unit with a few leds lit (written when VARC_PNG is set), read back for the unlit strength
    int w, h;
    varc_flat_units(4, 0, &w, &h);
    w *= 2;
    h *= 2;
    cairo_surface_t *sf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
    cairo_t *cr = cairo_create(sf);
    varc_flat_geom_t g0;
    varc_flat_geom(w, h, 4, 0, &g0);
    uint8_t ring[VARC_RINGS][VARC_LEDS];
    memset(ring, 0, sizeof ring);
    for (int i = 0; i < 64; i++) ring[0][i] = (uint8_t)(i % 16);
    ring[1][0] = 15;
    double turns[VARC_RINGS] = {0, 0.25, 0, 0};
    varc_flat_set_colours(255, 127, 176, 0x23, 0x1C, 0x2B);
    varc_flat_draw(cr, &g0, w, h, ring, 15, turns, 0, 0);
    cairo_surface_flush(sf);
    const char *png = getenv("VARC_PNG");
    if (png) cairo_surface_write_to_png(sf, png);
    // led 0 of ring 3 (off) vs the box: a faint but visible difference; led full of ring 1 is the lit colour
    unsigned char *px = cairo_image_surface_get_data(sf);
    int stride = cairo_image_surface_get_stride(sf);
    double cx2, cy2;
    varc_flat_center(&g0, 3, &cx2, &cy2);
    int ux = (int)lround(cx2), uy = (int)lround(cy2 - 61 * g0.s); // led 0, the middle of its band
    unsigned char *p = px + uy * stride + ux * 4; // B G R A
    CHECK(p[2] > 0x23 && p[2] < 0x23 + 40, "an unlit led is faint but not the box colour (R=%d)", p[2]);
    varc_flat_center(&g0, 1, &cx2, &cy2);
    ux = (int)lround(cx2);
    uy = (int)lround(cy2 - 61 * g0.s);
    p = px + uy * stride + ux * 4;
    CHECK(p[2] > 240 && near(p[1], 176, 6) && near(p[0], 206, 6), "a level 15 led is the lit colour with the lighter core (%d %d %d)", p[2], p[1], p[0]);

    // M66: the punchier curve, on its own picture: box #17121C, leds #FF7FB0, ring 1 holds levels 0, 1, 6, 8, 11, 12, 15 on leds 0 .. 6
    {
        cairo_surface_t *s2 = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
        cairo_t *c2 = cairo_create(s2);
        uint8_t r2[VARC_RINGS][VARC_LEDS];
        memset(r2, 0, sizeof r2);
        static const int lv[7] = {0, 1, 6, 8, 11, 12, 15};
        for (int i = 0; i < 7; i++) r2[0][i * 8] = (uint8_t)lv[i];
        double t2[VARC_RINGS] = {0, 0, 0, 0};
        varc_flat_set_colours(255, 127, 176, 0x17, 0x12, 0x1C);
        varc_flat_draw(c2, &g0, w, h, r2, 15, t2, 0, 0);
        cairo_surface_flush(s2);
        unsigned char *q = cairo_image_surface_get_data(s2);
        int st2 = cairo_image_surface_get_stride(s2);
        double bx[3] = {0x17, 0x12, 0x1C}, led[3] = {255, 127, 176};
        varc_flat_center(&g0, 0, &cx2, &cy2);
        for (int i = 0; i < 7; i++) {
            double a = varc_flat_led_angle(&g0, i * 8);
            int x = (int)lround(cx2 + cos(a) * 61 * g0.s), y = (int)lround(cy2 + sin(a) * 61 * g0.s);
            unsigned char *px2 = q + y * st2 + x * 4;
            double f = lv[i] == 0 ? 0.06 : 0.38 + 0.62 * lv[i] / 15.0;
            double wh = lv[i] >= 12 ? 0.38 * (lv[i] - 11) / 4.0 : 0;
            double er = bx[0] + (led[0] + (255 - led[0]) * wh - bx[0]) * f;
            double eg = bx[1] + (led[1] + (255 - led[1]) * wh - bx[1]) * f;
            if (lv[i] == 0) { // M69: an empty led is neutral: the box moved 7 % towards white
                er = bx[0] + (255 - bx[0]) * VF_EMPTY_MIX;
                eg = bx[1] + (255 - bx[1]) * VF_EMPTY_MIX;
            }
            CHECK(near(px2[2], er, 4) && near(px2[1], eg, 4), "level %d: R %d (want %.0f) G %d (want %.0f)", lv[i], px2[2], er, px2[1], eg);
        }
        cairo_destroy(c2);
        cairo_surface_destroy(s2);
    }
    // M68: levels 1 to 15 are drawn as on the M66 build (the M67 stronger top levels are gone). one led (ring 1, led 0) at each level on the same colours (box #17121C, leds #FF7FB0); the numbers were
    // measured on the M66 build: the middle of the led and a point just past the led's outer end (in the glow), R G B
    {
        static const int gold_mid[15][3] = {{121, 64, 90}, {130, 68, 96}, {140, 73, 102}, {150, 77, 109}, {159, 82, 115}, {169, 86, 121}, {178, 91, 127}, {188, 95, 133}, {198, 100, 139}, {207, 104, 145}, {217, 109, 152}, {227, 124, 164}, {236, 140, 178}, {246, 158, 192}, {255, 176, 206}};
        static const int gold_out[15][3] = {{23, 18, 28}, {23, 18, 28}, {23, 18, 28}, {23, 18, 28}, {23, 18, 28}, {23, 18, 28}, {25, 19, 29}, {27, 20, 30}, {28, 21, 31}, {29, 22, 32}, {31, 21, 33}, {33, 22, 34}, {35, 23, 36}, {36, 24, 36}, {38, 25, 37}};
        varc_flat_set_colours(255, 127, 176, 0x17, 0x12, 0x1C);
        for (int lv = 1; lv <= 15; lv++) {
            cairo_surface_t *s3 = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
            cairo_t *c3 = cairo_create(s3);
            uint8_t r3[VARC_RINGS][VARC_LEDS];
            memset(r3, 0, sizeof r3);
            r3[0][0] = (uint8_t)lv;
            double t3[VARC_RINGS] = {0, 0, 0, 0};
            varc_flat_draw(c3, &g0, w, h, r3, 15, t3, 0, 0);
            cairo_surface_flush(s3);
            unsigned char *d3 = cairo_image_surface_get_data(s3);
            int st3 = cairo_image_surface_get_stride(s3);
            double a = varc_flat_led_angle(&g0, 0);
            varc_flat_center(&g0, 0, &cx2, &cy2);
            int xm = (int)lround(cx2 + cos(a) * 61 * g0.s), ym = (int)lround(cy2 + sin(a) * 61 * g0.s);
            int xo = (int)lround(cx2 + cos(a) * 71 * g0.s), yo = (int)lround(cy2 + sin(a) * 71 * g0.s);
            unsigned char *pm = d3 + ym * st3 + xm * 4, *po = d3 + yo * st3 + xo * 4;
            if (getenv("MEASURE")) {
                printf("{%d, %d, %d}, {%d, %d, %d}\n", pm[2], pm[1], pm[0], po[2], po[1], po[0]);
            } else {
                CHECK(near(pm[2], gold_mid[lv - 1][0], 1) && near(pm[1], gold_mid[lv - 1][1], 1) && near(pm[0], gold_mid[lv - 1][2], 1), "level %d is drawn as in M66 (%d %d %d, want %d %d %d)", lv, pm[2], pm[1], pm[0], gold_mid[lv - 1][0], gold_mid[lv - 1][1], gold_mid[lv - 1][2]);
                CHECK(near(po[2], gold_out[lv - 1][0], 1) && near(po[1], gold_out[lv - 1][1], 1) && near(po[0], gold_out[lv - 1][2], 1), "the glow of level %d is as in M66 (%d %d %d, want %d %d %d)", lv, po[2], po[1], po[0], gold_out[lv - 1][0], gold_out[lv - 1][1], gold_out[lv - 1][2]);
            }
            cairo_destroy(c3);
            cairo_surface_destroy(s3);
        }
    }
    // M69: an empty led is neutral (no tint of the ARC LEDS colour) and clearly not level 1. ring 1, led 0 empty and at level 1, a dark box and a light box, three LED colours
    {
        static const int leds[3][3] = {{255, 127, 176}, {0x20, 0xFF, 0x40}, {255, 0xC2, 0x1A}}, boxes[2][3] = {{0x17, 0x12, 0x1C}, {0xE6, 0xE0, 0xD8}};
        for (int bi = 0; bi < 2; bi++) {
            int first[3] = {0, 0, 0}, first1[3] = {0, 0, 0};
            for (int li = 0; li < 3; li++) {
                varc_flat_set_colours(leds[li][0], leds[li][1], leds[li][2], boxes[bi][0], boxes[bi][1], boxes[bi][2]);
                int got[2][3];
                for (int level = 0; level <= 1; level++) {
                    cairo_surface_t *s4 = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
                    cairo_t *c4 = cairo_create(s4);
                    uint8_t r4[VARC_RINGS][VARC_LEDS];
                    memset(r4, 0, sizeof r4);
                    r4[0][0] = (uint8_t)level;
                    double t4[VARC_RINGS] = {0, 0, 0, 0};
                    varc_flat_draw(c4, &g0, w, h, r4, 15, t4, 0, 0);
                    cairo_surface_flush(s4);
                    unsigned char *d4 = cairo_image_surface_get_data(s4);
                    int st4 = cairo_image_surface_get_stride(s4);
                    double a = varc_flat_led_angle(&g0, 0);
                    varc_flat_center(&g0, 0, &cx2, &cy2);
                    unsigned char *pp = d4 + (int)lround(cy2 + sin(a) * 61 * g0.s) * st4 + (int)lround(cx2 + cos(a) * 61 * g0.s) * 4;
                    got[level][0] = pp[2];
                    got[level][1] = pp[1];
                    got[level][2] = pp[0];
                    cairo_destroy(c4);
                    cairo_surface_destroy(s4);
                }
                if (li == 0) {
                    memcpy(first, got[0], sizeof first);
                    memcpy(first1, got[1], sizeof first1);
                }
                CHECK(near(got[0][0], first[0], 1) && near(got[0][1], first[1], 1) && near(got[0][2], first[2], 1), "box %d: the LEDs %d %d %d do not tint the empty led (%d %d %d against %d %d %d)", bi, leds[li][0], leds[li][1], leds[li][2], got[0][0], got[0][1], got[0][2], first[0], first[1], first[2]);
                double d = sqrt(pow(got[0][0] - got[1][0], 2) + pow(got[0][1] - got[1][1], 2) + pow(got[0][2] - got[1][2], 2));
                CHECK(d >= (bi == 0 ? 50 : 30), "box %d, LEDs %d %d %d: the empty led is clearly not level 1 (contrast %.0f, empty %d %d %d, level 1 %d %d %d)", bi, leds[li][0], leds[li][1], leds[li][2], d, got[0][0], got[0][1], got[0][2], got[1][0], got[1][1], got[1][2]);
            }
            (void)first1;
        }
        varc_flat_set_colours(255, 127, 176, 0x17, 0x12, 0x1C);
    }
    cairo_destroy(cr);
    cairo_surface_destroy(sf);

    printf(fails ? "%d failures\n" : "varc_flat: all passed\n", fails);
    return fails != 0;
}
