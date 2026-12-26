/*
 * sdl_bridge.cc
 *
 * main-thread side of the macOS screen/input path (see sdl_bridge.h).
 *
 * the window shows the device (device_skin.h): the oled behind its bezel and K1-K3 /
 * E1-E3 where they sit on a standard norns. click a key to press it (held while the
 * button is held); drag a knob up/right or down/left, or use the wheel over it, to turn
 * it. the wheel elsewhere turns the nearest knob. keys and knobs show what norns
 * receives, whatever sent it (mouse, keyboard, midi mapping): matron reports every
 * key/enc event back through sdl_bridge_show_control().
 *
 * the button row above the device opens the menu pages, maiden, the manual and three
 * virtual devices, each in a window of its own:
 *  - GRID: libmonome sees a usb grid (vgrid_device.h), 64, 128 or 256 (the switch under
 *    it; the choice is kept in ~/.vgrid-size). click a key to press it, drag across keys to
 *    play them in turn, right-click (or ctrl-click) to latch a key down, for chords.
 *  - ARC: libmonome sees an arc with 4 rings. drag round a knob (or use the wheel over it)
 *    to turn it, right-click to push it.
 *  - KEYS: a two octave keyboard that norns sees as the midi device "Verdandi keys" (other
 *    apps see it too). click a key, higher up for softer; with the window in front the
 *    computer keyboard plays it (vkeys_skin.h).
 * the open windows are laid out round the norns window, as large as the screen allows;
 * when the last one closes, the norns window goes back.
 *
 * files dropped on any window go into dust (dust_import.h): audio is linked, or copied with
 * option held; scripts are copied. the menu bar (mac_menu.h)
 * imports, shows dust and the tape folder, and saves the screen as a png or records it
 * as a gif, to the desktop.
 *
 * keyboard: plain keys go to norns as the usb keyboard, where lua/core/keyboard.lua turns
 * 1 2 3 / QW AS ZX into K1-3 / E1-3 when nothing else wants them. window_keys.h adds the
 * overrides for scripts that use the keyboard: Option + those keys, and Option+Esc to force
 * them without Option. the computer keyboard is not mapped to keys/encs: while the
 * window has focus it is the norns usb keyboard (virtual hid device, linux key codes), as
 * on hardware.
 */

#include <cairo.h>
#ifdef NORNS_LINUX_DESKTOP
#include "ui_look.h"
#include "platform/linux/arc_keys.h"
#include "platform/linux/extras_layout.h"
#include "platform/linux/screen_window.h"
#include "platform/linux/window_actions.h"
#ifdef NORNS_WINDOWS
#include "platform/windows/present_coalesce.h"
#endif
#endif
#ifdef NORNS_LINUX_DESKTOP
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#endif
#include <math.h>
#include <pthread.h>
#include <pwd.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifdef __APPLE__
#include <dispatch/dispatch.h>
#include <removefile.h>
#else
#include <ftw.h>

#include <condition_variable>
#include <mutex>
#endif

#include <deque>
#include <string>
#include <vector>

#include "event_custom.h"
#include "event_types.h"
#include "events.h"

#include "../common/display_name.h"
#include "app_audio.h"
#include "device.h"
#include "device_list.h"
#ifdef __APPLE__
#include "device_runloop.h"
#endif
#include "device_skin.h"
#ifdef NORNS_LINUX_DESKTOP
#include "platform/linux/clip_text.h"
#endif
#include "dust_import.h"
#ifdef NORNS_LINUX_DESKTOP
#include "platform/windows/capture_dir.h" // (pure: where screenshots and GIFs go: <Pictures>/Verdandi; Windows and, since M25, Linux)
#endif
#ifdef NORNS_WINDOWS
#include "platform/windows/win_messages.h"
#include "platform/windows/win_paths.h"
#endif
#ifdef NORNS_LINUX_DESKTOP
#include "platform/linux/file_picker.h" // the folder chooser of SYSTEM > EXT FOLDERS (Windows and, since M27, Linux)
#endif
#include "gif_writer.h"
#ifdef NORNS_LINUX_DESKTOP
#include "platform/common/ext_drop.h"
#endif
#include "platform/common/desktop_shell.h"
#include "platform/common/key_names.h"
#include "platform/common/look_latest.h"
#include "platform/common/redraw_throttle.h"
#include "product.h"
#include "sdl_bridge.h"
#include "varc_skin.h"
#ifdef NORNS_LINUX_DESKTOP
#include "../linux/arc_button.h" // M59: the key button of the arc window
#include "../linux/varc_flat.h" // M59: the flat arc window of Linux and Windows (the Mac keeps varc_skin.c)
#endif
#include "platform/linux/arc_input.h"
#ifdef NORNS_LINUX_DESKTOP
#include "platform/linux/arc_trail.h" // M58: the trailing wheel (ARC TRAIL)
#include "platform/common/pin_state.h" // PIN (always on top): Windows since 0.10.7, Linux since M25: the KEYS button's slot
#endif
#ifdef NORNS_WINDOWS
extern "C" int pin_native_topmost(SDL_Window *w);
#endif
#include "vgrid_device.h"
#ifdef VERDANDI_COMPANION
#include "platform/windows/companion/comp_devices.h"
#endif
#ifdef VGRID_SHARE
#include "platform/windows/osc_front/osc_front.h" // M57: SHARE GRID / SHARE ARC
#include "platform/windows/osc_front/osc_front_win.h"
#endif
#include "vgrid_skin.h"
#ifdef VGRID_WINDOW
#include "../linux/vgrid_view.h"
#endif
#include "vkeys_skin.h"
#include "window_keys.h"

typedef enum {
    BRIDGE_CREATE_WINDOW,
    BRIDGE_PRESENT,
    BRIDGE_DESTROY_WINDOW,
} bridge_op_t;

typedef struct {
    bridge_op_t op;
    const char *title;
    int w, h;
    SDL_Window *window;
    SDL_Surface *src;
#ifdef __APPLE__
    dispatch_semaphore_t done;
#else
    std::mutex *done_lock;
    std::condition_variable *done_cv;
    bool *done_flag;
#endif
} bridge_req_t;

// the caller waits on the main thread's answer (bridge_call)
#ifdef __APPLE__
static void bridge_wait_init(bridge_req_t *req) {
    req->done = dispatch_semaphore_create(0);
}
static void bridge_wait(bridge_req_t *req) {
    dispatch_semaphore_wait(req->done, DISPATCH_TIME_FOREVER);
}
static void bridge_signal(bridge_req_t *req) {
    dispatch_semaphore_signal(req->done);
}
static void bridge_wait_free(bridge_req_t *req) {
    dispatch_release(req->done);
}
#else
static void bridge_wait_init(bridge_req_t *req) {
    req->done_lock = new std::mutex();
    req->done_cv = new std::condition_variable();
    req->done_flag = new bool(false);
}
static void bridge_wait(bridge_req_t *req) {
    std::unique_lock<std::mutex> lk(*req->done_lock);
    req->done_cv->wait(lk, [req] { return *req->done_flag; });
}
static void bridge_signal(bridge_req_t *req) {
    // the waiter frees all three after it wakes: stay under the lock until notified
    std::lock_guard<std::mutex> lk(*req->done_lock);
    *req->done_flag = true;
    req->done_cv->notify_all();
}
static void bridge_wait_free(bridge_req_t *req) {
    delete req->done_flag;
    delete req->done_cv;
    delete req->done_lock;
}
#endif

static Uint32 bridge_event_type = (Uint32)-1;
static Uint32 show_event_type = (Uint32)-1;
static Uint32 device_event_type = (Uint32)-1;
static Uint32 toast_event_type = (Uint32)-1;
static pthread_t main_thread;

// device_event_type codes
enum {
    DEV_GRID_LEDS = 0,
    DEV_TOGGLE = 1,
    DEV_ARC_LEDS = 2,
    DEV_APP_INPUT = 3,   // data1 target, data2 label (strdup, "" for none)
    DEV_INPUT_CHECK = 4, // data1 = which select it checks
    DEV_CHOOSE = 5,      // data1 folder (strdup)
    DEV_CHOOSE_CLOSE = 6,
#ifdef NORNS_LINUX_DESKTOP
    DEV_RAISE = 7, // a second start of the launcher asks for the window (raise_poll)
#endif
#ifdef VERDANDI_COMPANION
    DEV_COMPANION_SHOW = 9, // P2h: the plug-in's button counted: show or hide the norns window
#endif
#ifdef NORNS_WINDOWS
    DEV_TEST_DROP = 8, // tests only (VERDANDI_TEST_HOOKS): data1 = the dropped path (strdup): the test's drop reaches the window's handler without SDL's own drop event (M48, below)
#endif
};

//--- drawing (main thread only)

static SDL_Window *the_window = NULL;
static skin_state_t skin = {};
#ifdef NORNS_LINUX_DESKTOP
// MIDI MAP (docs/port/midi-map-plan.md): armed while a pick or a listen is open (a click on E1-E3 / K1-K3 is then reported to lua, not pressed or turned); the state lights the controls: 1 = pick, the six in turn,
// 2 = listen, the control being learned blinks. main thread only (events from lua come through handle_show)
static int midimap_armed = 0, midimap_state = 0, midimap_control = 0;
static unsigned midimap_phase = 0;
static volatile unsigned midimap_gen = 0;
// the virtual arc (docs/port/arc-plan.md): open or not (read from any thread, written on the main thread), the ramp setting of the arc keys, the arc keys held in its window
static volatile int arc_open_flag = 0;
static volatile int arc_keys_ramp = 0;
static int arc_key_down[8];
static int arc_key_repeats[8];
#endif
#ifdef NORNS_LINUX_DESKTOP
// what a click on the placeholder (the dark panel where the screen was while it is in its own window) answers: not a control of the box, only a click target
static const int HIT_PLACEHOLDER = 99;
#endif
static skin_geom_t geom = {};
// the last oled frame, kept so the window can be redrawn without matron
static cairo_surface_t *oled = NULL;
#ifdef NORNS_LINUX_DESKTOP
// the look of the screen (SYSTEM > UI, ui_look.h): oled is the raw grey image, oled_view the colours that the window, the screenshot and the gif show.
// at white, brightness 1 and greys 1.0 oled_view stays NULL and oled is used as it is
static cairo_surface_t *oled_view = NULL;
static uint8_t look_lut[3][256];
static double look_brightness = 1.0, look_gamma = 0.5;
static int look_rgb[3] = {255, 255, 255};
static bool look_identity = false; // before the first setting arrives the default look (greys 0.5) is not applied: the first frame of the boot is as it was
static bool look_set = false;
#endif
static int have_frame = 0;
// the device without the oled, at the current size
static cairo_surface_t *static_layer = NULL;
// what goes to the window
static cairo_surface_t *canvas = NULL;
static SDL_Surface *canvas_sdl = NULL;

static void free_layers(void) {
    if (canvas_sdl != NULL) {
        SDL_FreeSurface(canvas_sdl);
        canvas_sdl = NULL;
    }
    if (canvas != NULL) {
        cairo_surface_destroy(canvas);
        canvas = NULL;
    }
    if (static_layer != NULL) {
        cairo_surface_destroy(static_layer);
        static_layer = NULL;
    }
}

// (re)build the layers for a w x h pixel window surface; false if out of memory
static bool ensure_layers(int w, int h) {
    if (canvas != NULL && geom.w == w && geom.h == h) {
        return true;
    }
    free_layers();
    skin_geom(w, h, &geom);
    static_layer = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
    canvas = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
    if (cairo_surface_status(static_layer) != CAIRO_STATUS_SUCCESS ||
        cairo_surface_status(canvas) != CAIRO_STATUS_SUCCESS) {
        free_layers();
        return false;
    }
    cairo_t *cr = cairo_create(static_layer);
    skin_draw_static(cr, &geom);
    cairo_destroy(cr);
    // cairo RGB24 is native-endian xRGB, which is SDL's RGB888
    cairo_surface_flush(canvas);
    canvas_sdl = SDL_CreateRGBSurfaceWithFormatFrom(cairo_image_surface_get_data(canvas), w, h, 32,
                                                    cairo_image_surface_get_stride(canvas), SDL_PIXELFORMAT_RGB888);
    if (canvas_sdl == NULL) {
        free_layers();
        return false;
    }
    SDL_SetSurfaceBlendMode(canvas_sdl, SDL_BLENDMODE_NONE);
    return true;
}

#ifdef NORNS_LINUX_DESKTOP
// the screen as the window shows it: the mapped copy, or the raw image at the identity
static cairo_surface_t *oled_shown(void) {
    return look_set && !look_identity && oled_view != NULL ? oled_view : oled;
}

// remake oled_view from oled through the tables
static void make_view(void) {
    if (!look_set || look_identity || oled == NULL) {
        return;
    }
    int w = cairo_image_surface_get_width(oled), h = cairo_image_surface_get_height(oled);
    if (oled_view == NULL || cairo_image_surface_get_width(oled_view) != w || cairo_image_surface_get_height(oled_view) != h) {
        if (oled_view != NULL) {
            cairo_surface_destroy(oled_view);
        }
        oled_view = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w, h);
    }
    cairo_surface_flush(oled);
    cairo_surface_flush(oled_view);
    const uint8_t *src = cairo_image_surface_get_data(oled);
    uint8_t *dst = cairo_image_surface_get_data(oled_view);
    int ss = cairo_image_surface_get_stride(oled), ds = cairo_image_surface_get_stride(oled_view);
    // the screen backend draws in RGB565 (hardware/screen/sdl.cc): the red and blue of a grey are 5 bits, the green 6 bits, so the green is the best
    // grey; and a flat level (grey 17 n) is off by up to 1, so it is snapped back to 17 n (the anti-aliased greys in between pass as they are)
    uint8_t snap[256];
    for (int g = 0; g < 256; g++) {
        int n = (g + 8) / 17, near = n * 17;
        snap[g] = (uint8_t)(abs(g - near) <= 2 && n <= 15 ? near : g);
    }
    for (int y = 0; y < h; y++) {
        const uint32_t *sp = (const uint32_t *)(src + y * ss);
        uint32_t *dp = (uint32_t *)(dst + y * ds);
        for (int x = 0; x < w; x++) {
            unsigned grey = snap[(sp[x] >> 8) & 0xff];
            dp[x] = ((uint32_t)look_lut[0][grey] << 16) | ((uint32_t)look_lut[1][grey] << 8) | look_lut[2][grey];
        }
    }
    cairo_surface_mark_dirty(oled_view);
}

static void gif_palette(uint8_t pal[16][3]) {
    if (!look_set) { // no look was set: the window shows the raw levels
        ui_look_palette(pal, 1.0, 255, 255, 255, 1.0);
        return;
    }
    ui_look_palette(pal, look_brightness, look_rgb[0], look_rgb[1], look_rgb[2], look_gamma);
}
#define OLED_SHOWN() oled_shown()
#else
#define OLED_SHOWN() oled
#endif

static void draw_oled(cairo_t *cr) {
#ifdef NORNS_LINUX_DESKTOP
    // the screen is in its own window (screen_window.h): a placeholder where it was
    if (skin.screen_out) {
        skin_draw_placeholder(cr, &geom, skin.hover == HIT_PLACEHOLDER);
        return;
    }
#endif
    if (have_frame) {
        skin_draw_oled(cr, &geom, OLED_SHOWN());
    }
}

// full: the whole device; otherwise only the oled
#ifdef NORNS_LINUX_DESKTOP
// while the window is being dragged to a new size the box is drawn the quick way; a timer
// brings the crisp picture back when the size has been still for a moment
static bool resize_fast = false;
static unsigned resize_stamp = 0;
#define RESIZE_SETTLE_MS 180

static Uint32 resize_timer_cb(Uint32 interval, void *param) {
    (void)interval;
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = toast_event_type;
    ev.user.code = 5;
    ev.user.data1 = param;
    SDL_PushEvent(&ev);
    return 0;
}

static void resize_begin(void) {
    if (!resize_fast) {
        resize_fast = true;
        skin_set_fast(1);
    }
    resize_stamp++;
    SDL_AddTimer(RESIZE_SETTLE_MS, resize_timer_cb, (void *)(uintptr_t)resize_stamp);
}
#endif

static void redraw(bool full) {
    if (the_window == NULL) {
        return;
    }
#ifdef NORNS_LINUX_DESKTOP
    if (!full && skin.screen_out) {
        return; // the box shows the placeholder: only a full redraw changes anything
    }
#endif
    SDL_Surface *dst = SDL_GetWindowSurface(the_window);
    if (dst == NULL) {
        return;
    }
    bool rebuilt = canvas == NULL || geom.w != dst->w || geom.h != dst->h;
    if (!ensure_layers(dst->w, dst->h)) {
        return;
    }
    if (rebuilt) {
        full = true; // fresh layers are empty: a partial blit would show them (ghost frames)
    }
    // the in-window menu (linux) is over the oled too
    if (shell_menu_is_open()) {
        full = true;
    }
    cairo_t *cr = cairo_create(canvas);
    SDL_Rect r;
    if (full) {
        cairo_set_source_surface(cr, static_layer, 0, 0);
        cairo_paint(cr);
#ifdef NORNS_LINUX_DESKTOP
        if (midimap_state != 0) {
            // the learn lights a control the way the pointer does (every style draws a hovered key or knob lighter)
            skin_state_t lit = skin;
            if (midimap_state == 1) {
                lit.hover = 1 + (int)(midimap_phase % 6);
            } else if ((midimap_phase & 1) == 0 && midimap_control <= SKIN_E3) {
                lit.hover = midimap_control; // (7 to 10 are the arc's rings, lit in its own window)
            }
            skin_draw_controls(cr, &geom, &lit);
        } else {
            skin_draw_controls(cr, &geom, &skin);
        }
#else
        skin_draw_controls(cr, &geom, &skin);
#endif
        draw_oled(cr);
        shell_menu_draw(cr, dst->w, dst->h);
        r = {0, 0, dst->w, dst->h};
    } else {
        draw_oled(cr);
        // the bezel interior, generously
        int pad = (int)(20 * geom.s);
#ifdef NORNS_LINUX_DESKTOP
        r = {geom.oled_x - pad, geom.oled_y - pad, geom.oled_w + 2 * pad, geom.oled_h + 2 * pad};
#else
        r = {geom.oled_x - pad, geom.oled_y - pad, 128 * geom.oled_px + 2 * pad, 64 * geom.oled_px + 2 * pad};
#endif
    }
    cairo_destroy(cr);
    cairo_surface_flush(canvas);
    SDL_Rect clip = r;
    SDL_BlitSurface(canvas_sdl, &clip, dst, &r);
    SDL_UpdateWindowSurfaceRects(the_window, &r, 1);
}

static void gif_add_frame(void);

#ifdef NORNS_LINUX_DESKTOP
// the screen window (when the screen is detached) shows the current picture with the current toast; the box is not redrawn for it
static void screen_refresh(void) {
    if (skin.screen_out && have_frame) {
        screen_window_draw(OLED_SHOWN(), skin.toast, skin.recording != 0);
    }
}
#define SCREEN_REFRESH() screen_refresh()
#define SCREEN_SAVE() screen_window_save_now()
static void screen_toggle(void);
#else
#define SCREEN_REFRESH() ((void)0)
#define SCREEN_SAVE() ((void)0)
#endif

static void present(SDL_Window *window, SDL_Surface *src) {
    // a frame for a window that is gone (quit) is dropped
    if (src == NULL || window == NULL || window != the_window) {
        return;
    }
    if (oled == NULL) {
        oled = cairo_image_surface_create(CAIRO_FORMAT_RGB24, src->w, src->h);
    }
    cairo_surface_flush(oled);
    SDL_ConvertPixels(src->w, src->h, src->format->format, src->pixels, src->pitch, SDL_PIXELFORMAT_RGB888,
                      cairo_image_surface_get_data(oled), cairo_image_surface_get_stride(oled));
    cairo_surface_mark_dirty(oled);
#ifdef NORNS_LINUX_DESKTOP
    make_view();
#endif
    bool first = !have_frame;
    have_frame = 1;
#ifdef NORNS_LINUX_DESKTOP
    if (skin.screen_out) {
        // detached: the picture goes to the screen window; the box keeps its placeholder (drawn once, and whenever the box changes)
        if (first || canvas == NULL) {
            redraw(true);
        }
        screen_refresh();
        gif_add_frame();
        return;
    }
#endif
    redraw(first || canvas == NULL);
    gif_add_frame();
}

// dock icon from the png in NORNS_ICON (set by macos/norns.sh)
static void set_icon(SDL_Window *window) {
    const char *path = getenv("NORNS_ICON");
    if (path == NULL) {
        return;
    }
    cairo_surface_t *img = cairo_image_surface_create_from_png(path);
    if (cairo_surface_status(img) == CAIRO_STATUS_SUCCESS) {
        // cairo ARGB32 is native-endian ARGB, which is SDL's ARGB8888
        SDL_Surface *s = SDL_CreateRGBSurfaceWithFormatFrom(
            cairo_image_surface_get_data(img), cairo_image_surface_get_width(img), cairo_image_surface_get_height(img),
            32, cairo_image_surface_get_stride(img), SDL_PIXELFORMAT_ARGB8888);
        if (s != NULL) {
            SDL_SetWindowIcon(window, s);
            SDL_FreeSurface(s);
        }
    }
    cairo_surface_destroy(img);
}

static void fit_main_window(SDL_Window *w);

#if defined(NORNS_WINDOWS) || defined(NORNS_LINUX_DESKTOP)
// Windows and Linux (M25): the size and place of the main window are kept in <home>/main-window.conf (platform/windows/win_state.h, pure C, shared) and put back at the next start; saved 600 ms after the last
// change. a place that no screen shows any more (a monitor removed, another resolution) is not used: the window stays where the system puts it
#include "platform/windows/win_state.h"
static bool main_window_moved_by_layout(void); // the grid and arc windows moved or resized the norns window for a moment (extras_layout): that place is not the user's choice
static ws_t ws_now;
static int ws_gen;
static std::string ws_path() {
    const char *h = getenv("HOME");
    return std::string(h != NULL && h[0] != '\0' ? h : ".") + "/main-window.conf";
}
static bool ws_restore(SDL_Window *w) {
    ws_t saved, placed;
    if (!ws_load(ws_path().c_str(), &saved)) {
        return false;
    }
    ws_rect screens[8];
    int n = SDL_GetNumVideoDisplays();
    if (n > 8) n = 8;
    for (int i = 0; i < n; i++) {
        SDL_Rect r;
        if (SDL_GetDisplayUsableBounds(i, &r) == 0) {
            screens[i] = {r.x, r.y, r.w, r.h};
        } else {
            screens[i] = {0, 0, 0, 0};
        }
    }
    int minw, minh;
    SDL_GetWindowMinimumSize(w, &minw, &minh);
    if (!ws_place(&saved, screens, n, minw, minh, &placed)) {
        return false;
    }
    if (placed.has_size) SDL_SetWindowSize(w, placed.w, placed.h);
    if (placed.has_pos) SDL_SetWindowPosition(w, placed.x, placed.y);
    ws_now = placed;
    fprintf(stderr, "window: size and place of the last run restored (%dx%d%s)\n", placed.w, placed.h, placed.has_pos ? " at the place it was" : ", the place did not fit the screens now");
    return placed.has_size != 0;
}
static Uint32 ws_save_timer(Uint32, void *param) {
    if ((int)(intptr_t)param == ws_gen) {
        ws_save(ws_path().c_str(), &ws_now);
    }
    return 0;
}
// the main window moved or was resized (not while maximised or minimised): remember it and save when it has been quiet for a moment
static void ws_changed(SDL_Window *w, Uint8 e, int d1, int d2) {
    if (w == NULL || (SDL_GetWindowFlags(w) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP)) || main_window_moved_by_layout()) {
        return;
    }
    if (e == SDL_WINDOWEVENT_MOVED) {
        ws_now.has_pos = 1; ws_now.x = d1; ws_now.y = d2;
    } else if (e == SDL_WINDOWEVENT_SIZE_CHANGED) {
        ws_now.has_size = 1; ws_now.w = d1; ws_now.h = d2;
        int x, y;
        SDL_GetWindowPosition(w, &x, &y);
        ws_now.has_pos = 1; ws_now.x = x; ws_now.y = y;
    } else {
        return;
    }
    ws_gen++;
    SDL_AddTimer(600, ws_save_timer, (void *)(intptr_t)ws_gen);
}
#endif

#ifdef NORNS_LINUX_DESKTOP
static void pin_set_window(SDL_Window *w); // the PIN button (below): a window that opens gets the state at once
#endif

#ifdef VERDANDI_COMPANION
static void companion_start_show_poll(void); // P2h (defined below)
#endif

static void bridge_do(bridge_req_t *req) {
    switch (req->op) {
    case BRIDGE_CREATE_WINDOW:
        // the window is the device: one layout unit per point (sdl.cc's 512x256 is for the bare oled)
        (void)req->w;
        (void)req->h;
        req->window =
            SDL_CreateWindow(req->title, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, SKIN_W + 2 * SKIN_MARGIN,
                             SKIN_H + 2 * SKIN_MARGIN, SDL_WINDOW_SHOWN | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_RESIZABLE);
        if (req->window == NULL) {
            fprintf(stderr, "sdl_bridge: SDL_CreateWindow failed: %s\n", SDL_GetError());
        } else {
#ifdef NORNS_LINUX_DESKTOP
            // half the design size: the screen is then 256 x 128, two device pixels per screen pixel
            SDL_SetWindowMinimumSize(req->window, (SKIN_W + 2 * SKIN_MARGIN) / 2, (SKIN_H + 2 * SKIN_MARGIN) / 2);
#else
            SDL_SetWindowMinimumSize(req->window, (SKIN_W + 2 * SKIN_MARGIN) / 3, (SKIN_H + 2 * SKIN_MARGIN) / 3);
#endif
            fit_main_window(req->window);
#if defined(NORNS_WINDOWS) || defined(NORNS_LINUX_DESKTOP)
            {
                bool had_size = ws_restore(req->window);
#ifdef VERDANDI_COMPANION
                // P2n (the plug-in only): a new instance has no saved size: its window opens at the smallest size the window allows (half the design size, the window's minimum), not at the full design size
                if (!had_size) {
                    int mw = 0, mh = 0;
                    SDL_GetWindowMinimumSize(req->window, &mw, &mh);
                    if (mw > 0 && mh > 0) {
                        SDL_SetWindowSize(req->window, mw, mh);
                        fprintf(stderr, "window: a new instance opens at the smallest size (%dx%d)\n", mw, mh);
                    }
                }
#else
                (void)had_size;
#endif
            }
#endif
            set_icon(req->window);
#ifdef NORNS_LINUX_DESKTOP
            pin_set_window(req->window);
#endif
            the_window = req->window;
#ifdef VERDANDI_COMPANION
            companion_start_show_poll();
#endif
            // drops from apps other than the Finder
            shell_adopt_windows();
#ifdef NORNS_LINUX_DESKTOP
            if (screen_window_wanted_at_start()) {
                screen_toggle();
            }
#endif
        }
        break;
    case BRIDGE_PRESENT:
        present(req->window, req->src);
        break;
    case BRIDGE_DESTROY_WINDOW:
        if (the_window == req->window) {
            the_window = NULL;
            free_layers();
        }
        SDL_DestroyWindow(req->window);
        break;
    }
}

static void bridge_call(bridge_req_t *req) {
    if (pthread_equal(pthread_self(), main_thread)) {
        bridge_do(req);
        return;
    }
    bridge_wait_init(req);
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = bridge_event_type;
    ev.user.data1 = req;
    if (SDL_PushEvent(&ev) < 1) {
        fprintf(stderr, "sdl_bridge: SDL_PushEvent failed: %s\n", SDL_GetError());
    } else {
        bridge_wait(req);
    }
    bridge_wait_free(req);
}

//--- toasts: a short message on the box (main thread)

static std::string toast_text;
static unsigned toast_gen = 0;
static bool recording = false;

static Uint32 toast_timeout(Uint32 interval, void *gen) {
    (void)interval;
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = toast_event_type;
    ev.user.code = 1; // clear, if still the same message
    ev.user.data1 = gen;
    SDL_PushEvent(&ev);
    return 0;
}

// a message for a few seconds; while a gif is recorded the recording note stays instead
static void show_toast(const std::string &text, Uint32 ms = 3500) {
    toast_text = text;
    toast_gen++;
    skin.toast = toast_text.c_str();
    redraw(true);
    SCREEN_REFRESH();
    if (ms > 0) {
        SDL_AddTimer(ms, toast_timeout, (void *)(uintptr_t)toast_gen);
    }
}

static void recording_toast(void) {
    show_toast(GIF_STOP_TOAST, 0);
}

// a standing note (audio problems on Linux): back on screen whenever a toast has gone
static std::string sticky_text;

static void toast_expired(unsigned gen) {
    if (gen != toast_gen) {
        return;
    }
    if (recording) {
        recording_toast();
        return;
    }
    if (!sticky_text.empty()) {
        show_toast(sticky_text, 0);
        return;
    }
    toast_text.clear();
    skin.toast = NULL;
    redraw(true);
    SCREEN_REFRESH();
}

// any thread: a message, through the event queue
static void post_toast(const std::string &text) {
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = toast_event_type;
    ev.user.code = 0;
    ev.user.data1 = strdup(text.c_str());
    if (SDL_PushEvent(&ev) < 1) {
        free(ev.user.data1);
    }
}

// any thread: the standing note, "" to clear it
void sdl_bridge_set_warning(const char *text) {
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = toast_event_type;
    ev.user.code = 2;
    ev.user.data1 = strdup(text != NULL ? text : "");
    if (SDL_PushEvent(&ev) < 1) {
        free(ev.user.data1);
    }
}

#ifdef NORNS_LINUX_DESKTOP
// any thread: the look of the screen (SYSTEM > UI): brightness 0.1-1, the tint (r, g, b) and the gamma of the grey correction
void sdl_bridge_set_file_dialog(int on) {
    shell_set_file_dialog(on);
}

// any thread: the look of the box. one event (code 4) carries it to the main thread
typedef struct {
    int style, show, look;
    char col[5][12];
} box_look_msg_t;

void sdl_bridge_set_box_look(int style, const char *box, const char *keys, const char *encoders, const char *buttons, const char *font, int show_buttons, int pixel_look) {
    box_look_msg_t *m = (box_look_msg_t *)calloc(1, sizeof *m);
    if (m == NULL) {
        return;
    }
    const char *in[5] = {box, keys, encoders, buttons, font};
    m->style = style;
    m->show = show_buttons;
    m->look = pixel_look;
    for (int i = 0; i < 5; i++) {
        snprintf(m->col[i], sizeof m->col[i], "%s", in[i] != NULL ? in[i] : "");
    }
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = toast_event_type;
    ev.user.code = 4;
    ev.user.data1 = m;
    if (SDL_PushEvent(&ev) < 1) {
        free(m);
    }
}

// any thread: the clipboard. the SDL clipboard belongs to the main thread, so both calls are events (codes 6 and 7)
void sdl_bridge_clipboard_set(const char *text) {
    char *copy = strndup(text != NULL ? text : "", 256);
    if (copy == NULL) {
        return;
    }
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = toast_event_type;
    ev.user.code = 6;
    ev.user.data1 = copy;
    if (SDL_PushEvent(&ev) < 1) {
        free(copy);
    }
}

void sdl_bridge_toast(const char *text) {
    post_toast(text != NULL ? text : "");
}

#ifdef NORNS_LINUX_DESKTOP
int sdl_bridge_arc_turn(int n, int ticks) {
    if (!arc_open_flag) {
        return 0;
    }
    sdl_bridge_show_control(SDL_BRIDGE_SHOW_ARC_TURN, n, ticks);
    return 1;
}

// M60: the touch signal of an encoder that drives a ring through MIDI MAP (a Push 2's touch notes): the end of the touch is the "let go" of a wheel, the trail then runs as it does after the mouse
int sdl_bridge_arc_touch(int n, int down) {
    if (!arc_open_flag) {
        return 0;
    }
    sdl_bridge_show_control(SDL_BRIDGE_SHOW_ARC_TOUCH, n, down);
    return 1;
}

// M62: every trail stops (a script is loaded or unloaded)
int sdl_bridge_arc_trail_stop(void) {
    if (!arc_open_flag) {
        return 0;
    }
    sdl_bridge_show_control(SDL_BRIDGE_SHOW_ARC_TRAIL_STOP, 0, 0);
    return 1;
}

