/* M59: the key button of the arc window (matron/src/platform/linux/arc_button.h): momentary with the left button, latched by the right one, one down and one up for the program, shared with ring 1's own push. */
#include <stdio.h>
#include <string.h>

#include "arc_button.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL " __VA_ARGS__); printf("\n"); } } while (0)

// a window: the state and the messages the program got ("1d" key 1 down, "1u" up, "3d" ring 3 ...)
typedef struct { int pushed, btn, sent; char log[256]; } win_t;
static void sync_all(win_t *w) {
    for (int n = 0; n < 4; n++) {
        int ch = arc_key_change(n, w->pushed, w->btn, (w->sent >> n) & 1);
        if (ch < 0) continue;
        if (ch) w->sent |= 1 << n; else w->sent &= ~(1 << n);
        char m[8];
        snprintf(m, sizeof m, "%d%c ", n + 1, ch ? 'd' : 'u');
        strcat(w->log, m);
    }
}
static void left(win_t *w, int down) { w->btn = arc_btn_left(w->btn, down); sync_all(w); }
static void right(win_t *w) { w->btn = arc_btn_right(w->btn); sync_all(w); }
static void map(win_t *w, int op) { w->btn = arc_btn_map(w->btn, op); sync_all(w); }
static void push(win_t *w, int n, int down) { if (down) w->pushed |= 1 << n; else w->pushed &= ~(1 << n); sync_all(w); }

