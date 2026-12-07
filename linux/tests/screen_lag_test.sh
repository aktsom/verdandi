#!/bin/bash
# M56 (docs/port/m56-screen-lag.md): the SCREEN colour row of SYSTEM > LOOK stops at once on release (Linux and Windows).
#   1. the handler of a new screen look in the bridge (event code 3) draws the quick way: resize_begin() before redraw(false), inside the NORNS_LINUX_DESKTOP block (the Mac code is not touched)
#   2. the quick way is much cheaper than the crisp way at a window between whole multiples of 128 x 64 (linux/tests/oled_draw_bench.c, built with the real device_skin.c)
# run from the repo root: bash linux/tests/screen_lag_test.sh
cd "$(dirname "$0")/../.." || exit 1
F=matron/src/platform/macos/sdl_bridge.cc
fails=0
bad() { echo "FAIL $*"; fails=$((fails + 1)); }
blk=$(awk '/ev.user.code == 3\) \{/{on=1} on{print} /ev.user.code == 20\)/{if(on) exit}' "$F")
[ -n "$blk" ] || bad "the handler of event code 3 was not found in $F"
a=$(echo "$blk" | grep -n 'resize_begin()' | head -1 | cut -d: -f1)
b=$(echo "$blk" | grep -n 'redraw(false)' | head -1 | cut -d: -f1)
[ -n "$a" ] && [ -n "$b" ] && [ "$a" -lt "$b" ] || bad "the screen look handler does not call resize_begin() before redraw(false) (a crisp redraw per step: 7 to 58 ms)"
echo "$blk" | grep -q 'screen_refresh()' || bad "the detached screen window is not refreshed by the look handler"
# the handler is inside the Linux/Windows block: an #ifdef NORNS_LINUX_DESKTOP above it, no #else between
ln=$(grep -n 'ev.user.code == 3) {' "$F" | head -1 | cut -d: -f1)
up=$(head -n "$ln" "$F" | grep -n '^#ifdef NORNS_LINUX_DESKTOP\|^#else\|^#endif' | tail -1)
case "$up" in *"#ifdef NORNS_LINUX_DESKTOP"*) ;; *) bad "the look handler is not directly inside an NORNS_LINUX_DESKTOP block: $up" ;; esac
T=$(mktemp -d)
SK=matron/src/platform/macos; LN=matron/src/platform/linux
if cc -std=gnu11 -O2 -DNORNS_LINUX_DESKTOP -DVERDANDI_KEYS_BUTTON -I $SK -I $LN linux/tests/oled_draw_bench.c $SK/device_skin.c $SK/window_keys.c $LN/box_style.c $LN/toast_fit.c $LN/box_palette.c \
    $(pkg-config --cflags --libs cairo freetype2 fontconfig 2> /dev/null) -lm -o "$T/odb" 2> "$T/cc.log"; then
  out=$("$T/odb" --check 2>&1) || { echo "$out"; bad "oled_draw_bench --check"; }
else
  cat "$T/cc.log"; bad "oled_draw_bench does not build"
fi
[ "$fails" = 0 ] && echo "screen_lag_test: all passed" || { echo "screen_lag_test: $fails failed"; exit 1; }
