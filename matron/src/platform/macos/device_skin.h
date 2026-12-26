/*
 * device_skin.h
 *
 * the norns window drawn as the device: the aluminium box seen from the top, the oled
 * behind its bezel, K1-K3 and E1-E3 where they sit on a standard norns. pure cairo, no
 * SDL, so the drawing can be rendered to png and checked without a window
 * (macos/tests/device_skin_test.c).
 *
 * layout units: the box is SKIN_W x SKIN_H units, positions taken from the monome
 * "standard norns" legend. everything is drawn in device pixels through skin_geom_t.
 * NORNS_LINUX_DESKTOP (the Linux build) selects another layout table (device_skin.c): no OUT fader, MUTE in the top row, bigger
 * keys and encoders, a bigger screen, no K/E text. without it the layout is the one of the Mac app.
 */

#pragma once

// the label of the KEYS slot of the button row: the virtual keyboard is not built on Windows, its button is PIN (always on top; docs/port/phase-m16.md)
/* Windows and Linux (M25): the slot of the virtual keyboard is PIN (always on top); the Mac keeps KEYS. VERDANDI_KEYS_BUTTON (set by linux/tests/box_c_test.sh only) brings the old label back, so that the golden
 * pictures of the box styles still prove that nothing else in the picture changed */
#if defined(NORNS_LINUX_DESKTOP) && !defined(VERDANDI_KEYS_BUTTON)
#define KEYS_LABEL "PIN"
#else
#define KEYS_LABEL "KEYS"
#endif

#include <cairo.h>
#ifdef NORNS_LINUX_DESKTOP
#include "../linux/toast_fit.h"
#endif