// M62: the mapped MIDI button of the arc's round key (MIDI MAP > ARC KEY): op ARC_MAP_UP, ARC_MAP_DOWN or ARC_MAP_TOGGLE
int sdl_bridge_arc_key(int op) {
    if (!arc_open_flag) {
        return 0;
    }
    sdl_bridge_show_control(SDL_BRIDGE_SHOW_ARC_KEY, 0, op);
    return 1;
}

void sdl_bridge_arc_keys_block(int blocked) {
    arc_keys_set_blocked(blocked);
}

void sdl_bridge_arc_keys_ramp(int ramp) {
    arc_keys_ramp = ramp != 0;
}

int sdl_bridge_window_action(const char *name) {
    int i = window_action_find(name);
    if (i < 0) {
        return 0;
    }
    sdl_bridge_show_control(SDL_BRIDGE_SHOW_ACTION, i, 0);
    return 1;
}

void sdl_bridge_set_midi_actions(int on) {
    shell_set_midi_actions(on);
}

void sdl_bridge_midimap_arm(int armed) {
    sdl_bridge_show_control(SDL_BRIDGE_SHOW_MIDIMAP_ARM, armed != 0, 0);
}

void sdl_bridge_midimap_show(int state, int control) {
    sdl_bridge_show_control(SDL_BRIDGE_SHOW_MIDIMAP_RING, state, control);
}
#endif

void sdl_bridge_clipboard_request(void) {
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = toast_event_type;
    ev.user.code = 7;
    SDL_PushEvent(&ev);
}

// M55: the newest look of the screen, one event at a time (look_latest.h): a held key or a fast turn on LOOK must not queue an event, and a whole redraw, per step
static look_latest look_newest;

void sdl_bridge_set_screen_look(double brightness, int r, int g, int b, double gamma) {
    if (!look_newest.set(brightness, r, g, b, gamma)) {
        return; // an event is on its way: it takes these values
    }
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = toast_event_type;
    ev.user.code = 3;
    ev.user.data1 = NULL;
    if (SDL_PushEvent(&ev) < 1) {
        look_newest.queue_failed();
    }
}
#endif

// mac_menu.m's messages (any thread)
static void note_toast(const char *text) {
    post_toast(text != NULL ? text : ""); // (a std::string from a NULL pointer would crash)
}

//--- calls into lua: _norns.<fn>(args...) on matron's thread (any thread)

struct lua_call {
    std::string fn;
    std::vector<std::string> args;
};

static void lua_call_weave(lua_State *l, void *value, void *context) {
    (void)context;
    lua_call *c = (lua_call *)value;
    lua_getglobal(l, "_norns");
    if (lua_istable(l, -1)) {
        lua_getfield(l, -1, c->fn.c_str());
        if (lua_isfunction(l, -1)) {
            for (const std::string &a : c->args) {
                lua_pushstring(l, a.c_str());
            }
            if (lua_pcall(l, (int)c->args.size(), 0, 0) != LUA_OK) {
                fprintf(stderr, "sdl_bridge: _norns.%s: %s\n", c->fn.c_str(), lua_tostring(l, -1));
                lua_pop(l, 1);
            }
        } else {
            lua_pop(l, 1);
        }
    }
    lua_pop(l, 1);
}

static void lua_call_free(void *value, void *context) {
    (void)context;
    delete (lua_call *)value;
}

static struct event_custom_ops lua_call_ops = {"macos lua call", lua_call_weave, lua_call_free};

static void call_lua(const char *fn, std::vector<std::string> args) {
    event_post(event_custom_new(&lua_call_ops, new lua_call{fn, std::move(args)}, NULL));
}

#ifdef NORNS_LINUX_DESKTOP
// SYSTEM > EXT FOLDERS: the folder picker runs on its own thread; its answer is posted to lua like any event ("" = cancelled)
static void ext_folder_done(const char *const *paths, int n, void *ctx) {
    (void)ctx;
    if (n < 0) {
        // it failed (not the user's Cancel): the text says which step and its error code, lua puts it on the screen
        call_lua("ext_folder_chosen", {"", paths != NULL && paths[0] != NULL ? paths[0] : "the folder window failed"});
        return;
    }
    call_lua("ext_folder_chosen", {n > 0 && paths[0] != NULL ? paths[0] : ""});
}

void sdl_bridge_pick_folder(void) {
    if (picker_open(PICK_FOLDER, NULL, "Choose a folder with samples", ext_folder_done, NULL) != 0) {
#ifdef NORNS_WINDOWS
        call_lua("ext_folder_chosen", {"", "the folder window could not be started"});
#else
        // Linux: none of the portal, zenity and kdialog is there. a plain sentence on the page; nothing else happens
        call_lua("ext_folder_chosen", {"", "no folder window: install zenity or an xdg-desktop-portal (or drop a folder on this window)"});
#endif
    }
}
#endif

// Devices > Audio Input: lua decides (lua/core/menu.lua)
static void input_chosen(const char *mode, const char *bundle, const char *name) {
    call_lua("input_chosen", {mode != NULL ? mode : "mic", bundle != NULL ? bundle : "", name != NULL ? name : ""});
}

//--- extra windows: grid, arc, keys

typedef struct {
    SDL_Window *window;
    int uw, uh; // size at 1:1, in points
    cairo_surface_t *canvas;
    SDL_Surface *canvas_sdl;
    int w, h; // canvas in pixels
} pane_t;

static void pane_free_canvas(pane_t *p) {
    if (p->canvas_sdl != NULL) {
        SDL_FreeSurface(p->canvas_sdl);
        p->canvas_sdl = NULL;
    }
    if (p->canvas != NULL) {
        cairo_surface_destroy(p->canvas);
        p->canvas = NULL;
    }
    p->w = p->h = 0;
}

// a canvas the size of the window surface; *resized when it is new. NULL if none
static cairo_t *pane_begin(pane_t *p, bool *resized) {
    *resized = false;
    if (p->window == NULL) {
        return NULL;
    }
    SDL_Surface *dst = SDL_GetWindowSurface(p->window);
    if (dst == NULL) {
        return NULL;
    }
    if (p->canvas == NULL || p->w != dst->w || p->h != dst->h) {
        pane_free_canvas(p);
        p->canvas = cairo_image_surface_create(CAIRO_FORMAT_RGB24, dst->w, dst->h);
        p->canvas_sdl = SDL_CreateRGBSurfaceWithFormatFrom(cairo_image_surface_get_data(p->canvas), dst->w, dst->h, 32,
                                                           cairo_image_surface_get_stride(p->canvas),
                                                           SDL_PIXELFORMAT_RGB888);
        if (p->canvas_sdl == NULL) {
            pane_free_canvas(p);
            return NULL;
        }
        SDL_SetSurfaceBlendMode(p->canvas_sdl, SDL_BLENDMODE_NONE);
        p->w = dst->w;
        p->h = dst->h;
        *resized = true;
    }
    return cairo_create(p->canvas);
}

static void pane_end(pane_t *p, cairo_t *cr) {
    cairo_destroy(cr);
    cairo_surface_flush(p->canvas);
    SDL_Surface *dst = SDL_GetWindowSurface(p->window);
    if (dst != NULL) {
        SDL_BlitSurface(p->canvas_sdl, NULL, dst, NULL);
        SDL_UpdateWindowSurface(p->window);
    }
}

#ifdef NORNS_LINUX_DESKTOP
static void pane_size_note(pane_t *p, int w, int h); // M68: a size the program set is not the owner's
#endif
// plugin stage P2a: the plug-in's companion names its windows after the instance ("Verdandi plug-in 2 · grid"): VERDANDI_PANE_TITLE_PREFIX, set by norns-companion.exe only; without it the title is what it always was
static const char *pane_title(char *buf, size_t n, const char *base) {
    const char *pre = getenv("VERDANDI_PANE_TITLE_PREFIX");
    if (pre == NULL || pre[0] == '\0') {
        return base;
    }
    snprintf(buf, n, "%s \xC2\xB7 %s", pre, base);
    return buf;
}
static SDL_Window *pane_open(pane_t *p, const char *title, int uw, int uh) {
    p->uw = uw;
    p->uh = uh;
    char titlebuf[160];
    title = pane_title(titlebuf, sizeof titlebuf, title);
    p->window = SDL_CreateWindow(title, SDL_WINDOWPOS_UNDEFINED, SDL_WINDOWPOS_UNDEFINED, uw, uh,
                                 SDL_WINDOW_SHOWN | SDL_WINDOW_ALLOW_HIGHDPI | SDL_WINDOW_RESIZABLE);
    if (p->window != NULL) {
        if (getenv("VERDANDI_PANE_TITLE_PREFIX") != NULL) {
            fprintf(stderr, "sdl_bridge: window '%s' opened (%dx%d)\n", title, uw, uh); // the plug-in's log: which instance's window this is
        }
        SDL_SetWindowMinimumSize(p->window, uw / 3, uh / 3);
        set_icon(p->window);
#ifdef NORNS_LINUX_DESKTOP
        pane_size_note(p, uw, uh);
        pin_set_window(p->window);
#endif
        shell_adopt_windows();
    }
    return p->window;
}

static void pane_close(pane_t *p) {
    if (p->window != NULL) {
        SDL_DestroyWindow(p->window);
        p->window = NULL;
    }
    pane_free_canvas(p);
}

static bool is_pane(const pane_t *p, Uint32 window_id) {
    return p->window != NULL && window_id == SDL_GetWindowID(p->window);
}

// window points -> canvas pixels
static void pane_pixels(const pane_t *p, int x, int y, double *px, double *py) {
    int ww = 1, wh = 1;
    SDL_GetWindowSize(p->window, &ww, &wh);
    double k = p->w > 0 && ww > 0 ? (double)p->w / ww : 1;
    *px = x * k;
    *py = y * k;
}

static pane_t grid_pane = {};
static pane_t arc_pane = {};
static pane_t keys_pane = {};

#ifdef NORNS_LINUX_DESKTOP
//--- PIN: "always on top" for every Verdandi window (the KEYS button's place on Windows and, since M25, on Linux; docs/port/phase-m16.md). starts off at every start, never saved
static pin_state_t pin = {0};

#ifdef VERDANDI_COMPANION
// P2d: the plug-in keeps the PIN in the project (the standalone's rule "starts off, never saved" is not touched: this is only in the companion). The companion's start writes <home>/project-window.txt from the
// project's snapshot ("pin=1"); it is read once, when the first window is set up. The state now goes to the snapshot through _norns.window_pin_get (lua/core/companion_snapshot.lua)
static void pin_load_project(void) {
    static bool done = false;
    if (done) {
        return;
    }
    done = true;
    const char *home = getenv("HOME");
    if (home == NULL) {
        return;
    }
    std::string path = std::string(home) + "/project-window.txt";
    FILE *f = fopen(path.c_str(), "rb");
    if (f == NULL) {
        return;
    }
    char line[64] = "";
    size_t n = fread(line, 1, sizeof line - 1, f);
    line[n] = 0;
    fclose(f);
    if (strncmp(line, "pin=1", 5) == 0) {
        pin.on = 1;
        skin.keys_open = 1; // the button is lit
        fprintf(stderr, "window: always on top (PIN) is on, as the project had it\n");
    }
}
int sdl_bridge_pin_get(void) {
    pin_load_project();
    return pin_get(&pin);
}
#endif

// can this desktop keep a window on top at all? SDL asks the window manager (X11: _NET_WM_STATE_ABOVE); a Wayland client has no such request. Windows always can
static bool pin_possible(void) {
#ifdef NORNS_WINDOWS
    return true;
#else
    const char *drv = SDL_GetCurrentVideoDriver();
    return drv != NULL && strcmp(drv, "x11") == 0;
#endif
}

static void pin_set_window(SDL_Window *w) {
#ifdef VERDANDI_COMPANION
    pin_load_project();
#endif
    if (w != NULL && pin_possible()) {
        SDL_SetWindowAlwaysOnTop(w, pin_for_new_window(&pin) ? SDL_TRUE : SDL_FALSE);
    }
}

static void pin_set_cb(void *w, int on, void *ctx) {
    (void)ctx;
    SDL_SetWindowAlwaysOnTop((SDL_Window *)w, on ? SDL_TRUE : SDL_FALSE);
}

static void pin_windows(void *out[5]) {
    out[0] = the_window;
    out[1] = grid_pane.window;
    out[2] = arc_pane.window;
    out[3] = keys_pane.window;
    out[4] = screen_window_sdl();
}

// is the main window in view? minimized or hidden (X11: a window on another desktop is unmapped by the window manager, which SDL reports as hidden); on Windows also fully covered by other windows
// (nine points asked with WindowFromPoint, platform/windows/view_covered_win.c). X11 does not tell "covered": only minimized and hidden count there
#ifdef NORNS_WINDOWS
extern "C" int pin_native_covered(SDL_Window *w);
#endif
static view_state_t main_view_state(void) {
    view_state_t v = {0, 0, -1};
    if (the_window == NULL) {
        return v;
    }
    Uint32 f = SDL_GetWindowFlags(the_window);
    v.minimized = (f & SDL_WINDOW_MINIMIZED) != 0;
    v.hidden = (f & SDL_WINDOW_SHOWN) == 0 || (f & SDL_WINDOW_HIDDEN) != 0;
#ifdef NORNS_WINDOWS
    v.covered = (v.minimized || v.hidden) ? -1 : pin_native_covered(the_window);
#endif
    return v;
}

static void pin_restore_main(void) {
    if (the_window == NULL) {
        return;
    }
    Uint32 f = SDL_GetWindowFlags(the_window);
    if (f & SDL_WINDOW_MINIMIZED) {
        SDL_RestoreWindow(the_window);
    }
    if ((f & SDL_WINDOW_SHOWN) == 0 || (f & SDL_WINDOW_HIDDEN) != 0) {
        SDL_ShowWindow(the_window);
    }
}

static void toggle_pin(void) {
    if (!pin_possible()) {
        // not pretended: the state stays off, the button stays dark, one plain line says why
        const char *drv = SDL_GetCurrentVideoDriver();
        fprintf(stderr, "window: always on top (PIN) is not available here: the video driver is '%s', which has no way to keep a window on top (Wayland has none: try an X11 session)\n", drv != NULL ? drv : "none");
        show_toast("ALWAYS ON TOP: NOT AVAILABLE ON WAYLAND", 3500);
        return;
    }
    // M28: a press while the main window is not in view brings it up and turns PIN on (never off); in view it toggles as before (docs/port/phase-m28.md)
    view_state_t view = main_view_state();
    bool bring_up = pin_press(&pin, &view) == PIN_PRESS_BRING_UP;
    if (bring_up) {
        pin_restore_main(); // un-minimize and show: ordinary SDL requests, no input tricks; the keyboard focus may be refused by the system, the window still comes up
    }
    void *w[5];
    pin_windows(w);
    pin_apply(&pin, w, 5, pin_set_cb, NULL);
    if (bring_up && the_window != NULL) {
        SDL_RaiseWindow(the_window); // after the always-on-top flag: on Windows that alone puts it above every normal window
    }
    skin.keys_open = pin_get(&pin); // the button of this slot is lit while it is on, like the other toggle buttons
    shell_set_pin(pin_get(&pin));
    show_toast(pin_get(&pin) ? "ALWAYS ON TOP: ON" : "ALWAYS ON TOP: OFF", 2000);
    redraw(true);
}

// CI (VERDANDI_TEST_HOOKS=1): one line in norns.log with what SDL and the system say about every window (Linux: -1 for the system's own answer, only SDL's flag)
#ifndef NORNS_WINDOWS
static int pin_native_topmost(SDL_Window *) {
    return -1;
}
#endif
static void pin_report(int token) {
    void *w[5];
    pin_windows(w);
    static const char *const names[5] = {"main", "grid", "arc", "keys", "screen"};
    char line[320];
    view_state_t view = main_view_state();
    int n = snprintf(line, sizeof line, "pin report %d: state=%d lit=%d", token, pin_get(&pin), skin.keys_open);
    for (int i = 0; i < 5 && n < (int)sizeof line - 40; i++) {
        if (w[i] == NULL) {
            n += snprintf(line + n, sizeof line - n, " %s=-", names[i]);
        } else {
            int flag = (SDL_GetWindowFlags((SDL_Window *)w[i]) & SDL_WINDOW_ALWAYS_ON_TOP) != 0;
            n += snprintf(line + n, sizeof line - n, " %s=%d/%d", names[i], flag, pin_native_topmost((SDL_Window *)w[i]));
        }
    }
    // M28: where the main window is in view (the rule of the PIN press) comes last, so that the lines the older checks read are unchanged
    snprintf(line + n, sizeof line - n, " view=%s", view_in_view(&view) ? "in" : "out");
    fprintf(stderr, "%s\n", line);
    fflush(stderr);
    // also in a file of its own: a run with real windows does not always keep stderr in norns.log (the CI reads this file)
    const char *home = getenv("HOME");
    if (home != NULL) {
        std::string path = std::string(home) + "/pin_report.log";
        FILE *f = fopen(path.c_str(), "a");
        if (f != NULL) {
            fprintf(f, "%s\n", line);
            fclose(f);
        }
    }
}

#ifdef VERDANDI_COMPANION
// P2h: in the plug-in's norns the X of the norns window (and Ctrl+Q, F10) does NOT end the program: it HIDES the window. The program is the instance's sound engine, MIDI and grids; the host owns its life (the plug-in
// ends it). The window comes back from the plug-in's window (the button "Show or hide the norns window", counted in the shared memory: vcomp_show_seq) and from the test hook below. A hidden window stops nothing:
// the screen is still drawn into it, the keys and the audio are untouched.
extern "C" uint64_t vcomp_show_seq(void);
extern "C" void vcomp_set_window_hidden(int hidden);
static bool main_window_is_hidden(void) {
    if (the_window == NULL) {
        return false;
    }
    Uint32 f = SDL_GetWindowFlags(the_window);
    return (f & SDL_WINDOW_SHOWN) == 0 || (f & SDL_WINDOW_HIDDEN) != 0;
}
static void companion_report_hidden(const char *why) {
    int h = main_window_is_hidden() ? 1 : 0;
    vcomp_set_window_hidden(h);
    fprintf(stderr, "window report: hidden=%d (%s)\n", h, why);
    fflush(stderr);
}
static void companion_hide_main(const char *why) {
    if (the_window == NULL) {
        return;
    }
    SDL_HideWindow(the_window);
    companion_report_hidden(why);
}
static void companion_show_main(const char *why) {
    if (the_window == NULL) {
        return;
    }
    SDL_SetHint(SDL_HINT_FORCE_RAISEWINDOW, "1");
    if (SDL_GetWindowFlags(the_window) & SDL_WINDOW_MINIMIZED) {
        SDL_RestoreWindow(the_window);
    }
    SDL_ShowWindow(the_window);
    SDL_RaiseWindow(the_window);
    companion_report_hidden(why);
}
// the plug-in's button counts: every count flips shown / hidden (main thread, from the device event)
static void companion_toggle_main(void) {
    if (main_window_is_hidden()) {
        companion_show_main("shown by the plug-in");
    } else {
        companion_hide_main("hidden by the plug-in");
    }
}
static uint64_t show_seen = 0;
static Uint32 show_poll_cb(Uint32 interval, void *unused) {
    (void)unused;
    uint64_t n = vcomp_show_seq();
    if (n != show_seen && device_event_type != (Uint32)-1) {
        show_seen = n;
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = device_event_type;
        ev.user.code = DEV_COMPANION_SHOW;
        SDL_PushEvent(&ev);
    }
    return interval;
}
static void companion_start_show_poll(void) {
    static bool started = false;
    if (started) {
        return;
    }
    started = true;
    show_seen = vcomp_show_seq();
    SDL_AddTimer(200, show_poll_cb, NULL);
}
#endif

// CI only (VERDANDI_TEST_HOOKS=1), main thread: put the main window in a state the PIN press must notice. 1 minimize, 2 hide, 3 show and restore, 4 cover it with a window of our own (a borderless window over it, Windows),
// 5 take the cover away
static SDL_Window *test_cover = NULL;
static void window_test(int op) {
    if (the_window == NULL) {
        return;
    }
    switch (op) {
    case 1:
        SDL_MinimizeWindow(the_window);
        break;
    case 2:
        SDL_HideWindow(the_window);
        break;
    case 3:
        SDL_RestoreWindow(the_window);
        SDL_ShowWindow(the_window);
        break;
    case 4:
        if (test_cover == NULL) {
            int x = 0, y = 0, ww = 0, wh = 0;
            SDL_GetWindowPosition(the_window, &x, &y);
            SDL_GetWindowSize(the_window, &ww, &wh);
            test_cover = SDL_CreateWindow("cover", x - 20, y - 20, ww + 40, wh + 40, SDL_WINDOW_BORDERLESS | SDL_WINDOW_SHOWN);
            if (test_cover != NULL) {
                SDL_RaiseWindow(test_cover);
            }
        }
        break;
    case 5:
        if (test_cover != NULL) {
            SDL_DestroyWindow(test_cover);
            test_cover = NULL;
        }
        break;
#ifdef VERDANDI_COMPANION
    case 6: // P2h: the close button of the window manager (the X): the same code as the real SDL_WINDOWEVENT_CLOSE
        companion_hide_main("the X of the window (test)");
        break;
    case 7: // P2h: one line "window report: hidden=N" with the window's state
        companion_report_hidden("asked");
        break;
    case 8: // P2h: the plug-in's button
        companion_toggle_main();
        break;
#endif
    default:
        break;
    }
}

int sdl_bridge_window_test(int op) {
    const char *e = getenv("VERDANDI_TEST_HOOKS");
    if (e == NULL || strcmp(e, "1") != 0 || the_window == NULL || show_event_type == (Uint32)-1) {
        return 0;
    }
    sdl_bridge_show_control(SDL_BRIDGE_SHOW_WINDOW_TEST, op, 0);
    return 1;
}

int sdl_bridge_pin_report(int token) {
    const char *e = getenv("VERDANDI_TEST_HOOKS");
    if (e == NULL || strcmp(e, "1") != 0) {
        return 0;
    }
    if (the_window == NULL || show_event_type == (Uint32)-1) {
        return 0; // no window system: nothing to report
    }
    sdl_bridge_show_control(SDL_BRIDGE_SHOW_PIN_REPORT, token, 0);
    return 1;
}
#endif

//--- window layout

#define MAIN_W (SKIN_W + 2 * SKIN_MARGIN)
#define MAIN_H (SKIN_H + 2 * SKIN_MARGIN)
#define LAYOUT_GAP 12
#define LAYOUT_PAD 8

static SDL_Rect main_before_extras;
static bool main_saved = false;
#if defined(NORNS_WINDOWS) || defined(NORNS_LINUX_DESKTOP)
static bool main_window_moved_by_layout(void) {
    return main_saved;
}
#endif

// the free screen area (no menu bar, no dock) of the display the norns window is on
static bool usable_bounds(SDL_Rect *u) {
    int d = the_window != NULL ? SDL_GetWindowDisplayIndex(the_window) : 0;
    return SDL_GetDisplayUsableBounds(d < 0 ? 0 : d, u) == 0 && u->w > 0 && u->h > 0;
}

// window positions and sizes are the content; the title bar sits above it
static int title_height(SDL_Window *w) {
    int top = 0, left, bottom, right;
    if (w == NULL || SDL_GetWindowBordersSize(w, &top, &left, &bottom, &right) != 0 || top <= 0) {
        top = 28;
    }
    return top;
}

#ifdef NORNS_LINUX_DESKTOP
// M66 (docs/port/phase-m66.md): where the owner left the grid and arc windows. one file each in the norns home (grid-window.conf, arc-window.conf; the position only, platform/windows/win_state.h). a window
// that was never moved keeps the automatic place; a moved one opens there from then on, on a screen (pane_pos.h). M68: the same files also keep the size the owner dragged the window to (w, h and the layout units
// uw, uh of that shape; pane_pos.h pp_size). a move that the program made itself (the layout, ROT, the first show) is not the owner's:
// the move events within half a second after our own SDL_SetWindowPosition are ignored
#include "platform/linux/pane_pos.h"
typedef struct {
    ws_t saved;
    bool loaded;
    Uint32 ignore_until;
    bool has_set; // the place the program put the window in last: a move event that reports it is ours, however late it comes
    int set_x, set_y;
    int gen;
    // M68: the same for the size. a size the program set (the layout, ROT, the first show) is not the owner's: the size events within half a second after our own SDL_SetWindowSize, or one that reports the size we set, are ignored
    Uint32 size_ignore_until;
    bool has_set_size;
    int set_w, set_h;
} pane_place_t;
static pane_place_t place_grid, place_arc;
static pane_place_t *place_of(const pane_t *p) {
    return p == &grid_pane ? &place_grid : (p == &arc_pane ? &place_arc : NULL);
}
static std::string place_path(const pane_t *p) {
    const char *h = getenv("HOME");
    return std::string(h != NULL && h[0] != '\0' ? h : ".") + (p == &grid_pane ? "/grid-window.conf" : "/arc-window.conf");
}
static void place_load(const pane_t *p) {
    pane_place_t *pl = place_of(p);
    if (pl != NULL && !pl->loaded) {
        pl->loaded = true;
        ws_load(place_path(p).c_str(), &pl->saved);
    }
}
static int place_screens(pp_screen_t *sc, int max) {
    int n = SDL_GetNumVideoDisplays();
    if (n > max) {
        n = max;
    }
    int k = 0;
    for (int i = 0; i < n; i++) {
        SDL_Rect r;
        if (SDL_GetDisplayUsableBounds(i, &r) == 0 && r.w > 0 && r.h > 0) {
            sc[k++] = {r.x, r.y, r.w, r.h};
        }
    }
    return k;
}
static void place_set(pane_t *p, int x, int y) {
    pane_place_t *pl = place_of(p);
    if (pl != NULL) {
        pl->ignore_until = SDL_GetTicks() + 500;
        pl->has_set = true;
        pl->set_x = x;
        pl->set_y = y;
    }
    SDL_SetWindowPosition(p->window, x, y);
}
static void pane_size_note(pane_t *p, int w, int h) {
    pane_place_t *pl = place_of(p);
    if (pl != NULL) {
        pl->size_ignore_until = SDL_GetTicks() + 500;
        pl->has_set_size = true;
        pl->set_w = w;
        pl->set_h = h;
    }
}
// a size the program sets (not the owner's drag)
static void pane_set_size(pane_t *p, int w, int h) {
    pane_size_note(p, w, h);
    SDL_SetWindowSize(p->window, w, h);
}
static Uint32 place_save_timer(Uint32, void *param) {
    intptr_t v = (intptr_t)param;
    pane_place_t *pl = (v & 1) ? &place_arc : &place_grid;
    if ((int)(v >> 1) == pl->gen && (pl->saved.has_pos || pl->saved.has_size)) {
        ws_save((v & 1) ? place_path(&arc_pane).c_str() : place_path(&grid_pane).c_str(), &pl->saved);
    }
    return 0;
}
// the window was moved (SDL_WINDOWEVENT_MOVED): by the owner unless we moved it a moment ago
static void place_moved(pane_t *p, int x, int y, bool force) {
    pane_place_t *pl = place_of(p);
    if (pl == NULL || p->window == NULL || (SDL_GetWindowFlags(p->window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP))) {
        return;
    }
    if (!force && (SDL_GetTicks() < pl->ignore_until || (pl->has_set && x == pl->set_x && y == pl->set_y))) {
        return;
    }
    place_load(p); // (M68: the size in the file stays when the window is moved)
    pl->saved.has_pos = 1;
    pl->saved.x = x;
    pl->saved.y = y;
    pl->gen++;
    SDL_AddTimer(600, place_save_timer, (void *)(intptr_t)((pl->gen << 1) | (p == &arc_pane ? 1 : 0)));
}
// M68: the window was resized (SDL_WINDOWEVENT_SIZE_CHANGED): by the owner unless we set the size a moment ago. the size is kept with the layout units of the shape it was made for
static void place_sized(pane_t *p, int w, int h, bool force) {
    pane_place_t *pl = place_of(p);
    if (pl == NULL || p->window == NULL || w <= 0 || h <= 0 || p->uw <= 0 || p->uh <= 0 ||
        (SDL_GetWindowFlags(p->window) & (SDL_WINDOW_MINIMIZED | SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_FULLSCREEN_DESKTOP))) {
        return;
    }
    if (!force && (SDL_GetTicks() < pl->size_ignore_until || (pl->has_set_size && w == pl->set_w && h == pl->set_h))) {
        return;
    }
    place_load(p);
    if (pl->saved.has_size && pl->saved.has_units && pl->saved.w == w && pl->saved.h == h && pl->saved.uw == p->uw && pl->saved.uh == p->uh) {
        return;
    }
    pl->saved.has_size = 1;
    pl->saved.w = w;
    pl->saved.h = h;
    pl->saved.has_units = 1;
    pl->saved.uw = p->uw;
    pl->saved.uh = p->uh;
    pl->gen++;
    SDL_AddTimer(600, place_save_timer, (void *)(intptr_t)((pl->gen << 1) | (p == &arc_pane ? 1 : 0)));
}
// M68: the scale the owner made the window at (window points per layout unit: the smaller of width and height), from the saved size; false when none is saved. ROT and the key count apply it to the new shape
static bool pane_owner_scale(pane_t *p, double *k) {
    pane_place_t *pl = place_of(p);
    if (pl == NULL) {
        return false;
    }
    place_load(p);
    if (!pl->saved.has_size || !pl->saved.has_units || pl->saved.uw <= 0 || pl->saved.uh <= 0) {
        return false;
    }
    double kw = (double)pl->saved.w / pl->saved.uw, kh = (double)pl->saved.h / pl->saved.uh;
    *k = kw < kh ? kw : kh;
    return true;
}
// RESET WINDOWS (THEME): the saved places go, the windows go back to the automatic place
// M67: RESET WINDOWS clears the places only. the grid and arc windows keep the width and height they have (the owner's own window scale); only their top left corner goes back to the automatic place
// M68: the remembered size is not a place: it stays in the file (x and y go; no size saved: the file goes)
static bool place_keep_size = false;
static void arrange_windows(void);
static void place_reset(void) {
    for (pane_t *p : {&grid_pane, &arc_pane}) {
        pane_place_t *pl = place_of(p);
        place_load(p);
        pl->saved.has_pos = 0;
        pl->saved.x = pl->saved.y = 0;
        pl->gen++;
        if (pl->saved.has_size) {
            ws_save(place_path(p).c_str(), &pl->saved);
        } else {
            remove(place_path(p).c_str());
        }
    }
    place_keep_size = true;
    arrange_windows();
    place_keep_size = false;
}
#endif

