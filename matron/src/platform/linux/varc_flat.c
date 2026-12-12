/*
 * varc_flat.c: see varc_flat.h
 */

#include <math.h>
#include <stdio.h>

#include "varc_flat.h"

static double col_led[3] = {1.0, 127 / 255.0, 176 / 255.0};
static double col_box[3] = {0x17 / 255.0, 0x12 / 255.0, 0x1C / 255.0};
static int lit_ring = -1;

void varc_flat_set_colours(int lr, int lg, int lb, int br, int bg, int bb) {
    col_led[0] = lr / 255.0;
    col_led[1] = lg / 255.0;
    col_led[2] = lb / 255.0;
    col_box[0] = br / 255.0;
    col_box[1] = bg / 255.0;
    col_box[2] = bb / 255.0;
}

void varc_flat_set_lit(int ring) {
    lit_ring = ring;
}

// c towards t by f (0 .. 1)
static void mix(const double *c, const double *t, double f, double *out) {
    for (int i = 0; i < 3; i++) {
        out[i] = c[i] + (t[i] - c[i]) * f;
    }
}

static const double WHITE[3] = {1, 1, 1};
static const double BLACK[3] = {0, 0, 0};

// the knob: the box colour lifted a little (a lighter tone, 9 % towards white); the button one step lighter than the box (15 %); their rims lighter again
#define KNOB_UP 0.09
#define KNOB_RIM_UP 0.26
#define BTN_UP 0.15
#define BTN_RIM_UP 0.34

void varc_flat_knob_colour(int br, int bg, int bb, int *r, int *g, int *b) {
    double c[3] = {br / 255.0, bg / 255.0, bb / 255.0}, o[3];
    mix(c, WHITE, KNOB_UP, o);
    *r = (int)lround(o[0] * 255);
    *g = (int)lround(o[1] * 255);
    *b = (int)lround(o[2] * 255);
}

// ---------------------------------------------------------------- geometry

static void box_dims(int rings, int rot, double *bw, double *bh) {
    double w = rings * VF_CELL + 2 * VF_PAD, h = VF_CELL + 2 * VF_PAD;
    if (rot & 1) {
        *bw = h;
        *bh = w;
    } else {
        *bw = w;
        *bh = h;
    }
}

void varc_flat_units(int rings, int rot, int *w, int *h) {
    double bw, bh;
    box_dims(rings, rot, &bw, &bh);
    *w = (int)ceil(bw + 2 * VF_OUT);
    *h = (int)ceil(bh + 2 * VF_OUT + VF_ROT_GAP + VF_ROT_H);
}

void varc_flat_geom(int w, int h, int rings, int rot, varc_flat_geom_t *g) {
    int uw, uh;
    varc_flat_units(rings, rot & 3, &uw, &uh);
    g->rings = rings;
    g->rot = rot & 3;
    double sx = (double)w / uw, sy = (double)h / uh;
    g->s = sx < sy ? sx : sy;
    g->ox = (w - uw * g->s) / 2;
    g->oy = (h - uh * g->s) / 2;
}

// a point in a box turned rot x 90 degrees clockwise (y grows downward: (1,0) goes to (0,1))
static void turn(int rot, double x, double y, double *ox, double *oy) {
    switch (rot & 3) {
    case 1:
        *ox = -y;
        *oy = x;
        break;
    case 2:
        *ox = -x;
        *oy = -y;
        break;
    case 3:
        *ox = y;
        *oy = -x;
        break;
    default:
        *ox = x;
        *oy = y;
        break;
    }
}

// units, in the window: the box's centre
static void box_centre(const varc_flat_geom_t *g, double *x, double *y) {
    double bw, bh;
    box_dims(g->rings, g->rot, &bw, &bh);
    *x = VF_OUT + bw / 2;
    *y = VF_OUT + bh / 2;
}

static void ring_units(const varc_flat_geom_t *g, int n, double *x, double *y) {
    double cx, cy, dx, dy;
    box_centre(g, &cx, &cy);
    turn(g->rot, (n - (g->rings - 1) / 2.0) * VF_CELL, 0, &dx, &dy);
    *x = cx + dx;
    *y = cy + dy;
}

// M60: the distance of the button's centre from the two box edges beside ring 1 (A1). the ring's centre is m from each of those two edges (the margin and half a cell); with the button's centre c from both edges its
// distance to the ring's centre is sqrt(2) (m - c), and the three gaps (edge, edge, rim of the ring) are equal when sqrt(2) (m - c) - rim - r = c - r
double varc_flat_btn_inset(void) {
    double m = VF_PAD + VF_CELL / 2;
    return (sqrt(2.0) * m - VF_RIM_R) / (1.0 + sqrt(2.0));
}

