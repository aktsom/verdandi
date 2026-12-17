/*
 * sdl_bridge.h
 *
 * cocoa only allows windows and the event pump on the main thread, but matron draws from
 * its own thread. on macOS the main thread runs sdl_bridge_run(); matron asks it to create
 * the window and to present frames, and it turns window input into key/enc events.
 */

#pragma once

#include <SDL2/SDL.h>

#ifdef __cplusplus
extern "C" {
#endif

// main thread only
extern void sdl_bridge_init(void);
extern void sdl_bridge_run(void); // does not return; window close quits matron

// any thread; blocks until the main thread has done the work
extern SDL_Window *sdl_bridge_create_window(const char *title, int w, int h);
extern void sdl_bridge_present(SDL_Window *window, SDL_Surface *src);
extern void sdl_bridge_destroy_window(SDL_Window *window);

// any thread, does not block: a key (value 0/1) or enc (value = delta) event reached
// norns; the window moves the control to match
#define SDL_BRIDGE_SHOW_KEY 1
#define SDL_BRIDGE_SHOW_ENC 2
#define SDL_BRIDGE_SHOW_PAGE 3 // n = menu page 1-4, 0 = script
#define SDL_BRIDGE_SHOW_MIC 4  // n = what the input hears: SKIN_INPUT_* (0 off, 1 mic, 2 system, 3 app)
#ifdef NORNS_LINUX_DESKTOP
#define SDL_BRIDGE_SHOW_MIDIMAP_ARM 6   // MIDI MAP: n = 1 while a pick or a listen is open
#define SDL_BRIDGE_SHOW_MIDIMAP_RING 7  // n = 0 off, 1 pick (the six controls in turn), 2 listen; value = the control (SKIN_K1..SKIN_E3)
#define SDL_BRIDGE_SHOW_MIDIMAP_PHASE 8 // the blink (internal)
#define SDL_BRIDGE_SHOW_ARC_TURN 9      // n = ring 1-4, value = ticks: the virtual arc turns (docs/port/arc-plan.md)
#define SDL_BRIDGE_SHOW_ACTION 10       // n = the index of a window action (window_actions.h): the main thread does what a click on its button does
#define SDL_BRIDGE_SHOW_ACTION_FLASH 11 // n = the control that was flashed: its press ends (internal)
#endif
#ifdef NORNS_LINUX_DESKTOP
#define SDL_BRIDGE_SHOW_PIN_REPORT 15 // CI only: n = a number to find the line again (Windows and Linux)
#define SDL_BRIDGE_SHOW_WINDOWS_RESET 21 // M66 (Linux and Windows): the grid and arc windows go back to the automatic place (THEME > RESET WINDOWS)
#define SDL_BRIDGE_SHOW_PANE_TEST 22 // M66, CI only: n = op * 2^24 + token, value = packed x, y (see pane_test in sdl_bridge.cc)
#define SDL_BRIDGE_SHOW_WINDOW_TEST 16 // CI only: n = what to do to the main window (minimize, hide, restore, cover; see window_test in sdl_bridge.cc)
#endif
#ifdef NORNS_WINDOWS
#define SDL_BRIDGE_SHOW_ARC_TEST 13 // CI only: n = what * 16 + ring, value (see arc_test in sdl_bridge.cc)
#define SDL_BRIDGE_SHOW_GRID_TEST 17 // CI only: n = what * 4096 + c * 256 + r * 16 + (value and 15), value = value / 16 (see grid_test in sdl_bridge.cc)
#endif
#define SDL_BRIDGE_SHOW_ENC_DRAW 12 // (internal) the timer of the throttled knob redraw (platform/common/redraw_throttle.h)
#define SDL_BRIDGE_SHOW_ARC_DRAW 14 // (internal, Linux and Windows) the same for the arc window
#define SDL_BRIDGE_SHOW_ARC_TOUCH 18 // M60 (Linux and Windows): n = ring 1-4, value = 1 the touch of its encoder begins (the trail stops), 0 it ends (the trail starts if it moves)
#define SDL_BRIDGE_SHOW_ARC_TRAIL_STOP 19 // M62 (Linux and Windows): every wheel trail stops (a script is loaded or unloaded)
#define SDL_BRIDGE_SHOW_ARC_KEY 20 // M62 (Linux and Windows): value = ARC_MAP_UP 0, ARC_MAP_DOWN 1 or ARC_MAP_TOGGLE 2 (platform/linux/arc_button.h): the mapped MIDI button of the arc's round key (MIDI MAP > ARC KEY)
#define SDL_BRIDGE_SHOW_OUT 5  // n = the output level's place on its scale x 1000, value = muted
extern void sdl_bridge_show_control(int kind, int n, int value);

// any thread, does not block: open or close a virtual device window
#define SDL_BRIDGE_GRID 1
#define SDL_BRIDGE_ARC 2
#define SDL_BRIDGE_KEYS 3
extern void sdl_bridge_toggle_window(int which);
#ifdef NORNS_LINUX_DESKTOP
#include "../common/vgrid_features.h" // VGRID_SWITCH (M50)
#endif
#ifdef VGRID_SWITCH
// M43, tests only (VERDANDI_TEST_HOOKS=1): a second grid that is listed like a real one; its key, its LEDs
extern int sdl_bridge_test_fake_grid(int on);
extern void sdl_bridge_test_fake_grid_key(int x, int y, int down);
extern int sdl_bridge_test_fake_grid_leds(char *out, size_t n);
extern int sdl_bridge_test_vgrid_leds(char *out, size_t n);
#endif

// any thread, does not block: what norns' input hears besides the Mac's own input (the MIC
// button, lua/core/menu.lua): "system" (every other app), an app's bundle id, or NULL. label:
// the note on the device ("input: <label>"), NULL for none. lua hears back through
// _norns.input_ended() when it stops on its own
extern void sdl_bridge_app_input(const char *target, const char *label);

// any thread, does not block: the Finder's open panel for a script's file (lua's fileselect),
// starting in dir. the choice comes back as _norns.file_chosen(path), audio from outside dust
// linked into dust/audio/mac first; files dropped on the window come as _norns.file_dropped.
// again while it is open: it goes to dir. close: it goes away
extern void sdl_bridge_choose_file(const char *dir);
extern void sdl_bridge_choose_file_close(void);
#ifdef NORNS_LINUX_DESKTOP
// any thread, does not block: the folder chooser for SYSTEM > EXT FOLDERS (Windows: the folder window; Linux, since M27: platform/linux/file_picker.cc, the portal, zenity or kdialog); the choice comes back as _norns.ext_folder_chosen(path), "" when cancelled
extern void sdl_bridge_pick_folder(void);
// test hook: posts a drop of path on the window (registered in lua only with VERDANDI_TEST_HOOKS set)
extern void sdl_bridge_test_drop(const char *path);
#endif

// any thread, does not block: a note that stays on the device screen until cleared with "" (Linux:
// audio problems). other messages show over it for a few seconds
extern void sdl_bridge_set_warning(const char *text);

#ifdef NORNS_LINUX_DESKTOP
// any thread, does not block: the look of the screen (SYSTEM > UI): brightness 0.1-1, the tint colour and the gamma of the grey correction (ui_look.h)
extern void sdl_bridge_set_screen_look(double brightness, int r, int g, int b, double gamma);
// any thread, does not block: the tick of "Open the file dialog when a script loads a file" in the window's menu (lua reads ui.conf and says what it holds)
extern void sdl_bridge_set_file_dialog(int on);
// any thread, does not block: the look of the box (SYSTEM > BOX, docs/port/box-style-plan.md): style 0 aluminium / 1 pixel, the five colours as "RRGGBB", and whether the page buttons are shown, and the pixel look (0 PIXEL, 1 RETRO, 2 8-BIT, 3 16-BIT: docs/port/retro-look-plan.md)
extern void sdl_bridge_set_box_look(int style, const char *box, const char *keys, const char *encoders, const char *buttons, const char *font, int show_buttons, int pixel_look);
// any thread, does not block: the system clipboard (docs/port/colour-picker-plan.md). set: the text goes to the clipboard; request: the window reads it (at most 64 characters, see clip_text.h)
// and answers later with _norns.clipboard_text(text, status) through the event queue
extern void sdl_bridge_clipboard_set(const char *text);
extern void sdl_bridge_clipboard_request(void);
// any thread, does not block: a short message on the box (the toast beside E1), for a few seconds
extern void sdl_bridge_toast(const char *text);
// any thread, does not block: MIDI MAP (docs/port/midi-map-plan.md). arm: 1 while a pick or a listen is open (a click on E1-E3 / K1-K3 is reported to lua as _norns.midimap_pick("e" or "k", n), "x" for a click elsewhere, instead of pressing
// or turning); show: the window lights the controls: state 0 off, 1 pick, 2 listen the control (SKIN_K1..SKIN_E3 = 1..6)
// any thread, does not block: turn a ring of the virtual arc window by ticks (the same path as the mouse); 1 if the window is open and the turn was handed over, 0 if it is closed
extern int sdl_bridge_arc_turn(int n, int ticks);
#ifdef NORNS_WINDOWS
// CI only, any thread: drive the arc window like a mouse (wheel, drag, ring press) and save its picture; 0 unless VERDANDI_TEST_HOOKS=1 and the window is open
extern int sdl_bridge_arc_test(int what, int ring, int value);
// CI only, any thread: drive the virtual grid window like a mouse (a key with the left or right button, a size button) and save its picture; 0 unless VERDANDI_TEST_HOOKS=1 and the window is open
extern int sdl_bridge_grid_test(int what, int c, int r, int value);
#endif
#ifdef NORNS_LINUX_DESKTOP
// CI only, any thread: log what SDL (and Windows) say about the always-on-top state of every window (0 unless VERDANDI_TEST_HOOKS=1)
extern int sdl_bridge_pin_report(int token);
#ifdef VERDANDI_COMPANION
extern int sdl_bridge_pin_get(void); // P2d: the window's PIN (the plug-in keeps it in the project)
#endif
// CI only, any thread (M28): put the main window in a state the PIN press must notice: 1 minimize, 2 hide, 3 show and restore, 4 cover it with a window of our own, 5 take the cover away (0 unless VERDANDI_TEST_HOOKS=1)
extern int sdl_bridge_window_test(int op);
#endif
// any thread: the ramp setting of the arc keys in the arc window (the keys of the norns window are lua's)
extern void sdl_bridge_arc_keys_ramp(int ramp);
// how a left-button drag turns a ring of the arc window: ARC_DRAG_UPDOWN (1) or ARC_DRAG_CIRCLE (0), platform/linux/arc_input.h (Linux and Windows)
extern void sdl_bridge_arc_drag_config(int updown);
// any thread: ARC TRAIL (M62): the number, 0 (off), 1 to 63, 64 (no friction), and the time constant of that number in microseconds (core/midimap_settings.lua owns the scale); platform/linux/arc_trail.h (Linux and Windows)
extern void sdl_bridge_arc_trail_config(int step, int tau_us);
// M62: every wheel trail stops (a script is loaded or unloaded: a trail with no friction must not run on into another script); 0 if the arc window is not open
extern int sdl_bridge_arc_trail_stop(void);
// M62: the mapped MIDI button of the arc's round key: op 0 up, 1 down, 2 toggle (platform/linux/arc_button.h); 0 if the arc window is not open
extern int sdl_bridge_arc_key(int op);
// M60: a controller's touch of an encoder that drives ring n (1-4) begins (down 1) or ends (down 0): the trail of a let-go encoder (any thread; 0 if the arc window is not open)
extern int sdl_bridge_arc_touch(int n, int down);
// any thread (M59): the lit colour of the arc window's LEDs and the colour of its box, each r, g, b 0-255 (SYSTEM > LOOK: ARC LEDS, ARC BOX); nothing on the Mac
extern void sdl_bridge_arc_look(int led_r, int led_g, int led_b, int box_r, int box_g, int box_b);
// M66: GRID LEDS and GRID (Linux and Windows; the Mac does nothing)
extern void sdl_bridge_grid_look(int led_r, int led_g, int led_b, int plate_r, int plate_g, int plate_b);
// M66: RESET WINDOWS (Linux and Windows; the Mac does nothing): the grid and arc windows go back to the automatic place
extern void sdl_bridge_windows_reset(void);
// M66, CI only (VERDANDI_TEST_HOOKS=1): op 1 / 2 the owner drags the grid / arc window to x, y; 3 report (token); 4 / 5 toggle the grid / arc window. 1 if sent
extern int sdl_bridge_pane_test(int op, int x, int y, int token);
// any thread: a text entry is open (1) or not (0): the arc window takes no key while it is
extern void sdl_bridge_arc_keys_block(int blocked);
// any thread, does not block: a MIDI action (MIDI MAP, docs/port/midi-actions-plan.md): the name is one of the 14 of window_actions.h; 1 if it was handed to the window, 0 for any other name
extern int sdl_bridge_window_action(const char *name);
// any thread: the tick of "MIDI actions enabled" in the window's menu
extern void sdl_bridge_set_midi_actions(int on);
extern void sdl_bridge_midimap_arm(int armed);
extern void sdl_bridge_midimap_show(int state, int control);
#endif

#ifdef __cplusplus
}
#endif