// a first window that does not fit the screen opens smaller
static void fit_main_window(SDL_Window *w) {
    SDL_Rect u;
    int d = SDL_GetWindowDisplayIndex(w);
    if (SDL_GetDisplayUsableBounds(d < 0 ? 0 : d, &u) != 0) {
        return;
    }
    double k = fmin(1.0, fmin((double)(u.w - 2 * LAYOUT_PAD) / MAIN_W,
                              (double)(u.h - 2 * LAYOUT_PAD - title_height(w)) / MAIN_H));
    if (k < 1.0) {
        SDL_SetWindowSize(w, (int)(MAIN_W * k), (int)(MAIN_H * k));
        SDL_SetWindowPosition(w, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
    }
}

static void restore_main_window(void) {
    if (main_saved && the_window != NULL) {
        SDL_SetWindowSize(the_window, main_before_extras.w, main_before_extras.h);
        SDL_SetWindowPosition(the_window, main_before_extras.x, main_before_extras.y);
    }
    main_saved = false;
}

// norns and the open device windows, all at one scale, centred: the extras in a row below
// norns, all in one row, the extras in a column right of norns, or everything stacked,
// whichever leaves them largest. the norns window is remembered for when they close
static void arrange_windows(void) {
    pane_t *open[3];
    int n = 0;
    for (pane_t *p : {&grid_pane, &keys_pane, &arc_pane}) {
        if (p->window != NULL) {
            open[n++] = p;
        }
    }
    SDL_Rect u;
    if (the_window == NULL || !usable_bounds(&u)) {
        return;
    }
#ifdef NORNS_LINUX_DESKTOP
    // the norns window stays where it is and as large as the user made it (it used to be moved and resized to fit the device windows with it, as on the Mac): the device windows go round it
    if (n == 0) {
        return;
    }
    {
        SDL_Rect mr;
        SDL_GetWindowPosition(the_window, &mr.x, &mr.y);
        SDL_GetWindowSize(the_window, &mr.w, &mr.h);
        xl_rect_t usable = {u.x, u.y, u.w, u.h}, main_rect = {mr.x, mr.y, mr.w, mr.h}, out[3];
        int uw[3], uh[3];
        for (int i = 0; i < n; i++) {
            uw[i] = open[i]->uw;
            uh[i] = open[i]->uh;
        }
        extras_layout(&usable, &main_rect, title_height(the_window), n, uw, uh, out);
        for (int i = 0; i < n; i++) {
            int ox = out[i].x, oy = out[i].y, ow = out[i].w, oh = out[i].h;
            pane_place_t *pl = place_of(open[i]);
            if (pl != NULL) {
                place_load(open[i]);
                pp_screen_t sc[8];
                int ns = place_screens(sc, 8);
                if (pl->saved.has_pos) {
                    ox = pl->saved.x; // M66: the place the owner left it in wins
                    oy = pl->saved.y;
                }
                if (pl->saved.has_size && pl->saved.has_units && !place_keep_size) {
                    // M68: the size the owner made: as it is for the same shape, its scale for another (ROT, the key count), kept on the screen the window opens on
                    int si = pp_screen_of(ox, oy, sc, ns);
                    pp_size(pl->saved.w, pl->saved.h, pl->saved.uw, pl->saved.uh, open[i]->uw, open[i]->uh, title_height(the_window), si >= 0 ? &sc[si] : NULL, &ow, &oh);
                }
                if (!place_keep_size) {
                    pp_fit(&ox, &oy, ow, oh, title_height(the_window), sc, ns); // on a screen
                }
            }
            if (place_keep_size && place_of(open[i]) != NULL) {
                // M67: RESET WINDOWS: the size stays; the automatic corner is moved just enough that the window as it is now fits on a screen
                int kw = out[i].w, kh = out[i].h;
                SDL_GetWindowSize(open[i]->window, &kw, &kh);
                pp_screen_t sc2[8];
                pp_fit(&ox, &oy, kw, kh, title_height(the_window), sc2, place_screens(sc2, 8));
            } else {
                pane_set_size(open[i], ow, oh);
            }
            place_set(open[i], ox, oy);
            SDL_RaiseWindow(open[i]->window);
        }
        return;
    }
#endif
    if (n == 0) {
        restore_main_window();
        return;
    }
    if (!main_saved) {
        SDL_GetWindowPosition(the_window, &main_before_extras.x, &main_before_extras.y);
        SDL_GetWindowSize(the_window, &main_before_extras.w, &main_before_extras.h);
        main_saved = true;
    }
    int t = title_height(the_window);
    double aw = u.w - 2 * LAYOUT_PAD, ah = u.h - 2 * LAYOUT_PAD;
    int sum_w = 0, sum_h = 0, max_w = 0, max_h = 0;
    for (int i = 0; i < n; i++) {
        sum_w += open[i]->uw;
        sum_h += open[i]->uh;
        max_w = open[i]->uw > max_w ? open[i]->uw : max_w;
        max_h = open[i]->uh > max_h ? open[i]->uh : max_h;
    }
    // per layout: content width/height at 1:1 and the fixed gaps and title bars
    enum { BELOW,
           ROW,
           COLUMN,
           STACK };
    double k[4];
    k[BELOW] = fmin((aw - (n - 1) * LAYOUT_GAP) / fmax(MAIN_W, sum_w), (ah - 2 * t - LAYOUT_GAP) / (MAIN_H + max_h));
    k[ROW] = fmin((aw - n * LAYOUT_GAP) / (MAIN_W + sum_w), (ah - t) / fmax(MAIN_H, max_h));
    k[COLUMN] = fmin((aw - LAYOUT_GAP) / (MAIN_W + max_w),
                     fmin((ah - t) / MAIN_H, (ah - n * t - (n - 1) * LAYOUT_GAP) / sum_h));
    k[STACK] = fmin(aw / fmax(MAIN_W, max_w), (ah - (n + 1) * t - n * LAYOUT_GAP) / (MAIN_H + sum_h));
    int best = BELOW;
    for (int i = 1; i < 4; i++) {
        if (k[i] > k[best] + 0.01) {
            best = i;
        }
    }
    double s = fmin(1.0, k[best]);
    int mw = (int)(MAIN_W * s), mh = (int)(MAIN_H * s);
    int ew[3], eh[3];
    for (int i = 0; i < n; i++) {
        ew[i] = (int)(open[i]->uw * s);
        eh[i] = (int)(open[i]->uh * s);
    }
    int mx, my, ex[3], ey[3];
    if (best == BELOW || best == ROW) {
        int row_w = (n - 1) * LAYOUT_GAP, row_h = 0;
        for (int i = 0; i < n; i++) {
            row_w += ew[i];
            row_h = eh[i] > row_h ? eh[i] : row_h;
        }
        if (best == BELOW) {
            my = u.y + t + (u.h - (t + mh + LAYOUT_GAP + t + row_h)) / 2;
            mx = u.x + (u.w - mw) / 2;
            int x = u.x + (u.w - row_w) / 2;
            for (int i = 0; i < n; i++) {
                ex[i] = x;
                ey[i] = my + mh + LAYOUT_GAP + t;
                x += ew[i] + LAYOUT_GAP;
            }
        } else {
            int x = u.x + (u.w - (mw + LAYOUT_GAP + row_w)) / 2;
            mx = x;
            my = u.y + t + (u.h - t - mh) / 2;
            x += mw + LAYOUT_GAP;
            for (int i = 0; i < n; i++) {
                ex[i] = x;
                ey[i] = u.y + t + (u.h - t - eh[i]) / 2;
                x += ew[i] + LAYOUT_GAP;
            }
        }
    } else if (best == COLUMN) {
        int col_w = 0, col_h = (n - 1) * LAYOUT_GAP + (n - 1) * t;
        for (int i = 0; i < n; i++) {
            col_w = ew[i] > col_w ? ew[i] : col_w;
            col_h += eh[i];
        }
        mx = u.x + (u.w - (mw + LAYOUT_GAP + col_w)) / 2;
        my = u.y + t + (u.h - t - mh) / 2;
        int y = u.y + t + (u.h - t - col_h) / 2;
        for (int i = 0; i < n; i++) {
            ex[i] = mx + mw + LAYOUT_GAP;
            ey[i] = y;
            y += eh[i] + LAYOUT_GAP + t;
        }
    } else {
        int total = t + mh;
        for (int i = 0; i < n; i++) {
            total += LAYOUT_GAP + t + eh[i];
        }
        int y = u.y + (u.h - total) / 2 + t;
        mx = u.x + (u.w - mw) / 2;
        my = y;
        y += mh + LAYOUT_GAP + t;
        for (int i = 0; i < n; i++) {
            ex[i] = u.x + (u.w - ew[i]) / 2;
            ey[i] = y;
            y += eh[i] + LAYOUT_GAP + t;
        }
    }
    SDL_SetWindowSize(the_window, mw, mh);
    SDL_SetWindowPosition(the_window, mx, my);
    SDL_RaiseWindow(the_window);
    for (int i = 0; i < n; i++) {
        SDL_SetWindowSize(open[i]->window, ew[i], eh[i]);
        SDL_SetWindowPosition(open[i]->window, ex[i], ey[i]);
        SDL_RaiseWindow(open[i]->window);
    }
}

//--- virtual grid window (main thread, except grid_changed)

static vgrid_device_t *vgrid = NULL;
static vgrid_geom_t grid_geom = {};
static uint8_t grid_held[VGRID_MAX][VGRID_MAX];
static int grid_size = 0;                        // 1-3: 64, 128, 256 (vgrid_sizes); 0 = not read yet

// the flags that hold a key down (the outlines of a pending or staged key are flags of the drawing only and do not)
#ifdef VGRID_WINDOW
#define GRID_DOWN_FLAGS(r, c) (grid_held[r][c] & (VGRID_HELD_MOUSE | VGRID_HELD_LATCH | VGRID_HELD_FIRE))
#else
#define GRID_DOWN_FLAGS(r, c) (grid_held[r][c] & (VGRID_HELD_MOUSE | VGRID_HELD_LATCH))
#endif
static int grid_mouse_c = -1, grid_mouse_r = -1; // key held by the left button
static int grid_pending = 0;
#ifdef NORNS_LINUX_DESKTOP
static volatile unsigned grid_look_leds = 0xFFC21A, grid_look_plate = 0xDEDFE1; // M66: GRID LEDS and GRID (sdl_bridge_grid_look)
#endif
#ifdef VGRID_WINDOW
// M41 (docs/port/phase-m41.md): the device turned in the window (0-3 x 90 degrees clockwise; scripts do not see it) and shift multi-press (vgrid_view.h)
static int grid_rot = 0;
static bool grid_rot_loaded = false;
static vgv_t grid_multi;
#endif

// device thread: leds changed; one redraw request at a time
static void grid_changed(void *ctx) {
    (void)ctx;
    if (__atomic_exchange_n(&grid_pending, 1, __ATOMIC_ACQ_REL) == 0) {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = device_event_type;
        ev.user.code = DEV_GRID_LEDS;
        SDL_PushEvent(&ev);
    }
}

static void grid_redraw(void) {
    __atomic_store_n(&grid_pending, 0, __ATOMIC_RELEASE);
    if (vgrid == NULL) {
        return;
    }
    bool resized;
    cairo_t *cr = pane_begin(&grid_pane, &resized);
    if (cr == NULL) {
        return;
    }
    int cols = vgrid_sizes[grid_size][0], rows = vgrid_sizes[grid_size][1];
#ifdef VGRID_WINDOW
    if (resized || grid_geom.cols != cols || grid_geom.rows != rows || grid_geom.rot != grid_rot) {
        vgrid_skin_geom_rot(grid_pane.w, grid_pane.h, cols, rows, grid_rot, &grid_geom);
    }
#else
    if (resized || grid_geom.cols != cols || grid_geom.rows != rows) {
        vgrid_skin_geom(grid_pane.w, grid_pane.h, cols, rows, &grid_geom);
    }
#endif
    uint8_t level[VGRID_MAX][VGRID_MAX];
    int intensity;
    vgrid_levels(vgrid, level, &intensity);
#ifdef VGRID_WINDOW
    {
        unsigned gl = __atomic_load_n(&grid_look_leds, __ATOMIC_ACQUIRE), gp = __atomic_load_n(&grid_look_plate, __ATOMIC_ACQUIRE);
        vgrid_skin_set_colours((gl >> 16) & 255, (gl >> 8) & 255, gl & 255, (gp >> 16) & 255, (gp >> 8) & 255, gp & 255);
    }
#endif
    vgrid_skin_draw(cr, &grid_geom, grid_pane.w, grid_pane.h, level, intensity, grid_held, grid_size);
    pane_end(&grid_pane, cr);
}

// the size choice, in the norns home (norns.sh sets HOME)
static void grid_size_path(char *buf, size_t n) {
    const char *home = getenv("HOME");
    snprintf(buf, n, "%s/.vgrid-size", home ? home : ".");
}

static void grid_load_size(void) {
    grid_size = 2;
    char path[1024];
    grid_size_path(path, sizeof path);
    FILE *f = fopen(path, "r");
    if (f != NULL) {
        int keys = 0;
        if (fscanf(f, "%d", &keys) == 1) {
            grid_size = keys == 64 ? 1 : (keys == 256 ? 3 : 2);
        }
        fclose(f);
    }
}

static void grid_save_size(void) {
    static const int keys[4] = {0, 64, 128, 256};
    char path[1024];
    grid_size_path(path, sizeof path);
    FILE *f = fopen(path, "w");
    if (f != NULL) {
        fprintf(f, "%d\n", keys[grid_size]);
        fclose(f);
    }
}

#ifdef VGRID_WINDOW
// the rotation, in the norns home next to .vgrid-size (norns.sh sets HOME): one number 0-3; a missing or bad file is 0
static void grid_rot_path(char *buf, size_t n) {
    const char *home = getenv("HOME");
    snprintf(buf, n, "%s/.vgrid-rotation", home ? home : ".");
}

static void grid_load_rot(void) {
    char path[1024];
    grid_rot_path(path, sizeof path);
    grid_rot = vgv_load_rot(path);
    grid_rot_loaded = true;
}

static void grid_save_rot(void) {
    char path[1024];
    grid_rot_path(path, sizeof path);
    if (vgv_save_rot(path, grid_rot) != 0) {
        fprintf(stderr, "sdl_bridge: the virtual grid's rotation could not be saved (%s)\n", path);
    }
}

// the white outline of the pending keys is a flag of the drawing
static void grid_sync_pending(void) {
    for (int r = 0; r < VGRID_MAX; r++) {
        for (int c = 0; c < VGRID_MAX; c++) {
            if (vgv_is_pending(&grid_multi, c, r)) {
                grid_held[r][c] |= VGRID_HELD_PENDING;
            } else {
                grid_held[r][c] &= ~VGRID_HELD_PENDING;
            }
            if (vgv_is_staged(&grid_multi, c, r)) {
                grid_held[r][c] |= VGRID_HELD_STAGED;
            } else {
                grid_held[r][c] &= ~VGRID_HELD_STAGED;
            }
        }
    }
}

static void grid_press(int c, int r);

// what the state machine says: hold a key (down, and it stays like a latched key) or let it go (up, unless the mouse or a latch of its own still holds it)
static Uint32 grid_chord_timer(Uint32 interval, void *unused);

static void grid_do(const vgv_act_t *acts, int n) {
    if (vgrid == NULL) {
        return;
    }
    // M43: a fired chord (down = 2) goes down in ONE write to the device and comes up in one write after VGV_CHORD_HOLD_MS (down = 3). a key that something else holds already (a latch) sends nothing
    // and is not let go by the chord
    uint8_t batch[VGV_MAXKEYS][2];
    int nb = 0, fired = 0;
    for (int i = 0; i < n; i++) {
        int c = acts[i].x, r = acts[i].y;
        if (acts[i].down == 2) {
            fired = 1;
            if (GRID_DOWN_FLAGS(r, c) == 0 && nb < VGV_MAXKEYS) {
                batch[nb][0] = (uint8_t)c;
                batch[nb][1] = (uint8_t)r;
                nb++;
            }
            grid_held[r][c] |= VGRID_HELD_FIRE;
        }
    }
    if (nb > 0) {
        vgrid_key_batch(vgrid, batch, nb, 1);
    }
    if (fired) {
        SDL_AddTimer(VGV_CHORD_HOLD_MS, grid_chord_timer, NULL);
    }
    nb = 0;
    for (int i = 0; i < n; i++) {
        int c = acts[i].x, r = acts[i].y;
        if (acts[i].down == 3) {
            grid_held[r][c] &= ~VGRID_HELD_FIRE;
            if (GRID_DOWN_FLAGS(r, c) == 0 && nb < VGV_MAXKEYS) {
                batch[nb][0] = (uint8_t)c;
                batch[nb][1] = (uint8_t)r;
                nb++;
            }
        }
    }
    if (nb > 0) {
        vgrid_key_batch(vgrid, batch, nb, 0);
    }
    for (int i = 0; i < n; i++) {
        int c = acts[i].x, r = acts[i].y;
        if (acts[i].down >= 2) {
            continue;
        }
        if (acts[i].down) {
            grid_press(c, r);
            grid_held[r][c] |= VGRID_HELD_LATCH;
        } else if (grid_held[r][c] & VGRID_HELD_LATCH) {
            grid_held[r][c] &= ~VGRID_HELD_LATCH;
            if ((grid_held[r][c] & (VGRID_HELD_MOUSE | VGRID_HELD_LATCH)) == 0) {
                vgrid_key(vgrid, c, r, 0);
            }
        }
    }
}

// the pending set and the chord are not kept across a replug, a close or (the pending set) a turn
static void grid_after_multi(void) {
    grid_sync_pending();
    grid_redraw();
}

// M43: the hold time of a fired chord is over (a timer thread asks the main thread through an event)
static Uint32 grid_chord_timer(Uint32 interval, void *unused) {
    (void)interval;
    (void)unused;
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = toast_event_type;
    ev.user.code = 20;
    SDL_PushEvent(&ev);
    return 0; // once
}

static void grid_chord_release(void) {
    vgv_act_t acts[VGV_MAXACT];
    int n = vgv_fire_release(&grid_multi, acts);
    grid_do(acts, n);
    grid_after_multi();
}
#endif

#ifdef VGRID_SHARE
// M57: the device is shared with another program (osc_front): it is not in norns' device list, and its keys and LEDs belong to the other program. grid_resizing: the close and open of a new size keep the wish
static bool grid_shared = false, arc_shared = false, grid_resizing = false;
static volatile int share_open[OSC_FRONT_KINDS] = {0, 0}; // the window (and device) is open: for Lua (share_info), any thread
static void share_begin(int kind, bool plugged);
static void share_end(int kind, bool replug);
static inline bool grid_shared_now(void) {
    return grid_shared;
}
#else
static inline bool grid_shared_now(void) {
    return false;
}
#endif

static void toggle_grid(void);

// a new size: the grid is unplugged and plugged in again at that size, where it was
static void grid_set_size(int size) {
    if (size == grid_size || size < 1 || size > 3) {
        return;
    }
    grid_size = size;
    grid_save_size();
    if (vgrid != NULL) {
#ifdef VGRID_SHARE
        grid_resizing = true; // (the switch stays on: the device is announced again at the new size)
#endif
        toggle_grid();
        toggle_grid();
#ifdef VGRID_SHARE
        grid_resizing = false;
#endif
    }
}

#ifdef VGRID_WINDOW
// ROTATE: the device is turned 90 degrees clockwise in the window. nothing is plugged out (the script keeps its device, its keys and its leds); the window changes shape when the plate does (a 16 x 8
// stands up). it keeps its place (its top left corner) and its scale, and is moved back into the screen if the new shape would leave it. pending keys are thrown away without sending (the keys the
// user meant are not where they were); held keys stay (they are device keys)
static void grid_rotate(void) {
    grid_rot = (grid_rot + 1) & 3;
    grid_save_rot();
    vgv_rotation_changed(&grid_multi);
    grid_sync_pending();
    if (grid_pane.window != NULL && vgrid != NULL) {
        int cols = vgrid_sizes[grid_size][0], rows = vgrid_sizes[grid_size][1], uw, uh;
        vgrid_skin_units_rot(cols, rows, grid_rot, &uw, &uh);
        int ww = 1, wh = 1, wx = 0, wy = 0;
        SDL_GetWindowSize(grid_pane.window, &ww, &wh);
        SDL_GetWindowPosition(grid_pane.window, &wx, &wy);
        // the scale the window had (window points per layout unit), the same for the new shape
        double k = grid_pane.uw > 0 ? (double)ww / grid_pane.uw : 1.0;
        if (grid_pane.uh > 0 && (double)wh / grid_pane.uh < k) {
            k = (double)wh / grid_pane.uh;
        }
#ifdef NORNS_LINUX_DESKTOP
        pane_owner_scale(&grid_pane, &k); // M68: the scale the owner made it at, not one that a screen that was too small left it at
#endif
        SDL_Rect u;
        if (usable_bounds(&u)) {
            int room_h = u.h - title_height(grid_pane.window), room_w = u.w;
            if (uh * k > room_h) {
                k = (double)room_h / uh;
            }
            if (uw * k > room_w) {
                k = (double)room_w / uw;
            }
        }
        int nw = (int)(uw * k + 0.5), nh = (int)(uh * k + 0.5);
        grid_pane.uw = uw;
        grid_pane.uh = uh;
        SDL_SetWindowMinimumSize(grid_pane.window, uw / 3, uh / 3);
#ifdef NORNS_LINUX_DESKTOP
        pane_set_size(&grid_pane, nw, nh);
#else
        SDL_SetWindowSize(grid_pane.window, nw, nh);
#endif
        if (usable_bounds(&u)) {
            int top = title_height(grid_pane.window);
            if (wx + nw > u.x + u.w) {
                wx = u.x + u.w - nw;
            }
            if (wy + nh > u.y + u.h) {
                wy = u.y + u.h - nh;
            }
            if (wx < u.x) {
                wx = u.x;
            }
            if (wy < u.y + top) {
                wy = u.y + top;
            }
#ifdef NORNS_LINUX_DESKTOP
            place_set(&grid_pane, wx, wy); // (not a move of the owner's: the saved place stays)
#else
            SDL_SetWindowPosition(grid_pane.window, wx, wy);
#endif
        }
    }
    grid_redraw();
}
#endif

// macOS: devices are added and removed on the CoreMIDI/IOKit runloop thread. linux: the device
// list has its own lock, any thread will do
#ifdef __APPLE__
#define ON_DEVICE_THREAD(...) device_runloop_sync(^{ __VA_ARGS__; })
#else
#define ON_DEVICE_THREAD(...)                                                                                          \
    do {                                                                                                               \
        __VA_ARGS__;                                                                                                   \
    } while (0)
#endif


// a monome device for matron; libmonome has it open when this returns, so its link can go
static void plug_in(vgrid_device_t *g, const char *name) {
    const char *path = vgrid_path(g);
    ON_DEVICE_THREAD(dev_list_add(DEV_TYPE_MONOME, path, strdup(name), NULL));
    vgrid_unlink(g);
#ifdef VERDANDI_COMPANION
    // plugin stage P2a: this instance's devices are kept in one table (the real grids of P2b join it the same way)
    if (strstr(path, "-arc-") != NULL) {
        cdev_add(CDEV_ARC, CDEV_VIRTUAL, path, name, "", VARC_RINGS, 0);
    } else if (grid_size >= 1 && grid_size <= 3) {
        cdev_add(CDEV_GRID, CDEV_VIRTUAL, path, name, "", vgrid_sizes[grid_size][0], vgrid_sizes[grid_size][1]);
    }
#endif
}

// matron closes its side first (dev_delete -> monome_close), then the pty goes
static void unplug(vgrid_device_t *g) {
    const char *path = vgrid_path(g);
#ifdef VERDANDI_COMPANION
    char cdev_path[160];
    snprintf(cdev_path, sizeof cdev_path, "%s", path);
    cdev_remove(cdev_path);
#endif
    ON_DEVICE_THREAD(dev_list_remove(DEV_TYPE_MONOME, path));
    vgrid_close(g);
}

static void toggle_grid(void) {
    if (vgrid != NULL) {
#ifdef VGRID_SHARE
        if (grid_shared) {
            // closing the window ends the share (unless it is only a new size): the other program is told, the device goes
            if (!grid_resizing) {
                osc_front_set_share(OSC_FRONT_GRID, 0);
            }
            share_end(OSC_FRONT_GRID, false);
            vgrid_close(vgrid);
            share_open[OSC_FRONT_GRID] = 0;
            vgrid = NULL;
            pane_close(&grid_pane);
            memset(grid_held, 0, sizeof grid_held);
            vgv_device_gone(&grid_multi);
            grid_mouse_c = grid_mouse_r = -1;
            skin.grid_open = 0;
            arrange_windows();
            redraw(true);
            return;
        }
#endif
#ifdef VGRID_SWITCH
        {
            // M43/M45: the real grid that takes slot 1 back takes over: what the script has drawn is on it before the virtual grid goes (none when no real grid was in slot 1: a real grid in another slot is not written to) (the vports follow in Lua, core/grid.lua, when the removal arrives)
            char other[512];
            if (dev_list_grid_peer(other, sizeof other)) {
                dev_list_grid_copy_leds(vgrid_path(vgrid), other);
            }
        }
#endif
        unplug(vgrid);
        vgrid = NULL;
        pane_close(&grid_pane);
        memset(grid_held, 0, sizeof grid_held);
#ifdef VGRID_WINDOW
        vgv_device_gone(&grid_multi); // pending keys were never sent and held ones go with the device: nothing to send
#endif
        grid_mouse_c = grid_mouse_r = -1;
        skin.grid_open = 0;
        arrange_windows();
        redraw(true);
        return;
    }
    if (grid_size == 0) {
        grid_load_size();
    }
#ifdef VGRID_WINDOW
    if (!grid_rot_loaded) {
        grid_load_rot();
        vgv_reset(&grid_multi);
    }
#endif
    int cols = vgrid_sizes[grid_size][0], rows = vgrid_sizes[grid_size][1];
    vgrid = vgrid_open("virtual grid", cols, rows, grid_changed, NULL);
    if (vgrid == NULL) {
        fprintf(stderr, "sdl_bridge: virtual grid failed\n");
#ifdef NORNS_WINDOWS
        post_toast("VIRTUAL GRID: COULD NOT BE OPENED");
#endif
        return;
    }
    // one unit per point; arrange_windows fits the windows on the screen
    int uw, uh;
#ifdef VGRID_WINDOW
    vgrid_skin_units_rot(cols, rows, grid_rot, &uw, &uh);
#else
    vgrid_skin_units(cols, rows, &uw, &uh);
#endif
    if (pane_open(&grid_pane, "grid", uw, uh) != NULL) {
        arrange_windows();
    }
#ifdef VGRID_SHARE
    share_open[OSC_FRONT_GRID] = 1;
    if (osc_front_wanted(OSC_FRONT_GRID)) {
        share_begin(OSC_FRONT_GRID, false); // M57: the switch is on: the device is for the other program
    } else
#endif
    plug_in(vgrid, "virtual grid");
#ifdef VGRID_SWITCH
    if (!grid_shared_now()) {
        // M43/M45: the virtual grid takes over slot 1: what the script has drawn on the real grid that was in slot 1 is on it at once (none when slot 1 had no real grid)
        char other[512];
        if (dev_list_grid_peer(other, sizeof other)) {
            dev_list_grid_copy_leds(other, vgrid_path(vgrid));
        }
    }
#endif
    skin.grid_open = 1;
    redraw(true);
    grid_redraw();
}

static bool grid_key_at(int x, int y, int *c, int *r) {
    double px, py;
    pane_pixels(&grid_pane, x, y, &px, &py);
    return vgrid_skin_hit(&grid_geom, px, py, c, r);
}


static void grid_press(int c, int r) {
    if (GRID_DOWN_FLAGS(r, c) == 0) {
        vgrid_key(vgrid, c, r, 1);
    }
}

// the left button lets go of c,r: up unless it is latched
static void grid_let_go(int c, int r) {
    grid_held[r][c] &= ~VGRID_HELD_MOUSE;
    if (GRID_DOWN_FLAGS(r, c) == 0) {
        vgrid_key(vgrid, c, r, 0);
    }
}

#ifdef VGRID_WINDOW
// M43: the buttons of the bar (the sizes and ROTATE) act when the button is let go over the same button, as a click does. before, the size changed when the button went DOWN: the window was made
// again under the pressed button, so that the release went to a window that was gone and SDL kept the button as pressed: the next click on a key was lost (found with openbox)
static int grid_bar_down = 0;
#endif

static void grid_button(const SDL_MouseButtonEvent *b) {
#ifdef VGRID_WINDOW
    if (b->button == SDL_BUTTON_LEFT && b->type == SDL_MOUSEBUTTONUP && grid_bar_down != 0) {
        double px, py;
        pane_pixels(&grid_pane, b->x, b->y, &px, &py);
        int which = vgrid_skin_hit_size(&grid_geom, px, py), want = grid_bar_down;
        grid_bar_down = 0;
        if (which == want) {
            if (want == 4) {
                grid_rotate();
            } else {
                grid_set_size(want);
            }
        }
        return;
    }
    if (b->button == SDL_BUTTON_LEFT && b->type == SDL_MOUSEBUTTONDOWN && grid_mouse_c < 0) {
        double px, py;
        pane_pixels(&grid_pane, b->x, b->y, &px, &py);
        int size = vgrid_skin_hit_size(&grid_geom, px, py);
        if (size != 0) {
            grid_bar_down = size;
            return;
        }
    }
#else
    if (b->button == SDL_BUTTON_LEFT && b->type == SDL_MOUSEBUTTONDOWN && grid_mouse_c < 0) {
        double px, py;
        pane_pixels(&grid_pane, b->x, b->y, &px, &py);
        int size = vgrid_skin_hit_size(&grid_geom, px, py);
        if (size != 0) {
            grid_set_size(size);
            return;
        }
    }
#endif
    int c, r;
    bool hit = grid_key_at(b->x, b->y, &c, &r);
    bool ctrl = (SDL_GetModState() & KMOD_CTRL) != 0;
#ifdef VGRID_WINDOW
    // shift multi-press (vgrid_view.h). the shift state comes from the shift key events and is asked again here with every click, so a shift key-up that did not reach this window is found at once
    if (b->button == SDL_BUTTON_LEFT) {
        vgv_act_t acts[VGV_MAXACT];
        bool shift_now = (SDL_GetModState() & KMOD_SHIFT) != 0;
        if (b->type == SDL_MOUSEBUTTONDOWN && grid_mouse_c < 0 && hit && (ctrl || grid_multi.ctrl)) {
            // M43: Ctrl held: the click stages the key (a second click on it takes it out), nothing is sent; letting go of Ctrl fires everything staged in one batch
            int consumed = 0;
            int n = vgv_ctrl_click(&grid_multi, c, r, ctrl, acts, &consumed);
            grid_do(acts, n);
            grid_after_multi();
            return;
        }
        if (b->type == SDL_MOUSEBUTTONUP) {
            int n = vgv_ctrl_mouse_up(&grid_multi, acts);
            grid_do(acts, n);
            if (n > 0) {
                grid_after_multi();
            }
        } else {
            int n = vgv_ctrl(&grid_multi, ctrl, acts);
            grid_do(acts, n);
            if (n > 0) {
                grid_after_multi();
            }
        }
        if (b->type == SDL_MOUSEBUTTONDOWN) {
            if (grid_mouse_c < 0 && hit && !ctrl) {
                int consumed = 0;
                int n = vgv_mouse_down(&grid_multi, c, r, shift_now, acts, &consumed);
                grid_do(acts, n);
                if (consumed) {
                    grid_after_multi();
                    return; // a collecting click: the key is not pressed
                }
                grid_sync_pending();
            } else {
                grid_do(acts, vgv_shift(&grid_multi, shift_now, acts));
                grid_sync_pending();
            }
        } else {
            int n = vgv_mouse_up(&grid_multi, acts);
            grid_do(acts, n);
            grid_after_multi();
        }
    }
#endif
    if (b->button == SDL_BUTTON_LEFT && !ctrl) {
        if (b->type == SDL_MOUSEBUTTONDOWN) {
            if (!hit || grid_mouse_c >= 0) {
                return;
            }
            // a latched key taken by the left button is let go on release
            grid_press(c, r);
            grid_held[r][c] = VGRID_HELD_MOUSE;
            grid_mouse_c = c;
            grid_mouse_r = r;
        } else if (grid_mouse_c >= 0) {
            grid_let_go(grid_mouse_c, grid_mouse_r);
            grid_mouse_c = grid_mouse_r = -1;
        }
#ifdef VGRID_WINDOW
    } else if (b->button == SDL_BUTTON_RIGHT && b->type == SDL_MOUSEBUTTONDOWN && hit) { // M43: Ctrl + the left button stages a chord; the right button is the latch
#else
    } else if ((b->button == SDL_BUTTON_RIGHT || ctrl) && b->type == SDL_MOUSEBUTTONDOWN && hit) {
#endif
        if (grid_held[r][c] & VGRID_HELD_LATCH) {
            grid_held[r][c] &= ~VGRID_HELD_LATCH;
            if (GRID_DOWN_FLAGS(r, c) == 0) {
                vgrid_key(vgrid, c, r, 0);
            }
        } else {
            grid_press(c, r);
            grid_held[r][c] |= VGRID_HELD_LATCH;
        }
    }
    grid_redraw();
}

#ifdef VGRID_WINDOW
// a key of the grid window. true = taken (Esc that let keys go). the shift keys are told to the multi-press and go on (nothing else in the window uses them: the arc window's shift is the arc window's)
static bool grid_key_event(const SDL_KeyboardEvent *k) {
    vgv_act_t acts[VGV_MAXACT];
    if (k->keysym.scancode == SDL_SCANCODE_LSHIFT || k->keysym.scancode == SDL_SCANCODE_RSHIFT) {
        if (k->repeat == 0) {
            int n = vgv_shift(&grid_multi, (SDL_GetModState() & KMOD_SHIFT) != 0, acts);
            grid_do(acts, n);
            grid_after_multi();
        }
        return false;
    }
    if (k->keysym.scancode == SDL_SCANCODE_LCTRL || k->keysym.scancode == SDL_SCANCODE_RCTRL) {
        // M43: letting go of Ctrl fires the staged keys (SDL_GetModState is asked as well, with every mouse event)
        if (k->repeat == 0) {
            int n = vgv_ctrl(&grid_multi, (SDL_GetModState() & KMOD_CTRL) != 0, acts);
            grid_do(acts, n);
            grid_after_multi();
        }
        return false;
    }
    if (k->type == SDL_KEYDOWN && k->keysym.scancode == SDL_SCANCODE_ESCAPE) {
        int used = 0;
        int n = vgv_esc(&grid_multi, acts, &used);
        grid_do(acts, n);
        if (used) {
            grid_after_multi();
            return true;
        }
    }
    return false;
}

// the grid window lost the focus: pending keys are thrown away (nothing sent), held keys stay
static void grid_focus_lost(void) {
    vgv_focus_lost(&grid_multi);
    grid_sync_pending();
    grid_redraw();
}
#endif

static void grid_motion(const SDL_MouseMotionEvent *m) {
    int c, r;
#ifdef VGRID_WINDOW
    {
        vgv_act_t acts[VGV_MAXACT];
        int n = vgv_shift(&grid_multi, (SDL_GetModState() & KMOD_SHIFT) != 0, acts);
        grid_do(acts, n);
        if (n > 0) {
            grid_after_multi();
        }
        n = vgv_ctrl(&grid_multi, (SDL_GetModState() & KMOD_CTRL) != 0, acts);
        grid_do(acts, n);
        if (n > 0) {
            grid_after_multi();
        }
        // M43: a staging drag (Ctrl and the left button): the keys it crosses join the staged set, nothing is pressed
        if (grid_key_at(m->x, m->y, &c, &r) && vgv_ctrl_motion(&grid_multi, c, r)) {
            grid_after_multi();
            return;
        }
        if (grid_multi.mouse_ctrl) {
            return;
        }
        // a collecting drag (shift and the left button): the keys it crosses join the pending set, nothing is pressed
        if (grid_key_at(m->x, m->y, &c, &r) && vgv_motion(&grid_multi, c, r)) {
            grid_after_multi();
            return;
        }
        if (grid_multi.mouse) {
            return; // collecting, the pointer is off the keys
        }
    }
#endif
    if (grid_mouse_c < 0 || !grid_key_at(m->x, m->y, &c, &r) || (c == grid_mouse_c && r == grid_mouse_r)) {
        return;
    }
    // dragging across keys plays them one after the other
    grid_let_go(grid_mouse_c, grid_mouse_r);
    grid_press(c, r);
    grid_held[r][c] |= VGRID_HELD_MOUSE;
    grid_mouse_c = c;
    grid_mouse_r = r;
    grid_redraw();
}

#ifdef VGRID_SWITCH
// M43, tests only (VERDANDI_TEST_HOOKS=1): a second grid that is listed like a real one (a pseudo terminal that libmonome opens), so that the switch between a real grid and the virtual one can be tried without
// hardware. the window code never touches it
static vgrid_device_t *fake_real = NULL;
static void fake_real_changed(void *ctx) {
    (void)ctx;
}
int sdl_bridge_test_fake_grid(int on) {
    const char *hooks = getenv("VERDANDI_TEST_HOOKS");
    if (hooks == NULL || strcmp(hooks, "1") != 0) {
        return 0;
    }
    if (on && fake_real == NULL) {
        fake_real = vgrid_open("fake real grid", 16, 8, fake_real_changed, NULL);
        if (fake_real != NULL) {
            plug_in(fake_real, "fake real grid");
        }
    } else if (!on && fake_real != NULL) {
        unplug(fake_real);
        fake_real = NULL;
    }
    return fake_real != NULL;
}
// the lit keys of the VIRTUAL grid (the window's device), the same words
int sdl_bridge_test_vgrid_leds(char *out, size_t n) {
    uint8_t level[VGRID_MAX][VGRID_MAX];
    int intensity, count = 0;
    out[0] = 0;
    if (vgrid == NULL) {
        return -1;
    }
    vgrid_levels(vgrid, level, &intensity);
    size_t used = 0;
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            if (level[y][x] > 0) {
                count++;
                if (used + 16 < n) {
                    used += (size_t)snprintf(out + used, n - used, "%d,%d=%d ", x, y, level[y][x]);
                }
            }
        }
    }
    return count;
}
void sdl_bridge_test_fake_grid_key(int x, int y, int down) {
    if (fake_real != NULL) {
        vgrid_key(fake_real, x, y, down);
    }
}
// the lit keys of the fake real grid as "x,y=level" words (0-based), at most 64
int sdl_bridge_test_fake_grid_leds(char *out, size_t n) {
    uint8_t level[VGRID_MAX][VGRID_MAX];
    int intensity, count = 0;
    out[0] = 0;
    if (fake_real == NULL) {
        return -1;
    }
    vgrid_levels(fake_real, level, &intensity);
    size_t used = 0;
    for (int y = 0; y < 8; y++) {
        for (int x = 0; x < 16; x++) {
            if (level[y][x] > 0) {
                count++;
                if (used + 16 < n) {
                    used += (size_t)snprintf(out + used, n - used, "%d,%d=%d ", x, y, level[y][x]);
                }
            }
        }
    }
    return count;
}
#endif