// the unrotated box has ring 1 at its left and the button at its bottom left; the button is part of the box, so it is turned with it
static void button_units(const varc_flat_geom_t *g, double *x, double *y) {
    double bw0 = g->rings * VF_CELL + 2 * VF_PAD, bh0 = VF_CELL + 2 * VF_PAD, cx, cy, dx, dy;
    double c = varc_flat_btn_inset();
    box_centre(g, &cx, &cy);
    turn(g->rot, -bw0 / 2 + c, bh0 / 2 - c, &dx, &dy);
    *x = cx + dx;
    *y = cy + dy;
}

void varc_flat_box(const varc_flat_geom_t *g, double *x, double *y, double *w, double *h) {
    double bw, bh;
    box_dims(g->rings, g->rot, &bw, &bh);
    *x = g->ox + VF_OUT * g->s;
    *y = g->oy + VF_OUT * g->s;
    *w = bw * g->s;
    *h = bh * g->s;
}

static void rot_units(const varc_flat_geom_t *g, double *x, double *y) {
    double bw, bh;
    box_dims(g->rings, g->rot, &bw, &bh);
    *x = VF_OUT + bw / 2;
    *y = VF_OUT + bh + VF_ROT_GAP + VF_ROT_H / 2;
}

static void to_px(const varc_flat_geom_t *g, double ux, double uy, double *x, double *y) {
    *x = g->ox + ux * g->s;
    *y = g->oy + uy * g->s;
}

int varc_flat_hit(const varc_flat_geom_t *g, double x, double y) {
    double ux = (x - g->ox) / g->s, uy = (y - g->oy) / g->s;
    for (int n = 0; n < g->rings; n++) {
        double cx, cy;
        ring_units(g, n, &cx, &cy);
        if (hypot(ux - cx, uy - cy) <= VF_CELL / 2) {
            return n;
        }
    }
    return -1;
}

int varc_flat_hit_button(const varc_flat_geom_t *g, double x, double y) {
    double ux = (x - g->ox) / g->s, uy = (y - g->oy) / g->s, bx, by;
    button_units(g, &bx, &by);
    return hypot(ux - bx, uy - by) <= VF_BTN_R + 3;
}

int varc_flat_hit_rot(const varc_flat_geom_t *g, double x, double y) {
    double ux = (x - g->ox) / g->s, uy = (y - g->oy) / g->s, rx, ry;
    rot_units(g, &rx, &ry);
    return fabs(ux - rx) <= VF_ROT_W / 2 + 3 && fabs(uy - ry) <= VF_ROT_H / 2 + 3;
}

void varc_flat_center(const varc_flat_geom_t *g, int n, double *x, double *y) {
    double ux, uy;
    ring_units(g, n, &ux, &uy);
    to_px(g, ux, uy, x, y);
}

void varc_flat_button_center(const varc_flat_geom_t *g, double *x, double *y) {
    double ux, uy;
    button_units(g, &ux, &uy);
    to_px(g, ux, uy, x, y);
}

void varc_flat_rot_center(const varc_flat_geom_t *g, double *x, double *y) {
    double ux, uy;
    rot_units(g, &ux, &uy);
    to_px(g, ux, uy, x, y);
}

double varc_flat_led_angle(const varc_flat_geom_t *g, int i) {
    return -M_PI / 2 + i * 2 * M_PI / VARC_LEDS + (g->rot & 3) * M_PI / 2;
}

// ---------------------------------------------------------------- drawing

static void rounded_rect(cairo_t *cr, double x, double y, double w, double h, double r) {
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
    cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
}

static void src(cairo_t *cr, const double *c, double a) {
    cairo_set_source_rgba(cr, c[0], c[1], c[2], a);
}