#ifdef __cplusplus
extern "C" {
#endif

#define SKIN_W 960
#define SKIN_H 630
#define SKIN_MARGIN 16

// controls: 1-3 = K1-K3, 4-6 = E1-E3, then the button row along the top (not on the
// device): the menu pages MIX TAPE HOME PARAMS, MIC (input on/off), the virtual device
// windows GRID ARC KEYS, then MAIDEN, MANUAL
enum {
    SKIN_NONE = 0,
    SKIN_K1 = 1,
    SKIN_K3 = 3,
    SKIN_E1 = 4,
    SKIN_E3 = 6,
    SKIN_PAGE1 = 7,
    SKIN_PAGE4 = 10,
    SKIN_MIC = 11,
    SKIN_GRID = 12,
    SKIN_ARC = 13,
    SKIN_KEYS = 14,
    SKIN_MAIDEN = 15,
    SKIN_MANUAL = 16,
#ifdef NORNS_LINUX_DESKTOP
    // the Linux window has no OUT fader: MUTE is the 11th button of the top row, id SKIN_PAGE1 + 10. the Mac values below are not changed
    SKIN_MUTE = 17, // the last button of the top row: output off and back
#else
    SKIN_FADER = 17, // the OUT fader right of E3 (not on the device): norns' output level
    SKIN_MUTE = 18,  // under it: output off and back
#endif
};

// P2y: the plug-in's window has no MIC / SYS / OFF button (the host owns the sound card; the input comes from the host's sidechain). skin_hide_input(1) makes the skins leave that button out of the drawing and out of the hit-testing; the
// default is 0 (the standalone, the Mac and Linux are not changed). Only matron/src/platform/macos/sdl_bridge.cc calls it, and only when built as the companion (VERDANDI_COMPANION).
extern void skin_hide_input(int hidden);
extern int skin_control_hidden(int id);

// the MIC button: what reaches norns' input. lit unless OFF
enum {
    SKIN_INPUT_OFF = 0,
    SKIN_INPUT_MIC = 1,    // the Mac's microphone or the interface
    SKIN_INPUT_SYSTEM = 2, // every other app's sound
    SKIN_INPUT_APP = 3,    // one app's sound
};

typedef struct {
    int key_down[3];   // K1-K3 held
    int enc_ticks[3];  // E1-E3 turned so far, sets the knob angle
    int hover;         // control under the mouse, SKIN_NONE if none
    int page;          // menu page shown (1-4: MIX TAPE HOME PARAMS), 0 = script
    int grid_open;     // virtual grid window open
    int arc_open;      // virtual arc window open
    int keys_open;     // virtual keyboard window open
    int input;         // SKIN_INPUT_*: what norns' input hears (the MIC button)
    int button_down;   // button held by the mouse, SKIN_NONE if none
    int recording;     // a gif of the screen is being recorded
    const char *toast; // a short message on the box (import, screenshot), NULL for none
    double out_level;  // the OUT fader, 0-1 (the output level's place on its scale)
    int out_muted;     // MUTE is on
#ifdef NORNS_LINUX_DESKTOP
    int screen_out; // the screen is in its own window: the placeholder shows where it was (no control of the box changes)
#endif
} skin_state_t;

typedef struct {
    int w, h;                    // canvas in device pixels
    double s;                    // device pixels per layout unit
    double ox, oy;               // box origin in device pixels
    int oled_x, oled_y, oled_px; // oled position and pixel size (integer: crisp pixels)
#ifdef NORNS_LINUX_DESKTOP
    // the Linux screen scales with the window (ui-plan.md 1.9, option A): its rectangle in device pixels, always 2:1, on whole pixels.
    // oled_px is then only the nearest whole multiple (at least 1)
    int oled_w, oled_h;
#endif
} skin_geom_t;

// fit the box (plus margin) into a w x h canvas
extern void skin_geom(int w, int h, skin_geom_t *g);

// control under device pixel x/y, SKIN_NONE if none
extern int skin_hit(const skin_geom_t *g, double x, double y);

// centre of the encoder nearest to device pixel x/y: 1-3
extern int skin_nearest_enc(const skin_geom_t *g, double x, double y);

#ifndef NORNS_LINUX_DESKTOP
// the OUT fader's value (0-1) for the pointer at device pixel height y
extern double skin_fader_value(const skin_geom_t *g, double y);
#endif

#ifdef NORNS_LINUX_DESKTOP
// the look of the box (docs/port/box-style-plan.md): the style (the shape language) and the five colours, hex "RRGGBB" or "RGB"; NULL or an invalid colour = that part's default. a colour
// that is not the default tints the aluminium style (box_palette.c) and is the palette of the pixel style; with all five at their defaults the aluminium drawing is the original
enum { SKIN_STYLE_ALUMINIUM = 0, SKIN_STYLE_PIXEL = 1 };
extern void skin_set_look(int style, const char *box, const char *keys, const char *encoders, const char *buttons, const char *font);

// the aluminium style's toast, as it is drawn (layout units): the lines it wraps into (at most TOAST_MAX_LINES), the pill's rectangle. docs/port/KNOWN-ISSUES.md 33
typedef struct {
    toast_lines_t lines;
    double x, y, w, h; // the pill
    double line_h;     // distance between the lines
    double dot;        // room for the recording dot
} skin_toast_t;
// scale: device pixels per layout unit the pill is drawn at (cairo's glyph advances follow it); 0 or 1 for the unscaled layout
extern void skin_toast_layout(const char *text, int recording, double scale, skin_toast_t *out);
extern int skin_look_style(void);
// the pixel look of the pixel style (docs/port/retro-look-plan.md): 0 PIXEL, 1 RETRO, 2 8-BIT, 3 16-BIT; PIXEL is the look of the box styles step and never changes. the colours work with every look
extern void skin_set_pixel_look(int look);
// the page buttons shown or hidden (the right-click item): hidden, they are not drawn and have no hit area, except the MUTE chip while muted (skin_note_muted: draw_controls does it by itself)
extern void skin_set_buttons_shown(int shown);
// while the window is being resized the screen picture and the pixel box are placed with the cheap filter; set it false when the size settles and draw once more (the quality frame)
extern void skin_set_fast(int fast);
extern int skin_buttons_shown(void);
extern void skin_note_muted(int muted);
// the bezel (the recess the screen sits in) under device pixel x/y: where the placeholder is
extern int skin_in_bezel(const skin_geom_t *g, double x, double y);
// the screen's place while the screen is in its own window: a dark rectangle with one plain sentence
extern void skin_draw_placeholder(cairo_t *cr, const skin_geom_t *g, int hover);
#endif

// the oled pixel (0-127, 0-63) under device pixel x/y; false if it is not on the oled
extern int skin_oled_pixel(const skin_geom_t *g, double x, double y, int *ox, int *oy);

// background, box, bezel and labels: everything that only changes with the size
extern void skin_draw_static(cairo_t *cr, const skin_geom_t *g);

// keys and knobs
extern void skin_draw_controls(cairo_t *cr, const skin_geom_t *g, const skin_state_t *st);

// the oled frame: oled is a 128x64 image surface
extern void skin_draw_oled(cairo_t *cr, const skin_geom_t *g, cairo_surface_t *oled);

#ifdef __cplusplus
}
#endif
