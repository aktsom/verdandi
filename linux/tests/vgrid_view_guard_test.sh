#!/bin/bash
# M41 (docs/port/phase-m41.md), M50 stage 0 (docs/port/phase-m50-0.md): the virtual grid's parts sit behind two names that matron/src/platform/common/vgrid_features.h defines for the Linux desktop only: VGRID_WINDOW (the window's new controls, the key batch)
# and VGRID_SWITCH (the switch between a real grid and the virtual one, the test hooks): the macOS build compiles none of it, the Windows build none of it yet (the Windows virtual grid stays switched off until the later stages). read from the sources.
cd "$(dirname "$0")/../.." || exit 1
bad=0
fail() { echo "FAIL: $*"; bad=1; }
ok() { echo "ok   $*"; }
S=matron/src/platform/macos
H=matron/src/platform/common/vgrid_features.h
[ -f $H ] && ok "$H exists" || fail "$H is missing"
grep -q '^#if defined(NORNS_LINUX_DESKTOP) && !defined(VGRID_TEST_NO_ROTATE)$' $H && grep -q '^#define VGRID_WINDOW 1$' $H && grep -q '^#ifndef VGRID_TEST_NO_SWITCH$' $H && grep -q '^#define VGRID_SWITCH 1$' $H && ok "VGRID_WINDOW and VGRID_SWITCH are defined for the Linux desktop and Windows (not the Mac); the test flag can take the switch out" || fail "VGRID_WINDOW / VGRID_SWITCH are not behind the right guards"
# M50 stage 3: the Windows build has the switch: Lua (core/grid.lua), the three functions of the peer and the LED copy are declared for it, the test key of a fake grid
grep -q 'local switching = os.getenv("NORNS_PLATFORM") == "linux" or os.getenv("NORNS_PLATFORM") == "windows"' lua/core/grid.lua && ok "core/grid.lua switches on Linux and on Windows (not on the Mac)" || fail "core/grid.lua does not switch on Windows"
grep -q 'defined(VGRID_SWITCH) && defined(NORNS_WINDOWS)' matron/src/device/device_list.h && ok "device_list.h declares the peer and the LED copy for Windows" || fail "device_list.h does not declare the peer and the LED copy for Windows"
grep -q 'int vgrid_win_fake_key' matron/src/platform/windows/vgrid_device_win.c && ok "the Windows device has the test key of a fake grid" || fail "the Windows device has no test key of a fake grid"
if grep -rn "VGRID_ROTATE" matron --include=*.c --include=*.cc --include=*.h | grep -v "until M50 this was called"; then fail "the old name VGRID_ROTATE is still used"; else ok "the old name VGRID_ROTATE is gone from the sources"; fi
# the old guard "Linux desktop and not Windows" may stay only where it is not about the virtual grid (capture folder, MIDI): a new place needs a decision, and a note here
allowed="matron/src/platform/common/vgrid_features.h matron/src/device/device_midi.h matron/src/device/device_midi.cc matron/src/device/device_list.cc matron/src/platform/macos/sdl_bridge.cc" # (device_list.cc: its one place is about ALSA MIDI, not the grid)
for f in $(grep -rln 'defined(NORNS_LINUX_DESKTOP) && !defined(NORNS_WINDOWS)' matron --include=*.c --include=*.cc --include=*.h); do
    case " $allowed " in *" $f "*) ;; *) fail "$f has the old guard (Linux desktop and not Windows): use VGRID_WINDOW or VGRID_SWITCH for the virtual grid";; esac
