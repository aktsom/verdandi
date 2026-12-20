// P2k: F11 with the screen attached (no screen window open) is an action for the bridge (SW_FULLSCREEN); before, nothing took it. Shift+F11 with no window does nothing; a repeat does nothing.
//   g++ -std=c++17 -DNORNS_LINUX_DESKTOP -I matron/src -I matron/src/platform/macos -I matron/src/platform/linux $(pkg-config --cflags sdl2 cairo freetype2) linux/tests/f11_attached_test.cc matron/src/platform/linux/screen_window.cc -o /tmp/f11t $(pkg-config --libs sdl2 cairo freetype2) -lm
#include <stdio.h>
#include <string.h>
#include "screen_window.h"
static int fails = 0;
#define CHECK(c, what) do { if (!(c)) { fails++; printf("FAIL %s\n", what); } } while (0)
static SDL_Event key(int type, int sc, int mod, int rep) {
    SDL_Event e;
    memset(&e, 0, sizeof e);
    e.type = type;
    e.key.keysym.scancode = (SDL_Scancode)sc;
    e.key.keysym.mod = (Uint16)mod;
    e.key.repeat = (Uint8)rep;
    return e;
}
int main(void) {
    sw_action_t act;
    SDL_Event e = key(SDL_KEYDOWN, SDL_SCANCODE_F11, 0, 0);
    CHECK(screen_window_event(&e, &act) && act == SW_FULLSCREEN, "F11 attached is SW_FULLSCREEN");
    e = key(SDL_KEYUP, SDL_SCANCODE_F11, 0, 0);
    CHECK(screen_window_event(&e, &act) && act == SW_NONE, "the release is taken and does nothing");
    e = key(SDL_KEYDOWN, SDL_SCANCODE_F11, 0, 1);
    CHECK(screen_window_event(&e, &act) && act == SW_NONE, "a repeat does nothing");
    e = key(SDL_KEYDOWN, SDL_SCANCODE_F11, KMOD_SHIFT, 0);
    CHECK(screen_window_event(&e, &act) && act == SW_NONE, "Shift+F11 with the screen attached does nothing (the frame is the screen window's)");
    e = key(SDL_KEYDOWN, SDL_SCANCODE_F9, 0, 0);
    CHECK(screen_window_event(&e, &act) && act == SW_TOGGLE, "F9 is still the toggle");
    if (fails == 0) printf("f11 attached: all passed\n");
    return fails != 0;
}
