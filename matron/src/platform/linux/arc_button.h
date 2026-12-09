/*
 * arc_button.h: the key button of the newer arc in the arc window (M59, docs/port/phase-m59.md), header only so that a plain C test can run it (linux/tests/arc_button_test.c).
 * the button is ring 1's key for the program (the arc key 1, encoder 1): momentary with the left mouse button, latched by the right one. it shares that key with the ring's own push (right
 * button or Ctrl-click on ring 1): the key is down while either holds it, one down and one up per change, never a second down. M62: the mouse (left, right latch) and a mapped MIDI button are three sources of the same key,
 * each with its own bit: the key is down while ANY bit is set, and each source clears only its own bit (a latch by the next toggle of the same source), so nothing gets stuck on the other's release.
 */

#pragma once

#define ARC_BTN_HELD 1  // the left button is down on the key button
#define ARC_BTN_LATCH 2 // a right click latched it
#define ARC_BTN_MAP 4   // M62: a MIDI device's button (MIDI MAP > ARC KEY) holds it (MODE HOLD: while the device button is down; LATCH: toggled by each press)

// the operations of the mapped button (sdl_bridge_arc_key): 0 the device button is up (HOLD) or the mapping is gone (always lets go), 1 it is down (HOLD), 2 a press (LATCH: the first holds the key, the next lets it go)
#define ARC_MAP_UP 0
#define ARC_MAP_DOWN 1
#define ARC_MAP_TOGGLE 2
static inline int arc_btn_map(int btn, int op) {
    if (op == ARC_MAP_TOGGLE) {
        return btn ^ ARC_BTN_MAP;
    }
    return op == ARC_MAP_DOWN ? (btn | ARC_BTN_MAP) : (btn & ~ARC_BTN_MAP);
}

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