//--- virtual arc window (main thread, except arc_changed)

#define ARC_RINGS 4
#define ARC_NAME "monome arc virtual"
// ticks per turn, the drag gear, the ticks of a wheel notch: platform/linux/arc_input.h (the numbers are tested there)

static vgrid_device_t *varc = NULL;
#ifdef NORNS_LINUX_DESKTOP
// M59 (docs/port/phase-m59.md): the arc window of Linux and Windows is the flat one (varc_flat.c), turnable like the grid, with the key button of the newer arc. the Mac keeps varc_skin.c
static varc_flat_geom_t arc_geom = {};
static int arc_rot = 0; // 0-3 x 90 degrees clockwise, visual only (the program sees the same rings and directions)
static bool arc_rot_loaded = false;
static int arc_key_btn = 0;   // the key button: bit 0 the left mouse button holds it, bit 1 a right click latched it
static volatile unsigned arc_look_leds = 0xFF7FB0, arc_look_box = 0x17121C; // ARC LEDS and ARC BOX (sdl_bridge_arc_look)
static int arc_rot_down = 0;   // the left button went down on ROT (it acts on the release over it)
static int arc_key_mouse = 0; // the left button went down on the key button (its release is ours, wherever the pointer is)
static int arc_ring_sent = 0; // bit n: the program was told that ring n's key is down
#define ARC_UNITS(w, h) varc_flat_units(ARC_RINGS, arc_rot, w, h)
#define ARC_GEOM(w, h, g) varc_flat_geom(w, h, ARC_RINGS, arc_rot, g)
#define ARC_HIT(g, x, y) varc_flat_hit(g, x, y)
#define ARC_CENTER(g, n, x, y) varc_flat_center(g, n, x, y)
#else
static varc_geom_t arc_geom = {};
#define ARC_UNITS(w, h) varc_skin_units(ARC_RINGS, w, h)
#define ARC_GEOM(w, h, g) varc_skin_geom(w, h, ARC_RINGS, g)
#define ARC_HIT(g, x, y) varc_skin_hit(g, x, y)
#define ARC_CENTER(g, n, x, y) varc_skin_center(g, n, x, y)
#endif
static double arc_turns[ARC_RINGS]; // how far each knob turned, for its knurl: the SCRIPT position (the whole ticks that were sent), in turns
#ifdef NORNS_LINUX_DESKTOP
// M65: what the window draws is a smoothed follower of the script position (arc_turns), only for turns that come from a controller's encoder (arc_turn with smooth = true). the mouse path snaps: the drawn knob is the script position
// at once, as before. docs/port/phase-m65.md
static double arc_shown[ARC_RINGS];      // the angle drawn (turns, sub-tick)
static arc_follow_t arc_fol[ARC_RINGS];  // its follower (platform/linux/arc_trail.h)
static bool arc_fol_on[ARC_RINGS];       // the drawn knob of this ring is still on its way to the script position
static void arc_frame_kick(void);
static bool arc_rec_on = false;          // CI hook: the drawn angle of one ring is recorded per frame
#endif
static int arc_pushed = 0;          // bit n: push button n held by the right button
static int arc_drag = -1;           // knob turned by the left button
static double arc_last = 0, arc_acc[ARC_RINGS];
static int arc_pending = 0;
// how the left button turns a ring: round it (arc_last is the angle) or up and down (arc_last_y is the pointer's y in pixels of the pane). set by MIDI MAP > ARC DRAG through arc_drag_config.
// Linux and Windows only: the Mac keeps the drag round the ring
static volatile int arc_drag_updown = 0;
static double arc_last_y = 0;
static bool arc_captured = false; // the drag asked for the mouse to be captured (CI reads it)
static void arc_drag_end(void);
static void arc_trail_stop_all(void); // M58 (platform/linux/arc_trail.h; nothing on the Mac)
#ifdef NORNS_LINUX_DESKTOP
// the redraw of the arc window while rings are turned fast (Windows 0.10.5, docs/port/phase-m14.md): the same as the knobs of the norns window (platform/common/redraw_throttle.h, phase-m11.md 3).
// the drawn knob turns at once (arc_turns), the window is drawn at most every RT_GAP_MS from the end of the last draw, the last turn always gets its draw. "0": the old way, a full draw for every turn (to measure it)
static rt_state arc_rt;
static bool arc_throttle = getenv("VERDANDI_ARC_THROTTLE") == NULL || strcmp(getenv("VERDANDI_ARC_THROTTLE"), "0") != 0;
#else
static const bool arc_throttle = false;
#endif
static unsigned arc_n_turns = 0, arc_n_draws = 0; // since the last report
static Uint32 arc_slowest_draw = 0, arc_last_sent = 0, arc_first_sent = 0, arc_event_sent = 0; // arc_event_sent: when the turn being handled was pushed (0: a mouse turn, now)

void sdl_bridge_arc_drag_config(int updown) {
    arc_drag_updown = updown != 0;
}

static void arc_changed(void *ctx) {
    (void)ctx;
    if (__atomic_exchange_n(&arc_pending, 1, __ATOMIC_ACQ_REL) == 0) {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = device_event_type;
        ev.user.code = DEV_ARC_LEDS;
        SDL_PushEvent(&ev);
    }
}

#ifdef NORNS_LINUX_DESKTOP
static Uint32 arc_draw_due(Uint32 interval, void *unused);
#endif
static void arc_redraw_now(void);

// what a burst of turns cost the arc window (norns.log; the CI reads this line): one line when the burst is over
static void arc_stats_report(void) {
    if (arc_n_turns >= 50) {
        fprintf(stderr, "arc display: %u turns, %u draws, slowest draw %u ms, the last draw ended %u ms after the last turn was sent, %u ms after the first (%s)\n", arc_n_turns, arc_n_draws,
                (unsigned)arc_slowest_draw, (unsigned)(SDL_GetTicks() - arc_last_sent), (unsigned)(SDL_GetTicks() - arc_first_sent), arc_throttle ? "throttled" : "one draw per turn");
        fflush(stderr);
    }
    arc_n_turns = arc_n_draws = 0;
    arc_slowest_draw = 0;
}

static void arc_redraw(void) {
    Uint32 t0 = SDL_GetTicks();
    arc_redraw_now();
    Uint32 t1 = SDL_GetTicks();
#ifdef NORNS_LINUX_DESKTOP
    rt_drawn(&arc_rt, t1);
#endif
    arc_n_draws++;
    if (t1 - t0 > arc_slowest_draw) {
        arc_slowest_draw = t1 - t0;
    }
    if (!SDL_HasEvent(show_event_type)
#ifdef NORNS_LINUX_DESKTOP
        && !arc_rt.pending
#endif
    ) {
        arc_stats_report();
    }
}

// a turn or a change of the LEDs wants a draw: now, or (throttled) at the latest RT_GAP_MS after the end of the last one; the turns that come meanwhile wait in the counter and one timer draws them
static void arc_draw_request(void) {
#ifdef NORNS_LINUX_DESKTOP
    if (arc_throttle) {
        uint32_t delay = 0;
        switch (rt_request(&arc_rt, SDL_GetTicks(), &delay)) {
        case RT_DRAW_NOW:
            break;
        case RT_SCHEDULE:
            SDL_AddTimer(delay, arc_draw_due, NULL);
            return;
        case RT_WAIT:
            return;
        }
    }
#endif
    arc_redraw();
}

#ifdef NORNS_LINUX_DESKTOP
static Uint32 arc_draw_due(Uint32 interval, void *unused) {
    (void)interval, (void)unused;
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = show_event_type;
    ev.user.code = SDL_BRIDGE_SHOW_ARC_DRAW;
    SDL_PushEvent(&ev);
    return 0;
}
#endif

