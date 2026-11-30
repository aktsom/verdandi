#!/bin/bash
# M43, extended in M50 (stage 0): the code of the virtual grid must compile in the three ways the builds see it. the Windows CI found that a macro moved into the window part was missing there (windows-m1 70650caf:
# "GRID_DOWN_FLAGS was not declared"): the Linux build never saw it. every file that has VGRID_WINDOW or VGRID_SWITCH parts is built with -fsyntax-only with the Linux desktop's flags and
#   (a) -DVGRID_TEST_NO_ROTATE: neither feature (the Mac build, and the Windows build today)
#   (b) -DVGRID_TEST_NO_SWITCH: the window without the switch (the Linux desktop with the switch taken out)
#   (c) nothing: both (the Linux desktop)
#   (d) -DNORNS_WINDOWS=1: the Windows build since M50 stage 2: the window, not the switch (the files that are part of the Windows build; its own Windows code is compiled by windows-m1 only)
# skips when the headers are not here (no SDL, no Lua headers).
cd "$(dirname "$0")/../.." || exit 1
if ! pkg-config --exists sdl2 cairo lua5.3 glib-2.0 2> /dev/null; then echo "SKIP: the development headers of SDL2, Cairo, Lua or GLib are not installed"; exit 77; fi
INC="-I matron/src -I norns -I matron/src/device -I matron/src/hardware -I third-party/link/extensions/abl_link/include -I third-party/concurrentqueue -I third-party/readerwriterqueue -I crone -I crone/src -I crone/softcut/softcut-lib/include"
SYS="$(pkg-config --cflags sdl2 cairo freetype2 lua5.3 glib-2.0 gio-2.0 libevdev alsa opus 2> /dev/null) $(pkg-config --cflags avahi-compat-libdns_sd 2> /dev/null)"
DEFS='-DVERSION_MAJOR=0 -DVERSION_MINOR=0 -DVERSION_PATCH=0 -DVERSION_HASH="x" -D_GNU_SOURCE=1 -DHAVE_ALSA=1 -DHAVE_LIBUDEV=1 -DHAVE_LIBEVDEV=1 -DHAVE_GLIB_2_0=1 -DHAVE_GIO_2_0=1 -DHAVE_LIBLO=1 -DHAVE_CAIRO=1 -DHAVE_CAIRO_FT=1 -DHAVE_LUA53=1 -DHAVE_SNDFILE=1 -DHAVE_JACK=1 -DHAVE_LIBMONOME=1 -DHAVE_NNG=1 -DHAVE_ATOMIC=1 -DHAVE_SDL2=1 -DNORNS_DESKTOP=1 -DHAVE_ABLETON_LINK=1 -DHAVE_LUA_CJSON=1 -DNORNS_LINUX_DESKTOP=1'
CXXFILES="matron/src/platform/macos/sdl_bridge.cc matron/src/weaver.cc matron/src/device/device_list.cc matron/src/device/device_monome.cc"
CFILES="matron/src/platform/macos/vgrid_skin.c matron/src/platform/macos/vgrid_device.c"
bad=0
for view in "a:-DVGRID_TEST_NO_ROTATE:neither" "b:-DVGRID_TEST_NO_SWITCH:the window without the switch" "c::both" "d:-DNORNS_WINDOWS=1:the Windows view (the window without the switch)"; do
    IFS=: read -r tag flag what <<< "$view"
    for f in $CXXFILES; do
        out="$(eval g++ -std=c++14 -fsyntax-only $flag $DEFS $INC $SYS $f 2>&1)" || { echo "$out" | grep -E "error" | head -3; echo "FAIL: ($tag) $f does not compile with $what"; bad=1; }
    done
    for f in $CFILES; do
        [ "$tag" = d ] && [ "$f" = matron/src/platform/macos/vgrid_device.c ] && continue # (the pty device is not part of the Windows build)
        out="$(eval gcc -std=gnu11 -fsyntax-only $flag $DEFS $INC $SYS $f 2>&1)" || { echo "$out" | grep -E "error" | head -3; echo "FAIL: ($tag) $f does not compile with $what"; bad=1; }
    done
    [ $bad = 0 ] && echo "ok   ($tag) the files of the virtual grid compile with $what"
done
[ $bad = 0 ] && { echo "vgrid_no_rotate_build_test: all passed"; exit 0; }
echo "vgrid_no_rotate_build_test: failed"
exit 1
