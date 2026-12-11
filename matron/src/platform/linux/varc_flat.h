/*
 * varc_flat.h: the virtual arc window of Linux and Windows (M59, docs/port/phase-m59.md): a flat Verdandi look, not the silver plate of varc_skin.c (the Mac keeps that one: this file is
 * not built there). four rings in one tight box, 64 slim radial leds round a flat knob, the key button of the newer arc in the box's bottom left corner, and a ROT button under the box,
 * as the virtual grid's. every size is in "units" of a ring cell of VF_CELL units: the window is scaled as a whole.
 *
 * the picture can be turned in the window by rot x 90 degrees clockwise (visual only: the rings keep their numbers and turn directions for the program; only where they are drawn and which
 * ring a click is on change). the key button stays in the bottom left corner of the box on the screen.
 */

#pragma once

#include <cairo.h>
#include <stdint.h>

#include "../macos/vgrid_proto.h"

#ifdef __cplusplus
extern "C" {
#endif

// one ring cell, and the rest as the owner's proportions (relative to a cell of 160 units)
#define VF_CELL 160.0
#define VF_LED_R0 54.0   // the led band: from this radius ...
#define VF_LED_R1 68.0   // ... to this one (each led 14 long and VF_LED_W wide)
#define VF_LED_W 4.2
#define VF_KNOB_R 50.0   // the knob, diameter 100
#define VF_RIM_R 72.0    // the ring's edge, diameter 144 (a hairline)
#define VF_PAD 14.0      // the box's margin round the cells
#define VF_CORNER 10.0   // the box's corner radius
#define VF_OUT 10.0      // the window's margin round the box
#define VF_BTN_R 13.0    // the key button, 26 across (M60: was 30)
// M60: the key button sits in the box's corner next to ring 1 (A1) and turns with the box. its centre's distance from the two box edges there is VF_BTN_INSET, worked out so that the gap to each of the two
// edges and the gap to the rim of ring 1 are the same (see varc_flat_btn_inset in varc_flat.c)
#define VF_ROT_W 88.0    // the ROT button (as the grid's: 88 x 26)
#define VF_ROT_H 26.0
#define VF_ROT_GAP 6.0   // between the box and the ROT button
#define VF_UNLIT 0.06    // the strength of a led that is off (M66: 6 %, was 9 %)
#define VF_LIT_BASE 0.38 // M66: a lit led (level 1 .. 15) is VF_LIT_BASE + VF_LIT_SPAN x level / 15 of the led colour
#define VF_LIT_SPAN 0.62
#define VF_GLOW_ALPHA 0.46
#define VF_GLOW_FROM 6   // leds above this level (from level 7 up) get a small glow
// M67: the top levels. every number that sets how the brightest leds look is in this block; levels 1 to 11 are not touched by any of them. "top" grows from 1/4 at level 12 to 1 at level 15.
// raise a number for a stronger top, lower it for a calmer one (VF_CORE_MAX 0.38 and the two VF_TOP_GLOW numbers 0 give the M66 look); the colour must stay the chosen LED colour, so keep VF_CORE_MAX below about 0.7
#define VF_CORE_FROM 12        // from this level up the led colour is mixed towards white
#define VF_CORE_MAX 0.60       // ... up to this much white at level 15 (M66: 0.38). higher: a whiter core
#define VF_TOP_GLOW_ALPHA 0.30 // added to the glow's strength at level 15 (M66: 0). higher: a brighter glow
#define VF_TOP_GLOW_REACH 5.0  // added to the glow's radius of 11 at level 15 (M66: 0). higher: a larger glow

typedef struct {
    int rings;
    int rot;       // 0-3 (x 90 degrees clockwise)
    double s;      // device pixels per unit
    double ox, oy; // origin in device pixels
} varc_flat_geom_t;

// the colours (0-255 each): the lit colour of the leds and the colour of the box. the knob and the button are derived from the box colour
extern void varc_flat_set_colours(int led_r, int led_g, int led_b, int box_r, int box_g, int box_b);
// the colour the knob gets from a box colour (a lighter tone), for the tests and the menu
extern void varc_flat_knob_colour(int box_r, int box_g, int box_b, int *r, int *g, int *b);
// MIDI MAP learn: the ring to mark (0 to 3), -1 none
extern void varc_flat_set_lit(int ring);

// the window's size in units for rings turned rot x 90 degrees
extern void varc_flat_units(int rings, int rot, int *w, int *h);
extern void varc_flat_geom(int w, int h, int rings, int rot, varc_flat_geom_t *g);

// the ring under device pixel x/y, -1 if none
extern int varc_flat_hit(const varc_flat_geom_t *g, double x, double y);
// M60: the box (the rounded rectangle) in device pixels
extern void varc_flat_box(const varc_flat_geom_t *g, double *x, double *y, double *w, double *h);
// M60: the distance from the key button's centre to the two box edges beside it and to ring 1 (in units), and the three gaps, for the layout test
extern double varc_flat_btn_inset(void);
// 1 when the key button is under x/y
extern int varc_flat_hit_button(const varc_flat_geom_t *g, double x, double y);
// 1 when the ROT button is under x/y
extern int varc_flat_hit_rot(const varc_flat_geom_t *g, double x, double y);
// centre of ring n in device pixels, for turning a knob by dragging round it
extern void varc_flat_center(const varc_flat_geom_t *g, int n, double *x, double *y);
// centre of the key button in device pixels
extern void varc_flat_button_center(const varc_flat_geom_t *g, double *x, double *y);
extern void varc_flat_rot_center(const varc_flat_geom_t *g, double *x, double *y);
// where led i of a ring is, as an angle in radians (0 = right, clockwise) on the screen: led 0 at the top of an unturned window
extern double varc_flat_led_angle(const varc_flat_geom_t *g, int i);

// angle[n]: how far knob n has turned, in turns (the dot on the knob); pressed: bit n = the ring's push held; key_down: the key button is down (held or latched)
extern void varc_flat_draw(cairo_t *cr, const varc_flat_geom_t *g, int w, int h, const uint8_t ring[VARC_RINGS][VARC_LEDS], int intensity, const double angle[VARC_RINGS], int pressed,
                           int key_down);

#ifdef __cplusplus
}
#endif