static void draw_ring(cairo_t *cr, const varc_flat_geom_t *g, int n, const uint8_t *leds, double scale, const double *rim) {
    double cx, cy;
    ring_units(g, n, &cx, &cy);
    // the hairline rim, right outside the leds (nothing else round the ring: no recess, no band)
    cairo_set_line_width(cr, 1.0);
    src(cr, rim, 1);
    cairo_arc(cr, cx, cy, VF_RIM_R, 0, 2 * M_PI);
    cairo_stroke(cr);
    for (int i = 0; i < VARC_LEDS; i++) {
        double lv = leds[i] > 15 ? 15 : leds[i];
        // the same colour at 16 strengths: level 0 is off but stays faintly visible (9 %), 15 is full; the device's brightness scales the lit part
        double st = VF_UNLIT;
        if (lv > 0) {
            st = VF_UNLIT + (VF_LIT_BASE + VF_LIT_SPAN * lv / 15.0 - VF_UNLIT) * scale;
        }
        double c[3], led[3];
        const double *lc = col_led;
        if (lv >= VF_CORE_FROM && scale > 0) { // M66: a lighter core on the brightest leds
            mix(col_led, WHITE, VF_CORE_MAX * (lv - VF_CORE_FROM + 1) / (15.0 - VF_CORE_FROM + 1) * scale, led);
            lc = led;
        }
        if (lv > 0) {
            mix(col_box, lc, st, c);
        } else {
            // M69: an empty led is neutral: the box moved a little towards white (a dark box) or black (a light box), whatever the LED colour is
            double lum = 0.299 * col_box[0] + 0.587 * col_box[1] + 0.114 * col_box[2];
            mix(col_box, lum < 0.5 ? WHITE : BLACK, VF_EMPTY_MIX, c);
        }
        double a = varc_flat_led_angle(g, i);
        if (lv > VF_GLOW_FROM && scale > 0) {
            double mid = (VF_LED_R0 + VF_LED_R1) / 2, gx = cx + cos(a) * mid, gy = cy + sin(a) * mid;
            double k = (lv - VF_GLOW_FROM) / (15.0 - VF_GLOW_FROM) * scale;
            cairo_pattern_t *p = cairo_pattern_create_radial(gx, gy, 2, gx, gy, 11);
            cairo_pattern_add_color_stop_rgba(p, 0, col_led[0], col_led[1], col_led[2], VF_GLOW_ALPHA * k);
            cairo_pattern_add_color_stop_rgba(p, 1, col_led[0], col_led[1], col_led[2], 0);
            cairo_set_source(cr, p);
            cairo_arc(cr, gx, gy, 11, 0, 2 * M_PI);
            cairo_fill(cr);
            cairo_pattern_destroy(p);
        }
        cairo_save(cr);
        cairo_translate(cr, cx, cy);
        cairo_rotate(cr, a);
        cairo_rectangle(cr, VF_LED_R0, -VF_LED_W / 2, VF_LED_R1 - VF_LED_R0, VF_LED_W);
        src(cr, c, 1);
        cairo_fill(cr);
        cairo_restore(cr);
    }
}

static void draw_knob(cairo_t *cr, const varc_flat_geom_t *g, int n, double turns, int down, const double *knob, const double *edge) {
    double cx, cy;
    ring_units(g, n, &cx, &cy);
    double fill[3];
    if (down) {
        mix(knob, col_led, 0.18, fill); // a pushed knob takes a little of the led colour
    } else {
        fill[0] = knob[0];
        fill[1] = knob[1];
        fill[2] = knob[2];
    }
    cairo_arc(cr, cx, cy, VF_KNOB_R, 0, 2 * M_PI);
    src(cr, fill, 1);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, down ? 1.8 : 1.2);
    if (down) {
        src(cr, col_led, 0.8);
    } else {
        src(cr, edge, 1);
    }
    cairo_stroke(cr);
    // the dot in the led colour near the top edge: it turns with the wheel
    double a = -M_PI / 2 + turns * 2 * M_PI + (g->rot & 3) * M_PI / 2;
    cairo_arc(cr, cx + cos(a) * (VF_KNOB_R - 9), cy + sin(a) * (VF_KNOB_R - 9), 3.4, 0, 2 * M_PI);
    src(cr, col_led, 1);
    cairo_fill(cr);
}

static void draw_button(cairo_t *cr, const varc_flat_geom_t *g, int down, const double *box) {
    double bx, by;
    button_units(g, &bx, &by);
    double fill[3], rim[3];
    if (down) {
        mix(box, BLACK, 0.18, fill);
        mix(box, col_led, 0.55, rim);
        by += 0.8;
    } else {
        mix(box, WHITE, BTN_UP, fill);
        mix(box, WHITE, BTN_RIM_UP, rim);
    }
    cairo_arc(cr, bx, by, VF_BTN_R, 0, 2 * M_PI);
    src(cr, fill, 1);
    cairo_fill_preserve(cr);
    cairo_set_line_width(cr, 1.2);
    src(cr, rim, 1);
    cairo_stroke(cr);
    if (!down) {
        // a soft highlight, upper left
        cairo_pattern_t *p = cairo_pattern_create_radial(bx - 4.5, by - 5.5, 0.5, bx - 4.5, by - 5.5, 11);
        cairo_pattern_add_color_stop_rgba(p, 0, 1, 1, 1, 0.20);
        cairo_pattern_add_color_stop_rgba(p, 1, 1, 1, 1, 0);
        cairo_set_source(cr, p);
        cairo_arc(cr, bx, by, VF_BTN_R - 1, 0, 2 * M_PI);
        cairo_fill(cr);
        cairo_pattern_destroy(p);
    } else {
        // pressed in: an inner shadow at the top
        cairo_arc(cr, bx, by, VF_BTN_R - 1.6, M_PI * 1.05, M_PI * 1.95);
        cairo_set_line_width(cr, 1.6);
        cairo_set_source_rgba(cr, 0, 0, 0, 0.35);
        cairo_stroke(cr);
    }
}