static void arc_redraw_now(void) {
    __atomic_store_n(&arc_pending, 0, __ATOMIC_RELEASE);
    if (varc == NULL) {
        return;
    }
    bool resized;
    cairo_t *cr = pane_begin(&arc_pane, &resized);
    if (cr == NULL) {
        return;
    }
#ifdef NORNS_LINUX_DESKTOP
    {
        unsigned l = __atomic_load_n(&arc_look_leds, __ATOMIC_ACQUIRE), bx = __atomic_load_n(&arc_look_box, __ATOMIC_ACQUIRE);
        varc_flat_set_colours((l >> 16) & 255, (l >> 8) & 255, l & 255, (bx >> 16) & 255, (bx >> 8) & 255, bx & 255);
    }
    if (resized || arc_geom.rot != arc_rot || arc_geom.rings != ARC_RINGS) {
#else
    if (resized) {
#endif
        ARC_GEOM(arc_pane.w, arc_pane.h, &arc_geom);
    }
    uint8_t ring[VARC_RINGS][VARC_LEDS];
    int intensity;
    vgrid_rings(varc, ring, &intensity);
#ifdef NORNS_LINUX_DESKTOP
    // MIDI MAP learn: PICK lights the four rings in turn, LISTEN blinks the ring being learned (control 7 to 10)
    if (midimap_state == 1) {
        varc_flat_set_lit((int)(midimap_phase % ARC_RINGS));
    } else if (midimap_state == 2 && midimap_control > SKIN_E3 && (midimap_phase & 1) == 0) {
        varc_flat_set_lit(midimap_control - SKIN_E3 - 1);
    } else {
        varc_flat_set_lit(-1);
    }
#endif
#ifdef NORNS_LINUX_DESKTOP
    varc_flat_draw(cr, &arc_geom, arc_pane.w, arc_pane.h, ring, intensity, arc_shown, arc_pushed, arc_key_btn != 0);
#else
    varc_skin_draw(cr, &arc_geom, arc_pane.w, arc_pane.h, ring, intensity, arc_turns, arc_pushed);
#endif
    pane_end(&arc_pane, cr);
}

#ifdef NORNS_LINUX_DESKTOP
// M59: the saved rotation of the arc window, its own file next to the grid's (norns.sh sets HOME): one number 0-3, a missing or bad file is 0
static void arc_rot_path(char *buf, size_t n) {
    const char *home = getenv("HOME");
    snprintf(buf, n, "%s/.varc-rotation", home ? home : ".");
}

static void arc_load_rot(void) {
    char path[1024];
    arc_rot_path(path, sizeof path);
    // (the same file format as the grid's vgv_load_rot, written out here: vgrid_view.h is only part of the build with VGRID_WINDOW, the arc window is not)
    arc_rot = 0;
    FILE *f = fopen(path, "r");
    if (f) {
        char buf[64];
        size_t n = fread(buf, 1, sizeof buf - 1, f);
        fclose(f);
        buf[n] = '\0';
        char *end = NULL;
        long v = strtol(buf, &end, 10);
        while (end != buf && (*end == ' ' || *end == '\t' || *end == '\r' || *end == '\n')) {
            end++;
        }
        if (end != buf && v >= 0 && v <= 3 && *end == '\0') {
            arc_rot = (int)v;
        }
    }
    arc_rot_loaded = true;
}

static void arc_save_rot(void) {
    char path[1024];
    arc_rot_path(path, sizeof path);
    FILE *f = fopen(path, "w");
    if (!f || fprintf(f, "%d\n", arc_rot & 3) < 0) {
        fprintf(stderr, "sdl_bridge: the virtual arc's rotation could not be saved (%s)\n", path);
    }
    if (f) {
        fclose(f);
    }
}

// the key of ring n as the program sees it: down while the ring's push (right button or Ctrl-click) or, for ring 1, the key button of the newer arc holds it. one message for each change, never a second down or a
// second up (the button and the ring's push together are one key)
static void arc_key_sync(int n) {
    int ch = arc_key_change(n, arc_pushed, arc_key_btn, (arc_ring_sent >> n) & 1);
    if (ch < 0) {
        return;
    }
    if (ch) {
        arc_ring_sent |= 1 << n;
    } else {
        arc_ring_sent &= ~(1 << n);
    }
    if (varc != NULL) {
        vgrid_enc_key(varc, n, ch);
    }
}

// every key up (the window closes, a share starts or ends): send = false when the device is not plugged into norns (nothing to tell)
static void arc_release_keys(bool send) {
    arc_pushed = 0;
    arc_key_btn = 0;
    arc_rot_down = 0;
    if (arc_key_mouse) {
        arc_key_mouse = 0;
        SDL_CaptureMouse(SDL_FALSE);
    }
    for (int n = 0; n < ARC_RINGS; n++) {
        if (send) {
            arc_key_sync(n);
        } else {
            arc_ring_sent &= ~(1 << n);
        }
    }
}

// ROT: the picture is turned 90 degrees clockwise in the window. nothing else changes (the program keeps its rings and its directions). the window changes shape (the rings stand up at 90 and 270),
// keeps its place and its scale, and is moved back into the screen if it would leave it (as the grid's ROTATE)
static void arc_rotate(void) {
    arc_rot = (arc_rot + 1) & 3;
    arc_save_rot();
    if (arc_pane.window != NULL && varc != NULL) {
        int uw, uh;
        ARC_UNITS(&uw, &uh);
        int ww = 1, wh = 1, wx = 0, wy = 0;
        SDL_GetWindowSize(arc_pane.window, &ww, &wh);
        SDL_GetWindowPosition(arc_pane.window, &wx, &wy);
        double k = arc_pane.uw > 0 ? (double)ww / arc_pane.uw : 1.0;
        if (arc_pane.uh > 0 && (double)wh / arc_pane.uh < k) {
            k = (double)wh / arc_pane.uh;
        }
        pane_owner_scale(&arc_pane, &k); // M68: the scale the owner made it at, not one that a screen that was too small left it at
        SDL_Rect u;
        if (usable_bounds(&u)) {
            int room_h = u.h - title_height(arc_pane.window), room_w = u.w;
            if (uh * k > room_h) {
                k = (double)room_h / uh;
            }
            if (uw * k > room_w) {
                k = (double)room_w / uw;
            }
        }
        int nw = (int)(uw * k + 0.5), nh = (int)(uh * k + 0.5);
        arc_pane.uw = uw;
        arc_pane.uh = uh;
        SDL_SetWindowMinimumSize(arc_pane.window, uw / 3, uh / 3);
        pane_set_size(&arc_pane, nw, nh);
        if (usable_bounds(&u)) {
            int top = title_height(arc_pane.window);
            if (wx + nw > u.x + u.w) {
                wx = u.x + u.w - nw;
            }
            if (wy + nh > u.y + u.h) {
                wy = u.y + u.h - nh;
            }
            if (wx < u.x) {
                wx = u.x;
            }
            if (wy < u.y + top) {
                wy = u.y + top;
            }
            place_set(&arc_pane, wx, wy); // (M66: not a move of the owner's: the saved place stays)
        }
    }
    arc_redraw();
}
#else
// the Mac: the old loop (ring pushes only)
static void arc_release_keys(bool send) {
    for (int n = 0; n < ARC_RINGS; n++) {
        if (send && varc != NULL && (arc_pushed & (1 << n))) {
            vgrid_enc_key(varc, n, 0);
        }
    }
    arc_pushed = 0;
}
#endif

static void toggle_arc(void) {
    if (varc != NULL) {
        arc_release_keys(true);
#ifdef VGRID_SHARE
        if (arc_shared) {
            osc_front_set_share(OSC_FRONT_ARC, 0); // closing the window ends the share
            share_end(OSC_FRONT_ARC, false);
            vgrid_close(varc);
            arc_trail_stop_all();
        } else
#endif
        unplug(varc);
        arc_trail_stop_all();
#ifdef VGRID_SHARE
        share_open[OSC_FRONT_ARC] = 0;
#endif
        varc = NULL;
#ifdef NORNS_LINUX_DESKTOP
        arc_open_flag = 0;
        memset(arc_key_down, 0, sizeof arc_key_down);
#endif
        pane_close(&arc_pane);
        arc_pushed = 0;
        if (arc_drag >= 0) {
            arc_drag_end();
        }
        skin.arc_open = 0;
        arrange_windows();
        redraw(true);
        return;
    }
    // lua/core/startup.lua tells an arc from a grid by its name: "monome arc..."
    varc = vgrid_open_arc(ARC_NAME, ARC_RINGS, arc_changed, NULL);
    if (varc == NULL) {
        fprintf(stderr, "sdl_bridge: virtual arc failed\n");
#ifdef NORNS_WINDOWS
        post_toast("VIRTUAL ARC FAILED: SEE LOGS/NORNS.LOG");
#endif
        return;
    }
    int uw, uh;
#ifdef NORNS_LINUX_DESKTOP
    if (!arc_rot_loaded) {
        arc_load_rot();
    }
#endif
    ARC_UNITS(&uw, &uh);
    if (pane_open(&arc_pane, "arc", uw, uh) != NULL) {
        arrange_windows();
    }
#ifdef VGRID_SHARE
    share_open[OSC_FRONT_ARC] = 1;
    if (osc_front_wanted(OSC_FRONT_ARC)) {
        share_begin(OSC_FRONT_ARC, false); // M57: the switch is on: the arc is for the other program
    } else
#endif
    plug_in(varc, ARC_NAME);
#ifdef NORNS_LINUX_DESKTOP
    arc_open_flag = 1;
#endif
    skin.arc_open = 1;
    redraw(true);
    arc_redraw();
}

// shift: 4x finer, command: 4x faster (as on the norns knobs)
static double turn_factor(void) {
    SDL_Keymod mod = SDL_GetModState();
    if (mod & KMOD_SHIFT) {
        return 0.25;
    }
    if (mod & KMOD_GUI) {
        return 4;
    }
#ifndef __APPLE__
    // Windows and Linux (M25): the Windows key (Super) opens the Start menu or the desktop's menu when it is let go: Ctrl is the faster turn here as well (a Ctrl-click is the push button, so a drag is not
    // started with it; nothing else in the arc window uses Ctrl with the wheel or a drag, and the arc keys ignore a key pressed with Ctrl). The Super key keeps working. The Mac keeps Command only
    if (mod & KMOD_CTRL) {
        return 4;
    }
#endif
    return 1;
}

static void arc_turn(int n, double ticks, bool smooth = false) {
    int t = arc_input_take(&arc_acc[n], ticks);
    if (t != 0) {
        vgrid_enc(varc, n, t);
        arc_turns[n] += t / ARC_TICKS_PER_TURN; // the script position
#ifdef NORNS_LINUX_DESKTOP
        if (smooth) {
            // M65: the scripts get the raw turn (above); the drawn knob follows it smoothly, on the frame clock (arc_frame_tick), not on the turn
            arc_fol_on[n] = true;
            arc_frame_kick();
            if (arc_n_turns == 0) {
                arc_first_sent = arc_event_sent != 0 ? arc_event_sent : SDL_GetTicks();
            }
            arc_n_turns++;
            arc_last_sent = arc_event_sent != 0 ? arc_event_sent : SDL_GetTicks();
            if (!arc_throttle) {
                arc_redraw(); // VERDANDI_ARC_THROTTLE=0 (a measuring mode): a full draw for every turn, as before M65
            }
            return;
        }
        arc_fol[n].x = arc_shown[n] = arc_turns[n]; // the mouse and the keys: the drawn knob follows at once, whatever the window is drawn
        arc_fol[n].w = 0;
#endif
        (void)smooth;
        Uint32 now = arc_event_sent != 0 ? arc_event_sent : SDL_GetTicks();
        if (arc_n_turns == 0) {
            arc_first_sent = now;
        }
        arc_n_turns++;
        arc_last_sent = now;
        arc_draw_request();
    }
}

#ifdef NORNS_LINUX_DESKTOP
// M58: ARC TRAIL (docs/port/phase-m58.md, platform/linux/arc_trail.h). a wheel that is let go while it moves keeps turning and fades. the trail comes out through arc_turn, the same path as the drag. the setting (0 off ...
// 4 longest) comes from Lua (sdl_bridge_arc_trail_config); the fixed 200 Hz clock is an SDL timer that pushes event 31 while any wheel trails
static arc_trail_t arc_trails[ARC_RINGS];
static int arc_trail_step = 0;
static int arc_trail_tau_us = 0; // the time constant of the number, microseconds (from Lua)
static bool arc_trail_inited = false;
static SDL_TimerID arc_trail_timer = 0;
static int arc_trail_pending = 0;
static Uint64 arc_trail_last = 0;

static double arc_seconds(void) {
    return (double)SDL_GetPerformanceCounter() / (double)SDL_GetPerformanceFrequency();
}

static void arc_trail_setup(void) {
    if (!arc_trail_inited) {
        for (int i = 0; i < ARC_RINGS; i++) {
            arc_trail_init(&arc_trails[i]);
        }
        arc_trail_inited = true;
    }
}

static Uint32 arc_trail_cb(Uint32 interval, void *param) {
    (void)param;
    if (!__atomic_exchange_n(&arc_trail_pending, 1, __ATOMIC_ACQ_REL)) {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = toast_event_type;
        ev.user.code = 31;
        SDL_PushEvent(&ev);
    }
    return interval;
}

// M59 (CI hook): does any wheel trail now
static int arc_trail_running(void) {
    for (int n = 0; n < ARC_RINGS; n++) {
        if (arc_trails[n].active) {
            return 1;
        }
    }
    return 0;
}
static void arc_trail_timer_stop(void) {
    if (arc_trail_timer != 0) {
        SDL_RemoveTimer(arc_trail_timer);
        arc_trail_timer = 0;
    }
    __atomic_store_n(&arc_trail_pending, 0, __ATOMIC_RELEASE);
}

// the wheel n stops at once (a press, a window closed, a share switched ...)
static void arc_trail_stop_ring(int n) {
    arc_trail_setup();
    if (n >= 0 && n < ARC_RINGS) {
        arc_trail_stop(&arc_trails[n]);
    }
}

static void arc_trail_stop_all(void) {
    arc_trail_setup();
    for (int i = 0; i < ARC_RINGS; i++) {
        arc_trail_stop(&arc_trails[i]);
    }
    arc_trail_timer_stop();
}

// a motion of a drag of wheel n (ticks as sent): the history of the release speed
static void arc_trail_note(int n, double ticks) {
    if (arc_trail_step <= 0 || n < 0 || n >= ARC_RINGS) {
        return;
    }
    arc_trail_setup();
    arc_trail_sample(&arc_trails[n], arc_seconds(), ticks);
}

// the left button is let go (or lost) on wheel n: the trail starts if it moves
static void arc_trail_let_go(int n) {
    if (n < 0 || n >= ARC_RINGS) {
        return;
    }
    arc_trail_setup();
    if (arc_trail_step > 0 && arc_trail_release(&arc_trails[n], arc_seconds(), arc_trail_step) && arc_trail_timer == 0) {
        arc_trail_last = SDL_GetPerformanceCounter();
        arc_trail_timer = SDL_AddTimer(5, arc_trail_cb, NULL);
    }
}

// M65: the touch of the encoder that drives ring n. a touch ON is the hand on the wheel: a coast stops at once for the scripts (the drawn ring brakes in about ARC_TRAIL_FOLLOW_TIME, see arc_frame_tick) and the flywheel
// starts from rest. a touch OFF is ignored (a controller reports it 80 to 170 ms after the knob stopped, too late to be useful; the wheel is "let go" when the turns stop, see arc_trail_tick): it only writes the log
static void arc_trail_touched(int n, bool down) {
    arc_trail_setup();
    arc_trail_t *tr = &arc_trails[n];
    double err = (arc_fol[n].x - arc_turns[n]) * ARC_TICKS_PER_TURN; // how far the drawn ring is from the script position, ticks
    if (down) {
        bool was_running = tr->active != 0;
        double v = tr->v;
        arc_trail_stop(tr);
        fprintf(stderr, "arc trail: touch on, ring %d%s, drawn ring %.1f ticks from the script position\n", n + 1, was_running ? " (a running coast stopped for the scripts)" : "", err);
        if (was_running) {
            fprintf(stderr, "arc trail: ring %d coast stopped by the touch at %.0f ticks/s\n", n + 1, v);
        }
    } else {
        fprintf(stderr, "arc trail: touch off, ring %d (ignored), %s, speed at the lift %.0f ticks/s, drawn ring %.1f ticks from the script position\n", n + 1, tr->active ? "coasting" : (tr->fly_on ? "turning" : "not coasting"),
                tr->active ? tr->v : (tr->fly_on ? tr->fly_acc / ARC_TRAIL_FLY_TIME : 0.0), err);
    }
    fflush(stderr);
}

static void arc_trail_timer_start(void) {
    if (arc_trail_timer == 0) {
        arc_trail_last = SDL_GetPerformanceCounter();
        arc_trail_timer = SDL_AddTimer(5, arc_trail_cb, NULL);
    }
}

// M60/M65: a turn from outside the window (a mapped encoder) reaches ring n: it feeds the flywheel, and a coast that runs on the ring ends (the hand is on the knob again; the new speed starts from the coast's speed)
static void arc_trail_turn_in(int n, double ticks) {
    if (n < 0 || n >= ARC_RINGS) {
        return;
    }
    arc_trail_setup();
    arc_trail_t *tr = &arc_trails[n];
    if (arc_trail_step <= 0) {
        return; // ARC TRAIL OFF: the turns go to the scripts and the drawn ring only
    }
    if (tr->dbg_turns == 0 && !tr->active) {
        fprintf(stderr, "arc trail: first turn of ring %d (%.1f ticks), number %d\n", n + 1, ticks, arc_trail_step);
        fflush(stderr);
    }
    arc_trail_fly_turn(tr, arc_seconds(), ticks);
    arc_trail_timer_start();
}

// event 31: the clock ticked. the real time since the last tick (at most 0.1 s: after a stall the coast does not jump) is run in fixed steps. a wheel whose turns stopped for ARC_TRAIL_COAST_GAP is let go: it coasts
static void arc_trail_tick(void) {
    __atomic_store_n(&arc_trail_pending, 0, __ATOMIC_RELEASE);
    Uint64 now = SDL_GetPerformanceCounter();
    double elapsed = (double)(now - arc_trail_last) / (double)SDL_GetPerformanceFrequency();
    arc_trail_last = now;
    if (elapsed > 0.1) {
        elapsed = 0.1;
    }
    int step = __atomic_load_n(&arc_trail_step, __ATOMIC_ACQUIRE);
    double tau = (double)__atomic_load_n(&arc_trail_tau_us, __ATOMIC_ACQUIRE) / 1e6;
    bool any = false;
    for (int n = 0; n < ARC_RINGS; n++) {
        arc_trail_t *tr = &arc_trails[n];
        if (varc == NULL) {
            arc_trail_stop(tr);
            continue;
        }
        double el = elapsed;
        if (tr->fly_on && !tr->active) {
            double gap = arc_seconds() - tr->fly_t;
            int started = arc_trail_fly_coast(tr, arc_seconds(), step, tau);
            static const char *why[] = {"started", "ARC TRAIL is OFF", "no turn", "late", "under the minimum speed", "too few turns (a click, not a flick)"};
            int w = tr->dbg_why >= 0 && tr->dbg_why <= ARC_TRAIL_WHY_FEW ? tr->dbg_why : ARC_TRAIL_WHY_NOTURNS;
            if (started || (!tr->fly_on && !tr->active)) {
                fprintf(stderr, "arc trail: let go, ring %d, number %d, %.0f ms after the last turn, flywheel speed %.0f ticks/s (minimum %.0f): %s\n", n + 1, step, gap * 1000.0, tr->dbg_v, ARC_TRAIL_COAST_MIN, started ? "COAST started" : why[w]);
                fflush(stderr);
            }
            if (started) {
                el = 0; // the coast's clock already holds the gap
            }
        }
        if (tr->active) {
            double k = arc_trail_advance(tr, el, step, tau);
            if (k != 0) {
                arc_turn(n, k, tr->touch != 0);
            }
        }
        any = any || tr->active || tr->fly_on;
    }
    if (!any) {
        arc_trail_timer_stop();
    }
}

// ---- M65: the frame clock of the drawn ring. every ARC_TRAIL_FRAME_MS (at most as fast as a draw is done) each ring that is on its way to the script position steps its follower by the REAL time that passed (the exact
// critically damped solution: the same at any frame rate) and the window is drawn with the sub-tick angle. nothing here changes what the scripts get
static SDL_TimerID arc_frame_timer = 0;
static int arc_frame_pending = 0;
static Uint64 arc_frame_last = 0;
#define ARC_REC_MAX 4096
static struct {
    int ring, n;
    double base; // the script position (ticks) when the record began: the record is relative to it
    Uint64 t0;
    float ms[ARC_REC_MAX], shown[ARC_REC_MAX], script[ARC_REC_MAX];
} arc_rec;

static Uint32 arc_frame_cb(Uint32 interval, void *param) {
    (void)param;
    if (!__atomic_exchange_n(&arc_frame_pending, 1, __ATOMIC_ACQ_REL)) {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = toast_event_type;
        ev.user.code = 32;
        SDL_PushEvent(&ev);
    }
    return interval;
}

static void arc_frame_kick(void) {
    if (arc_frame_timer == 0) {
        arc_frame_last = SDL_GetPerformanceCounter();
        arc_frame_timer = SDL_AddTimer(ARC_TRAIL_FRAME_MS, arc_frame_cb, NULL);
    }
}

static void arc_frame_stop(void) {
    if (arc_frame_timer != 0) {
        SDL_RemoveTimer(arc_frame_timer);
        arc_frame_timer = 0;
    }
    __atomic_store_n(&arc_frame_pending, 0, __ATOMIC_RELEASE);
}

static void arc_frame_tick(void) {
    __atomic_store_n(&arc_frame_pending, 0, __ATOMIC_RELEASE);
    Uint64 now = SDL_GetPerformanceCounter();
    double dt = (double)(now - arc_frame_last) / (double)SDL_GetPerformanceFrequency();
    arc_frame_last = now;
    if (dt > 0.1) {
        dt = 0.1;
    } else if (dt < 0) {
        dt = 0;
    }
    bool moving = false;
    for (int n = 0; n < ARC_RINGS; n++) {
        if (!arc_fol_on[n]) {
            continue;
        }
        arc_follow_step(&arc_fol[n], arc_turns[n], dt, ARC_TRAIL_FOLLOW_TIME);
        if (varc == NULL || arc_follow_settled(&arc_fol[n], arc_turns[n], ARC_TICKS_PER_TURN)) {
            arc_fol[n].x = arc_turns[n]; // lands on the script position exactly
            arc_fol[n].w = 0;
            arc_fol_on[n] = false;
        } else {
            moving = true;
        }
        arc_shown[n] = arc_fol[n].x;
    }
    if (arc_rec_on && arc_rec.n < ARC_REC_MAX) {
        if (arc_rec.n == 0) {
            arc_rec.t0 = now;
        }
        int i = arc_rec.n++;
        arc_rec.ms[i] = (float)((double)(now - arc_rec.t0) * 1000.0 / (double)SDL_GetPerformanceFrequency());
        arc_rec.shown[i] = (float)(arc_shown[arc_rec.ring] * ARC_TICKS_PER_TURN - arc_rec.base);
        arc_rec.script[i] = (float)(arc_turns[arc_rec.ring] * ARC_TICKS_PER_TURN - arc_rec.base);
    }
    arc_redraw();
    if (!moving) {
        arc_frame_stop();
    }
}

// M59: ARC LEDS and ARC BOX (SYSTEM > LOOK), any thread: packed 0xRRGGBB; the SDL thread takes them when it draws
void sdl_bridge_arc_look(int lr, int lg, int lb, int br, int bg, int bb) {
    __atomic_store_n(&arc_look_leds, ((unsigned)(lr & 255) << 16) | ((unsigned)(lg & 255) << 8) | (unsigned)(lb & 255), __ATOMIC_RELEASE);
    __atomic_store_n(&arc_look_box, ((unsigned)(br & 255) << 16) | ((unsigned)(bg & 255) << 8) | (unsigned)(bb & 255), __ATOMIC_RELEASE);
    arc_changed(NULL); // a redraw
}
// M66: GRID LEDS and GRID (THEME page), any thread
void sdl_bridge_grid_look(int lr, int lg, int lb, int pr, int pg, int pb) {
    __atomic_store_n(&grid_look_leds, ((unsigned)(lr & 255) << 16) | ((unsigned)(lg & 255) << 8) | (unsigned)(lb & 255), __ATOMIC_RELEASE);
    __atomic_store_n(&grid_look_plate, ((unsigned)(pr & 255) << 16) | ((unsigned)(pg & 255) << 8) | (unsigned)(pb & 255), __ATOMIC_RELEASE);
    grid_changed(NULL);
}
// M66: RESET WINDOWS (THEME), any thread: the grid and arc windows go back to the automatic place
void sdl_bridge_windows_reset(void) {
    sdl_bridge_show_control(SDL_BRIDGE_SHOW_WINDOWS_RESET, 0, 0);
}
// M66, CI only (VERDANDI_TEST_HOOKS=1), main thread. op 1 / 2: the owner drags the grid / arc window to x, y (the move is made and noted as the owner's); op 3: one line "pane report N: ..." with where the windows are
// and what is saved (in norns.log and in pane_report.log); op 4 / 5: the grid / arc window is closed or opened as its toggle does (the CI has no mouse for the window's own button)
static void pane_test(int op, int x, int y, int token) {
    pane_t *panes[2] = {&grid_pane, &arc_pane};
    if ((op == 1 || op == 2) && panes[op - 1]->window != NULL) {
        SDL_SetWindowPosition(panes[op - 1]->window, x, y);
        place_moved(panes[op - 1], x, y, true);
        return;
    }
    if ((op == 6 || op == 7) && panes[op - 6]->window != NULL) {
        SDL_SetWindowSize(panes[op - 6]->window, x, y); // M67: the owner drags the window larger or smaller (op 6 the grid, op 7 the arc)
        place_sized(panes[op - 6], x, y, true);          // M68: noted as the owner's, as the size event of a real drag is
        return;
    }
    // M68: ROT of the grid (8), ROT of the arc (9), the key count of the grid (10: x = 1, 2, 3 for 64, 128, 256), as their buttons do
    if (op == 8 || op == 9 || op == 10) {
#ifdef VGRID_WINDOW
        if (op == 8 && grid_pane.window != NULL) {
            grid_rotate();
        } else
#endif
        if (op == 9 && arc_pane.window != NULL) {
            arc_rotate();
        } else if (op == 10) {
            grid_set_size(x);
        }
        return;
    }
    if (op == 4 || op == 5) {
        if (op == 4) {
            toggle_grid();
        } else {
            toggle_arc();
        }
        return;
    }
    if (op != 3) {
        return;
    }
    char line[800];
    int n = snprintf(line, sizeof line, "pane report %d:", token);
    for (int i = 0; i < 2; i++) {
        pane_t *p = panes[i];
        pane_place_t *pl = place_of(p);
        place_load(p);
        const char *name = i == 0 ? "grid" : "arc";
        if (p->window != NULL) {
            int wx = 0, wy = 0, ww = 0, wh = 0;
            SDL_GetWindowPosition(p->window, &wx, &wy);
            SDL_GetWindowSize(p->window, &ww, &wh);
            n += snprintf(line + n, sizeof line - n, " %s=%d,%d,%dx%d %s_u=%dx%d", name, wx, wy, ww, wh, name, p->uw, p->uh);
        } else {
            n += snprintf(line + n, sizeof line - n, " %s=-", name);
        }
        if (pl->saved.has_pos) {
            n += snprintf(line + n, sizeof line - n, " %s_saved=%d,%d", name, pl->saved.x, pl->saved.y);
        } else {
            n += snprintf(line + n, sizeof line - n, " %s_saved=-", name);
        }
        // M68: the remembered size and the units of its shape
        if (pl->saved.has_size && pl->saved.has_units) {
            n += snprintf(line + n, sizeof line - n, " %s_size=%dx%d@%dx%d", name, pl->saved.w, pl->saved.h, pl->saved.uw, pl->saved.uh);
        } else {
            n += snprintf(line + n, sizeof line - n, " %s_size=-", name);
        }
    }
    {
        SDL_Rect ub = {0, 0, 0, 0};
        usable_bounds(&ub);
        n += snprintf(line + n, sizeof line - n, " usable=%dx%d", ub.w, ub.h); // M68: the room the windows have (the clamp of a big saved size)
    }
    n += snprintf(line + n, sizeof line - n, " gridkeys=%d", grid_size > 0 ? vgrid_sizes[grid_size][0] * vgrid_sizes[grid_size][1] : 0); // M67: the key count (64, 128, 256)
    fprintf(stderr, "%s\n", line);
    fflush(stderr);
    const char *home = getenv("HOME");
    if (home != NULL) {
        std::string path = std::string(home) + "/pane_report.log";
        FILE *f = fopen(path.c_str(), "a");
        if (f != NULL) {
            fprintf(f, "%s\n", line);
            fclose(f);
        }
    }
}
int sdl_bridge_pane_test(int op, int x, int y, int token) {
    const char *e = getenv("VERDANDI_TEST_HOOKS");
    if (e == NULL || strcmp(e, "1") != 0 || the_window == NULL || show_event_type == (Uint32)-1) {
        return 0;
    }
    // one int each way: n = op * 2^24 + token (0 to 2^24 - 1); value = (x + 32768) * 65536 + y + 32768
    sdl_bridge_show_control(SDL_BRIDGE_SHOW_PANE_TEST, (op << 24) | (token & 0xFFFFFF), (int)((((unsigned)(x + 32768) & 0xFFFF) << 16) | ((unsigned)(y + 32768) & 0xFFFF)));
    return 1;
}
void sdl_bridge_arc_trail_config(int step, int tau_us) {
    __atomic_store_n(&arc_trail_tau_us, tau_us < 0 ? 0 : tau_us, __ATOMIC_RELEASE);
    __atomic_store_n(&arc_trail_step, step < 0 ? 0 : (step >= ARC_TRAIL_STEPS ? ARC_TRAIL_STEPS - 1 : step), __ATOMIC_RELEASE);
}
#else
// the Mac has no trail and no arc look: the Lua calls exist (weaver.cc registers them everywhere) and do nothing
void sdl_bridge_arc_trail_config(int, int) {}
int sdl_bridge_arc_trail_stop(void) {
    return 0;
}
int sdl_bridge_arc_key(int) {
    return 0;
}
void sdl_bridge_arc_look(int, int, int, int, int, int) {}
void sdl_bridge_grid_look(int, int, int, int, int, int) {}
void sdl_bridge_windows_reset(void) {}
int sdl_bridge_pane_test(int, int, int, int) {
    return 0;
}
int sdl_bridge_arc_touch(int, int) {
    return 0;
}
static void arc_trail_turn_in(int, double) {}
static void arc_trail_touched(int, bool) {}
static void arc_trail_stop_ring(int) {}
static void arc_trail_stop_all(void) {}
static void arc_trail_note(int, double) {}
static void arc_trail_let_go(int) {}
#endif

static double arc_angle_at(int n, int x, int y, double *dist) {
    double px, py, cx, cy;
    pane_pixels(&arc_pane, x, y, &px, &py);
    ARC_CENTER(&arc_geom, n, &cx, &cy);
    *dist = hypot(px - cx, py - cy) / (arc_geom.s > 0 ? arc_geom.s : 1);
    return atan2(py - cy, px - cx);
}

static void arc_drag_end(void) {
    arc_drag = -1;
    arc_captured = false;
    SDL_CaptureMouse(SDL_FALSE);
}

#ifdef VGRID_SHARE
// M57: SHARE GRID / SHARE ARC (docs/port/phase-m57.md). the SDL thread applies what the switches say (osc_front_set_share, from Lua, asks through event 30)

// the device goes from norns to the other program. plugged: it is in norns' device list now (it comes out; the real grid in slot 1, if any, gets what the script drew, M45)
static void share_begin(int kind, bool plugged) {
    if (kind == OSC_FRONT_GRID) {
        if (vgrid == NULL) {
            return;
        }
        // keys held now are let go the old way: the script sees them up before the device is gone
        for (int r = 0; r < VGRID_MAX; r++) {
            for (int c = 0; c < VGRID_MAX; c++) {
                if (plugged && GRID_DOWN_FLAGS(r, c) != 0) {
                    vgrid_key(vgrid, c, r, 0);
                }
            }
        }
        memset(grid_held, 0, sizeof grid_held);
        vgv_device_gone(&grid_multi);
        if (plugged) {
            char other[512];
            if (dev_list_grid_peer(other, sizeof other)) {
                dev_list_grid_copy_leds(vgrid_path(vgrid), other);
            }
            const char *path = vgrid_path(vgrid);
            ON_DEVICE_THREAD(dev_list_remove(DEV_TYPE_MONOME, path));
        }
        int cols = vgrid_sizes[grid_size][0], rows = vgrid_sizes[grid_size][1];
        vgrid_win_set_sink(vgrid, osc_front_device_event, (void *)(intptr_t)OSC_FRONT_GRID);
        if (osc_front_attach(OSC_FRONT_GRID, cols, rows, vgrid) <= 0) {
            vgrid_win_set_sink(vgrid, NULL, NULL);
            osc_front_set_share(OSC_FRONT_GRID, 0);
            post_toast("SHARE GRID: COULD NOT START");
            plug_in(vgrid, "virtual grid");
            return;
        }
        grid_shared = true;
        grid_redraw();
    } else {
        if (varc == NULL) {
            return;
        }
        arc_release_keys(plugged);
        if (plugged) {
            const char *path = vgrid_path(varc);
            ON_DEVICE_THREAD(dev_list_remove(DEV_TYPE_MONOME, path));
        }
        arc_pushed = 0;
        arc_trail_stop_all(); // M58: a share starts: no wheel trails on into the other program
        if (arc_drag >= 0) {
            arc_drag_end();
        }
        vgrid_win_set_sink(varc, osc_front_device_event, (void *)(intptr_t)OSC_FRONT_ARC);
        if (osc_front_attach(OSC_FRONT_ARC, 0, 0, varc) <= 0) {
            vgrid_win_set_sink(varc, NULL, NULL);
            osc_front_set_share(OSC_FRONT_ARC, 0);
            post_toast("SHARE ARC: COULD NOT START");
            plug_in(varc, ARC_NAME);
            return;
        }
        arc_shared = true;
        arc_redraw();
    }
}

// the share ends: the other program is told (/serialosc/remove), the keys held are let go to it. replug: the device goes back to norns (the slot rules of M45 decide where)
static void share_end(int kind, bool replug) {
    if (kind == OSC_FRONT_GRID) {
        if (!grid_shared) {
            return;
        }
        for (int r = 0; r < VGRID_MAX; r++) {
            for (int c = 0; c < VGRID_MAX; c++) {
                if (vgrid != NULL && GRID_DOWN_FLAGS(r, c) != 0) {
                    vgrid_key(vgrid, c, r, 0);
                }
            }
        }
        memset(grid_held, 0, sizeof grid_held);
        vgv_device_gone(&grid_multi);
        osc_front_detach(OSC_FRONT_GRID);
        if (vgrid != NULL) {
            vgrid_win_set_sink(vgrid, NULL, NULL);
        }
        grid_shared = false;
        if (replug && vgrid != NULL) {
            plug_in(vgrid, "virtual grid");
            char other[512];
            if (dev_list_grid_peer(other, sizeof other)) {
                dev_list_grid_copy_leds(other, vgrid_path(vgrid));
            }
            grid_redraw();
        }
    } else {
        if (!arc_shared) {
            return;
        }
        arc_release_keys(varc != NULL);
        arc_pushed = 0;
        arc_trail_stop_all(); // M58: the share ends: no wheel trails on into norns
        if (arc_drag >= 0) {
            arc_drag_end();
        }
        osc_front_detach(OSC_FRONT_ARC);
        if (varc != NULL) {
            vgrid_win_set_sink(varc, NULL, NULL);
        }
        arc_shared = false;
        if (replug && varc != NULL) {
            plug_in(varc, ARC_NAME);
            arc_redraw();
        }
    }
}

// event 30: a switch changed. on: the window opens if it is closed (the open path shares it), or the open device is taken out of norns. off: the device goes back
static void share_apply(void) {
    for (int kind = 0; kind < OSC_FRONT_KINDS; kind++) {
        bool want = osc_front_wanted(kind) != 0;
        bool have = kind == OSC_FRONT_GRID ? grid_shared : arc_shared;
        if (want && !have) {
            bool open = kind == OSC_FRONT_GRID ? vgrid != NULL : varc != NULL;
            if (!open) {
                if (kind == OSC_FRONT_GRID) {
                    toggle_grid();
                } else {
                    toggle_arc();
                }
                open = kind == OSC_FRONT_GRID ? vgrid != NULL : varc != NULL;
                if (!open) {
                    osc_front_set_share(kind, 0); // the window could not be opened
                }
            } else {
                share_begin(kind, true);
            }
        } else if (!want && have) {
            share_end(kind, true);
        }
    }
    redraw(true);
}

void sdl_bridge_share_changed(void) {
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = toast_event_type;
    ev.user.code = 30;
    SDL_PushEvent(&ev);
}

// for Lua (_norns.share_status): is the window of this kind open (1/0)
int sdl_bridge_share_open(int kind) {
    return kind >= 0 && kind < OSC_FRONT_KINDS ? share_open[kind] : 0;
}
#endif

static void arc_button(const SDL_MouseButtonEvent *b) {
    double px, py;
    pane_pixels(&arc_pane, b->x, b->y, &px, &py);
    int n = ARC_HIT(&arc_geom, px, py);
#ifdef NORNS_LINUX_DESKTOP
    if (midimap_armed) {
        // MIDI MAP learn: a click on a ring picks it (nothing turns or is pushed); a click elsewhere in the window ends a pick
        if (b->type == SDL_MOUSEBUTTONDOWN) {
            if (n >= 0) {
                call_lua("midimap_pick", {"a", std::to_string(n + 1)});
            } else {
                call_lua("midimap_pick", {"x", "0"});
            }
        }
        return;
    }
#endif
    bool ctrl = (SDL_GetModState() & KMOD_CTRL) != 0;
#ifdef NORNS_LINUX_DESKTOP
    // M59: ROT acts when the left button is let go over it (as the grid's), the key button of the newer arc is momentary with the left button and latches with the right one. neither is a press on a
    // wheel: a trail goes on
    if (b->button == SDL_BUTTON_LEFT && b->type == SDL_MOUSEBUTTONUP && arc_rot_down) {
        arc_rot_down = 0;
        if (varc_flat_hit_rot(&arc_geom, px, py)) {
            arc_rotate();
        }
        return;
    }
    if (b->button == SDL_BUTTON_LEFT && b->type == SDL_MOUSEBUTTONUP && arc_key_mouse) {
        arc_key_mouse = 0;
        arc_key_btn = arc_btn_left(arc_key_btn, 0);
        SDL_CaptureMouse(SDL_FALSE);
        arc_key_sync(0);
        arc_redraw();
        return;
    }
    if (b->type == SDL_MOUSEBUTTONDOWN && arc_drag < 0) {
        if (b->button == SDL_BUTTON_LEFT && varc_flat_hit_rot(&arc_geom, px, py)) {
            arc_rot_down = 1;
            return;
        }
        if (varc_flat_hit_button(&arc_geom, px, py)) {
            if (b->button == SDL_BUTTON_LEFT) {
                if (!arc_key_mouse) {
                    arc_key_mouse = 1;
                    arc_key_btn = arc_btn_left(arc_key_btn, 1);
                    SDL_CaptureMouse(SDL_TRUE);
                }
            } else if (b->button == SDL_BUTTON_RIGHT) {
                arc_key_btn = arc_btn_right(arc_key_btn); // the right click: the first holds the key down, the next lets it go
            } else {
                return;
            }
            arc_key_sync(0);
            arc_redraw();
            return;
        }
    }
#endif
    if (b->button == SDL_BUTTON_LEFT && !ctrl) {
        if (b->type == SDL_MOUSEBUTTONDOWN && n >= 0 && arc_drag < 0) {
            double d;
            arc_trail_stop_ring(n); // M58: a press on a trailing wheel stops it at once
            arc_drag = n;
            arc_last = arc_angle_at(n, b->x, b->y, &d); // round the ring
            arc_last_y = py;                            // up and down
            // the mouse stays ours until the button is let go, also outside the ring and the window (the motion and the release still come here)
            arc_captured = true;
            SDL_CaptureMouse(SDL_TRUE);
        } else if (b->type == SDL_MOUSEBUTTONUP && arc_drag >= 0) {
            int was = arc_drag;
            arc_drag_end();
            arc_trail_let_go(was); // M58: the wheel keeps turning if it was moving
        }
        return;
    }
    // right button (or ctrl-click): the push button, held while the mouse button is
    if (b->type == SDL_MOUSEBUTTONDOWN && n >= 0 && !(arc_pushed & (1 << n))) {
        arc_trail_stop_ring(n); // M58: the push button is a press on the wheel too
        arc_pushed |= 1 << n;
#ifdef NORNS_LINUX_DESKTOP
        arc_key_sync(n);
#else
        vgrid_enc_key(varc, n, 1);
#endif
        arc_redraw();
    } else if (b->type == SDL_MOUSEBUTTONUP && arc_pushed) {
#ifdef NORNS_LINUX_DESKTOP
        arc_pushed = 0;
        for (int i = 0; i < ARC_RINGS; i++) {
            arc_key_sync(i);
        }
#else
        for (int i = 0; i < ARC_RINGS; i++) {
            if (arc_pushed & (1 << i)) {
                vgrid_enc_key(varc, i, 0);
            }
        }
        arc_pushed = 0;
#endif
        arc_redraw();
    }
}

static void arc_motion(const SDL_MouseMotionEvent *m) {
#ifdef NORNS_LINUX_DESKTOP
    // a release of the key button that never came (the system took the mouse away): the key goes up with the first motion without the left button
    if (arc_key_mouse && !(m->state & SDL_BUTTON_LMASK)) {
        arc_key_mouse = 0;
        arc_key_btn = arc_btn_left(arc_key_btn, 0);
        SDL_CaptureMouse(SDL_FALSE);
        arc_key_sync(0);
        arc_redraw();
    }
#endif
    if (arc_drag < 0) {
        return;
    }
    // a release that never came (the system took the mouse away): the drag ends with the first motion without the left button
    if (!(m->state & SDL_BUTTON_LMASK)) {
        int was = arc_drag;
        arc_drag_end();
        arc_trail_let_go(was);
        return;
    }
    if (arc_drag_updown) {
        // up is clockwise: the distance moved (in units of the window, so a bigger window is not touchier) decides how far. only y counts; the pointer may be anywhere, also outside the window
        double px, py;
        pane_pixels(&arc_pane, m->x, m->y, &px, &py);
        double k = arc_input_ud_ticks(&arc_last_y, py, arc_geom.s, turn_factor());
        arc_trail_note(arc_drag, k);
        arc_turn(arc_drag, k);
        return;
    }
    // round the knob: clockwise is up. near the centre the angle jumps, so it waits there
    double d, a = arc_angle_at(arc_drag, m->x, m->y, &d);
    if (d < ARC_DRAG_DEAD_ZONE) {
        return;
    }
    double da = arc_input_angle_step(a, arc_last);
    arc_last = a;
    double k = arc_input_drag_ticks(da, turn_factor());
    arc_trail_note(arc_drag, k);
    arc_turn(arc_drag, k);
}

// the wheel at window point mx,my: over a ring it turns that ring
static void arc_wheel_at(int mx, int my, double dy, bool flipped) {
    double px, py;
    pane_pixels(&arc_pane, mx, my, &px, &py);
    int n = ARC_HIT(&arc_geom, px, py);
    if (n < 0) {
        return;
    }
    // M58: a wheel notch starts no trail (a notch has no release) but it is a hand on the wheel: it stops a trail that runs
    arc_trail_stop_ring(n);
    arc_turn(n, arc_input_wheel_ticks(dy, flipped, turn_factor()));
}

static void arc_wheel(const SDL_MouseWheelEvent *w) {
    int mx, my;
    SDL_GetMouseState(&mx, &my);
    arc_wheel_at(mx, my, w->preciseY != 0 ? w->preciseY : w->y, w->direction == SDL_MOUSEWHEEL_FLIPPED);
}

#ifdef NORNS_WINDOWS
// CI only (VERDANDI_TEST_HOOKS=1, _norns.arc_test): the arc window is driven through the same functions the mouse events call, at points computed from the ring
// geometry, and its picture is saved. docs/port/phase-m13.md
static bool arc_test_enabled(void) {
    const char *e = getenv("VERDANDI_TEST_HOOKS");
    return e != NULL && strcmp(e, "1") == 0;
}

// a point in the window, in window points: ring n, angle (radians, 0 = right, clockwise), dist units from its centre
static void arc_test_point(int n, double angle, double dist, int *x, int *y) {
    int ww = 1, wh = 1;
    SDL_GetWindowSize(arc_pane.window, &ww, &wh);
    double k = arc_pane.w > 0 && ww > 0 ? (double)arc_pane.w / ww : 1, cx, cy;
    ARC_CENTER(&arc_geom, n, &cx, &cy);
    *x = (int)lround((cx + cos(angle) * dist * arc_geom.s) / k);
    *y = (int)lround((cy + sin(angle) * dist * arc_geom.s) / k);
}

static int arc_test(int what, int n, int value) {
    if (varc == NULL || n < 0 || n >= ARC_RINGS) {
        return 0;
    }
    int x, y;
    SDL_MouseButtonEvent b;
    SDL_zero(b);
    b.windowID = SDL_GetWindowID(arc_pane.window);
    switch (what) {
    case 1: // wheel: value in hundredths of a notch
        arc_test_point(n, 0, 40, &x, &y);
        arc_wheel_at(x, y, value / 100.0, false);
        return 1;
    case 2: { // drag: value degrees clockwise round ring n, in steps of 3 degrees, from the top
        double start = -M_PI / 2, step = (value < 0 ? -3.0 : 3.0) * M_PI / 180;
        int was_ud = arc_drag_updown;
        arc_drag_updown = 0; // this case is the drag round the ring: the way is forced for the run (on Windows the saved default is up and down; the setting is put back below)
        arc_test_point(n, start, 40, &x, &y);
        b.type = SDL_MOUSEBUTTONDOWN;
        b.button = SDL_BUTTON_LEFT;
        b.x = x;
        b.y = y;
        arc_button(&b);
        int steps = abs(value) / 3;
        for (int i = 1; i <= steps; i++) {
            SDL_MouseMotionEvent m;
            SDL_zero(m);
            m.state = SDL_BUTTON_LMASK; // as a real motion event with the left button held
            arc_test_point(n, start + i * step, 40, &m.x, &m.y);
            arc_motion(&m);
        }
        b.type = SDL_MOUSEBUTTONUP;
        arc_button(&b);
        arc_drag_updown = was_ud;
        return 1;
    }
    case 3: // ring press (the right button): value 1 down, 0 up
        arc_test_point(n, 0, 40, &x, &y);
        b.type = value ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
        b.button = SDL_BUTTON_RIGHT;
        b.x = x;
        b.y = y;
        arc_button(&b);
        return 1;
    case 5:   // drag up and down (value pixels up, negative down; 3 points a step; the pointer may leave the window), no key held
    case 6:   // the same with Shift held
    case 7: { // the same with Ctrl held (let down after the press: with Ctrl at the press it is the push button)
        // the same functions the mouse events call. the way is forced to up and down for the run (the saved setting is put back); what is logged is read by CI (windows/ci/maiden_probe.py, VERDANDI_PROBE=arc)
        int was = arc_drag_updown;
        arc_drag_updown = 1;
        SDL_SetModState(KMOD_NONE);
        arc_test_point(n, -M_PI / 2, 40, &x, &y);
        b.type = SDL_MOUSEBUTTONDOWN;
        b.button = SDL_BUTTON_LEFT;
        b.x = x;
        b.y = y;
        arc_button(&b);
        SDL_SetModState(what == 6 ? KMOD_SHIFT : what == 7 ? KMOD_CTRL : KMOD_NONE);
        int steps = (abs(value) + 2) / 3, y0 = y;
        for (int i = 1; i <= steps; i++) {
            SDL_MouseMotionEvent m;
            SDL_zero(m);
            m.state = SDL_BUTTON_LMASK;
            m.x = x;
            m.y = y0 - (value < 0 ? -1 : 1) * (i * 3 > abs(value) ? abs(value) : i * 3); // y grows downward: up is smaller
            arc_motion(&m);
        }
        bool held = arc_captured && arc_drag == n;
        SDL_SetModState(KMOD_NONE);
        b.type = SDL_MOUSEBUTTONUP;
        arc_button(&b);
        fprintf(stderr, "arc test: updown drag ring %d, %d px, mod %s: ended at y %d (the window is %d high), drag held and capture asked until the release: %s, after the release: capture %s drag %s\n", n + 1,
                value, what == 6 ? "shift" : what == 7 ? "ctrl" : "none", y0 - value, arc_pane.h, held ? "yes" : "NO", arc_captured ? "STILL ASKED" : "off", arc_drag >= 0 ? "STILL ON" : "off");
        fflush(stderr);
        arc_drag_updown = was;
        return 1;
    }
    case 8:   // M59: the key button, the left button: value 1 down, 0 up (momentary)
    case 9: { // the same with the right button: one click (down and up); the first latches the key, the next lets it go
        double bx, by;
        varc_flat_button_center(&arc_geom, &bx, &by);
        int ww = 1;
        SDL_GetWindowSize(arc_pane.window, &ww, &y);
        double k = arc_pane.w > 0 && ww > 0 ? (double)arc_pane.w / ww : 1;
        b.x = (int)lround(bx / k);
        b.y = (int)lround(by / k);
        if (what == 8) {
            b.type = value ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
            b.button = SDL_BUTTON_LEFT;
            arc_button(&b);
        } else {
            b.button = SDL_BUTTON_RIGHT;
            b.type = SDL_MOUSEBUTTONDOWN;
            arc_button(&b);
            b.type = SDL_MOUSEBUTTONUP;
            arc_button(&b);
        }
        return 1;
    }
    case 10: { // the ROT button clicked (press and release)
        double rx, ry;
        varc_flat_rot_center(&arc_geom, &rx, &ry);
        int ww = 1, wh = 1;
        SDL_GetWindowSize(arc_pane.window, &ww, &wh);
        double k = arc_pane.w > 0 && ww > 0 ? (double)arc_pane.w / ww : 1;
        b.x = (int)lround(rx / k);
        b.y = (int)lround(ry / k);
        b.button = SDL_BUTTON_LEFT;
        b.type = SDL_MOUSEBUTTONDOWN;
        arc_button(&b);
        b.type = SDL_MOUSEBUTTONUP;
        arc_button(&b);
        return 1;
    }
    case 11: { // a flick: value degrees clockwise round ring n in steps of 6 degrees six milliseconds apart (a real pointer's time), then the release. a trail (ARC TRAIL) goes on by itself after it
        double start = -M_PI / 2, step = (value < 0 ? -6.0 : 6.0) * M_PI / 180;
        int was_ud = arc_drag_updown;
        arc_drag_updown = 0;
        arc_test_point(n, start, 40, &x, &y);
        b.type = SDL_MOUSEBUTTONDOWN;
        b.button = SDL_BUTTON_LEFT;
        b.x = x;
        b.y = y;
        arc_button(&b);
        int steps = abs(value) / 6;
        for (int i = 1; i <= steps; i++) {
            SDL_MouseMotionEvent m;
            SDL_zero(m);
            m.state = SDL_BUTTON_LMASK;
            arc_test_point(n, start + i * step, 40, &m.x, &m.y);
            arc_motion(&m);
            SDL_Delay(6);
        }
        b.type = SDL_MOUSEBUTTONUP;
        arc_button(&b);
        arc_drag_updown = was_ud;
        return 1;
    }
    case 12: // a press on the wheel with the left button (down and up, no motion): it stops a trail
        arc_test_point(n, 0, 40, &x, &y);
        b.button = SDL_BUTTON_LEFT;
        b.x = x;
        b.y = y;
        b.type = SDL_MOUSEBUTTONDOWN;
        arc_button(&b);
        b.type = SDL_MOUSEBUTTONUP;
        arc_button(&b);
        return 1;
    case 13: // what the window holds, in the log: the turn of the picture, the key button, the keys told to the program, whether a trail runs
        fprintf(stderr, "arc test: state rot %d key_btn %d keys_sent %d trailing %d\n", arc_rot, arc_key_btn, arc_ring_sent, arc_trail_running());
        fflush(stderr);
        return 1;
    case 14: // M65: where the drawn ring of ring n is, in ticks: the script position (the whole ticks sent), the drawn one and its speed
        fprintf(stderr, "arc test: pos ring %d script %.0f shown %.3f ticks speed %.1f ticks/s following %d\n", n + 1, arc_turns[n] * ARC_TICKS_PER_TURN, arc_shown[n] * ARC_TICKS_PER_TURN, arc_fol[n].w * ARC_TICKS_PER_TURN, arc_fol_on[n] ? 1 : 0);
        fflush(stderr);
        return 1;
    case 15: // M65: starts the record of the drawn angle of ring n, one entry per frame
        arc_rec.ring = n;
        arc_rec.n = 0;
        arc_rec.base = arc_turns[n] * ARC_TICKS_PER_TURN;
        arc_rec_on = true;
        return 1;
    case 16: { // M65: ends it and writes it to the log: "arc test: rec ring N frames F" and lines "arc test: rec ms shown script;..." (ms from the first frame, drawn ticks, script ticks; both relative to the script position when the record began)
        arc_rec_on = false;
        fprintf(stderr, "arc test: rec ring %d frames %d\n", arc_rec.ring + 1, arc_rec.n);
        for (int i = 0; i < arc_rec.n; i += 16) {
            fprintf(stderr, "arc test: rec");
            for (int j = i; j < arc_rec.n && j < i + 16; j++) {
                fprintf(stderr, " %.2f,%.3f,%.0f;", arc_rec.ms[j], arc_rec.shown[j], arc_rec.script[j]);
            }
            fprintf(stderr, "\n");
        }
        fprintf(stderr, "arc test: rec end\n");
        fflush(stderr);
        return 1;
    }
    case 4: { // the window's picture, <home>/arc_window_<value>.png (HOME is the norns home of the run)
        const char *home = getenv("HOME");
        if (home == NULL || arc_pane.canvas == NULL) {
            return 0;
        }
        arc_redraw();
        std::string path = std::string(home) + "/arc_window_" + std::to_string(value) + ".png";
        int ok = cairo_surface_write_to_png(arc_pane.canvas, path.c_str()) == CAIRO_STATUS_SUCCESS;
        fprintf(stderr, "arc test: picture %s: %s\n", path.c_str(), ok ? "saved" : "NOT saved");
        return ok;
    }
    }
    return 0;
}

int sdl_bridge_arc_test(int what, int ring, int value) {
    if (!arc_test_enabled() || !arc_open_flag) {
        return 0;
    }
    sdl_bridge_show_control(SDL_BRIDGE_SHOW_ARC_TEST, what * 16 + ring, value);
    return 1;
}
#endif
#ifdef NORNS_WINDOWS
// CI only (VERDANDI_TEST_HOOKS=1, _norns.grid_test): the virtual grid window is driven through the same function the mouse events call (grid_button), at points found by asking the window's own hit tests, and its picture is saved.
// docs/port/phase-m50-1.md
static bool grid_test_point(int what, int c, int r, int *x, int *y) {
    if (grid_pane.window == NULL) {
        return false;
    }
    int ww = 1, wh = 1;
    SDL_GetWindowSize(grid_pane.window, &ww, &wh);
    double k = grid_pane.w > 0 && ww > 0 ? (double)grid_pane.w / ww : 1;
    for (int py = 0; py < wh; py += 2) {
        for (int px = 0; px < ww; px += 2) {
            double dx = px * k, dy = py * k;
            int hc, hr;
            if (what == 1 ? (vgrid_skin_hit(&grid_geom, dx, dy, &hc, &hr) && hc == c && hr == r) : vgrid_skin_hit_size(&grid_geom, dx, dy) == c) {
                *x = px;
                *y = py;
                return true;
            }
        }
    }
    return false;
}

// what: 1 a key (c, r) clicked with the left button (value 1 down, 0 up), 2 the same with the right button (the latch), 3 a button of the bar clicked (c = 1..3 the sizes, 4 ROTATE: press and release),
// 4 the picture <home>/grid_window_<value>.png, 5 a modifier key (c = 1 Shift, 2 Ctrl; value 1 down, 0 up: the key event and the modifier state SDL would report), 6 the Esc key (down and up), 7 the window loses the focus
static int grid_test(int what, int c, int r, int value) {
    if (vgrid == NULL || grid_pane.window == NULL) {
        return 0;
    }
    SDL_MouseButtonEvent b;
    SDL_zero(b);
    b.windowID = SDL_GetWindowID(grid_pane.window);
    if (what == 4) {
        const char *home = getenv("HOME");
        if (home == NULL || grid_pane.canvas == NULL) {
            return 0;
        }
        grid_redraw();
        std::string path = std::string(home) + "/grid_window_" + std::to_string(value) + ".png";
        int ok = cairo_surface_write_to_png(grid_pane.canvas, path.c_str()) == CAIRO_STATUS_SUCCESS;
        fprintf(stderr, "grid test: picture %s: %s\n", path.c_str(), ok ? "saved" : "NOT saved");
        return ok;
    }
#ifdef VGRID_WINDOW
    if (what == 5 || what == 6 || what == 7) {
        if (what == 7) {
            grid_focus_lost();
            fprintf(stderr, "grid test: the grid window lost the focus\n");
            return 1;
        }
        SDL_KeyboardEvent k;
        SDL_zero(k);
        k.windowID = b.windowID;
        if (what == 5) {
            int shift = c == 1;
            Uint16 mod = SDL_GetModState();
            Uint16 bit = shift ? KMOD_SHIFT : KMOD_CTRL;
            SDL_SetModState((SDL_Keymod)(value ? (mod | (shift ? KMOD_LSHIFT : KMOD_LCTRL)) : (mod & ~bit)));
            k.type = value ? SDL_KEYDOWN : SDL_KEYUP;
            k.keysym.scancode = shift ? SDL_SCANCODE_LSHIFT : SDL_SCANCODE_LCTRL;
            grid_key_event(&k);
            fprintf(stderr, "grid test: %s %s\n", shift ? "shift" : "ctrl", value ? "down" : "up");
            return 1;
        }
        k.type = SDL_KEYDOWN;
        k.keysym.scancode = SDL_SCANCODE_ESCAPE;
        bool taken = grid_key_event(&k);
        k.type = SDL_KEYUP;
        grid_key_event(&k);
        fprintf(stderr, "grid test: Esc %s\n", taken ? "let keys go" : "had nothing to let go");
        return 1;
    }
#endif
    grid_redraw(); // (the geometry of the plate is made when it is drawn: after ROTATE or a size change it is new)
    int x = 0, y = 0;
    if (what < 1 || what > 3 || !grid_test_point(what == 3 ? 3 : 1, c, r, &x, &y)) {
        fprintf(stderr, "grid test: no point in the window for %d %d %d\n", what, c, r);
        return 0;
    }
    b.x = x;
    b.y = y;
    if (what == 3) {
        b.button = SDL_BUTTON_LEFT;
        b.type = SDL_MOUSEBUTTONDOWN;
        grid_button(&b);
        b.type = SDL_MOUSEBUTTONUP; // (a button of the bar acts on the press on the Mac and on the release on the Linux desktop and on Windows since stage 2: both ways get both events)
        if (vgrid != NULL && grid_pane.window != NULL) {
            grid_button(&b);
        }
        fprintf(stderr, "grid test: size button %d clicked\n", c);
        return 1;
    }
    b.button = what == 1 ? SDL_BUTTON_LEFT : SDL_BUTTON_RIGHT;
    b.type = value ? SDL_MOUSEBUTTONDOWN : SDL_MOUSEBUTTONUP;
    grid_button(&b);
    fprintf(stderr, "grid test: %s button %s on key %d,%d\n", what == 1 ? "left" : "right", value ? "down" : "up", c, r);
    return 1;
}

int sdl_bridge_grid_test(int what, int c, int r, int value) {
    if (!arc_test_enabled() || vgrid == NULL) {
        return 0;
    }
    sdl_bridge_show_control(SDL_BRIDGE_SHOW_GRID_TEST, what * 4096 + c * 256 + r * 16 + (value & 15), value >> 4);
    return 1;
}
#endif

//--- virtual keyboard window: a MIDI source matron picks up like any app's port
// macOS: a CoreMIDI source. linux: shell_keys_* (platform/linux/keys_midi.cc)

#ifdef __APPLE__
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

#define NORNS_KEYS_UID 0x6e726e6b // 'nrnk', so other apps remember the port
#endif

static vkeys_state_t vk = {};
static vkeys_geom_t keys_geom = {};
#ifdef __APPLE__
static MIDIEndpointRef keys_src = 0;
#endif
static int keys_mouse = -1;        // key held by the left button
static int keys_sounding[VKEYS_N]; // note sent for each key, -1 if silent
static char keys_labels[VKEYS_N][16];

static bool keys_is_open(void) {
#ifdef __APPLE__
    return keys_src != 0;
#else
    return shell_keys_is_open() != 0;
#endif
}

static void keys_send(uint8_t status, uint8_t d1, uint8_t d2) {
#ifdef __APPLE__
    if (keys_src == 0) {
        return;
    }
    Byte buf[64];
    MIDIPacketList *list = (MIDIPacketList *)buf;
    MIDIPacket *p = MIDIPacketListInit(list);
    const Byte msg[3] = {status, d1, d2};
    if (MIDIPacketListAdd(list, sizeof buf, p, 0, 3, msg) != NULL) {
        MIDIReceived(keys_src, list);
    }
#else
    shell_keys_send(status, d1, d2);
#endif
}

// false: the source could not be made
static bool keys_backend_open(void) {
#ifdef __APPLE__
    MIDIClientRef client = coremidi_client();
    if (client == 0 || MIDISourceCreate(client, CFSTR(MACOS_PRODUCT " keys"), &keys_src) != noErr) {
        keys_src = 0;
        return false;
    }
    MIDIObjectSetIntegerProperty(keys_src, kMIDIPropertyUniqueID, NORNS_KEYS_UID);
    return true;
#else
    return shell_keys_open() == 0;
#endif
}

static void keys_backend_close(void) {
#ifdef __APPLE__
    MIDIEndpointDispose(keys_src);
    keys_src = 0;
#else
    shell_keys_close();
#endif
}

static void keys_redraw(void) {
    bool resized;
    cairo_t *cr = pane_begin(&keys_pane, &resized);
    if (cr == NULL) {
        return;
    }
    if (resized) {
        vkeys_skin_geom(keys_pane.w, keys_pane.h, &keys_geom);
    }
    vkeys_skin_draw(cr, &keys_geom, keys_pane.w, keys_pane.h, &vk);
    pane_end(&keys_pane, cr);
}

// key k gets a hold of kind bit: the note starts with the first hold
static void keys_hold(int k, int bit, int velocity) {
    if (vk.held[k] == 0) {
        int note = vkeys_note(&vk, k);
        if (note >= 0 && note <= 127) {
            keys_send(0x90, (uint8_t)note, (uint8_t)(velocity < 1 ? 1 : (velocity > 127 ? 127 : velocity)));
            keys_sounding[k] = note;
        }
    }
    vk.held[k] |= (uint8_t)bit;
}

// and loses it: the note ends with the last
static void keys_release(int k, int bits) {
    if (vk.held[k] == 0) {
        return;
    }
    vk.held[k] &= (uint8_t)~bits;
    if (vk.held[k] == 0 && keys_sounding[k] >= 0) {
        keys_send(0x80, (uint8_t)keys_sounding[k], 0);
        keys_sounding[k] = -1;
    }
}

static void keys_release_all(int bits) {
    for (int k = 0; k < VKEYS_N; k++) {
        keys_release(k, bits);
    }
}

static void keys_set_labels(void) {
    for (int k = 0; k < VKEYS_N; k++) {
        int usage = vkeys_typed_usage(k);
        vk.typed_label[k] = NULL;
        if (usage < 0) {
            continue;
        }
        // the letter printed on this key of the user's keyboard layout
        const char *name = SDL_GetKeyName(SDL_GetKeyFromScancode((SDL_Scancode)usage));
        if (name != NULL && name[0] != '\0' && strlen(name) < sizeof keys_labels[k]) {
            snprintf(keys_labels[k], sizeof keys_labels[k], "%s", name);
            vk.typed_label[k] = keys_labels[k];
        }
    }
}

static void keys_control(int c) {
    switch (c) {
    case VK_OCT_DOWN:
    case VK_OCT_UP: {
        int o = vk.octave + (c == VK_OCT_UP ? 1 : -1);
        if (o >= VKEYS_OCT_MIN && o <= VKEYS_OCT_MAX) {
            // the sounding notes end, as they would on a controller with its octave changed
            keys_release_all(VKEYS_HELD_MOUSE | VKEYS_HELD_LATCH | VKEYS_HELD_TYPED);
            keys_mouse = -1;
            vk.octave = o;
        }
        break;
    }
    case VK_VEL_DOWN:
        vk.velocity = vk.velocity > 20 ? vk.velocity - 10 : 10;
        break;
    case VK_VEL_UP:
        vk.velocity = vk.velocity < 117 ? vk.velocity + 10 : 127;
        break;
    case VK_LATCH:
        vk.latch = !vk.latch;
        if (!vk.latch) {
            keys_release_all(VKEYS_HELD_LATCH);
        }
        break;
    default:
        break;
    }
    keys_redraw();
}

static void toggle_keys(void) {
#ifdef NORNS_LINUX_DESKTOP
    toggle_pin(); // the virtual keyboard is not built on Windows and, since M25, not offered on Linux: its button, F7 and the MIDI action are PIN. (the Mac keeps its KEYS window)
    return;
#endif
    if (keys_is_open()) {
        keys_release_all(VKEYS_HELD_MOUSE | VKEYS_HELD_LATCH | VKEYS_HELD_TYPED);
        keys_backend_close();
        pane_close(&keys_pane);
        keys_mouse = -1;
        skin.keys_open = 0;
        arrange_windows();
        redraw(true);
        return;
    }
    if (!keys_backend_open()) {
        fprintf(stderr, "sdl_bridge: virtual keyboard failed\n");
#ifdef NORNS_WINDOWS
        post_toast("VIRTUAL KEYBOARD: NOT ON WINDOWS YET");
#endif
        return;
    }
    if (vk.velocity == 0) {
        vk.octave = 3;
        vk.velocity = 100;
    }
    memset(vk.held, 0, sizeof vk.held);
    for (int k = 0; k < VKEYS_N; k++) {
        keys_sounding[k] = -1;
    }
    vk.hover = vk.button_down = VK_NONE;
    keys_set_labels();
    int uw, uh;
    vkeys_skin_units(&uw, &uh);
    if (pane_open(&keys_pane, "keys", uw, uh) != NULL) {
        arrange_windows();
    }
    skin.keys_open = 1;
    redraw(true);
    keys_redraw();
}

#ifdef __APPLE__
#pragma clang diagnostic pop
#endif

static int keys_hit(int x, int y, int *key, int *velocity) {
    double px, py;
    pane_pixels(&keys_pane, x, y, &px, &py);
    return vkeys_skin_hit(&keys_geom, px, py, key, velocity);
}

static void keys_button(const SDL_MouseButtonEvent *b) {
    int key = -1, vel = 0;
    int c = keys_hit(b->x, b->y, &key, &vel);
    bool ctrl = (SDL_GetModState() & KMOD_CTRL) != 0;
    bool right = b->button == SDL_BUTTON_RIGHT || (b->button == SDL_BUTTON_LEFT && ctrl);
    if (b->type == SDL_MOUSEBUTTONDOWN) {
        if (c != VK_KEY) {
            if (c != VK_NONE && b->button == SDL_BUTTON_LEFT) {
                vk.button_down = c;
                keys_redraw();
            }
            return;
        }
        if (right || vk.latch) {
            // latch: a click holds the note, the next click lets it go
            if (vk.held[key] & VKEYS_HELD_LATCH) {
                keys_release(key, VKEYS_HELD_LATCH);
            } else {
                keys_hold(key, VKEYS_HELD_LATCH, vel);
            }
        } else if (b->button == SDL_BUTTON_LEFT && keys_mouse < 0) {
            keys_hold(key, VKEYS_HELD_MOUSE, vel);
            keys_mouse = key;
        }
        keys_redraw();
        return;
    }
    if (b->button != SDL_BUTTON_LEFT) {
        return;
    }
    if (vk.button_down != VK_NONE) {
        int down = vk.button_down;
        vk.button_down = VK_NONE;
        if (c == down) {
            keys_control(c);
        } else {
            keys_redraw();
        }
    }
    if (keys_mouse >= 0) {
        keys_release(keys_mouse, VKEYS_HELD_MOUSE);
        keys_mouse = -1;
        keys_redraw();
    }
}

static void keys_motion(const SDL_MouseMotionEvent *m) {
    int key = -1, vel = 0;
    int c = keys_hit(m->x, m->y, &key, &vel);
    if (keys_mouse >= 0) {
        // dragging across keys plays them one after the other
        if (c == VK_KEY && key != keys_mouse) {
            keys_release(keys_mouse, VKEYS_HELD_MOUSE);
            keys_hold(key, VKEYS_HELD_MOUSE, vel);
            keys_mouse = key;
            keys_redraw();
        }
        return;
    }
    int hover = c == VK_KEY ? VK_KEY + key : c;
    if (hover != vk.hover) {
        vk.hover = hover;
        keys_redraw();
    }
}

// the computer keyboard while the keys window is in front; command keys go to the menus
static void keys_typed(const SDL_KeyboardEvent *k) {
    if (k->repeat || (k->keysym.mod & KMOD_GUI)) {
        return;
    }
    int control;
    int key = vkeys_typed((int)k->keysym.scancode, &control);
    if (k->type == SDL_KEYDOWN && control != VK_NONE) {
        keys_control(control);
        return;
    }
    if (key < 0) {
        return;
    }
    if (k->type == SDL_KEYDOWN) {
        keys_hold(key, VKEYS_HELD_TYPED, vk.velocity);
    } else {
        keys_release(key, VKEYS_HELD_TYPED);
    }
    keys_redraw();
}

//--- files in: drops and the import panel (a worker thread links and copies)

struct import_item {
    std::string path;
    int mode;    // SHELL_IMPORT_LINK, _COPY (audio into dust/audio), _TAKE (copy, then remove path)
    bool chosen; // a script's file from the open panel: back to lua's fileselect
};

static std::deque<import_item> import_queue;
static pthread_mutex_t import_lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_cond_t import_cond = PTHREAD_COND_INITIALIZER;
static bool import_running = false;

static std::string dust_dir(void) {
    const char *home = getenv("HOME");
    return std::string(home != NULL ? home : ".") + "/dust";
}

// the user's own home (HOME is the norns home here)
static std::string user_home(void) {
    struct passwd *pw = getpwuid(getuid());
    const char *home = pw != NULL && pw->pw_dir != NULL ? pw->pw_dir : getenv("HOME");
    return home != NULL ? home : ".";
}

// path is in dust already (also through a link to it)
static bool in_dust(const std::string &path) {
    char real[PATH_MAX], dust[PATH_MAX];
    if (realpath(path.c_str(), real) == NULL || realpath(dust_dir().c_str(), dust) == NULL) {
        return false;
    }
    size_t n = strlen(dust);
    return strncmp(real, dust, n) == 0 && real[n] == '/';
}

// a file an app wrote for the drop, and its folder of its own (mac_menu.m)
#ifndef __APPLE__
static int remove_entry(const char *path, const struct stat *sb, int flag, struct FTW *ftw) {
    (void)sb;
    (void)flag;
    (void)ftw;
    return remove(path);
}
#endif

static void remove_taken(const std::string &path) {
#ifdef __APPLE__
    removefile(path.c_str(), NULL, REMOVEFILE_RECURSIVE);
#else
    nftw(path.c_str(), remove_entry, 16, FTW_DEPTH | FTW_PHYS);
#endif
    size_t slash = path.rfind('/');
    if (slash != std::string::npos && slash > 0) {
        rmdir(path.substr(0, slash).c_str());
    }
}

// "kick.wav linked in dust/audio/mac" or "3 copied to dust/audio"
static std::string import_part(int count, const std::string &last, const char *what) {
    return (count == 1 ? last : std::to_string(count)) + " " + what;
}

static void *import_worker(void *arg) {
    (void)arg;
    int linked = 0, copied = 0, scripts = 0, skipped = 0, failed = 0;
    std::string last_linked, last_copied, last_script;
    for (;;) {
        pthread_mutex_lock(&import_lock);
        if (import_queue.empty()) {
            // a batch is done: one message for all of it
            if (linked + copied + scripts + skipped + failed > 0) {
                std::vector<std::string> parts;
                if (scripts > 0) {
                    parts.push_back(scripts == 1 ? "script " + last_script + " added to dust/code"
                                                 : std::to_string(scripts) + " scripts added to dust/code");
                }
                if (linked > 0) {
                    parts.push_back(import_part(linked, last_linked, "linked in dust/audio/" DUST_LINK_DIR));
                }
                if (copied > 0) {
                    parts.push_back(import_part(copied, last_copied, "copied to dust/audio"));
                }
                std::string msg;
                for (size_t i = 0; i < parts.size(); i++) {
                    msg += (i > 0 ? ", " : "") + parts[i];
                }
                if (msg.empty()) {
#ifdef NORNS_WINDOWS
                    msg = WIN_IMPORT_NOT_AVAILABLE; // the Windows build has no import yet: say that, not that the files are wrong
#else
                    msg = failed > 0 ? "could not add it to dust" : "nothing to import: not audio or a script";
#endif
                } else if (skipped + failed > 0) {
                    msg += " (" + std::to_string(skipped + failed) + " left out)";
                }
                post_toast(msg);
                linked = copied = scripts = skipped = failed = 0;
            }
            struct timespec until;
            clock_gettime(CLOCK_REALTIME, &until);
            until.tv_sec += 1;
            pthread_cond_timedwait(&import_cond, &import_lock, &until);
            pthread_mutex_unlock(&import_lock);
            continue;
        }
        import_item item = import_queue.front();
        import_queue.pop_front();
        pthread_mutex_unlock(&import_lock);

        dust_kind_t kind = dust_import_kind(item.path.c_str());
        // a script's file: audio from outside dust is linked in, anything else stays where it is
        // (a .lua file it reads is no script to install)
        if (item.chosen && (kind != DUST_AUDIO || in_dust(item.path))) {
            call_lua("file_chosen", {item.path});
            continue;
        }
        char dest[2048];
        int as_link = 0;
        // a link to a temporary file dies with it: a copy
        bool link = item.mode == SHELL_IMPORT_LINK &&
                    !dust_import_volatile(item.path.c_str(), getenv("TMPDIR"), user_home().c_str());
        if (kind == DUST_SKIP) {
            skipped++;
        } else if (dust_import(dust_dir().c_str(), item.path.c_str(), link, dest, sizeof dest, &as_link)) {
            const char *slash = strrchr(dest, '/');
            std::string name = slash != NULL ? slash + 1 : dest;
            fprintf(stderr, "sdl_bridge: %s %s -> %s\n", as_link ? "linked" : "copied", item.path.c_str(), dest);
            if (kind == DUST_SCRIPT) {
                scripts++;
                last_script = name;
            } else if (as_link) {
                linked++;
                last_linked = name;
            } else {
                copied++;
                last_copied = name;
            }
            // to the script that asked for it, or to a file browser that is open (lua's
            // fileselect takes a dropped sample like a chosen one)
            if (item.chosen) {
                call_lua("file_chosen", {dest});
            } else if (kind == DUST_AUDIO) {
                call_lua("file_dropped", {dest});
            }
        } else {
            fprintf(stderr, "sdl_bridge: import of %s failed\n", item.path.c_str());
            failed++;
            if (item.chosen) {
                call_lua("file_chosen", {item.path});
            }
        }
        if (item.mode == SHELL_IMPORT_TAKE) {
            remove_taken(item.path);
        }
    }
    return NULL;
}

static void import_queue_push(const import_item &item) {
    pthread_mutex_lock(&import_lock);
    if (!import_running) {
        pthread_t t;
        if (pthread_create(&t, NULL, import_worker, NULL) == 0) {
            pthread_detach(t);
            import_running = true;
        }
    }
    import_queue.push_back(item);
    pthread_cond_signal(&import_cond);
    pthread_mutex_unlock(&import_lock);
}

static void import_path(const char *path, int mode) {
    import_queue_push({path, mode, false});
}

// the open panel's choice for lua's fileselect (main thread)
static void import_chosen(const char *path) {
    import_queue_push({path, SHELL_IMPORT_LINK, true});
}

#ifdef NORNS_LINUX_DESKTOP
// a drop on any window (main thread), Windows and Linux (M27): a folder is added as an ext folder by lua, a file is refused with one short message
#ifdef NORNS_WINDOWS
extern "C" int norns_win_is_dir(const char *path_utf8);
static bool drop_is_dir(const char *path) {
    return norns_win_is_dir(path) != 0;
}
#else
static bool drop_is_dir(const char *path) {
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}
#endif
static void drop_path(const char *path) {
    if (ext_drop_decide(drop_is_dir(path) ? 1 : 0) == EXT_DROP_ADD_FOLDER) {
        call_lua("ext_dropped", {path});
    } else {
        post_toast(EXT_DROP_REFUSED);
    }
}

// a test hook (weaver.cc registers it only when VERDANDI_TEST_HOOKS is set): the same event the window system sends for a drop
void sdl_bridge_test_drop(const char *path) {
    SDL_Event ev;
    SDL_zero(ev);
#ifdef NORNS_WINDOWS
    // M48: the Windows build's SDL2.dll is MSYS2's sdl2-compat (SDL2's API over SDL3). a pushed SDL_DROPFILE event with a string of ours is taken over by SDL3's event queue, which frees it with its own
    // rules: norns.exe crashed (access violation, exit code 0xc0000005) in the CI's drop check when the handler below freed it as well. the test's drop is a device event of our own now (the memory stays
    // ours) and goes through the same drop_path as the real SDL_DROPFILE does; a real drop is the owner's check (HARDWARE-CHECKLIST.md)
    ev.type = device_event_type;
    ev.user.code = DEV_TEST_DROP;
    ev.user.data1 = strdup(path);
    if (SDL_PushEvent(&ev) < 1) {
        free(ev.user.data1);
    }
#else
    ev.type = SDL_DROPFILE;
    ev.drop.file = SDL_strdup(path);
    if (SDL_PushEvent(&ev) < 1) {
        SDL_free(ev.drop.file);
    }
#endif
}
#endif

//--- the screen out: png and gif on the desktop

#ifdef NORNS_WINDOWS
// Windows: screenshots and GIFs go to the Pictures known folder (it follows a OneDrive redirection; any letters in the user name), in a subfolder "Verdandi"; the dust folder when that cannot be found or made
static bool capture_in_pictures = false;
static std::string windows_capture_dir(void) {
    char pic[2048], sub[2300], out[2400];
    pic[0] = 0;
    int made = 0;
    if (win_known_pictures(pic, sizeof pic) == 0) {
        snprintf(sub, sizeof sub, "%s/%s", pic, CAPTURE_SUBFOLDER);
        made = win_mkdirs_utf8(sub) == 0;
    }
    capture_in_pictures = capture_dir_pick(pic, made, dust_dir().c_str(), out, sizeof out) == 1;
    return out;
}
#endif

#if defined(NORNS_LINUX_DESKTOP) && !defined(NORNS_WINDOWS)
static bool capture_in_pictures = false; // Linux (M25): the shots went into <Pictures>/Verdandi (as on Windows), not into dust or the Pictures folder itself
#endif
// the user's own desktop (HOME is the norns home here)
static std::string desktop_dir(void) {
#ifdef NORNS_WINDOWS
    return windows_capture_dir();
#endif
#ifdef __APPLE__
    std::string d = user_home() + "/Desktop";
#else
    // linux: the pictures folder (XDG_PICTURES_DIR from the environment or ~/.config/user-dirs.dirs)
    std::string d = user_home() + "/Pictures";
    const char *env = getenv("XDG_PICTURES_DIR");
    if (env != NULL && env[0] == '/') {
        d = env;
    } else {
        FILE *f = fopen((user_home() + "/.config/user-dirs.dirs").c_str(), "r");
        char line[1024];
        while (f != NULL && fgets(line, sizeof line, f) != NULL) {
            // XDG_PICTURES_DIR="$HOME/Pictures"
            const char *q = strstr(line, "XDG_PICTURES_DIR=\"");
            if (q != NULL && line[0] != '#') {
                std::string v = q + strlen("XDG_PICTURES_DIR=\"");
                v = v.substr(0, v.find('"'));
                if (v.compare(0, 6, "$HOME/") == 0) {
                    v = user_home() + v.substr(5);
                }
                if (!v.empty() && v[0] == '/') {
                    d = v;
                }
            }
        }
        if (f != NULL) {
            fclose(f);
        }
    }
#endif
    struct stat st;
#if defined(NORNS_LINUX_DESKTOP) && !defined(NORNS_WINDOWS)
    // M25: as on Windows, screenshots and GIFs go into a subfolder "Verdandi" of the Pictures folder (which is found as before: XDG_PICTURES_DIR, ~/.config/user-dirs.dirs, ~/Pictures); the dust folder when
    // there is no Pictures folder or the subfolder cannot be made. (before M25 the files went straight into the Pictures folder)
    {
        bool pic_ok = stat(d.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
        std::string sub = d + "/" + CAPTURE_SUBFOLDER;
        bool made = pic_ok && ((stat(sub.c_str(), &st) == 0 && S_ISDIR(st.st_mode)) || mkdir(sub.c_str(), 0755) == 0);
        char out[2400];
        capture_in_pictures = capture_dir_pick(pic_ok ? d.c_str() : "", made, dust_dir().c_str(), out, sizeof out) == 1;
        return out;
    }
#endif
    return stat(d.c_str(), &st) == 0 && S_ISDIR(st.st_mode) ? d : dust_dir();
}

// "Verdandi 2026-10-20 at 14.03.12.png", like a macOS screenshot
static std::string capture_path(const char *ext) {
    time_t now = time(NULL);
    struct tm tm;
    localtime_r(&now, &tm);
    char name[64];
    strftime(name, sizeof name, MACOS_PRODUCT " %Y-%m-%d at %H.%M.%S", &tm);
    std::string dir = desktop_dir(), path = dir + "/" + name + ext;
#ifdef NORNS_WINDOWS
    for (int i = 2; win_exists_utf8(path.c_str()) && i < 100; i++) {
#else
    for (int i = 2; access(path.c_str(), F_OK) == 0 && i < 100; i++) {
#endif
        path = dir + "/" + name + " " + std::to_string(i) + ext;
    }
    return path;
}

static const char *where(const std::string &path) {
#ifdef NORNS_WINDOWS
    (void)path;
    return capture_in_pictures ? "Pictures\\Verdandi" : "dust";
#endif
    if (path.find("/Desktop/") != std::string::npos) {
        return "Desktop";
    }
#if defined(NORNS_LINUX_DESKTOP) && !defined(NORNS_WINDOWS)
    if (capture_in_pictures) {
        return "Pictures/Verdandi";
    }
#endif
    return path.find("/Pictures/") != std::string::npos ? "Pictures" : "dust";
}

#define CAPTURE_SCALE 4

#ifdef NORNS_WINDOWS
// the PNG through a wide-character path (cairo's own file function takes the ANSI code page)
static cairo_status_t png_write_cb(void *closure, const unsigned char *data, unsigned int len) {
    return fwrite(data, 1, len, (FILE *)closure) == len ? CAIRO_STATUS_SUCCESS : CAIRO_STATUS_WRITE_ERROR;
}
static bool write_png_utf8(cairo_surface_t *surface, const std::string &path) {
    FILE *f = win_fopen_utf8(path.c_str(), "wb");
    if (f == NULL) {
        return false;
    }
    cairo_status_t st = cairo_surface_write_to_png_stream(surface, png_write_cb, f);
    bool ok = fclose(f) == 0 && st == CAIRO_STATUS_SUCCESS;
    if (!ok) {
        win_unlink_utf8(path.c_str());
    }
    return ok;
}
#endif

static void save_screenshot(void) {
    if (!have_frame) {
        show_toast("no screen to save yet");
        return;
    }
    int w = cairo_image_surface_get_width(oled), h = cairo_image_surface_get_height(oled);
    cairo_surface_t *big = cairo_image_surface_create(CAIRO_FORMAT_RGB24, w * CAPTURE_SCALE, h * CAPTURE_SCALE);
    cairo_t *cr = cairo_create(big);
    cairo_scale(cr, CAPTURE_SCALE, CAPTURE_SCALE);
    cairo_set_source_surface(cr, OLED_SHOWN(), 0, 0); // the colours of the window (SYSTEM > UI)
    // crisp pixels, as on the oled
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
    cairo_paint(cr);
    cairo_destroy(cr);
    std::string path = capture_path(".png");
#ifdef NORNS_WINDOWS
    bool saved = write_png_utf8(big, path);
#else
    bool saved = cairo_surface_write_to_png(big, path.c_str()) == CAIRO_STATUS_SUCCESS;
#endif
    if (saved) {
        show_toast(std::string("screenshot saved to ") + where(path));
    } else {
        show_toast("screenshot could not be saved");
    }
    cairo_surface_destroy(big);
}

#define GIF_W 128
#define GIF_H 64
#define GIF_MAX_MS 60000

typedef struct {
    std::vector<std::vector<uint8_t>> frames;
    std::vector<Uint32> at; // ms each frame appeared
} gif_take_t;

static gif_take_t *gif_take = NULL;
static Uint32 gif_start = 0;

// the oled as 16 levels (its 4 bits)
static bool oled_levels(std::vector<uint8_t> &out) {
    if (oled == NULL || cairo_image_surface_get_width(oled) != GIF_W || cairo_image_surface_get_height(oled) != GIF_H) {
        return false;
    }
    cairo_surface_flush(oled);
    const uint8_t *data = cairo_image_surface_get_data(oled);
    int stride = cairo_image_surface_get_stride(oled);
    out.resize(GIF_W * GIF_H);
    for (int y = 0; y < GIF_H; y++) {
        const uint32_t *row = (const uint32_t *)(data + y * stride);
        for (int x = 0; x < GIF_W; x++) {
            uint32_t p = row[x];
            int r = (p >> 16) & 0xff, g = (p >> 8) & 0xff, b = p & 0xff;
            int v = r > g ? (r > b ? r : b) : (g > b ? g : b);
            out[y * GIF_W + x] = (uint8_t)((v * 15 + 127) / 255);
        }
    }
    return true;
}

static void gif_stop(void);

static void gif_add_frame(void) {
    if (gif_take == NULL) {
        return;
    }
    Uint32 now = SDL_GetTicks() - gif_start;
    if (now > GIF_MAX_MS) {
        gif_stop();
        return;
    }
    std::vector<uint8_t> f;
    if (!oled_levels(f) || (!gif_take->frames.empty() && gif_take->frames.back() == f)) {
        return;
    }
    gif_take->frames.push_back(std::move(f));
    gif_take->at.push_back(now);
}

typedef struct {
    gif_take_t *take;
    Uint32 end;
    std::string path;
} gif_job_t;

static void *gif_encode(void *arg) {
    gif_job_t *job = (gif_job_t *)arg;
    gif_take_t *take = job->take;
#ifdef NORNS_WINDOWS
    FILE *f = win_fopen_utf8(job->path.c_str(), "wb");
#else
    FILE *f = fopen(job->path.c_str(), "wb");
#endif
    bool ok = f != NULL;
    if (ok) {
        gif_writer_t g;
#ifdef NORNS_LINUX_DESKTOP
        // the colour table is the window's look: the frames keep the raw levels, the palette maps them (the setting at the time of encoding)
        uint8_t pal[16][3];
        gif_palette(pal);
        ok = gif_begin_palette(&g, f, GIF_W, GIF_H, CAPTURE_SCALE, &pal[0][0]);
#else
        ok = gif_begin(&g, f, GIF_W, GIF_H, CAPTURE_SCALE);
#endif
        // delays in hundredths, rounded so the total stays true
        Uint32 shown = 0;
        for (size_t i = 0; ok && i < take->frames.size(); i++) {
            Uint32 until = i + 1 < take->at.size() ? take->at[i + 1] : job->end;
            int cs = (int)((until - take->at[0]) / 10) - (int)(shown / 10);
            shown += (Uint32)(cs > 0 ? cs : 0) * 10;
            ok = gif_frame(&g, take->frames[i].data(), cs);
        }
        ok = ok && gif_end(&g);
        ok = fclose(f) == 0 && ok;
    }
    if (ok) {
        post_toast(std::string("GIF saved to ") + where(job->path));
    } else {
#ifdef NORNS_WINDOWS
        win_unlink_utf8(job->path.c_str());
#else
        unlink(job->path.c_str());
#endif
        post_toast("GIF could not be saved");
    }
    delete take;
    delete job;
    return NULL;
}

static void gif_stop(void) {
    if (gif_take == NULL) {
        return;
    }
    gif_job_t *job = new gif_job_t{gif_take, SDL_GetTicks() - gif_start, capture_path(".gif")};
    gif_take = NULL;
    recording = false;
    skin.recording = 0;
    shell_set_recording(0);
    if (job->take->frames.empty()) {
        delete job->take;
        delete job;
        show_toast("nothing recorded");
        return;
    }
    show_toast("saving GIF", 0);
    pthread_t t;
    if (pthread_create(&t, NULL, gif_encode, job) == 0) {
        pthread_detach(t);
    } else {
        delete job->take;
        delete job;
        show_toast("GIF could not be saved");
    }
}

static void gif_toggle(void) {
    if (gif_take != NULL) {
        gif_stop();
        return;
    }
    if (!have_frame) {
        show_toast("no screen to record yet");
        return;
    }
    gif_take = new gif_take_t();
    gif_start = SDL_GetTicks();
    recording = true;
    skin.recording = 1;
    shell_set_recording(1);
    // the screen as it is now: a still screen records too
    gif_add_frame();
    recording_toast();
}

#ifdef NORNS_LINUX_DESKTOP
// the screen in its own window and back (F9, the menu item, the placeholder, the window's close button); main thread
// the screen window gets the icon and the PIN state when it opens
static void decorate_screen_window(SDL_Window *w) {
    set_icon(w);
#ifdef NORNS_LINUX_DESKTOP
    pin_set_window(w);
#endif
}

static void screen_toggle(void) {
    if (skin.screen_out) {
        screen_window_close();
        skin.screen_out = 0;
        shell_set_screen_out(0);
        redraw(true);
        return;
    }
    if (the_window == NULL) {
        return;
    }
    if (!screen_window_open(the_window, decorate_screen_window)) {
        show_toast("the screen window could not be opened");
        return;
    }
    skin.screen_out = 1;
    shell_set_screen_out(1);
    redraw(true);
    screen_refresh();
}
#endif

#ifdef NORNS_LINUX_DESKTOP
// a second start of linux/norns.sh does not start a second copy: it writes <norns home>/.norns-raise and waits for <norns home>/.norns-raise.done. a timer thread
// looks for the request twice a second (a rename claims it), the main thread raises the norns window and the screen window (if the screen is detached), restores them
// if minimised, asks the window manager to activate them (SDL_HINT_FORCE_RAISEWINDOW: _NET_ACTIVE_WINDOW, which also switches the desktop where the window manager
// allows it), and answers "ok" or "no-window". no extra program is needed; on Wayland a compositor may refuse to raise a window of its own accord (then the window
// is only marked as wanting attention, or nothing happens): the answer says "ok" when the request was made. nothing but these control files is written
static std::string raise_file(const char *suffix) {
    const char *h = getenv("HOME");
    return std::string(h != NULL && h[0] != '\0' ? h : ".") + "/.norns-raise" + suffix;
}

static Uint32 raise_timer(Uint32 interval, void *unused) {
    (void)unused;
    std::string req = raise_file(""), claimed = raise_file(".claimed");
    if (access(req.c_str(), F_OK) == 0 && rename(req.c_str(), claimed.c_str()) == 0) {
        SDL_Event ev;
        SDL_zero(ev);
        ev.type = device_event_type;
        ev.user.code = DEV_RAISE;
        SDL_PushEvent(&ev);
    }
    return interval;
}

static void raise_answer(const char *text) {
    std::string tmp = raise_file(".done.tmp");
    FILE *f = fopen(tmp.c_str(), "w");
    if (f != NULL) {
        fprintf(f, "%s\n", text);
        fclose(f);
        rename(tmp.c_str(), raise_file(".done").c_str());
    }
    unlink(raise_file(".claimed").c_str());
}

static void raise_windows(void) {
    SDL_SetHint(SDL_HINT_FORCE_RAISEWINDOW, "1");
    bool any = false;
    auto bring = [&](SDL_Window *w) {
        if (w == NULL) {
            return;
        }
        if (SDL_GetWindowFlags(w) & SDL_WINDOW_MINIMIZED) {
            SDL_RestoreWindow(w);
        }
        SDL_ShowWindow(w);
        SDL_RaiseWindow(w);
        any = true;
    };
    // the screen window first, the norns window last: that one ends in front and has the keyboard
    if (screen_window_is_open()) {
        bring(SDL_GetWindowFromID(screen_window_id()));
    }
    bring(the_window);
    if (the_window != NULL) {
        SDL_SetWindowInputFocus(the_window);
    }
    raise_answer(any ? "ok" : "no-window");
}

// at start: an old request or answer of a norns that crashed is not this start's business
static void raise_poll_start(void) {
    unlink(raise_file("").c_str());
    unlink(raise_file(".claimed").c_str());
    unlink(raise_file(".done").c_str());
    unlink(raise_file(".done.tmp").c_str());
    SDL_AddTimer(300, raise_timer, NULL);
}
#endif

//--- menu bar

static void show_in_finder(const std::string &dir) {
    mkdir(dir.c_str(), 0755);
    shell_open_url(dir.c_str());
}

#ifdef NORNS_LINUX_DESKTOP
static void open_maiden(void);
static void post_window_button(int n);
#endif

static void menu_item(int id) {
    switch (id) {
    case SHELL_MENU_DUST:
        show_in_finder(dust_dir());
        break;
    case SHELL_MENU_TAPE:
        mkdir((dust_dir() + "/audio").c_str(), 0755);
        show_in_finder(dust_dir() + "/audio/tape");
        break;
    case SHELL_MENU_SCREENSHOT:
        save_screenshot();
        break;
    case SHELL_MENU_GIF:
        gif_toggle();
        break;
    case SHELL_MENU_GRID:
        toggle_grid();
        break;
    case SHELL_MENU_ARC:
        toggle_arc();
        break;
    case SHELL_MENU_KEYS:
        toggle_keys();
        break;
#ifndef __APPLE__
    case SHELL_MENU_QUIT:
#ifdef VERDANDI_COMPANION
        companion_hide_main("Ctrl+Q or F10"); // P2h: the plug-in's norns is ended by the plug-in, not by a key
        break;
#endif
        SCREEN_SAVE();
        event_post(event_data_new(EVENT_QUIT));
        break;
#ifdef NORNS_LINUX_DESKTOP
    case SHELL_MENU_SCREEN:
        screen_toggle();
        break;
    case SHELL_MENU_FILE_DIALOG:
        // the menu flipped its tick: lua decides, saves it in ui.conf (core/ui_settings.lua)
        call_lua("ui_file_dialog_changed", {shell_get_file_dialog() ? "1" : "0"});
        break;
    case SHELL_MENU_SHOW_BUTTONS:
        // the menu flipped its tick: the row is hidden or shown now, lua saves it in box.conf (core/box_settings.lua)
        skin_set_buttons_shown(shell_get_buttons_shown());
        redraw(true);
        call_lua("box_buttons_changed", {shell_get_buttons_shown() ? "1" : "0"});
        break;
    case SHELL_MENU_MUTE:
        call_lua("output_mute", {}); // the same as the MUTE button; the state comes back through SDL_BRIDGE_SHOW_OUT
        break;
    case SHELL_MENU_MAIDEN:
        open_maiden();
        break;
    case SHELL_MENU_MANUAL:
        post_window_button(5);
        break;
    case SHELL_MENU_EXTRA_FOLDERS:
        call_lua("open_extra_folders", {}); // lua opens SYSTEM > EXT FOLDERS (Windows and Linux)
        break;
    case SHELL_MENU_MIDI_ACTIONS:
        // the menu (or Ctrl+Shift+M) flipped its tick: lua saves it in midimap.conf (core/midimap.lua) and the page row follows
        call_lua("midi_actions_changed", {shell_get_midi_actions() ? "1" : "0"});
        show_toast(window_actions_switch_message(shell_get_midi_actions()));
        break;
#endif
#endif
    default:
        break;
    }
}

//--- input

static void post_key(int n, int z) {
    union event_data *ev = event_data_new(EVENT_KEY);
    ev->key.n = n;
    ev->key.val = z;
    event_post(ev);
}

static void post_enc(int n, int delta) {
    union event_data *ev = event_data_new(EVENT_ENC);
    ev->enc.n = n;
    ev->enc.delta = delta;
    event_post(ev);
}

// a button on the device for lua (_norns.window_button): 1-4 menu page, 5 manual, 6 mic, 7 (Linux) maiden is not running, 8 (Linux) maiden has no norns console
static void post_window_button(int n) {
    union event_data *ev = event_data_new(EVENT_WINDOW_BUTTON);
    ev->key.n = n;
    ev->key.val = 1;
    event_post(ev);
}

#ifdef NORNS_LINUX_DESKTOP
// Linux: maiden is a separate process that linux/norns.sh starts when it is built (and the port is free); the button only opens a
// browser page that answers. nothing listening: say so in the window (lua/core/menu.lua, _norns.window_button 7) instead of
// opening a browser tab with "connection refused"
static bool maiden_listening(int port) {
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return false;
    }
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons((uint16_t)port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    bool up = false;
    if (connect(fd, (struct sockaddr *)&addr, sizeof addr) == 0) {
        up = true;
    } else if (errno == EINPROGRESS) {
        struct pollfd pfd = {fd, POLLOUT, 0};
        int err = 0;
        socklen_t len = sizeof err;
        up = poll(&pfd, 1, 300) == 1 && getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) == 0 && err == 0;
    }
    close(fd);
    return up;
}

static void open_maiden() {
    const char *env = getenv("NORNS_MAIDEN_PORT");
    int port = env != NULL ? atoi(env) : 5000;
    if (port <= 0 || port > 65535) {
        port = 5000;
    }
#ifdef NORNS_WINDOWS
    // maiden is not in the Windows build yet (M1): whatever else listens on the port (another program on 5000) is not maiden, so the page is not opened.
    // VERDANDI_MAIDEN=1 (set by the launcher once maiden is part of the build) turns the check on
    const char *have_maiden = getenv("VERDANDI_MAIDEN");
    if (have_maiden == NULL || strcmp(have_maiden, "1") != 0) {
        post_window_button(9);
        return;
    }
#endif
    if (maiden_listening(port)) {
        char url[64];
        snprintf(url, sizeof url, "http://127.0.0.1:%d/maiden", port);
        shell_open_url(url);
        // started with --terminal: matron's prompt is the terminal, nothing listens for maiden's norns console (5555)
        if (!maiden_listening(5555)) {
            post_window_button(8);
        }
    } else {
        post_window_button(7);
    }
}
#endif

static void button_action(int control) {
    if (control >= SKIN_PAGE1 && control <= SKIN_PAGE4) {
        post_window_button(control - SKIN_PAGE1 + 1);
    } else if (control == SKIN_MANUAL) {
        post_window_button(5);
    } else if (control == SKIN_MIC) {
        post_window_button(6);
    } else if (control == SKIN_MAIDEN) {
#ifdef NORNS_LINUX_DESKTOP
        open_maiden();
#else
        shell_open_url("http://127.0.0.1:5000/maiden");
#endif
    } else if (control == SKIN_GRID) {
        toggle_grid();
    } else if (control == SKIN_ARC) {
        toggle_arc();
    } else if (control == SKIN_KEYS) {
        toggle_keys();
    } else if (control == SKIN_MUTE) {
        call_lua("output_mute", {});
#ifdef NORNS_LINUX_DESKTOP
    } else if (control == HIT_PLACEHOLDER) {
        screen_toggle();
#endif
    }
}

// window points -> window surface pixels (retina)
static void to_pixels(Uint32 window_id, int x, int y, double *px, double *py) {
    SDL_Window *window = SDL_GetWindowFromID(window_id);
    int ww = 1, wh = 1;
    if (window != NULL) {
        SDL_GetWindowSize(window, &ww, &wh);
    }
    double k = geom.w > 0 && ww > 0 ? (double)geom.w / ww : 1;
    *px = x * k;
    *py = y * k;
}

#ifndef __APPLE__
// the in-window menu (linux) sees the norns window's mouse and keys first; true: it used the event
static bool menu_event(const SDL_Event *ev) {
    if (the_window == NULL) {
        return false;
    }
    Uint32 id = SDL_GetWindowID(the_window);
    SDL_Surface *surf = SDL_GetWindowSurface(the_window);
    if (surf == NULL) {
        return false;
    }
    int w = surf->w, h = surf->h;
    // (P2j) the menu's text follows the size of the norns window: its base size (13 px) was made for a full-size window, a smaller or a larger window now scales it the same way, and never below 1
    double scale = (geom.s > 0.0 ? geom.s : 1.0) * 1.8;
    if (scale < 1.0) {
        scale = 1.0;
    }
    double px = 0, py = 0;
    int r = 0;
    switch (ev->type) {
    case SDL_MOUSEMOTION:
        if (ev->motion.windowID != id) {
            return false;
        }
        to_pixels(id, ev->motion.x, ev->motion.y, &px, &py);
        r = shell_menu_mouse(0, 0, px, py, scale, w, h);
        break;
    case SDL_MOUSEBUTTONDOWN:
    case SDL_MOUSEBUTTONUP:
        if (ev->button.windowID != id) {
            return false;
        }
        to_pixels(id, ev->button.x, ev->button.y, &px, &py);
        r = shell_menu_mouse(ev->type == SDL_MOUSEBUTTONDOWN ? 1 : 2, ev->button.button, px, py, scale, w, h);
        break;
    case SDL_MOUSEWHEEL:
        // an open menu keeps the wheel
        return ev->wheel.windowID == id && shell_menu_is_open();
    case SDL_KEYDOWN:
    case SDL_KEYUP: {
#ifdef NORNS_LINUX_DESKTOP
        // the screen window's keys: the shortcuts (Ctrl+O, Ctrl+Shift+S, Ctrl+Q) and F10 work from there too. F10 brings the box forward and opens its menu there
        if (ev->key.windowID != id && screen_window_is_open() && ev->key.windowID == screen_window_id()) {
            if (ev->type == SDL_KEYDOWN && ev->key.keysym.scancode == SDL_SCANCODE_F10 && !shell_menu_is_open()) {
                SDL_RaiseWindow(the_window);
            }
        } else
#endif
        if (ev->key.windowID != id) {
            return false;
        }
        int mx = -1, my = -1;
        if (SDL_GetMouseFocus() == the_window) {
            SDL_GetMouseState(&mx, &my);
            to_pixels(id, mx, my, &px, &py);
        } else {
            px = py = -1;
        }
        r = shell_menu_key(ev->type == SDL_KEYDOWN, (int)ev->key.keysym.scancode, (int)ev->key.keysym.mod, px, py, scale,
                           w, h);
        break;
    }
    default:
        return false;
    }
    if (r & SHELL_REDRAW) {
        redraw(true);
    }
    return (r & SHELL_USED) != 0;
}
#endif

static int held_key = 0;        // key held by the mouse, 1-3
static int drag_enc = 0;        // knob turned by the mouse, 1-3
static bool drag_fader = false; // the OUT fader held by the mouse
static bool drag_oled = false;  // pressed on the oled on the MIX page (lua/core/menu/mix.lua)
static double drag_acc = 0;
static int drag_x, drag_y;
// mouse travel per detent, in layout units; with shift 4x finer, with command 4x faster
#define DRAG_STEP 5.0

static double drag_step(void) {
    return DRAG_STEP / turn_factor();
}

static SDL_Cursor *cursor_hand = NULL;
static SDL_Cursor *cursor_arrow = NULL;

#ifdef NORNS_LINUX_DESKTOP
// the control under the pointer; while the screen is detached the placeholder (where the screen was) is a click target of its own, no control of the box
static int hit_control(double px, double py) {
    int c = skin_hit(&geom, px, py);
    if (c == SKIN_NONE && skin.screen_out && skin_in_bezel(&geom, px, py)) {
        return HIT_PLACEHOLDER;
    }
    return c;
}
#define SKIN_HIT(px, py) hit_control(px, py)
#else
#define SKIN_HIT(px, py) skin_hit(&geom, px, py)
#endif

static void set_hover(int control) {
    if (control == skin.hover) {
        return;
    }
    skin.hover = control;
    if (cursor_hand == NULL) {
        cursor_hand = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_HAND);
        cursor_arrow = SDL_CreateSystemCursor(SDL_SYSTEM_CURSOR_ARROW);
    }
    SDL_SetCursor(control != SKIN_NONE ? cursor_hand : cursor_arrow);
    redraw(true);
}

// the OUT fader to the pointer: shown at once, the level set by lua (output_level)
#ifndef NORNS_LINUX_DESKTOP // the Linux window has no OUT fader (MUTE is a button of the top row)
static void fader_to(double py) {
    skin.out_level = skin_fader_value(&geom, py);
    skin.out_muted = 0;
    redraw(true);
    call_lua("output_fader", {std::to_string(skin.out_level)});
}
#endif

// the mouse on the oled, as oled pixels, for the menu page (MIX only: its levels)
static bool mouse_on_mix(void) {
    return skin.page == 1;
}

static void oled_mouse(double px, double py, const char *kind, int value) {
    int ox, oy;
    if (!skin_oled_pixel(&geom, px, py, &ox, &oy)) {
        // dragged off the oled: the nearest pixel on it
#ifdef NORNS_LINUX_DESKTOP
        double fx = (px - geom.oled_x) * 128 / geom.oled_w, fy = (py - geom.oled_y) * 64 / geom.oled_h;
#else
        double fx = (px - geom.oled_x) / geom.oled_px, fy = (py - geom.oled_y) / geom.oled_px;
#endif
        ox = fx < 0 ? 0 : fx > 127 ? 127
                                   : (int)fx;
        oy = fy < 0 ? 0 : fy > 63 ? 63
                                  : (int)fy;
    }
    call_lua("screen_mouse", {std::to_string(ox), std::to_string(oy), kind, std::to_string(value)});
}

static void handle_button(const SDL_MouseButtonEvent *b) {
    if (b->button != SDL_BUTTON_LEFT) {
        return;
    }
    double px, py;
    to_pixels(b->windowID, b->x, b->y, &px, &py);
    if (b->type == SDL_MOUSEBUTTONDOWN) {
        if (held_key != 0 || drag_enc != 0 || drag_fader || drag_oled || skin.button_down != SKIN_NONE) {
            return;
        }
        int c = SKIN_HIT(px, py);
        int ox, oy;
#ifdef NORNS_LINUX_DESKTOP
        if (midimap_armed) {
            // MIDI MAP learn: a click on one of the six controls picks it (nothing is pressed or turned); a click anywhere else tells lua, which ends a pick
            if (c >= SKIN_K1 && c <= SKIN_K3) {
                call_lua("midimap_pick", {"k", std::to_string(c - SKIN_K1 + 1)});
            } else if (c >= SKIN_E1 && c <= SKIN_E3) {
                call_lua("midimap_pick", {"e", std::to_string(c - SKIN_E1 + 1)});
            } else if (skin_oled_pixel(&geom, px, py, &ox, &oy)) {
                call_lua("midimap_pick", {"c", "0"}); // P2j: a click on the norns screen cancels the learn (K2 is a control that can be mapped, a click on it picks it)
            } else {
                call_lua("midimap_pick", {"x", "0"});
            }
            return;
        }
#endif
#ifndef NORNS_LINUX_DESKTOP
        if (c == SKIN_FADER) {
            if (b->clicks >= 2) {
                // double click: back to 0 dB, and no drag after it (the pointer's slightest
                // move would take the fader straight back to it)
                call_lua("output_reset", {});
            } else {
                drag_fader = true;
                SDL_CaptureMouse(SDL_TRUE);
                fader_to(py);
            }
        } else
#endif
        if (c == SKIN_NONE && mouse_on_mix() && skin_oled_pixel(&geom, px, py, &ox, &oy)) {
            drag_oled = true;
            SDL_CaptureMouse(SDL_TRUE);
            oled_mouse(px, py, b->clicks >= 2 ? "double" : "down", 0);
        } else if (c >= SKIN_PAGE1) {
            // buttons act on release over the same button, like any mac button
            skin.button_down = c;
            redraw(true);
        } else if (c >= SKIN_K1 && c <= SKIN_K3) {
            held_key = c - SKIN_K1 + 1;
            post_key(held_key, 1);
        } else if (c >= SKIN_E1 && c <= SKIN_E3) {
            drag_enc = c - SKIN_E1 + 1;
            drag_acc = 0;
            drag_x = b->x;
            drag_y = b->y;
            // keep getting motion when the pointer leaves the window
            SDL_CaptureMouse(SDL_TRUE);
        }
    } else {
        if (skin.button_down != SKIN_NONE) {
            int c = skin.button_down;
            skin.button_down = SKIN_NONE;
            redraw(true);
            if (SKIN_HIT(px, py) == c) {
                button_action(c);
            }
        }
        if (held_key != 0) {
            post_key(held_key, 0);
            held_key = 0;
        }
        if (drag_enc != 0) {
            drag_enc = 0;
            SDL_CaptureMouse(SDL_FALSE);
        }
        if (drag_fader) {
            drag_fader = false;
            SDL_CaptureMouse(SDL_FALSE);
        }
        if (drag_oled) {
            drag_oled = false;
            SDL_CaptureMouse(SDL_FALSE);
            oled_mouse(px, py, "up", 0);
        }
    }
}

static void handle_motion(const SDL_MouseMotionEvent *m) {
    if (drag_fader || drag_oled) {
        double px, py;
        to_pixels(m->windowID, m->x, m->y, &px, &py);
#ifndef NORNS_LINUX_DESKTOP
        if (drag_fader) {
            fader_to(py);
        } else
#endif
        {
            oled_mouse(px, py, "drag", 0);
        }
        return;
    }
    if (drag_enc != 0) {
        // up and right turn clockwise
        double px0, py0, px1, py1;
        to_pixels(m->windowID, drag_x, drag_y, &px0, &py0);
        to_pixels(m->windowID, m->x, m->y, &px1, &py1);
        drag_x = m->x;
        drag_y = m->y;
        drag_acc += ((px1 - px0) - (py1 - py0)) / (geom.s > 0 ? geom.s : 1);
        double step = drag_step();
        int ticks = (int)(drag_acc / step);
        if (ticks != 0) {
            drag_acc -= ticks * step;
            post_enc(drag_enc, ticks);
        }
        return;
    }
    if (held_key != 0 || skin.button_down != SKIN_NONE) {
        return;
    }
    double px, py;
    to_pixels(m->windowID, m->x, m->y, &px, &py);
    set_hover(SKIN_HIT(px, py));
}

static void handle_wheel(const SDL_MouseWheelEvent *w) {
    if (w->y == 0) {
        return;
    }
    int mx, my;
    SDL_GetMouseState(&mx, &my);
    double px, py;
    to_pixels(w->windowID, mx, my, &px, &py);
    int c = SKIN_HIT(px, py);
    int delta = w->direction == SDL_MOUSEWHEEL_FLIPPED ? -w->y : w->y;
    int ox, oy;
    // over the fader: the output level a step; over the oled on the MIX page: the level there
#ifndef NORNS_LINUX_DESKTOP
    if (c == SKIN_FADER || c == SKIN_MUTE) {
        call_lua("output_step", {std::to_string(delta)});
        return;
    }
#endif
    if (c == SKIN_NONE && mouse_on_mix() && skin_oled_pixel(&geom, px, py, &ox, &oy)) {
        oled_mouse(px, py, "wheel", delta);
        return;
    }
    int n = c >= SKIN_E1 && c <= SKIN_E3 ? c - SKIN_E1 + 1 : skin_nearest_enc(&geom, px, py);
    post_enc(n, delta);
}

static window_keys_t keys;

static void handle_key(const SDL_KeyboardEvent *k) {
#ifdef NORNS_LINUX_DESKTOP
    // F1 to F12 are norns' own keys (the menu pages, F5, F6 grid, F7 keys, F8 arc, F9 the screen, F10 the menu ...): from the keys window they go the same way as from every other window, so that F7 closes it again
    // the virtual arc window in front: 5 6 / T Y / G H / B N turn its rings (docs/port/arc-plan.md 3.3); the keys never go on to a script
    if (is_pane(&arc_pane, k->windowID) && varc != NULL) {
        int ring, dir;
        int mods = k->keysym.mod;
        if (!arc_keys_blocked() && arc_key_lookup((int)k->keysym.scancode, &ring, &dir) && !(mods & (KMOD_CTRL | KMOD_ALT | KMOD_GUI | KMOD_MODE))) {
            if (k->type == SDL_KEYDOWN) {
                arc_key_down[ring - 1 + (dir > 0 ? 4 : 0)] = 1;
                int rep = k->repeat != 0;
                int idx = ring - 1 + (dir > 0 ? 4 : 0);
                arc_key_repeats[idx] = rep ? arc_key_repeats[idx] + 1 : 0;
                int ticks = arc_key_ticks(1, rep, (mods & KMOD_SHIFT) != 0, arc_key_repeats[idx], arc_keys_ramp);
                arc_turn(ring - 1, dir * ticks);
            } else {
                arc_key_down[ring - 1 + (dir > 0 ? 4 : 0)] = 0; // a key up steps nothing
            }
            return;
        }
        int ring2, dir2;
        if (k->type == SDL_KEYUP && arc_key_lookup((int)k->keysym.scancode, &ring2, &dir2)) {
            return; // the release of a key the window took
        }
    }
    bool function_key = k->keysym.scancode >= SDL_SCANCODE_F1 && k->keysym.scancode <= SDL_SCANCODE_F12;
    if (is_pane(&keys_pane, k->windowID) && !function_key) {
#else
    if (is_pane(&keys_pane, k->windowID)) {
#endif
        keys_typed(k);
        return;
    }
    window_key_event_t out;
    int option = (k->keysym.mod & KMOD_ALT) != 0;
    int shift = (k->keysym.mod & KMOD_SHIFT) != 0;
    // SDL scancodes are USB HID keyboard usages
    if (!window_keys_process(&keys, (int)k->keysym.scancode, k->type == SDL_KEYDOWN, k->repeat, option, shift, &out)) {
        return;
    }
    switch (out.kind) {
    case WK_KEY:
        post_key(out.n, out.value);
        break;
    case WK_ENC:
        post_enc(out.n, out.value);
        break;
    case WK_HID:
        shell_hid_keyboard_event((uint16_t)out.n, out.value);
        break;
    case WK_MODE: {
        SDL_Window *window = SDL_GetWindowFromID(k->windowID);
#ifdef NORNS_LINUX_DESKTOP
        if (screen_window_is_open() && k->windowID == screen_window_id()) {
            window = NULL; // the screen window keeps its title
        }
#endif
        if (window != NULL) {
            const char *name = display_name(MACOS_PRODUCT);
            if (out.value) {
                char title[256];
                snprintf(title, sizeof title, "%s · keys", name);
                SDL_SetWindowTitle(window, title);
            } else {
                SDL_SetWindowTitle(window, name);
            }
        }
        break;
    }
    }
}

// a key/enc event reached norns: move the control on screen
#ifdef NORNS_LINUX_DESKTOP
static Uint32 midimap_phase_cb(Uint32 interval, void *gen) {
    if ((unsigned)(uintptr_t)gen != midimap_gen) {
        return 0;
    }
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = show_event_type;
    ev.user.code = SDL_BRIDGE_SHOW_MIDIMAP_PHASE;
    ev.user.data1 = (void *)(intptr_t)0;
    ev.user.data2 = (void *)(uintptr_t)gen;
    SDL_PushEvent(&ev);
    return interval;
}
#endif

#ifdef NORNS_LINUX_DESKTOP
static Uint32 action_flash_cb(Uint32 interval, void *control) {
    (void)interval;
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = show_event_type;
    ev.user.code = SDL_BRIDGE_SHOW_ACTION_FLASH;
    ev.user.data1 = (void *)(intptr_t)(int)(intptr_t)control;
    ev.user.data2 = (void *)(uintptr_t)0;
    SDL_PushEvent(&ev);
    return 0;
}

// a MIDI action (window_actions.h): the same call a click on the button ends in (button_action), so a mapped note and the mouse do the same thing. the pressed look lasts
// 150 ms, only while the row of buttons is drawn; nothing is said when it worked
static bool fs_auto_detached = false; // the FULLSCREEN control (or F11 with the screen attached) detached the screen itself: its next press attaches it again
// FULLSCREEN, the control and the key F11 (P2k: F11 with the screen attached did nothing, only the detached window took it)
static void fullscreen_control(void) {
    // (P2j) the control goes fullscreen at once. Attached: the screen is detached first (it is the screen window that goes fullscreen) and the next press leaves fullscreen and attaches it again.
    // Detached before: it goes fullscreen and the next press only leaves fullscreen (the screen stays detached).
    if (skin.screen_out && screen_window_is_open()) {
        if (screen_window_is_fullscreen()) {
            screen_window_set_fullscreen(false);
            if (fs_auto_detached) {
                fs_auto_detached = false;
                screen_toggle(); // back where it was: attached
            }
        } else {
            fs_auto_detached = false;
            screen_window_set_fullscreen(true);
        }
    } else {
        screen_toggle(); // detach
        if (skin.screen_out && screen_window_is_open()) {
            fs_auto_detached = true;
            screen_window_set_fullscreen(true);
        } else {
            show_toast(window_action_fullscreen_message());
        }
    }
}
static void run_window_action(int index) {
    const wa_entry_t *e = window_action_get(index);
    if (e == NULL) {
        return;
    }
    if (e->kind == WA_CONTROL) {
        if (e->control >= SKIN_PAGE1 && e->control <= SKIN_MUTE && skin_buttons_shown() && skin.button_down == SKIN_NONE) {
            skin.button_down = e->control;
            redraw(true);
            SDL_AddTimer(150, action_flash_cb, (void *)(intptr_t)e->control);
        }
        button_action(e->control);
    } else if (e->kind == WA_FULLSCREEN) {
        fullscreen_control();
    } else if (e->kind == WA_SCREENSHOT) {
        save_screenshot();
    }
}
#endif

//--- the drawn knobs while an encoder is turned fast (docs/port/phase-m11.md): a turn is an event; a full redraw per event fell behind a fast turning and the knob went on after the turning stopped
static rt_state enc_rt;                                  // main thread
static bool enc_throttle = getenv("VERDANDI_ENC_THROTTLE") == NULL || strcmp(getenv("VERDANDI_ENC_THROTTLE"), "0") != 0; // "0": the old way, one draw per turn (to measure it)
static unsigned enc_turns = 0, enc_draws = 0;            // since the last report
static Uint32 enc_slowest_draw = 0, enc_worst_wait = 0, enc_first_turn = 0, enc_last_timestamp = 0;

static void enc_stats_report(void) {
    if (enc_turns >= 50) {
        // a burst of turning ended: what it cost the window (norns.log; the CI reads this line)
        fprintf(stderr, "enc display: %u turns, %u draws, slowest draw %u ms, a turn waited %u ms in the queue at the most, the last draw %u ms after the first turn (%s)\n", enc_turns, enc_draws,
                (unsigned)enc_slowest_draw, (unsigned)enc_worst_wait, (unsigned)(SDL_GetTicks() - enc_first_turn), enc_throttle ? "throttled" : "one draw per turn");
        fflush(stderr);
    }
    enc_turns = enc_draws = 0;
    enc_slowest_draw = enc_worst_wait = 0;
}

static void enc_stats_turn(void) {
    Uint32 now = SDL_GetTicks();
    if (enc_turns == 0) {
        enc_first_turn = now;
    }
    enc_turns++;
    if (enc_last_timestamp != 0 && now - enc_last_timestamp > enc_worst_wait) {
        enc_worst_wait = now - enc_last_timestamp; // how long ago this turn was pushed (the time stamp SDL put on its event)
    }
}

static void enc_redraw(void) {
    Uint32 t0 = SDL_GetTicks();
    redraw(true);
    Uint32 t1 = SDL_GetTicks();
    rt_drawn(&enc_rt, t1);
    enc_draws++;
    if (t1 - t0 > enc_slowest_draw) {
        enc_slowest_draw = t1 - t0;
    }
    if (!SDL_HasEvent(show_event_type)) {
        enc_stats_report();
    }
}

static Uint32 enc_draw_due(Uint32 interval, void *unused) {
    (void)interval, (void)unused;
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = show_event_type;
    ev.user.code = SDL_BRIDGE_SHOW_ENC_DRAW;
    SDL_PushEvent(&ev);
    return 0;
}

static void handle_show(int kind, int n, int value) {
    if (kind == SDL_BRIDGE_SHOW_ENC_DRAW) {
        rt_fired(&enc_rt);
        enc_redraw();
        return;
    }
#ifdef NORNS_LINUX_DESKTOP
    if (kind == SDL_BRIDGE_SHOW_ARC_DRAW) {
        rt_fired(&arc_rt);
        arc_redraw();
        return;
    }
#endif
#ifdef NORNS_LINUX_DESKTOP
    if (kind == SDL_BRIDGE_SHOW_MIDIMAP_ARM) {
        midimap_armed = n != 0;
        return;
    }
    if (kind == SDL_BRIDGE_SHOW_MIDIMAP_RING) {
        midimap_state = (n >= 0 && n <= 2) ? n : 0;
        midimap_control = (value >= SKIN_K1 && value <= SKIN_E3 + 4) ? value : 0; // 1-6 the box, 7-10 the arc's rings
        midimap_phase = 0;
        midimap_gen++;
        if (midimap_state != 0) {
            SDL_AddTimer(300, midimap_phase_cb, (void *)(uintptr_t)midimap_gen);
        }
        redraw(true);
        if (varc != NULL) {
            arc_redraw();
        }
        return;
    }
    if (kind == SDL_BRIDGE_SHOW_MIDIMAP_PHASE) {
        if ((unsigned)value == midimap_gen && midimap_state != 0) {
            midimap_phase++;
            redraw(true);
            if (varc != NULL) {
                arc_redraw();
            }
        }
        return;
    }
#ifdef NORNS_LINUX_DESKTOP
    if (kind == SDL_BRIDGE_SHOW_PIN_REPORT) {
        pin_report(n);
        return;
    }
    if (kind == SDL_BRIDGE_SHOW_WINDOW_TEST) {
        window_test(n);
        return;
    }
    if (kind == SDL_BRIDGE_SHOW_WINDOWS_RESET) {
        place_reset();
        return;
    }
    if (kind == SDL_BRIDGE_SHOW_PANE_TEST) {
        pane_test(n >> 24, (int)(((unsigned)value >> 16) & 0xFFFF) - 32768, (int)((unsigned)value & 0xFFFF) - 32768, n & 0xFFFFFF);
        return;
    }
#endif
#ifdef NORNS_WINDOWS
    if (kind == SDL_BRIDGE_SHOW_ARC_TEST) {
        arc_test(n / 16, n % 16, value);
        return;
    }
    if (kind == SDL_BRIDGE_SHOW_GRID_TEST) {
        grid_test(n / 4096, (n / 256) % 16, (n / 16) % 16, (value << 4) | (n % 16));
        return;
    }
#endif
    if (kind == SDL_BRIDGE_SHOW_ARC_TURN) {
        if (varc != NULL && n >= 1 && n <= ARC_RINGS) {
            arc_event_sent = enc_last_timestamp; // when the turn was pushed (the time stamp SDL put on its event), for the report
            // M60: a turn that comes in (a mapped encoder) ends a trail that was running on the ring and is noted for the speed of its release (the trail itself comes out through arc_turn below this, not through here)
            arc_trail_turn_in(n - 1, value);
            arc_turn(n - 1, value, true); // M65: the scripts get the turn as it is, the drawn knob follows it smoothly
            arc_event_sent = 0;
        }
        return;
    }
#ifdef NORNS_LINUX_DESKTOP
    if (kind == SDL_BRIDGE_SHOW_ARC_TRAIL_STOP) {
        arc_trail_stop_all();
        return;
    }
    if (kind == SDL_BRIDGE_SHOW_ARC_KEY) {
        // M62: the key is down while the mouse (left, right latch) or the mapped button holds it: the bits of arc_key_btn (arc_button.h); the key change goes out once. A press on the key never touches a trail
        if (varc != NULL) {
            arc_key_btn = arc_btn_map(arc_key_btn, value);
            arc_key_sync(0);
            arc_redraw();
        }
        return;
    }
#endif
    if (kind == SDL_BRIDGE_SHOW_ARC_TOUCH) {
        if (varc != NULL && n >= 1 && n <= ARC_RINGS) {
            arc_trail_touched(n - 1, value != 0);
        }
        return;
    }
    if (kind == SDL_BRIDGE_SHOW_ACTION) {
        run_window_action(n);
        return;
    }
    if (kind == SDL_BRIDGE_SHOW_ACTION_FLASH) {
        // the 150 ms press of a button ends (if nothing else is pressed meanwhile)
        if (skin.button_down == n && n != SKIN_NONE) {
            skin.button_down = SKIN_NONE;
            redraw(true);
        }
        return;
    }
#endif
    if (kind == SDL_BRIDGE_SHOW_MIC) {
        shell_set_input(n);
        if (skin.input != n) {
            skin.input = n;
            redraw(true);
        }
        return;
    }
    if (kind == SDL_BRIDGE_SHOW_OUT) {
        // while the mouse holds the fader it is where the mouse is
        if (!drag_fader) {
            skin.out_level = n / 1000.0;
#ifdef NORNS_LINUX_DESKTOP
            // muting with the row of buttons hidden would be silent: say so, and the menu's tick follows
            if (value != 0 && !skin.out_muted && !skin_buttons_shown()) {
                show_toast("Output muted (Ctrl+M)");
            }
            shell_set_muted(value != 0);
#endif
            skin.out_muted = value != 0;
            redraw(true);
        }
        return;
    }
    if (kind == SDL_BRIDGE_SHOW_PAGE) {
        if (n >= 0 && n <= 4 && n != skin.page) {
            skin.page = n;
            redraw(true);
        }
        return;
    }
    if (n < 1 || n > 3) {
        return;
    }
    if (kind == SDL_BRIDGE_SHOW_KEY) {
        skin.key_down[n - 1] = value != 0;
    } else {
        // the drawn knob follows the turns at once (an add); the window is drawn again at most every RT_GAP_MS, counted from the end of the last draw, and the last turn always gets its draw
        skin.enc_ticks[n - 1] += value;
        enc_stats_turn();
        if (enc_throttle) {
            uint32_t delay = 0;
            switch (rt_request(&enc_rt, SDL_GetTicks(), &delay)) {
            case RT_DRAW_NOW:
                break; // draws below
            case RT_SCHEDULE:
                SDL_AddTimer(delay, enc_draw_due, NULL);
                return;
            case RT_WAIT:
                return;
            }
        }
        enc_redraw();
        return;
    }
    redraw(true);
}

static void toggle_window(int which) {
    if (which == SDL_BRIDGE_ARC) {
        toggle_arc();
    } else if (which == SDL_BRIDGE_KEYS) {
        toggle_keys();
    } else {
        toggle_grid();
    }
}

void sdl_bridge_init(void) {
    main_thread = pthread_self();
    window_keys_init(&keys);
    // until lua says otherwise (lua/core/menu.lua, MIC)
    skin.input = SKIN_INPUT_MIC;
#ifdef VERDANDI_COMPANION
    skin_hide_input(1); // P2y (the plug-in only): no MIC / SYS / OFF button in the window; the standalone, the Mac and Linux keep it
#endif
    // keep default SIGINT/SIGTERM behaviour (terminate), as on linux; SDL would otherwise
    // swallow them as SDL_QUIT
    SDL_SetHint(SDL_HINT_NO_SIGNAL_HANDLERS, "1");
    // the first click into the window already presses a key
    SDL_SetHint(SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH, "1");
    // the menu SDL makes is named after the process
    shell_set_app_name(MACOS_PRODUCT);
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_TIMER) != 0) {
        fprintf(stderr, "sdl_bridge: SDL_Init failed: %s\n", SDL_GetError());
    }
    // right button on a trackpad: ctrl-click
    SDL_SetHint(SDL_HINT_MAC_CTRL_CLICK_EMULATE_RIGHT_CLICK, "1");
    bridge_event_type = SDL_RegisterEvents(4);
#ifdef NORNS_LINUX_DESKTOP
    screen_window_init();
#endif
    show_event_type = bridge_event_type + 1;
    device_event_type = bridge_event_type + 2;
    toast_event_type = bridge_event_type + 3;
    SDL_EventState(SDL_DROPFILE, SDL_ENABLE);
    shell_install(menu_item, import_path, note_toast, input_chosen);
#ifdef NORNS_LINUX_DESKTOP
    raise_poll_start();
#endif
}

