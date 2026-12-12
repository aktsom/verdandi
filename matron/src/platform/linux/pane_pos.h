/*
 * pane_pos.h (M66): where the virtual grid and arc windows were left. pure C, no SDL: linux/tests/pane_pos_test.c. Windows and Linux.
 *
 * each window has its own file in the norns home (grid-window.conf, arc-window.conf: ws_t of platform/windows/win_state.h, with the position only). a window that was never moved has no file and keeps the
 * automatic place (extras_layout); once the owner has moved it, the saved place wins. a saved place that no screen shows (another monitor, another resolution) is moved back onto a screen.
 */
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    int x, y, w, h; // a screen's usable area, pixels
} pp_screen_t;

// the place (content rectangle x, y, w, h; the title bar of height t is above y) is on a screen if at least 40 x 40 pixels of it are on one and the title bar is not above the screen. returns 1 if it is.
extern int pp_visible(int x, int y, int w, int h, int t, const pp_screen_t *screens, int n);

// the place fitted to the screens: if it is visible it is returned as it is (0); else it is moved the shortest way onto the screen it overlaps most (or the nearest one), the whole window inside if it fits, else its
// top left corner at the screen's (1). n = 0 changes nothing (0).
extern int pp_fit(int *x, int *y, int w, int h, int t, const pp_screen_t *screens, int n);

// M68: the size a device window opens at. the owner's saved size (saved_w x saved_h, made when the window had the layout units saved_uw x saved_uh) for a window of the units uw x uh: the same shape gives the
// saved size as it is; another shape (ROT, the key count) gets the owner's scale (the smaller of saved_w / saved_uw and saved_h / saved_uh) applied to the new units. the result is kept on the screen
// (usable area of s, the title bar of height t above the content) and never under uw / 3 x uh / 3 (the window's minimum), keeping its shape. returns 0 when nothing is saved (saved_w, saved_h or the units
// are 0): *w and *h are then not touched.
extern int pp_size(int saved_w, int saved_h, int saved_uw, int saved_uh, int uw, int uh, int t, const pp_screen_t *s, int *w, int *h);

// the index of the screen a window whose top left corner is (x, y) opens on: the one that holds the point, else the nearest. -1 when n = 0.
extern int pp_screen_of(int x, int y, const pp_screen_t *screens, int n);

#ifdef __cplusplus
}
#endif