done
[ "$(grep -c 'defined(NORNS_LINUX_DESKTOP) && !defined(NORNS_WINDOWS)' $S/sdl_bridge.cc)" = 3 ] && ok "sdl_bridge.cc has the old guard only in its 3 places about the capture folder" || fail "sdl_bridge.cc: the old guard is not in exactly the 3 places of the capture folder"
# the code of the switch (peer, copy of the LEDs, the test grid) is used only inside #ifdef VGRID_SWITCH: the Windows build will have the window before it has the switch (M57: VGRID_SHARE is defined only with VGRID_SWITCH, which needs VGRID_WINDOW: it counts as both)
for f in $S/sdl_bridge.cc matron/src/weaver.cc; do
    awk -v file="$f" '
        /^[ \t]*#[ \t]*if(def)?[ \t]+(VGRID_SWITCH|VGRID_SHARE)/ { stack[++sp] = "sw"; next }
        /^[ \t]*#[ \t]*if/ { stack[++sp] = "other"; next }
        /^[ \t]*#[ \t]*else/ { if (stack[sp] == "sw") { stack[sp] = "notsw" } else if (stack[sp] == "notsw") { stack[sp] = "sw" } next }
        /^[ \t]*#[ \t]*endif/ { sp--; next }
        {
            insw = 0
            for (i = 1; i <= sp; i++) if (stack[i] == "sw") insw = 1
            if (!insw && ($0 ~ /dev_list_grid_peer|dev_list_grid_copy_leds|dev_monome_copy_leds|sdl_bridge_test_fake_grid|sdl_bridge_test_vgrid_leds|_grid_peer\(|_test_fake_grid|_test_vgrid_leds/) && $0 !~ /^[ \t]*(\/\/|\*|\/\*)/) { print file ":" NR ": " $0; found = 1 }
        }
        END { exit found }' "$f" || fail "$f uses the switch outside VGRID_SWITCH"
done
[ "$bad" = 0 ] && ok "the switch (peer, LED copy, test grid) is used only inside VGRID_SWITCH"
# every use of the new names in the shared files is inside an #ifdef VGRID_WINDOW: count the lines that mention them outside
for f in $S/vgrid_skin.c $S/sdl_bridge.cc; do
    awk -v file="$f" '
        /^[ \t]*#[ \t]*if(def)?[ \t]+(VGRID_WINDOW|VGRID_SHARE)/ { depth_rot++; stack[++sp] = "rot"; next }
        /^[ \t]*#[ \t]*if/ { stack[++sp] = "other"; next }
        /^[ \t]*#[ \t]*else/ { if (stack[sp] == "rot") { stack[sp] = "notrot" } else if (stack[sp] == "notrot") { stack[sp] = "rot" } next }
        /^[ \t]*#[ \t]*endif/ { sp--; next }
        {
            inrot = 0
            for (i = 1; i <= sp; i++) if (stack[i] == "rot") inrot = 1
            if (!inrot && ($0 ~ /vgv_|VGRID_HELD_PENDING|grid_multi|vgrid_skin_geom_rot|vgrid_skin_units_rot|grid_rotate|grid_rot[^a-z_]/) && $0 !~ /^[ \t]*(\/\/|\*|\/\*)/) { print file ":" NR ": " $0; found = 1 }
        }
        END { exit found }' "$f" || fail "$f uses the new names outside VGRID_WINDOW"
done
[ "$bad" = 0 ] && ok "the shared files use the new names only inside VGRID_WINDOW"
# M50 stage 2: the Windows device has the key batch the chord needs
grep -q 'void vgrid_key_batch' matron/src/platform/windows/vgrid_device_win.c && ok "vgrid_device_win.c has vgrid_key_batch" || fail "vgrid_device_win.c has no vgrid_key_batch"
# M50 stage 1: the Windows virtual grid is on (the pipe device, serial m0000001, no switch-off line, no "not on Windows" toast); the window features and the switch are still not in the Windows build (stages 2 and 3)
W=matron/src/platform/windows/vgrid_device_win.c
if grep -q 'not on Windows (switched off)' $W; then fail "$W still switches the virtual grid off"; else ok "the Windows virtual grid is not switched off (M50 stage 1)"; fi
grep -q 'return open_device(id, cols, rows, 0, 1, on_change, ctx);' $W && grep -q 'verdandi-grid-%lu-%d-m0000001' $W && ok "vgrid_open opens the pipe device with the serial m0000001" || fail "vgrid_open on Windows is not the pipe device with serial m0000001"
if grep -q 'VIRTUAL GRID: NOT ON WINDOWS YET' $S/sdl_bridge.cc; then fail "sdl_bridge.cc still says the virtual grid is not on Windows"; else ok "the toast 'not on Windows yet' is gone for the grid"; fi
[ "$bad" = 0 ] && echo "vgrid_view_guard_test: all passed" || { echo "vgrid_view_guard_test: failed"; exit 1; }