void sdl_bridge_show_control(int kind, int n, int value) {
    if (show_event_type == (Uint32)-1) {
        return;
    }
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = show_event_type;
    ev.user.code = kind;
    ev.user.data1 = (void *)(intptr_t)n;
    ev.user.data2 = (void *)(intptr_t)value;
    SDL_PushEvent(&ev);
}

//--- what norns' input hears besides the Mac's own (lua/core/menu.lua decides)

static unsigned input_gen = 0;

static Uint32 input_check_due(Uint32 interval, void *gen) {
    (void)interval;
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = device_event_type;
    ev.user.code = DEV_INPUT_CHECK;
    ev.user.data1 = gen;
    SDL_PushEvent(&ev);
    return 0;
}

// main thread; frees both
static void set_app_input(char *target, char *label) {
    const char *t = target != NULL && target[0] != '\0' ? target : NULL;
    const char *cur = app_audio_current();
    // the same again (lua at startup, the button's own state): nothing to restart
    bool same = (t == NULL && cur == NULL) || (t != NULL && cur != NULL && strcmp(t, cur) == 0);
    if (!same && !app_audio_select(t) && t != NULL) {
        show_toast("app input does not start (see norns.log)");
        call_lua("input_ended", {});
    } else if (label != NULL && label[0] != '\0') {
        show_toast(std::string("input: ") + label);
    }
    if (t != NULL && !same) {
        // the helper ends at once when it cannot tap here
        SDL_AddTimer(1200, input_check_due, (void *)(uintptr_t)++input_gen);
    }
    free(target);
    free(label);
}

