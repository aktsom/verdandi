/*
 * arc_button.h: the key button of the newer arc in the arc window (M59, docs/port/phase-m59.md), header only so that a plain C test can run it (linux/tests/arc_button_test.c).
 * the button is ring 1's key for the program (the arc key 1, encoder 1): momentary with the left mouse button, latched by the right one. it shares that key with the ring's own push (right
 * button or Ctrl-click on ring 1): the key is down while either holds it, one down and one up per change, never a second down.
 */

#pragma once

#define ARC_BTN_HELD 1  // the left button is down on the key button
#define ARC_BTN_LATCH 2 // a right click latched it

static inline int arc_btn_left(int btn, int down) {
    return down ? (btn | ARC_BTN_HELD) : (btn & ~ARC_BTN_HELD);
}

// a right click: the first holds the key down, the next lets it go
static inline int arc_btn_right(int btn) {
    return btn ^ ARC_BTN_LATCH;
}

// is key n down: pushed (bit n: the ring's push) or, for the first ring, the key button
static inline int arc_key_want(int n, int pushed, int btn) {
    return ((pushed >> n) & 1) | ((n == 0 && btn != 0) ? 1 : 0);
}

// what to tell the program about key n: 1 key down, 0 key up, -1 nothing (it already knows). sent = what it was told last
static inline int arc_key_change(int n, int pushed, int btn, int sent) {
    int want = arc_key_want(n, pushed, btn);
    return want == (sent & 1) ? -1 : want;
}