int main(void) {
    win_t w;
    // momentary: down while the left button is, up at the release
    memset(&w, 0, sizeof w);
    left(&w, 1); left(&w, 0);
    CHECK(strcmp(w.log, "1d 1u ") == 0, "left click: key 1 down then up (%s)", w.log);
    // a held left button repeated (a second down while held) sends nothing more
    memset(&w, 0, sizeof w);
    left(&w, 1); left(&w, 1); left(&w, 0); left(&w, 0);
    CHECK(strcmp(w.log, "1d 1u ") == 0, "no second down, no second up (%s)", w.log);
    // latch: the first right click holds it, the next lets it go
    memset(&w, 0, sizeof w);
    right(&w);
    CHECK(strcmp(w.log, "1d ") == 0 && w.btn == ARC_BTN_LATCH, "first right click: key down and held (%s)", w.log);
    right(&w);
    CHECK(strcmp(w.log, "1d 1u ") == 0 && w.btn == 0, "second right click: key up (%s)", w.log);
    // a latched key stays down through a left click, and a left click does not unlatch it
    memset(&w, 0, sizeof w);
    right(&w); left(&w, 1); left(&w, 0);
    CHECK(strcmp(w.log, "1d ") == 0 && w.btn == ARC_BTN_LATCH, "latched: a left click adds nothing and takes nothing (%s)", w.log);
    right(&w);
    CHECK(strcmp(w.log, "1d 1u ") == 0, "and the next right click lets it go (%s)", w.log);
    // a right click while the left button holds it latches; letting go of the left keeps it down
    memset(&w, 0, sizeof w);
    left(&w, 1); right(&w); left(&w, 0);
    CHECK(strcmp(w.log, "1d ") == 0 && w.btn == ARC_BTN_LATCH, "held then latched then left let go: still down (%s)", w.log);
    // the ring's own push on ring 1 and the button are one key: down while either holds it
    memset(&w, 0, sizeof w);
    push(&w, 0, 1); left(&w, 1); push(&w, 0, 0);
    CHECK(strcmp(w.log, "1d ") == 0, "the push let go while the button holds: no up yet (%s)", w.log);
    left(&w, 0);
    CHECK(strcmp(w.log, "1d 1u ") == 0, "up when the button lets go too (%s)", w.log);
    // other rings' pushes are their own keys and the button never touches them
    memset(&w, 0, sizeof w);
    push(&w, 2, 1); left(&w, 1); left(&w, 0); push(&w, 2, 0);
    CHECK(strcmp(w.log, "3d 1d 1u 3u ") == 0, "ring 3's push and the button are separate keys (%s)", w.log);
    // the button is key 1 only
    CHECK(arc_key_want(0, 0, ARC_BTN_HELD) == 1 && arc_key_want(1, 0, ARC_BTN_HELD) == 0 && arc_key_want(3, 0, ARC_BTN_LATCH) == 0, "key 1 only");
    // releasing everything (the window closes, a share starts): one up for a latched key
    memset(&w, 0, sizeof w);
    right(&w);
    w.btn = 0; w.pushed = 0; sync_all(&w);
    CHECK(strcmp(w.log, "1d 1u ") == 0, "release all: the latched key goes up once (%s)", w.log);
    sync_all(&w);
    CHECK(strcmp(w.log, "1d 1u ") == 0, "and nothing more (%s)", w.log);
    // M62: the mapped MIDI button is a third source of the same key (its own bit): the key is down while ANY source holds it, each clears only its own bit
    memset(&w, 0, sizeof w);
    map(&w, ARC_MAP_DOWN); map(&w, ARC_MAP_UP);
    CHECK(strcmp(w.log, "1d 1u ") == 0 && w.btn == 0, "mapped HOLD: down while held, up at the release (%s)", w.log);
    memset(&w, 0, sizeof w);
    map(&w, ARC_MAP_DOWN); map(&w, ARC_MAP_DOWN); map(&w, ARC_MAP_UP); map(&w, ARC_MAP_UP);
    CHECK(strcmp(w.log, "1d 1u ") == 0, "mapped: no second down, no second up (%s)", w.log);
    memset(&w, 0, sizeof w);
    map(&w, ARC_MAP_TOGGLE);
    CHECK(strcmp(w.log, "1d ") == 0 && w.btn == ARC_BTN_MAP, "mapped LATCH: the first press holds the key (%s)", w.log);
    map(&w, ARC_MAP_TOGGLE);
    CHECK(strcmp(w.log, "1d 1u ") == 0 && w.btn == 0, "the next press lets it go (%s)", w.log);
    // with the mouse: the key is down while either is
    memset(&w, 0, sizeof w);
    left(&w, 1); map(&w, ARC_MAP_DOWN); left(&w, 0);
    CHECK(strcmp(w.log, "1d ") == 0, "mouse held then mapped held, mouse let go: the key stays down (%s)", w.log);
    map(&w, ARC_MAP_UP);
    CHECK(strcmp(w.log, "1d 1u ") == 0, "and goes up when the mapped button lets go too (%s)", w.log);
    memset(&w, 0, sizeof w);
    map(&w, ARC_MAP_TOGGLE); left(&w, 1); left(&w, 0);
    CHECK(strcmp(w.log, "1d ") == 0 && (w.btn & ARC_BTN_MAP), "mapped latch, then a mouse click: the click does not unlatch it (%s)", w.log);
    right(&w); right(&w);
    CHECK(strcmp(w.log, "1d ") == 0 && (w.btn & ARC_BTN_MAP), "the mouse latch comes and goes on its own bit (%s)", w.log);
    map(&w, ARC_MAP_TOGGLE);
    CHECK(strcmp(w.log, "1d 1u ") == 0 && w.btn == 0, "the next mapped press clears the mapped latch: up (%s)", w.log);
    memset(&w, 0, sizeof w);
    right(&w); map(&w, ARC_MAP_DOWN); map(&w, ARC_MAP_UP);
    CHECK(strcmp(w.log, "1d ") == 0 && w.btn == ARC_BTN_LATCH, "mouse latch, mapped press and release: stays down on the mouse's latch (%s)", w.log);
    right(&w);
    CHECK(strcmp(w.log, "1d 1u ") == 0, "and the mouse's next right click lets it go (%s)", w.log);
    memset(&w, 0, sizeof w);
    map(&w, ARC_MAP_DOWN); right(&w); map(&w, ARC_MAP_UP); right(&w);
    CHECK(strcmp(w.log, "1d 1u ") == 0, "neither gets the other stuck (%s)", w.log);
    memset(&w, 0, sizeof w);
    push(&w, 0, 1); map(&w, ARC_MAP_DOWN); push(&w, 0, 0); map(&w, ARC_MAP_UP);
    CHECK(strcmp(w.log, "1d 1u ") == 0, "with ring 1's own push: one down, one up (%s)", w.log);
    memset(&w, 0, sizeof w);
    map(&w, ARC_MAP_DOWN); w.btn = 0; sync_all(&w); map(&w, ARC_MAP_UP);
    CHECK(strcmp(w.log, "1d 1u ") == 0, "the window closed while it was held (every bit cleared): one up, and the late up adds nothing (%s)", w.log);
    CHECK(arc_key_want(1, 0, ARC_BTN_MAP) == 0, "the mapped button is key 1 only");
    printf(fails ? "%d failures\n" : "arc_button: all passed\n", fails);
    return fails != 0;
}