static void check_app_input(unsigned gen) {
    if (gen == input_gen && app_audio_current() == NULL) {
        show_toast("app input stopped (see norns.log)");
        call_lua("input_ended", {});
    }
}

void sdl_bridge_app_input(const char *target, const char *label) {
    if (device_event_type == (Uint32)-1) {
        return;
    }
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = device_event_type;
    ev.user.code = DEV_APP_INPUT;
    ev.user.data1 = strdup(target != NULL ? target : "");
    ev.user.data2 = strdup(label != NULL ? label : "");
    SDL_PushEvent(&ev);
}

void sdl_bridge_choose_file(const char *dir) {
    if (device_event_type == (Uint32)-1) {
        return;
    }
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = device_event_type;
    ev.user.code = DEV_CHOOSE;
    ev.user.data1 = strdup(dir != NULL ? dir : "");
    SDL_PushEvent(&ev);
}

void sdl_bridge_choose_file_close(void) {
    if (device_event_type == (Uint32)-1) {
        return;
    }
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = device_event_type;
    ev.user.code = DEV_CHOOSE_CLOSE;
    SDL_PushEvent(&ev);
}

void sdl_bridge_toggle_window(int which) {
    if (device_event_type == (Uint32)-1) {
        return;
    }
    SDL_Event ev;
    SDL_zero(ev);
    ev.type = device_event_type;
    ev.user.code = DEV_TOGGLE;
    ev.user.data1 = (void *)(intptr_t)which;
    SDL_PushEvent(&ev);
}