// the ROT button as the grid's (vgrid_skin.c): a dark rounded button, a led that says the window is turned, the label "ROT 90"
static void draw_rot(cairo_t *cr, const varc_flat_geom_t *g) {
    double cx, cy;
    rot_units(g, &cx, &cy);
    double x = cx - VF_ROT_W / 2, y = cy - VF_ROT_H / 2;
    int on = (g->rot & 3) != 0;
    rounded_rect(cr, x, y, VF_ROT_W, VF_ROT_H, 6);
    cairo_pattern_t *p = cairo_pattern_create_linear(0, y, 0, y + VF_ROT_H);
    cairo_pattern_add_color_stop_rgb(p, 0, 0.24, 0.25, 0.26);
    cairo_pattern_add_color_stop_rgb(p, 1, 0.14, 0.14, 0.15);
    cairo_set_source(cr, p);
    cairo_fill(cr);
    cairo_pattern_destroy(p);
    double lx = x + 13, ly = cy;
    if (on) {
        p = cairo_pattern_create_radial(lx, ly, 0, lx, ly, 9);
        cairo_pattern_add_color_stop_rgba(p, 0, 1, 0.69, 0.29, 0.55);
        cairo_pattern_add_color_stop_rgba(p, 1, 1, 0.69, 0.29, 0);
        cairo_set_source(cr, p);
        cairo_arc(cr, lx, ly, 9, 0, 2 * M_PI);
        cairo_fill(cr);
        cairo_pattern_destroy(p);
    }
    cairo_arc(cr, lx, ly, 3, 0, 2 * M_PI);
    if (on) {
        cairo_set_source_rgb(cr, 1, 0.77, 0.42);
    } else {
        cairo_set_source_rgb(cr, 0.23, 0.24, 0.25);
    }
    cairo_fill(cr);
    char label[16];
    snprintf(label, sizeof label, "ROT %d", (g->rot & 3) * 90);
    cairo_select_font_face(cr, "Helvetica Neue", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 12);
    cairo_text_extents_t te;
    cairo_text_extents(cr, label, &te);
    double area = x + 22, aw = VF_ROT_W - 26;
    cairo_move_to(cr, area + (aw - te.width) / 2 - te.x_bearing, ly - te.height / 2 - te.y_bearing);
    if (on) {
        cairo_set_source_rgb(cr, 1, 1, 1);
    } else {
        cairo_set_source_rgb(cr, 0.76, 0.78, 0.80);
    }
    cairo_show_text(cr, label);
}

void varc_flat_draw(cairo_t *cr, const varc_flat_geom_t *g, int w, int h, const uint8_t ring[VARC_RINGS][VARC_LEDS], int intensity, const double angle[VARC_RINGS], int pressed,
                    int key_down) {
    cairo_save(cr);
    cairo_set_source_rgb(cr, 0.10, 0.10, 0.11);
    cairo_rectangle(cr, 0, 0, w, h);
    cairo_fill(cr);
    cairo_translate(cr, g->ox, g->oy);
    cairo_scale(cr, g->s, g->s);
    double bw, bh, rim[3], knob[3], edge[3];
    box_dims(g->rings, g->rot, &bw, &bh);
    mix(col_box, WHITE, 0.14, rim);
    mix(col_box, WHITE, KNOB_UP, knob);
    mix(col_box, WHITE, KNOB_RIM_UP, edge);
    rounded_rect(cr, VF_OUT, VF_OUT, bw, bh, VF_CORNER);
    src(cr, col_box, 1);
    cairo_fill(cr);
    double scale = (intensity < 0 ? 15 : intensity) / 15.0;
    for (int n = 0; n < g->rings; n++) {
        draw_ring(cr, g, n, ring[n], scale, rim);
    }
    for (int n = 0; n < g->rings; n++) {
        draw_knob(cr, g, n, angle[n], (pressed >> n) & 1, knob, edge);
    }
    draw_button(cr, g, key_down, col_box);
    if (lit_ring >= 0 && lit_ring < g->rings) {
        // the ring being learned (MIDI MAP): a bright circle round it
        double cx, cy;
        ring_units(g, lit_ring, &cx, &cy);
        cairo_set_source_rgb(cr, 1.0, 0.85, 0.2);
        cairo_set_line_width(cr, 3);
        cairo_arc(cr, cx, cy, VF_RIM_R + 3, 0, 2 * M_PI);
        cairo_stroke(cr);
    }
    draw_rot(cr, g);
    cairo_restore(cr);
}