#ifdef NORNS_WINDOWS
extern "C" void win_modal_install(void (*tick)(void));
static void win_present_run(void);
// during a drag or resize of the window (a modal loop of Windows, in this thread) SDL still calls its event watchers for the window events and our timer ticks: the frames the script drew meanwhile are shown,
// and the box is drawn again at the new size, so that both stay alive
static bool in_modal_tick = false;
static void modal_tick(void) {
    if (in_modal_tick) {
        return;
    }
    in_modal_tick = true;
    SDL_Event q;
    while (SDL_PeepEvents(&q, 1, SDL_GETEVENT, bridge_event_type, bridge_event_type) == 1) {
        if (q.user.code == 2) {
            win_present_run();
        } else {
            bridge_req_t *req = (bridge_req_t *)q.user.data1;
            bridge_do(req);
            bridge_signal(req);
        }
    }
    if (the_window != NULL && have_frame) {
        redraw(true);
    }
    in_modal_tick = false;
}
static int SDLCALL win_event_watch(void *, SDL_Event *e) {
    if (e->type == SDL_WINDOWEVENT && pthread_equal(pthread_self(), main_thread)) {
        modal_tick();
    }
    return 0;
}
#endif

void sdl_bridge_run(void) {
    SDL_Event ev;
#ifdef NORNS_WINDOWS
    SDL_AddEventWatch(win_event_watch, NULL);
    win_modal_install(modal_tick);
#endif
    for (;;) {
        if (!SDL_WaitEvent(&ev)) {
            continue;
        }
        if (ev.type == bridge_event_type) {
#ifdef NORNS_WINDOWS
            if (ev.user.code == 2) {
                win_present_run();
                continue;
            }
#endif
            bridge_req_t *req = (bridge_req_t *)ev.user.data1;
            bridge_do(req);
            bridge_signal(req);
            continue;
        }
        if (ev.type == show_event_type) {
            enc_last_timestamp = ev.common.timestamp;
            handle_show(ev.user.code, (int)(intptr_t)ev.user.data1, (int)(intptr_t)ev.user.data2);
            continue;
        }
        if (ev.type == device_event_type) {
            if (ev.user.code == DEV_TOGGLE) {
                toggle_window((int)(intptr_t)ev.user.data1);
#ifdef VERDANDI_COMPANION
            } else if (ev.user.code == DEV_COMPANION_SHOW) {
                companion_toggle_main();
#endif
            } else if (ev.user.code == DEV_APP_INPUT) {
                set_app_input((char *)ev.user.data1, (char *)ev.user.data2);
            } else if (ev.user.code == DEV_INPUT_CHECK) {
                check_app_input((unsigned)(uintptr_t)ev.user.data1);
            } else if (ev.user.code == DEV_CHOOSE) {
                char *dir = (char *)ev.user.data1;
                shell_choose_file(dir, dust_dir().c_str(), import_chosen);
                free(dir);
            } else if (ev.user.code == DEV_CHOOSE_CLOSE) {
                shell_choose_file_close();
#ifdef NORNS_LINUX_DESKTOP
            } else if (ev.user.code == DEV_RAISE) {
                raise_windows();
#endif
#ifdef NORNS_WINDOWS
            } else if (ev.user.code == DEV_TEST_DROP) {
                char *dropped = (char *)ev.user.data1;
                if (dropped != NULL) {
                    drop_path(dropped);
                    free(dropped);
                }
#endif
            } else if (ev.user.code == DEV_ARC_LEDS) {
                arc_draw_request();
            } else {
                grid_redraw();
            }
            continue;
        }
        if (ev.type == toast_event_type) {
            if (ev.user.code == 1) {
                toast_expired((unsigned)(uintptr_t)ev.user.data1);
#ifdef NORNS_LINUX_DESKTOP
            } else if (ev.user.code == 3) {
                // SYSTEM > UI: a new look for the screen (sdl_bridge_set_screen_look)
                double v[5];
                look_newest.take(v); // (the newest values; a call from now on queues the next event)
                look_brightness = v[0];
                look_rgb[0] = (int)v[1];
                look_rgb[1] = (int)v[2];
                look_rgb[2] = (int)v[3];
                look_gamma = v[4];
                if (!ui_look_normalise(&look_rgb[0], &look_rgb[1], &look_rgb[2])) {
                    look_rgb[0] = look_rgb[1] = look_rgb[2] = 255;
                }
                look_identity = ui_look_is_identity(look_brightness, look_rgb[0], look_rgb[1], look_rgb[2], look_gamma);
                look_set = true;
                ui_look_table(look_lut, look_brightness, look_rgb[0], look_rgb[1], look_rgb[2], look_gamma);
                make_view();
                if (have_frame) {
                    // M56: the screen picture of a window that is between whole multiples of 128 x 64 costs 7 to 58 ms the crisp way and under 1 ms the quick way (linux/tests/oled_draw_bench.c). a held key or a fast
                    // turn on the SCREEN colour row asks for one redraw per step, the menu's own redraw follows each, and the crisp ones queued up: the row kept moving after release. the quick way is the one the
                    // box uses for a colour that is being changed (code 4); the crisp picture follows when the look has been still for a moment (code 5)
                    resize_begin();
                    redraw(false);
                    screen_refresh();
                }
#ifdef NORNS_LINUX_DESKTOP
            } else if (ev.user.code == 31) {
                arc_trail_tick(); // M58: the clock of the trailing wheel
            } else if (ev.user.code == 32) {
                arc_frame_tick(); // M65: the frame clock of the drawn ring
#endif
#ifdef VGRID_SHARE
            } else if (ev.user.code == 30) {
                share_apply(); // M57
#endif
#ifdef VGRID_WINDOW
            } else if (ev.user.code == 20) {
                grid_chord_release(); // M43: the hold time of a fired chord is over
#endif
            } else if (ev.user.code == 6) {
                // Ctrl+C on a colour: the text goes to the system clipboard (SDL: X11 or Wayland, whichever the window runs on)
                char *text = (char *)ev.user.data1;
                SDL_SetClipboardText(text);
                free(text);
            } else if (ev.user.code == 7) {
                // Ctrl+V: read the clipboard (at most 64 characters are looked at) and answer Lua through the event queue
                char out[CLIP_MAX + 1];
                char *text = SDL_HasClipboardText() ? SDL_GetClipboardText() : NULL;
                clip_status_t st = clip_classify(text, out, sizeof out);
                if (text != NULL) {
                    SDL_free(text);
                }
                call_lua("clipboard_text", {st == CLIP_OK ? out : "", clip_status_name(st)});
            } else if (ev.user.code == 5) {
                // the window stopped changing size: the crisp picture
                if ((unsigned)(uintptr_t)ev.user.data1 == resize_stamp && resize_fast) {
                    resize_fast = false;
                    skin_set_fast(0);
                    free_layers();
                    redraw(true);
                }
            } else if (ev.user.code == 4) {
                // SYSTEM > BOX: a new look for the box (sdl_bridge_set_box_look): the layers are made again
                box_look_msg_t *m = (box_look_msg_t *)ev.user.data1;
                skin_set_look(m->style, m->col[0], m->col[1], m->col[2], m->col[3], m->col[4]);
                skin_set_pixel_look(m->look);
                skin_set_buttons_shown(m->show);
                shell_set_buttons_shown(m->show);
                free(m);
                resize_begin(); // a colour that is being changed live (the colour picker) is drawn the quick way, the crisp picture follows when it has been still for a moment
                free_layers();
                redraw(true);
#endif
            } else if (ev.user.code == 2) {
                char *text = (char *)ev.user.data1;
                sticky_text = text;
                free(text);
                if (!recording) {
                    if (sticky_text.empty()) {
                        toast_text.clear();
                        skin.toast = NULL;
                        redraw(true);
                        SCREEN_REFRESH();
                    } else {
                        show_toast(sticky_text, 0);
                    }
                }
            } else {
                char *text = (char *)ev.user.data1;
                show_toast(text);
                free(text);
            }
            continue;
        }
#ifdef NORNS_LINUX_DESKTOP
        {
            // the screen window, F9 and F11 (screen_window.h)
            sw_action_t act;
            if (screen_window_event(&ev, &act)) {
                if (act == SW_TOGGLE || act == SW_REDOCK) {
                    screen_toggle();
                } else if (act == SW_FULLSCREEN) {
                    fullscreen_control(); // F11, attached or detached: the same as the FULLSCREEN control
                } else if (act == SW_REDRAW) {
                    screen_refresh();
                }
                continue;
            }
        }
#endif
#ifndef __APPLE__
        if (menu_event(&ev)) {
            continue;
        }
#endif
        switch (ev.type) {
        case SDL_QUIT:
#ifdef VERDANDI_COMPANION
            // P2h: the plug-in's norns is not ended by the window (SDL sends this when its last window is closed): it is hidden; the plug-in ends the program
            companion_hide_main("SDL quit (test or the X)");
            break;
#endif
            // window closed: let matron leave its event loop; the norns thread cleans up
            // and exits the process
            SCREEN_SAVE();
            event_post(event_data_new(EVENT_QUIT));
            break;
        case SDL_KEYDOWN:
        case SDL_KEYUP:
#ifdef VGRID_WINDOW
            // the grid window: the shift keys tell the multi-press when shift is let go (SDL_GetModState is asked as well, with every mouse event), Esc lets the held keys go. a key the window
            // took is not passed on; every other key (and Esc with nothing to let go) goes on as before
            if (is_pane(&grid_pane, ev.key.windowID) && vgrid != NULL && grid_key_event(&ev.key)) {
                break;
            }
#endif
            handle_key(&ev.key);
            break;
        case SDL_DROPFILE:
            if (ev.drop.file != NULL) {
#ifdef NORNS_LINUX_DESKTOP
                // Windows and Linux (M27): a dropped folder becomes an ext folder, a dropped file is refused (nothing is imported or copied)
                drop_path(ev.drop.file);
#else
                // option held while dropping: a copy, as in the Finder
                import_path(ev.drop.file, shell_option_held() ? SHELL_IMPORT_COPY : SHELL_IMPORT_LINK);
#endif
                SDL_free(ev.drop.file);
            }
            break;
        case SDL_MOUSEWHEEL:
            if (is_pane(&arc_pane, ev.wheel.windowID)) {
                arc_wheel(&ev.wheel);
            } else if (!is_pane(&grid_pane, ev.wheel.windowID) && !is_pane(&keys_pane, ev.wheel.windowID)) {
                handle_wheel(&ev.wheel);
            }
            break;
        case SDL_MOUSEBUTTONDOWN:
        case SDL_MOUSEBUTTONUP:
            if (is_pane(&grid_pane, ev.button.windowID)) {
                grid_button(&ev.button);
            } else if (is_pane(&arc_pane, ev.button.windowID)) {
                arc_button(&ev.button);
            } else if (is_pane(&keys_pane, ev.button.windowID)) {
                keys_button(&ev.button);
            } else {
                handle_button(&ev.button);
            }
            break;
        case SDL_MOUSEMOTION:
            if (is_pane(&grid_pane, ev.motion.windowID)) {
                grid_motion(&ev.motion);
            } else if (is_pane(&arc_pane, ev.motion.windowID)) {
                arc_motion(&ev.motion);
            } else if (is_pane(&keys_pane, ev.motion.windowID)) {
                keys_motion(&ev.motion);
            } else {
                handle_motion(&ev.motion);
            }
            break;
        case SDL_WINDOWEVENT: {
            Uint32 id = ev.window.windowID;
            Uint8 e = ev.window.event;
            bool repaint = e == SDL_WINDOWEVENT_SIZE_CHANGED || e == SDL_WINDOWEVENT_EXPOSED;
            if (is_pane(&grid_pane, id)) {
                if (e == SDL_WINDOWEVENT_CLOSE) {
                    toggle_grid();
#ifdef VGRID_WINDOW
                } else if (e == SDL_WINDOWEVENT_FOCUS_LOST) {
                    grid_focus_lost();
#endif
#ifdef NORNS_LINUX_DESKTOP
                } else if (e == SDL_WINDOWEVENT_MOVED) {
                    place_moved(&grid_pane, ev.window.data1, ev.window.data2, false);
                } else if (e == SDL_WINDOWEVENT_SIZE_CHANGED) {
                    place_sized(&grid_pane, ev.window.data1, ev.window.data2, false); // M68: the owner's size is remembered
                    grid_redraw();
#endif
                } else if (repaint) {
                    grid_redraw();
                }
                break;
            }
            if (is_pane(&arc_pane, id)) {
                if (e == SDL_WINDOWEVENT_CLOSE) {
                    toggle_arc();
#ifdef NORNS_LINUX_DESKTOP
                } else if (e == SDL_WINDOWEVENT_MOVED) {
                    place_moved(&arc_pane, ev.window.data1, ev.window.data2, false);
                } else if (e == SDL_WINDOWEVENT_SIZE_CHANGED) {
                    place_sized(&arc_pane, ev.window.data1, ev.window.data2, false); // M68: the owner's size is remembered
                    arc_redraw();
#endif
                } else if (repaint) {
                    arc_redraw();
                }
                break;
            }
            if (is_pane(&keys_pane, id)) {
                if (e == SDL_WINDOWEVENT_CLOSE) {
                    toggle_keys();
                } else if (e == SDL_WINDOWEVENT_FOCUS_LOST) {
                    // typed notes would hang: their key-up goes to another window
                    keys_release_all(VKEYS_HELD_TYPED);
                    keys_redraw();
                } else if (e == SDL_WINDOWEVENT_LEAVE && vk.hover != VK_NONE) {
                    vk.hover = VK_NONE;
                    keys_redraw();
                } else if (repaint) {
                    keys_redraw();
                }
                break;
            }
#if defined(NORNS_WINDOWS) || defined(NORNS_LINUX_DESKTOP)
            if (e == SDL_WINDOWEVENT_MOVED || e == SDL_WINDOWEVENT_SIZE_CHANGED) {
                ws_changed(the_window, e, ev.window.data1, ev.window.data2);
            }
#endif
            if (e == SDL_WINDOWEVENT_CLOSE) {
#ifdef VERDANDI_COMPANION
                // P2h: the X hides the window of the plug-in's norns, the program goes on
                companion_hide_main("the X of the window");
                break;
#endif
                // with a device window open, closing the norns window is no SDL_QUIT
                SCREEN_SAVE();
                event_post(event_data_new(EVENT_QUIT));
            } else if (repaint) {
#ifdef NORNS_LINUX_DESKTOP
                if (e == SDL_WINDOWEVENT_SIZE_CHANGED) {
                    resize_begin();
                    // a newer size is queued: only the latest is drawn
                    SDL_PumpEvents();
                    SDL_Event nx;
                    if (SDL_PeepEvents(&nx, 1, SDL_PEEKEVENT, SDL_WINDOWEVENT, SDL_WINDOWEVENT) == 1 &&
                        nx.window.windowID == id && nx.window.event == SDL_WINDOWEVENT_SIZE_CHANGED) {
                        break;
                    }
                }
#endif
                redraw(true);
            } else if (e == SDL_WINDOWEVENT_LEAVE && held_key == 0 && drag_enc == 0) {
                set_hover(SKIN_NONE);
            }
            break;
        }
        default:
            break;
        }
    }
}

SDL_Window *sdl_bridge_create_window(const char *title, int w, int h) {
    bridge_req_t req = {};
    req.op = BRIDGE_CREATE_WINDOW;
    req.title = title;
    req.w = w;
    req.h = h;
    bridge_call(&req);
    return req.window;
}

#ifdef NORNS_WINDOWS
// Windows: showing a frame never makes the norns thread wait for this (main) thread. while the user drags or resizes the window Windows runs a modal loop in this thread and the loop below does not run:
// a synchronous present stopped the norns thread (the Lua event loop, the handlers of the metros and the clock) until the mouse was let go, and the script went silent. a note (code 2) is posted
// when none is outstanding; the main loop, or the window watcher during a drag, shows the newest frame
static vpresent_state win_present;
static void win_present_run(void) {
    void *w, *s;
    vpresent_take(&win_present, &w, &s);
    if (w != NULL && s != NULL) {
        present((SDL_Window *)w, (SDL_Surface *)s);
    }
}
#endif

void sdl_bridge_present(SDL_Window *window, SDL_Surface *src) {
#ifdef NORNS_WINDOWS
    if (!pthread_equal(pthread_self(), main_thread)) {
        if (vpresent_request(&win_present, window, src)) {
            SDL_Event ev;
            SDL_zero(ev);
            ev.type = bridge_event_type;
            ev.user.code = 2;
            if (SDL_PushEvent(&ev) < 1) {
                win_present.queued.store(0); // not posted: the next frame tries again
            }
        }
        return;
    }
#endif
    bridge_req_t req = {};
    req.op = BRIDGE_PRESENT;
    req.window = window;
    req.src = src;
    bridge_call(&req);
}

void sdl_bridge_destroy_window(SDL_Window *window) {
    bridge_req_t req = {};
    req.op = BRIDGE_DESTROY_WINDOW;
    req.window = window;
    bridge_call(&req);
}
