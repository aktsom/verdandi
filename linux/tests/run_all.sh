#!/bin/bash
# linux/tests/run_all.sh: every test that needs no hardware and no macOS.
#   - the macOS-independent lua tests (macos/tests/*_test.lua)
#   - the C tests of the shared desktop layer (window_keys, device_skin, vgrid)
#   - the upstream waf unit tests (./waf test)
#   - a headless boot: Xvfb + jackd dummy + norns + sclang, loads a script (probe_boot.lua)
# usage: linux/tests/run_all.sh   (after linux/setup-deps.sh and linux/build.sh)
#
# KNOWN failures are listed by name and do not fail the run; they are the phase 2 work
# (docs/port/phase-1.md). a test that fails and is not known fails the run.

set -u
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$REPO"
P=matron/src/platform/macos
M=macos/tests
T="$(mktemp -d)"
# KEEP_LOGS=<dir>: copy every log of this run there before the temporary folder goes (to diagnose a failure)
trap '[ -n "${KEEP_LOGS:-}" ] && { mkdir -p "$KEEP_LOGS" && cp "$T"/*.log "$T"/*.rate "$KEEP_LOGS"/ 2> /dev/null; }; rm -rf "$T"' EXIT
. "$REPO/linux/waf-path.sh"
WAF="$(find_waf)"

FAILED=()
KNOWN=()
# M22: the run can be cut into SHARDS that a CI workflow runs side by side (SHARD=lua|native|windows-0|windows-1|heavy; empty = everything), a test that cannot run says SKIP (exit code 77, or "SKIP" as the first
# line of its output) and is counted as skipped, never as passed, and the tests on linux/tests/known-failures.txt may fail without failing the run (a test that is not on the list and fails does; a test on the
# list that passes says so). docs/port/phase-m22.md
SHARD="${SHARD:-}"
KNOWN_FILE="${KNOWN_FAILURES:-$REPO/linux/tests/known-failures.txt}"
SKIPPED=(); NOWPASS=(); KNOWNFAIL=(); FAILTAILS=(); PASSED=0
shard_of() { # test name -> shard
    case "${1%%[: ]*}" in
        windows) printf 'windows-%s' "$(( $(printf '%s' "$1" | cksum | cut -d' ' -f1) % 2 ))" ;;
        lua | box | screen | input | manual | branding | scan-fkeys | metro | devices | udev | linux | script | shims | launcher | tidy | shell | engine*) echo lua ;;
        c | grid | midi | clock | serialosc | audio) echo native ;;
        *) printf 'heavy-%s' "$(( $(printf '%s' "$1" | cksum | cut -d' ' -f1) % 2 ))" ;;
    esac
}
skip() { # "name (reason)": a test that was not run here: printed as SKIPPED (never PASS) and counted
    wanted "$1" || return 0
    echo "SKIPPED $1"
    SKIPPED+=("$1")
}
wanted() { { [ -z "$SHARD" ] || [ "$(shard_of "$1")" = "$SHARD" ]; } && { [ -z "${ONLY:-}" ] || [[ "$1" =~ $ONLY ]]; }; } # (ONLY=<regex>: only the tests whose name matches, to try one test or the job itself)
test_key() { printf '%s' "${1%% (*}"; } # the name up to its first " (": what the known-failures list names
is_known_failure() { [ -f "$KNOWN_FILE" ] && grep -v '^#' "$KNOWN_FILE" | cut -d'|' -f1 | sed 's/ *$//' | grep -qxF -- "$(test_key "$1")"; }
logfile() { # name -> a safe, short file name in $T (a name may hold slashes, > and quotes, and be long)
    printf '%s/%s-%s.log' "$T" "$(printf '%s' "$1" | tr -c 'A-Za-z0-9' '_' | cut -c1-60)" "$(printf '%s' "$1" | cksum | cut -d' ' -f1)"
}
run() { # name, command...
    local name="$1" log rc first t0 took
    shift
    wanted "$name" || return 0
    log="$(logfile "$name")"
    t0=$SECONDS
    # a test that hangs ends after TEST_TIMEOUT seconds (default 1500) and counts as a failure that says so, instead of using up the whole job
    if [ "$(type -t "$1")" != function ] && command -v timeout > /dev/null 2>&1 && [ "${TEST_TIMEOUT:-1500}" != 0 ]; then timeout -k 20 "${TEST_TIMEOUT:-1500}" "$@" > "$log" 2>&1; else "$@" > "$log" 2>&1; fi
    rc=$?
    [ "$rc" -eq 124 ] && echo "TIMED OUT after ${TEST_TIMEOUT:-1500} s" >> "$log"
    took=$((SECONDS - t0))
    first="$(grep -v '^[[:space:]]*$' "$log" | head -n 1)"
    if [ "$rc" -eq 77 ] || { [ "$rc" -eq 0 ] && [ "${first#SKIP}" != "$first" ]; }; then
        echo "SKIPPED $name  [${first:-skipped}]"
        SKIPPED+=("$name")
    elif [ "$rc" -eq 0 ]; then
        if is_known_failure "$name"; then
            echo "PASS  $name  [it is on linux/tests/known-failures.txt and passes now: take it off the list]"
            NOWPASS+=("$name")
        else
            echo "PASS  $name  [${took}s]"
        fi
        PASSED=$((PASSED + 1))
    elif is_known_failure "$name"; then
        echo "KNOWN $name  [on linux/tests/known-failures.txt: $(grep -v '^#' "$KNOWN_FILE" | grep -F -- "$(test_key "$name")" | head -n 1 | cut -d'|' -f2 | sed 's/^ *//')]"
        KNOWNFAIL+=("$name")
    else
        echo "FAIL  $name (log: tail below)"
        tail -5 "$log" | sed 's/^/        /'
        FAILED+=("$name")
        FAILTAILS+=("== ${name:0:110}"$'\n'"$(tail -n 14 "$log" | cut -c1-220 | sed 's/^/    /')")
    fi
}
known() { # name, command...: a failure is expected and recorded
    local name="$1" log
    shift
    log="$(logfile "$name")"
    if "$@" > "$log" 2>&1; then
        echo "PASS  $name (was a known failure: update docs/port/phase-1.md)"
    else
        echo "KNOWN $name"
        KNOWN+=("$name")
    fi
}

run "lua:devices midi status" lua5.3 linux/tests/devices_midi_test.lua
run "lua:M70 DEVICES: an entry that is saved or mapped but not connected reads (not connected), never a connected one or an empty slot, the mark follows a plug-in and a removal, the Mac list as before" env NORNS_PLATFORM=linux lua5.3 linux/tests/devices_not_connected_test.lua
run "lua:M70 DEVICES on Windows (the same)" env NORNS_PLATFORM=windows lua5.3 linux/tests/devices_not_connected_test.lua
run "lua:M70 DEVICES on the Mac (no mark, no watch)" env NORNS_PLATFORM=macos lua5.3 linux/tests/devices_not_connected_test.lua
run "lua:devices midi busy (M37: a MIDI port that another program holds is said on SYSTEM > DEVICES: the list entry and the title row; nothing when none; no error without the function)" lua5.3 linux/tests/devices_midi_busy_test.lua
run "lua:ext folders together at the top of the file browsers (M42: A to Z by real name, digits first, case, same name, files, no ext folder = unchanged, the EXT FOLDERS page untouched; Windows and Linux)" lua5.3 linux/tests/ext_sort_test.lua
run "midi:busy port guard (M37: the skip list, the non-blocking open and the bounded scan are Linux desktop only: the device build, macOS and Windows keep their code)" bash linux/tests/midi_busy_guard_test.sh
run "lua:input monitor per mode" lua5.3 linux/tests/input_monitor_test.lua
run "lua:device window notes" lua5.3 linux/tests/grid_note_test.lua
for t in menu_pages input_modes fileselect_finder output_fader; do
    run "lua:$t" lua5.3 "$M/${t}_test.lua"
done
run "lua:keyboard_hardware" env NORNS_HARDWARE_KEYS=1 lua5.3 "$M/keyboard_hardware_test.lua"
VH="$(mktemp -d)"
run "lua:virtual_home" env HOME="$VH" lua5.3 "$M/virtual_home_test.lua" lua/core/virtual_home.lua
# the real nb library (github.com/sixolet/nb: scripts such as cheat codes 2 include it): fetched if the network allows, else those checks are skipped, said out loud
NB_DIR=""
if timeout 60 git clone -q --depth 1 https://github.com/sixolet/nb.git "$T/nb" 2> /dev/null; then
    NB_DIR="$T/nb"
else
    skip "the real nb library could not be fetched (no network?): its checks are not run"
fi
VH2="$(mktemp -d)"
run "lua:virtual_home chunk names (script and library folders from debug.getinfo)" env HOME="$VH2" NB_DIR="$NB_DIR" lua5.3 linux/tests/virtual_chunkname_test.lua lua/core/virtual_home.lua

# gnu11, not c11: M_PI and ptsname need the GNU feature macros, as in the waf build
CFLAGS="-std=gnu11 -D_GNU_SOURCE -I $P -I /usr/local/include"
cc $CFLAGS "$M/window_keys_test.c" "$P/window_keys.c" -o "$T/wkt" && run "c:window_keys" "$T/wkt"
cc $CFLAGS $(pkg-config --cflags cairo) "$M/device_skin_test.c" "$P/device_skin.c" "$P/vgrid_skin.c" \
    "$P/varc_skin.c" "$P/vkeys_skin.c" -o "$T/dst" $(pkg-config --libs cairo) -lm && run "c:device_skin" "$T/dst"
# the Linux window layout (arrangement A: no OUT fader, MUTE in the top row, bigger keys and encoders, the screen at 4 px with the Mac's margins, scaling with the window): the same device_skin.c built with
# -DNORNS_LINUX_DESKTOP, as matron is on Linux. the line above is the Mac layout (the file without the define), unchanged
cc $CFLAGS -DNORNS_LINUX_DESKTOP linux/tests/device_skin_linux_test.c "$P/device_skin.c" "$P/window_keys.c" -o "$T/dsl" \
    $(pkg-config --cflags --libs cairo) -lm && run "c:device_skin_linux (geometry, hit testing, rendered window, keyboard mapping unchanged)" "$T/dsl"
cc $CFLAGS -I matron/src/platform/linux $(pkg-config --cflags cairo) linux/tests/menu_skin_test.c \
    matron/src/platform/linux/menu_skin.c -o "$T/mst" $(pkg-config --libs cairo) -lm && run "c:menu_skin" "$T/mst"
# the screen window's picture rule and its state file (docs/port/detach-plan.md): pure C, no window
cc $CFLAGS -I matron/src/platform/linux linux/tests/screen_window_geom_test.c matron/src/platform/linux/screen_window_geom.c -lm -o "$T/swg" \
    && run "c:screen_window_geom (whole scales crisp, in between by the two-step rule, centred, never cut off)" "$T/swg"
cc $CFLAGS -I matron/src/platform/linux linux/tests/screen_window_conf_test.c matron/src/platform/linux/screen_window_conf.c -o "$T/swc" \
    && run "c:screen_window_conf (state file: defaults, damaged values with log lines, round trip, atomic write)" "$T/swc"
run "scan-fkeys:which scripts name F9, F11, F12, and read Ctrl+M or Ctrl+Shift+M (reads only)" linux/tests/scan_fkeys_test.sh
run "launcher:a second start asks the running Verdandi to raise its window; no answer or no window: one sentence; nothing of its data touched; a crash leaves no lock" linux/tests/second_start_test.sh
# needs libmonome with linux/patches/libmonome-pty-serial.patch (linux/setup-deps.sh)
cc $CFLAGS "$M/vgrid_test.c" "$P/vgrid_proto.c" "$P/vgrid_device.c" -L/usr/local/lib -lmonome -lpthread \
    -o "$T/vgt" && LD_LIBRARY_PATH=/usr/local/lib run "c:vgrid" "$T/vgt"
# M41 (docs/port/phase-m41.md): the virtual grid window's ROTATE (the device turned in the window: mapping, saved file, drawing, hit test, the fourth button) and shift multi-press (the state machine);
# the Mac build's picture is the old one; the same through the real libmonome for every size, script rotation and turn of the window
cc -std=gnu11 -Wall -Wextra -I matron/src/platform/linux linux/tests/vgrid_view_test.c -o "$T/vgv" && run "c:vgrid view (M41: the turn of the plate for 4 rotations and 3 sizes, the saved rotation file also when bad, shift multi-press as event tables)" "$T/vgv"
cc -std=gnu11 -Wall -Wextra -DNORNS_LINUX_DESKTOP -DEXPECT_ROTATE -I "$P" $(pkg-config --cflags cairo) linux/tests/vgrid_skin_rot_test.c "$P/vgrid_skin.c" -lm $(pkg-config --libs cairo) -o "$T/vsr_l" \
    && run "c:vgrid skin turned (M41: units, hit test, drawing at 4 rotations and 3 sizes, the fourth button, the white outline of a pending key, the old picture at rotation 0)" "$T/vsr_l"
cc -std=gnu11 -Wall -Wextra -DNORNS_LINUX_DESKTOP -DNORNS_WINDOWS -DEXPECT_ROTATE -I "$P" $(pkg-config --cflags cairo) linux/tests/vgrid_skin_rot_test.c "$P/vgrid_skin.c" -lm $(pkg-config --libs cairo) -o "$T/vsr_w" \
    && run "c:vgrid skin as the Windows build has it (M50 stage 2: the same turned plate, fourth button, pending outline and hint line as the Linux desktop; the picture at rotation 0 is the old one)" "$T/vsr_w"
cc -std=gnu11 -Wall -Wextra -I "$P" $(pkg-config --cflags cairo) linux/tests/vgrid_skin_rot_test.c "$P/vgrid_skin.c" -lm $(pkg-config --libs cairo) -o "$T/vsr_m" \
    && run "c:vgrid skin as the Mac builds it (M41: the picture is the old one, three buttons, no ROTATE)" "$T/vsr_m"
cc -std=gnu11 -Wall -Wextra -DNORNS_LINUX_DESKTOP -I "$P" -I matron/src/platform/linux -I/usr/local/include $(pkg-config --cflags cairo) linux/tests/vgrid_rot_e2e_test.c "$P/vgrid_device.c" "$P/vgrid_proto.c" \
    "$P/vgrid_skin.c" -L/usr/local/lib -lmonome -lpthread -lutil -lm $(pkg-config --libs cairo) -o "$T/vre" \
    && LD_LIBRARY_PATH=/usr/local/lib run "c:vgrid rotation through libmonome (M41: leds, hit test and presses agree for 3 sizes x 4 script rotations x 4 turns of the window; quad writes also on the 16 x 16; the multi-press burst reaches the script in order)" "$T/vre"
run "windows:MSYS2 packages are pinned (M49: the lock, the pinned install, the stop with the package, the pinned and the installed version when anything differs)" "$REPO/linux/tests/msys2_pin_test.sh"
run "windows:twins installer wrapper (the installer of twins runs unchanged; the od, cmp and install answers; progress; failures; installer not recognised)" lua5.3 linux/tests/twins_shim_test.lua
run "windows:twins engine decision (hash, keys.h, sync, lock, pair removal; the engine is built on the owner PC, never shipped)" "$REPO/linux/tests/twins_engine_test.sh"
run "windows:build inputs are pinned (M49: commits and file hashes, actions by commit, the candidate lock of windows-update-pins, the green check)" "$REPO/linux/tests/pins_test.sh"
run "windows:the virtual grid probe of the Windows CI (M50 stage 1: probe and check agree, the steps are registered, gridprobe.lua against a stub of the grid API, the Windows device is the real pipe device with serial m0000001)" "$REPO/linux/tests/windows_vgrid_probe_test.sh"
run "windows:SDL3.dll is collected when SDL2.dll is sdl2-compat (M48: the cause of the norns.exe that never started on the CI: 'Failed loading SDL3 library.')" "$REPO/linux/tests/windows_sdl3_test.sh"
run "windows:CI stops at once when norns.exe does not start, and says where a step was when the job was stopped (M48: preflight, running note, tighter ASIO limit)" "$REPO/linux/tests/windows_ci_failfast_test.sh"
run "lua:grid switch (M43: the virtual grid takes port 1 at once and the real grid takes it back when it goes; keys held on the grid that is left are let go for the script; the grid that takes over is announced; six rounds; no real grid; a real grid plugged in meanwhile)" env NORNS_PLATFORM=linux lua5.3 linux/tests/grid_switch_test.lua
run "lua:grid switch on the Mac and when the platform is not Linux (M43: nothing changes: the virtual grid joins the list as before)" env NORNS_PLATFORM=macos lua5.3 linux/tests/grid_switch_test.lua
run "lua:grid switch on Windows (M50 stage 3: the same switch as on the Linux desktop: the virtual grid takes port 1 at once, the real grid takes it back, keys let go, six rounds)" env NORNS_PLATFORM=windows lua5.3 linux/tests/grid_switch_test.lua
run "lua:grid slots (M45: the virtual grid never moves a real grid's slot for good: a real grid in slot 2 stays, a real grid in slot 1 moves and comes back, unplug and replug, nothing wrong saved; this test was written in M45 and not registered here until M50)" env NORNS_PLATFORM=linux lua5.3 linux/tests/grid_slots_test.lua
run "lua:grid slots on Windows (M50 stage 3: the same M45 rules in the Windows build, also for a real grid on a COM port: the rules go by the device's name)" env NORNS_PLATFORM=windows lua5.3 linux/tests/grid_slots_test.lua
run "lua:grid slots on the Mac (nothing changes: the test is skipped)" env NORNS_PLATFORM=macos lua5.3 linux/tests/grid_slots_test.lua
run "lua:the slot of the virtual grid is a setting (M50 stage 4: any slot 1 to 4 with the M45 rules, never slot 1 for a displaced grid unless the setting is 1, no LED copy for another slot, changed while on, clamped, no virtual grid ever saved, a leftover name cleared, the saved setting read)" env NORNS_PLATFORM=linux lua5.3 linux/tests/grid_slots_test.lua
run "lua:M53 C1: the slot of the virtual grid is chosen on SYSTEM > DEVICES > GRID only (closed and open, written to system.state at once, restored at the start, an older state keeps its slot, the same result as the old PARAMS entry; the entry is gone)" env NORNS_PLATFORM=linux lua5.3 linux/tests/grid_slot_menu_test.lua
run "lua:M53 C1 on Windows (the same)" env NORNS_PLATFORM=windows lua5.3 linux/tests/grid_slot_menu_test.lua
run "lua:M53 C1 on the Mac (nothing changes: skipped)" env NORNS_PLATFORM=macos lua5.3 linux/tests/grid_slot_menu_test.lua
run "lua:SYSTEM > DEVICES > GRID: choosing the virtual grid for a slot is the setting (M50 stage 4), Linux and Windows" env NORNS_PLATFORM=linux lua5.3 linux/tests/devices_grid_virtual_test.lua
run "lua:SYSTEM > DEVICES > GRID on Windows: the same" env NORNS_PLATFORM=windows lua5.3 linux/tests/devices_grid_virtual_test.lua
run "lua:SYSTEM > DEVICES > GRID on the Mac: unchanged, no setting (M50 stage 4)" env NORNS_PLATFORM=macos lua5.3 linux/tests/devices_grid_virtual_test.lua
cc -std=gnu11 -Wall -Wextra -DNORNS_LINUX_DESKTOP -I "$P" $(pkg-config --cflags cairo) linux/tests/vgrid_skin_colours_test.c "$P/vgrid_skin.c" -lm $(pkg-config --libs cairo) -o "$T/vsc" 2> "$T/vsc.err" || cat "$T/vsc.err"
run "c:M66 GRID LEDS and GRID tint the grid skin (the default colours draw exactly the old picture, a plate colour and a lit colour show, the levels stay)" "$T/vsc"
cc -std=gnu11 -Wall -Wextra -DNORNS_LINUX_DESKTOP -I "$P" $(pkg-config --cflags cairo) linux/tests/vgrid_skin_levels_test.c "$P/vgrid_skin.c" -lm $(pkg-config --libs cairo) -o "$T/vsl" 2> "$T/vsl.err" || cat "$T/vsl.err"
run "c:M69 the empty grid key is flat neutral grey, no LED tint, no plate dependence, clearly not level 1 (contrast probes), lit keys glossy with an inner light, level curve and glow as M66" "$T/vsl"
run "c:vgrid window code compiles without VGRID_WINDOW (M43: the Mac and Windows view of sdl_bridge.cc; the Windows CI found a macro that only the Linux build had)" bash linux/tests/vgrid_no_rotate_build_test.sh
run "midi:vgrid guard (M41: ROTATE and the multi-press are Linux desktop only: not in the Mac build, not on Windows)" bash linux/tests/vgrid_view_guard_test.sh
# libmonome's write to a port that is slow to take data: no message cut in the middle (linux/patches/libmonome-write-retry.patch)
cc $CFLAGS -I matron/src/platform/macos -I/usr/local/include linux/tests/monome_write_test.c "$P/vgrid_proto.c" -L/usr/local/lib -lmonome \
    -lpthread -o "$T/mwt" && LD_LIBRARY_PATH=/usr/local/lib run "c:monome_write (a stalled serial port, no half message)" "$T/mwt"
run "grid:LED data reaches the serial port (script, script change clears, prompt commands)" linux/tests/grid_led_test.sh
run "grid:LEDs go off when norns ends (Ctrl+Q, window close, SIGTERM, SIGHUP, a crash; bounded; the crash report names functions)" linux/tests/grid_exit_test.sh
# M25: a tape recording that runs when norns ends is closed first, whichever way it ends (the WAV header is written when the file is closed: a file cut off by a signal had length zero). SIGINT needed the REPL's
# signal(SIGINT, SIG_DFL) fixed too (lua_eval.cc put the default action back after the first line of the REPL)
run "audio:a tape recording is closed when norns ends (Ctrl+Q, window close, SIGTERM, SIGHUP, SIGINT, RESTART, the shutdown action, SLEEP: a WAV with a header that matches the file)" linux/tests/tape_end_test.sh
# M25: a console port (5555 norns, 5556 sclang) that another program holds never stops norns, SuperCollider or the audio
run "launcher:console ports held by another program: the choice and the plain line, ws-wrapper does not crash and does not stop its child (the old one died with a segmentation fault)" env PART=1 linux/tests/console_ports_linux_test.sh
run "launcher:ws-wrapper with a port that is held (the child runs and its status is the wrapper's, a chatty child is not blocked, none = no console, a free port as before)" env PART=2 linux/tests/console_ports_linux_test.sh
cc $CFLAGS "$M/dust_import_test.c" "$P/dust_import.c" -o "$T/dit" && run "c:dust_import" "$T/dit"
# the same as an ordinary user: root can read every file, so the failed-copy case only runs here
chmod 755 "$T" && setpriv --reuid=65534 --regid=65534 --clear-groups true 2> /dev/null &&
    run "c:dust_import (as nobody)" setpriv --reuid=65534 --regid=65534 --clear-groups "$T/dit"
skip "c:gif (links ImageIO), objc: drop_test app_input_test"

run "waf:unit tests" "$WAF" test

# maiden (web editor): loopback binds, file API, script install, Origin/Host checks. needs linux/maiden-build.sh
# (built by setup-deps.sh / build.sh); not built (NORNS_NO_MAIDEN=1) is a SKIP, said out loud
if [ -x "${NORNS_MAIDEN_DIR:-$(dirname "$REPO")/maiden}/maiden" ]; then
    run "maiden:server, origin checks" linux/tests/maiden_test.sh "${NORNS_MAIDEN_DIR:-$(dirname "$REPO")/maiden}"
    run "maiden:launcher, norns REPL origin" linux/tests/maiden_launcher_test.sh "${NORNS_MAIDEN_DIR:-$(dirname "$REPO")/maiden}"
    run "maiden:console ports 5555/5556 held by another program (the real norns.sh: norns starts, both consoles answer on the new ports, maiden's page is told, the plain line)" env PART=3 linux/tests/console_ports_linux_test.sh "${NORNS_MAIDEN_DIR:-$(dirname "$REPO")/maiden}"
    run "maiden:install a script, plug-in check" linux/tests/maiden_install_test.sh "${NORNS_MAIDEN_DIR:-$(dirname "$REPO")/maiden}"
    run "maiden:button (opens maiden, or a note when not running)" linux/tests/maiden_button_test.sh "${NORNS_MAIDEN_DIR:-$(dirname "$REPO")/maiden}"
else
    skip "maiden:server, origin checks (maiden is not built: linux/maiden-build.sh)"
fi
jack_null_ok() {
    gcc -std=gnu11 -Wall -Wextra -Werror=implicit-function-declaration -I matron/src/platform/windows/jack_null/include linux/tests/jack_null_test.c \
        matron/src/platform/windows/jack_null/jack_null.c -lpthread -o "$T/jack_null_test" || return 1
    "$T/jack_null_test"
}
run "windows:JACK-compatible null backend (ring buffer, unique names, ports, physical ports, connections, processing order, block cadence, frame time, deactivate)" jack_null_ok
# the Windows port (docs/port/phase-m1.md): needs the mingw-w64 cross compiler and Wine (apt: g++-mingw-w64-x86-64 wine64); said out loud when they are not there
if command -v x86_64-w64-mingw32-gcc-posix > /dev/null 2>&1 && [ -x /usr/lib/wine/wine64 ]; then
    run "windows:null backend, POSIX stand-ins, shell runner and launcher, cross-built and run under Wine" linux/tests/windows_wine_test.sh
    run "windows:M22 busy console ports 5555/5556: the launcher takes free ports, says which program holds them, keeps norns and sclang running (Wine)" linux/tests/console_ports_wine_test.sh
    run "windows:M22 user and program folders with accents and letters outside the code page: the UTF-8 manifest, narrow calls under Wine, with a control without the manifest" linux/tests/utf8_paths_wine_test.sh
    run "windows:every source of norns.exe compiles with mingw-w64 (syntax check by xcheck.sh)" env XC_QUIET=1 windows/ci/xcheck.sh
    run "windows:ASIO probe against a stub ASIO driver under Wine (nothing registered, a working driver with its channels and buffer sizes, a driver that refuses with its own message, a class that cannot be made, a missing driver file)" linux/tests/asio_probe_test.sh
    run "windows:ASIO backend against a stub ASIO driver under Wine (open, close and open again from any thread, other pair, other buffer, the card clock is never changed, channel names, buffer sizes; SKIP without an ASIO build of PortAudio for mingw)" linux/tests/asio_backend_test.sh
    run "windows:update-and-run.cmd under Wine with stand-ins for curl, tar and the questions (a newer build unpacked into its own folder, old builds kept or removed on request, the data folder never touched, plain messages when the download fails)" linux/tests/update_and_run_test.sh
else
    skip "windows:cross-built tests (no mingw-w64 cross compiler or Wine here: apt install g++-mingw-w64-x86-64 wine64)"
fi
run "windows:start/restart cycle test hook (VERDANDI_TEST_CYCLES: a restart after each start-up until the start number is reached, then a shutdown; inactive without the variable)" lua5.3 linux/tests/test_cycles_test.lua
run "windows:the cycle test check passes a good run and fails the real failing run with the log of the failing round in the report" bash linux/tests/cycle_check_test.sh
run "windows:publishing a build to GitHub Releases (tags, assets, windows-latest updated in place and only when no check failed, old releases pruned, the notes) with a stand-in for gh" bash linux/tests/release_publish_test.sh
ll_ok() { g++ -std=gnu++14 -O1 -pthread linux/tests/look_latest_test.cc -o "$T/llt" && "$T/llt"; }
run "desktop:a burst of screen-look calls (a held key or a fast turn on LOOK) is one event in the SDL queue that takes the newest values, so the screen is not redrawn per step and key events are not held up (look_latest.h)" ll_ok
run "desktop:M56 the SCREEN colour row stops at once on release (the look handler draws the quick way, which is 70 to 115 times cheaper than the crisp redraw between whole multiples of the screen; Mac code untouched)" bash linux/tests/screen_lag_test.sh
pc_ok() { g++ -std=gnu++14 -O1 -pthread linux/tests/present_coalesce_test.cc -o "$T/pct" && "$T/pct"; }
run "windows:showing a frame never makes the norns thread wait for the SDL thread (a stuck main thread, as in a window drag, does not hold up the Lua event loop; one note outstanding, the newest frame is shown)" pc_ok
run "windows:metros that are stopped right after their start (and restarted ones) stop for good (metro.cc with NORNS_WINDOWS against a fake event queue: the thread learns its start from its argument, not from a counter that a later stop has moved)" bash linux/tests/metro_win_test.sh
dedupe_ok() { gcc -std=gnu11 -Wall -o "$T/dedupe_test" linux/tests/dedupe_test.c && "$T/dedupe_test"; }
run "windows:the same error message again and again is written once and counted (msg_dedupe.h)" dedupe_ok
run "windows:the Windows workflow makes and publishes ONE zip (jobs, needs, M30 limits kept, no second zip, no FLAVOR or EXPECT_ASIO left)" bash linux/tests/windows_one_zip_workflow_test.sh
run "windows:a cancelled, failed, skipped or not-green run cannot reach the release job (dry run of the if: conditions of windows-m1.yml)" bash linux/tests/windows_release_gate_test.sh
run "windows:the window note follows the audio state while the program runs (a driver that vanishes says NO SOUND with the reason, the note goes when it is back)" lua5.3 linux/tests/audio_note_poll_test.lua
run "windows:the vanish probe reads the window note exactly (no padding bars: nil means the note is gone)" python3 linux/tests/vt_note_parse_test.py
run "windows:assembling THE zip (M31: the ASIO build is the build: its PortAudio, the SDK licence, the notice, the sources, static names without asio, no FLAVOR.txt, stops without the ASIO build output)" bash linux/tests/assemble_flavor_test.sh
if command -v actionlint > /dev/null 2>&1 || [ -x "$HOME/go/bin/actionlint" ]; then
    run "windows:the workflows pass actionlint" bash -c 'PATH="$PATH:$HOME/go/bin" actionlint .github/workflows/windows-m0.yml .github/workflows/windows-m1.yml'
fi
run "build:waf-path ignores an unknown or root SUDO_USER" linux/tests/waf_path_test.sh
run "udev:rule syntax and narrowness (monome devices only, uaccess only)" linux/tests/udev_test.sh
run "manual:file, table of contents, sources comments, names exist in the code" linux/tests/manual_test.sh
run "screen:a script's global refresh() is called about 60 times a second, stops with the script, scripts without it are unaffected" linux/tests/refresh_test.sh
run "window:buttons start the system xdg-open with the user's own HOME and XDG folders (not the norns home)" linux/tests/open_browser_test.sh
g++ -std=gnu++14 -D_GNU_SOURCE -DNORNS_LINUX_DESKTOP -DVGRID_TEST_NO_SWITCH -I matron/src -I matron/src/device -I matron/src/platform/linux -I matron/src/platform/macos \
    $(pkg-config --cflags lua5.3 libevdev 2>/dev/null) -I/usr/include/libevdev-1.0 linux/tests/device_monitor_null_test.cc -o "$T/dmn" \
    && run "c:device_monitor (devices without node, product, vendor or model: no strdup(NULL), no crash)" "$T/dmn"
# the virtual MIDI card (snd-virmidi) is the bridge a DAW reads: norns must never list or open it as a controller (KNOWN-ISSUES 40). the rules (names, defaults, midi_ignore, the
# alsa_midi_out_to target), the sources scan, and the monitor itself with a fake udev and ALSA (in the replug test below: skipped, said once, released when it was open)
midi_ignore_ok() {
    g++ -std=c++14 -I third-party/doctest -I matron/src linux/tests/midi_ignore_test.cpp -o "$T/midi_ignore_test" || return 1
    "$T/midi_ignore_test"
}
run "midi:ignore rules (the virtual MIDI card by id, driver and name, midi_ignore, the alsa_midi_out_to target; real controllers never matched)" midi_ignore_ok
run "midi:sources scan (the raw port is opened in one place, ALSA cards only behind the ignore rule, the sequencer is output only, no Lua reads the cards)" linux/tests/midi_sources_test.sh
run "midi:VIRMIDI page load with a fake pkexec (running, then loaded by itself; cancelled, no agent, modprobe failed, timeout, no pkexec)" linux/tests/virmidi_pkexec_test.sh
# a USB MIDI device that is unplugged, powered off and comes back (the BeatStep Pro of the owner's laptop, KNOWN-ISSUES 36): the real device monitor, list and read threads with a fake udev and a fake ALSA, lua/core/midi.lua as norns
# runs it: the same node again, a new node, no udev remove, a remove that comes late, a card that is not ready, a busy port, repeated adds, and random plug / unplug sequences (the settled state is checked: list, Lua, vports, handles)
g++ -std=gnu++14 -D_GNU_SOURCE -DNORNS_LINUX_DESKTOP -DVGRID_TEST_NO_SWITCH -I matron/src -I matron/src/device -I matron/src/platform/linux -I matron/src/platform/macos \
    $(pkg-config --cflags lua5.3 libevdev alsa 2>/dev/null) -I/usr/include/libevdev-1.0 linux/tests/midi_replug_test.cc matron/src/device/device_list.cc matron/src/device/device.cc matron/src/device/device_midi.cc \
    -Wl,--wrap=access -o "$T/midi_replug_test" $(pkg-config --libs lua5.3 libevdev) -lpthread -ldl 2> "$T/midi_replug_build.log" \
    && run "c:midi unplug and replug (device monitor, list, read threads with a fake udev and ALSA that answers like the kernel; no remove, late remove, not ready, busy, duplicates, the virtual MIDI card skipped and released; M37: a port that another program holds is skipped, said once, added by itself when it is free, two threads adding the same port, a scan that blocks, a write that is not taken; 30 random sequences)" "$T/midi_replug_test" 30 1 \
    || run "c:midi unplug and replug does not build" bash -c 'tail -5 "$0"; exit 1' "$T/midi_replug_build.log"
run "linux:crash report (signal, thread name, backtrace in the log and crash-report.txt; the default action and the core dump kept)" linux/tests/crash_report_test.sh
cc $CFLAGS -I "$P" linux/tests/ui_look_test.c "$P/ui_look.c" "$P/gif_writer.c" -o "$T/ulk" -lm 2> "$T/ulk.err" || cat "$T/ulk.err"
python3 docs/port/ui-previews/ui_tint.py dump > "$T/ui-dump.txt"
run "c:ui_look (grey correction, tint, brightness: equal to the Python reference at 89600 values; black stays black, white stays white; the gif palette)" "$T/ulk" "$T/ui-dump.txt"
run "lua:file dialog setting (off by default, ticked, unticked at once, saved, damaged value, result and cancel, macOS unchanged)" lua5.3 linux/tests/file_dialog_setting_test.lua
run "lua:box settings and looks (hex, box.conf, built-in and own looks, files, names, both styles take colours)" lua5.3 linux/tests/box_settings_test.lua
run "lua:text entry (6-digit hex limit and hint, clean redraw, every way of closing hands the page back, double enter, long names; device path unchanged)" env NORNS_PLATFORM=1 lua5.3 linux/tests/textentry_test.lua
run "lua:THEME and SCREEN pages under random keys, the colour picker and the clipboard (every state change is drawn, handlers stay the page's own, selection in range, modal flags, ESC always leaves; handler errors logged)" env NORNS_PLATFORM=linux NORNS_HARDWARE_KEYS=1 lua5.3 linux/tests/menu_stress_test.lua 120 500
run "windows:lua side without the Linux tools ls, find, grep, cp, rm, nmcli (script scan, empty SELECT list, pset and tape listings, network page)" lua5.3 linux/tests/windows_lua_test.lua
audio_chain_ok() {
    gcc -std=gnu11 -O1 -I matron/src/platform/windows/jack_null/include -I matron/src/platform/windows linux/tests/audio_chain_test.c matron/src/platform/windows/audio/audio_device.c \
        matron/src/platform/windows/audio/audio_bridge_host.c matron/src/platform/windows/audio/exit_win.c matron/src/platform/windows/jack_null/jack_null.c -lpthread -lm -lrt -o "$T/audio_chain_test" || return 1
    local sc
    for sc in config device small noguest busy notfound badrate latecrone preconnected null in_duplex in_mono in_separate in_asio in_missing in_asio_other sys sys_none measure measure_none asio_ok asio_busy asio_gone reblock480 reblock64 reblock1024 burst apply_ok apply_revert apply_null excl_busy excl_ok lagfirst startup adapt rate_excl rate_shared selftest selftest_noguest selftest_null grow_start decay sys_hidden lagcap_auto lagcap_128 sys_noinput asio_sys clock_start clock_none clock_live clock_quiet conf_rate reblock4096 reblock8192 bigbuf_refused away_nodefault away_default away_apply; do
        "$T/audio_chain_test" "$sc" 2> /dev/null || return 1
    done
    for sc in 1 2 3 4 5 6 7 8; do
        "$T/audio_chain_test" exit > /dev/null 2>&1
        [ $? -eq 42 ] || return 1
    done
    # M19: a busy scsynth makes underruns and every one of them is a line in the log with the counter, the time, the reason and the settings
    "$T/audio_chain_test" grow_start 2> "$T/chain-grow.err" > /dev/null || return 1
    grep -a -q "audio: UNDERRUN u[0-9]* at [0-9][0-9]:[0-9][0-9]:[0-9][0-9]\.[0-9]*: the engine's block was not ready (bridge call [0-9]*): .*hold-back [0-9]* blocks of 128 frames.*card buffer .* frames" "$T/chain-grow.err" || { echo "no UNDERRUN line in the log"; head -5 "$T/chain-grow.err"; return 1; }
    return 0
}
run "windows:audio chain with a fake sound card (card -> crone stand-in -> bridge -> scsynth stand-in -> card; device busy, missing or at another rate falls back with a note; audio.conf values; device list; M3: ASIO driver busy falls back to WASAPI with the plain words, input MIC / OFF / SYS with channel mapping, separate input stream, loopback, no feedback at start, measured round trip)" audio_chain_ok
audio_pa_ok() {
    pkg-config --exists portaudio-2.0 || { echo "SKIP: no libportaudio-dev"; return 0; }
    gcc -std=gnu11 -I matron/src/platform/windows linux/tests/audio_pa_test.c matron/src/platform/windows/audio/audio_device.c matron/src/platform/windows/audio/audio_backend_pa.c \
        -lpthread -lm $(pkg-config --libs portaudio-2.0) -o "$T/audio_pa_test" || return 1
    "$T/audio_pa_test" 2> /dev/null
}
hello_late_ok() {
    g++ -std=c++14 -DNORNS_WINDOWS -I matron/src -I matron/src/hardware -I matron/src/device $(pkg-config --cflags lua5.3 glib-2.0 liblo libevdev cairo) linux/tests/hello_late_test.cc matron/src/hello.cc -lpthread -o "$T/hello_late_test" || return 1
    "$T/hello_late_test" late && "$T/hello_late_test" ok
}
run "windows:start-up wait for SuperCollider (a time limit, the question every 100 ms, a late ready message from crone completes the start-up instead of staying SUPERCOLLIDER FAIL)" hello_late_ok
run "windows:the PortAudio backend on Linux (list, an unknown device is refused as not found, start ends in a card or null audio with a note, no hang)" audio_pa_ok
tape_ok() {
    g++ -std=gnu++17 -I crone/src -I third-party/readerwriterqueue linux/tests/tape_finalize_test.cc crone/src/Window.cpp $(pkg-config --libs sndfile) -ljack -lpthread -o "$T/tape_finalize_test" || return 1
    "$T/tape_finalize_test"
}
run "windows:a tape recording that runs when the program ends is closed first (the real crone Tape::Writer: a child that ends with _exit leaves a file with no valid header without finalize, a valid WAV file with it, also when the audio callback is gone)" tape_ok
# the metrics of the norns screen font (measured by cairo), for the width tests (also used by the page width tests further down)
gcc -o "$T/font_widths_dump" linux/tests/font_widths_dump.c $(pkg-config --cflags --libs cairo freetype2) 2> "$T/fwd.err" || cat "$T/fwd.err"
"$T/font_widths_dump" "$REPO/resources/liquid.ttf" 8 > "$T/font_widths_liquid.txt"
run "windows:SYSTEM > AUDIO: one short list (DRIVER OUTPUT [OUT CH] INPUT [IN CH] BUFFER TEST), every change applied live without a restart (reverted with one plain line when it fails), the status line, TEST results in plain words, bright text, nothing wider than the screen with the real font, the marquee" env FONT_WIDTHS="$T/font_widths_liquid.txt" lua5.3 linux/tests/audio_page_windows_test.lua
run "windows:AUDIO page and ASIO (the ASIO build without a usable driver says why on the DRIVER row and the status line, the normal build says nothing; a driver's buffer sizes in frames and ms and its channels)" env NORNS_PLATFORM=linux lua5.3 linux/tests/audio_asio_page_test.lua
run "windows: mod scan finds mods by folder listing (accents, blanks), enabled and found again after restart; glob unchanged without listing" lua5.3 linux/tests/mods_scan_windows_test.lua
run "engine that fails to build (fake Autumn: Class Decimator not found, Message ar not understood in Engine_Autumn:alloc): load stopped within a tick, plain line and screen text, next script loads" env NORNS_PLATFORM=linux lua5.3 linux/tests/engine_fail_test.lua
run "windows: class check reads the unquoted form, uses the extensions folder, one plain line for all missing classes" env NORNS_PLATFORM=linux lua5.3 linux/tests/sc_class_check_test.lua
# ---- M4: MIDI devices, clock, OSC input, route measurement (docs/port/phase-m4.md)
midi_m4_ok() {
    local MD=matron/src/platform/windows/midi
    g++ -std=c++17 -Wall -I matron/src linux/tests/midi_core_test.cpp -o "$T/midi_core_test" || return 1
    "$T/midi_core_test" || return 1
    g++ -std=c++17 -Wall -I matron/src linux/tests/midi_port_test.cpp $MD/midi_port.cc -lpthread -o "$T/midi_port_test" || return 1
    "$T/midi_port_test" || return 1
    g++ -std=c++17 -Wall -I matron/src linux/tests/midi_monitor_test.cpp $MD/midi_monitor.cc -lpthread -o "$T/midi_monitor_test" || return 1
    "$T/midi_monitor_test" 2> /dev/null || return 1
    g++ -std=c++17 -Wall -I matron/src linux/tests/midi_allow_test.cpp $MD/midi_monitor.cc -lpthread -o "$T/midi_allow_test" || return 1
    "$T/midi_allow_test" 2> /dev/null || return 1
    g++ -std=c++17 -Wall -I matron/src linux/tests/midi_devices_conf_test.cpp -o "$T/midi_devices_conf_test" || return 1
    "$T/midi_devices_conf_test" || return 1
    g++ -std=c++17 -Wall -I matron/src linux/tests/midi_onoff_test.cpp $MD/midi_monitor.cc -lpthread -o "$T/midi_onoff_test" || return 1
    "$T/midi_onoff_test" 2> /dev/null || return 1
    NORNS_PLATFORM=windows lua5.3 linux/tests/midi_onoff_page_test.lua > /dev/null || return 1
    g++ -std=c++17 -Wall -I matron/src linux/tests/midi_ports_test.cpp $MD/midi_monitor.cc $MD/midi_port.cc -lpthread -o "$T/midi_ports_test" || return 1
    "$T/midi_ports_test" 2> /dev/null || return 1
    g++ -std=c++17 -Wall -I matron/src linux/tests/osc_midi_test.cpp $MD/osc_in.cc $MD/midi_port.cc -lpthread -o "$T/osc_midi_test" || return 1
    "$T/osc_midi_test" || return 1
    g++ -std=c++17 -Wall -I matron/src linux/tests/midi_measure_test.cpp $MD/midi_measure.cc $MD/midi_port.cc -lpthread -o "$T/midi_measure_test" || return 1
    "$T/midi_measure_test"
}
run "windows:MIDI devices (WinMM names: MIDIIN2 wrappers and '2- ' prefixes, ports of one device put together, keys independent of the system's order, replug, stale entries, 20 devices, midi_ignore, held ports tried again, notes for the DEVICES page, virtual cables named; clock and song position at once on the callback thread with tick statistics; ring and reader that can be cancelled; OSC to MIDI over a real UDP socket on 127.0.0.1; round trip and jitter of a route)" midi_m4_ok
windows_rename_ok() {
    local H; H=$(mktemp -d)
    env HOME="$H" lua5.3 linux/tests/windows_rename_test.lua || return 1
    gcc -D_WIN32 -I matron/src/platform/linux linux/tests/windows_conf_rename_test.c matron/src/platform/linux/screen_window_conf.c -o "$T/windows_conf_rename_test" || return 1
    "$T/windows_conf_rename_test"
}
windows_quote_ok() {
    local H; H=$(mktemp -d); mkdir -p "$H/home with blank"
    env HOME="$H/home with blank" lua5.3 linux/tests/windows_cmd_quote_test.lua
}
run "windows:a shell command of a script names /home/we: with a blank in the user's folder name the path is quoted for the shell (unquoted, cp and cmp worked on the wrong files)" windows_quote_ok
run "windows:settings survive a restart (os.rename and rename() replace an existing file on Windows: ui.conf, box.conf, midimap.conf, the window state file; the restart cycle test reads back what the round before saved)" windows_rename_ok
grid_m5_ok() {
    local GD=matron/src/platform/windows/grid
    g++ -std=c++17 -Wall -I matron/src linux/tests/grid_core_test.cpp -o "$T/grid_core_test" || return 1
    "$T/grid_core_test" || return 1
    g++ -std=c++17 -Wall -I matron/src linux/tests/grid_monitor_test.cpp $GD/grid_monitor.cc -lpthread -o "$T/grid_monitor_test" || return 1
    "$T/grid_monitor_test" 2> /dev/null || return 1
    cc -std=gnu11 -Wall -I matron/src/platform/macos -I $GD -I/usr/local/include linux/tests/grid_protocol_test.c matron/src/platform/macos/vgrid_proto.c $GD/grid_reader.c -L/usr/local/lib -lmonome -lpthread -o "$T/grid_protocol_test" || return 1
    LD_LIBRARY_PATH=/usr/local/lib "$T/grid_protocol_test" || return 1
    cc -std=gnu11 -Wall -I matron/src/platform/windows linux/tests/win_state_test.c matron/src/platform/windows/win_state.c -o "$T/win_state_test" || return 1
    "$T/win_state_test"
}
run "windows:monome grids (which serial ports are grids: the 128 by USB id, the 2011 256 by its FTDI serial, a generic FTDI port is not and is never opened; the serial from the instance id; two grids, replug on another COM port, a port held by another program, a monome that does not answer; the real libmonome against fake grids on pseudo terminals: sizes, serials, 16 LED levels, keys, all off, the Windows reader loop; the main window's size and place file)" grid_m5_ok
run "windows:GRID PORTS page (grids by name, size, serial and port, problems with plain help, other ports left alone, the DEVICES entry; widths with the real font)" env FONT_WIDTHS="$T/font_widths_liquid.txt" lua5.3 linux/tests/grid_page_windows_test.lua
# ---- M7: plug-in packs, a failing extension must not stop sclang's start-up (docs/port/phase-m7.md)
run "windows:M7 pack checks (UNITS.txt, a class for every UGen, no class twice, PACK-ID only with plug-in files AND class files; the mi-UGens pack without classes)" linux/tests/pack_check_test.sh
run "windows:M7 a failing initClass of an extension no longer stops sclang's start-up (real sclang: failure reproduced, then fixed), pack check line" linux/tests/safe_init_test.sh
run "windows:M7 round 3: /home/we in sclang on Windows (a script-like engine scans a /home/we path; NORNS_HOME with a drive, backslashes and a blank; same code as the Linux file)" linux/tests/sc_virtual_home_win_test.sh
run "windows:M7 round 4: the launcher's duplicate-class guard with the real sclang (the 0.8.2 failure reproduced: duplicate Class found, Library has not been compiled; healed; sclang starts)" linux/tests/dup_heal_sclang_test.sh
run "windows:the MAIDEN button note when the launcher did not start maiden (port held by another program)" lua5.3 linux/tests/maiden_note_test.lua
run "windows:M22 console port choice (free ports, the other console's port, no free port) and the plain line" bash -c 'cc -std=gnu11 -Wall linux/tests/console_port_test.c -o "$0" && "$0"' "$T/console_port_test"
# ---- M6: maiden, serialosc, plug-ins (docs/port/phase-m6.md)
m6_ok() {
    g++ -std=c++17 -Wall -I matron/src linux/tests/serialosc_core_test.cpp -o "$T/serialosc_core_test" || return 1
    "$T/serialosc_core_test" || return 1
    cc -std=gnu11 -Wall -I windows/launcher linux/tests/plugin_heal_test.c -o "$T/plugin_heal_test" || return 1
    "$T/plugin_heal_test" || return 1
    cc -std=gnu11 -Wall -I windows/launcher linux/tests/pack_refresh_test.c -o "$T/pack_refresh_test" || return 1
    "$T/pack_refresh_test" || return 1
    cc -std=gnu11 -Wall -I windows/launcher linux/tests/maiden_port_test.c -o "$T/maiden_port_test" || return 1
    "$T/maiden_port_test" || return 1
    cc -std=gnu11 -Wall -I windows/launcher linux/tests/dup_heal_test.c -o "$T/dup_heal_test" || return 1
    "$T/dup_heal_test" || return 1
    cc -std=gnu11 -Wall -I windows/launcher linux/tests/sc_fail_test.c -o "$T/sc_fail_test" || return 1
    "$T/sc_fail_test" || return 1
    cc -std=gnu11 -Wall -I matron/src/platform/windows linux/tests/capture_dir_test.c -o "$T/capture_dir_test" || return 1
    "$T/capture_dir_test" || return 1
    g++ -std=c++17 -Wall -I matron/src/platform/windows linux/tests/cmdline_quote_test.cpp -o "$T/cmdline_quote_test" || return 1
    "$T/cmdline_quote_test"
}
run "windows:serialosc handling (exact image names only, a service before its processes, the plain note, the administrator command and how to keep it from coming back) and the plug-in kinds (only a PE x86-64 file is loaded: ELF, Mach-O, ARM are moved aside) and the quoting of the sidecar's command line (round trip against an independent parser)" m6_ok
run "windows:maiden probe of the CI against the Linux stack (maiden answers, a script with an accented, spaced name is installed from a zip over HTTP, the norns and sclang consoles on websockets answer, a page from another site gets no console; skipped when maiden is not built)" bash linux/tests/maiden_probe_test.sh
run "windows:ext folders (links named [ext] <folder> under dust/audio: the refusals, name clash, the same folder twice, a path inside dust, a folder with no audio, a real folder with a link's name is never touched, only a real link is removed, the target's files survive, removal with a file open, restart and a missing target; POSIX backend of the code the Windows runner runs with junctions)" bash -c 'cc -std=gnu11 -Wall -Wno-format-truncation -I matron/src/platform/common -I matron/src/platform/macos linux/tests/extfolders_test.c matron/src/platform/common/extfolders.c -o "$0/extfolders_test" && "$0/extfolders_test"' "$T"
run "windows:SYSTEM > EXT FOLDERS page (rows, MISSING mark, ADD FOLDER opens the picker, K3 on a folder only asks, K3 again removes, K2 cancels, the warning says the files are NOT deleted, K2 goes back, the menu item opens the page)" lua5.3 linux/tests/extra_folders_page_test.lua
run "windows:folder picker and key names as source checks (cancel only for ERROR_CANCELLED, GUIDs from the headers, every step logged with its HRESULT, the failure text reaches the screen, PowerShell fallback present, GIF note says Ctrl on Windows/Linux and Cmd only on macOS)" bash linux/tests/picker_source_test.sh
run "windows:find -printf as -exec printf (the installer of twins: same files as GNU find, what is left alone)" lua5.3 linux/tests/find_printf_test.lua
run "windows:shim logic of nice, sudo and systemctl (the command lines twins uses: where the command starts, the restart request, the plain lines)" bash -c 'cc -std=gnu11 -Wall -Wextra -I windows/shims linux/tests/shim_win_logic_test.c -o "$0/swl" && "$0/swl"' "$T"
run "windows:server watch of the launcher (sclang's 'Server exited with exit code N' line: the crash code, the last line counts, the decision restart twice then stop, the plain sentences)" bash -c 'cc -std=gnu11 -Wall -Wextra -I windows/launcher linux/tests/server_watch_test.c -o "$0/swt" && "$0/swt"' "$T"
run "windows:fileselect long names (the preview and the selection use the real name, not the row's text cut with '..'; hidden files do not shift the rows)" lua5.3 linux/tests/fileselect_longname_test.lua
run "windows:MIDI MAP encoder sensitivity, the new scale (the table old and new, 5 is the old 2 and 9 is the old 9, 1 is two thirds of the old 1, even steps, the conversion of saved settings and presets once with a marker, a fresh install, the old default's speed kept)" env NORNS_PLATFORM=linux lua5.3 linux/tests/midimap_sens_test.lua
run "windows:P2y plug-in menus (no SLEEP, read-only AUDIO page, nothing written)" lua5.3 linux/tests/plugin_menu_test.lua
cc -std=gnu11 -D_GNU_SOURCE -DNORNS_LINUX_DESKTOP -I matron/src/platform/macos -I matron/src/platform/linux $(pkg-config --cflags cairo freetype2) linux/tests/skin_hide_input_test.c matron/src/platform/macos/device_skin.c matron/src/platform/macos/window_keys.c matron/src/platform/linux/box_style.c matron/src/platform/linux/toast_fit.c matron/src/platform/linux/box_palette.c -o "$T/shi" $(pkg-config --libs cairo freetype2) -lm && run "windows:P2y the plug-in window has no MIC button (skin_hide_input), the default is unchanged" "$T/shi"
run "windows:HOME page with no stat numbers (norns.cpu nil: the error of 0.10.1) and with them" lua5.3 linux/tests/home_page_test.lua
run "windows:the drawn encoder knob while an encoder is turned fast (a simulated window: the old way leaves seconds of lag, the throttled way ends within a draw of the last turn and shows every turn)" bash -c 'cc -std=gnu11 -Wall -Wextra -I matron/src/platform/common linux/tests/redraw_throttle_test.c -o "$0/rtt" && "$0/rtt"' "$T"
run "windows:MIDI learn remembers the port (stored_port, =Name for two identical devices, existing files load unchanged, an exact port survives a file round trip, ANY by hand)" env NORNS_PLATFORM=linux lua5.3 linux/tests/midimap_port_test.lua
run "windows:the common list code (rows cut with ... and never scrolling, the info area: two lines, an ellipsis in the middle with the end kept, a long device name, a long file name with a long path, non-ASCII names, the same place every time)" env FONT_WIDTHS="$T/font_widths_liquid.txt" lua5.3 linux/tests/winui_info_test.lua
link_pair_ok() {
    g++ -std=c++14 -w -DLINK_PLATFORM_LINUX=1 -I third-party/link/include -I third-party/link/modules/asio-standalone/asio/include windows/ci/link_pair_probe.cpp -o "$T/link_pair_probe" -lpthread || return 1
    local rc=0
    timeout 60 "$T/link_pair_probe" || rc=$?
    [ "$rc" = 2 ] && { echo "no peer found on this machine's network: skipped"; return 0; }
    return "$rc"
}
run "windows:Ableton Link, two instances in one process find each other and follow a tempo (the same probe the Windows CI runs; skipped when the machine's network does not carry the discovery)" link_pair_ok
run "windows:MIDI ROUTES page (held ports as rows with plain help that names no program, cables, OSC IN, tests on the row, the quickest route, K2 back, the DEVICES entry; widths with the real font)" env FONT_WIDTHS="$T/font_widths_liquid.txt" lua5.3 linux/tests/midi_page_windows_test.lua
run "windows:PARAMS > CLOCK says what drives the clock (internal, midi from a named device or no clock coming in, link with peers or none)" lua5.3 linux/tests/clock_driving_windows_test.lua
run "windows:MIDI MAP device names (MIDIIN2 (Name), '2- Name', plain names, the device name means every port; unchanged off Windows)" lua5.3 linux/tests/midimap_windows_names_test.lua
loopback_ok() {
    g++ -std=c++17 -O1 -I matron/src/platform/windows/audio linux/tests/loopback_convert_test.cc -o "$T/loopback_convert_test" || return 1
    "$T/loopback_convert_test"
}
run "windows:WASAPI loopback conversion (any format to float stereo at norns's rate)" loopback_ok
run "windows:MIC / OFF / SYS switch (OFF at every start, nothing remembered, no input device or no loopback stays OFF with the reason)" lua5.3 linux/tests/input_windows_test.lua
run "windows:scsynth with the Verdandi bridge driver against the bridge host (needs a patched scsynth: VERDANDI_SCSYNTH)" bash linux/tests/scsynth_bridge_test.sh
hid_virtual_ok() {
    g++ -std=c++14 -I matron/src -I matron/src/device $(pkg-config --cflags libevdev glib-2.0 lua5.3 cairo) linux/tests/hid_virtual_test.cc matron/src/platform/linux/hid_virtual.cc -o "$T/hid_virtual_test" || return 1
    "$T/hid_virtual_test"
}
run "windows:the window keyboard reaches the event queue as a HID device (key events injected)" hid_virtual_ok
run "lua:network page without the iw tool (short message, no error)" env NORNS_PLATFORM=linux lua5.3 linux/tests/wifi_iw_test.lua
run "lua:colour conversion and steps (hex <-> hue, saturation, brightness: round trips for every grey, a million spread and 100k random codes, black and white, the middle #408080, steps, clamping)" lua5.3 linux/tests/colour_test.lua
run "lua:clipboard (copy, the window's answer, valid and refused texts: empty, long, binary, 3 digits, with and without #)" lua5.3 linux/tests/clipboard_test.lua
run "c:clipboard classifier and the real SDL clipboard round trip (valid, empty, 65 characters, binary, 50 MB never walked through)" linux/tests/clip_test.sh
run "lua:renames (SCREEN and THEME in the list, the manual and RUN-ON-LAPTOP.md; ids, aliases and files unchanged; the device list as before)" env NORNS_PLATFORM=linux lua5.3 linux/tests/rename_test.lua
run "lua:SYSTEM > BOX page (rows, hex entry, STYLE, PRESET list and markers, SAVE, overwrite and delete questions, scrolling)" lua5.3 linux/tests/box_page_test.lua
run "lua:M53 C2: SYSTEM > LOOK (SCREEN and THEME as one page with two sections: all rows, E2 over the border, E3/K3/K2 as before, the picker returns to LOOK, Ctrl+C/V, saved in the same files; the SYSTEM list)" env NORNS_PLATFORM=linux lua5.3 linux/tests/look_page_test.lua
run "lua:M53 C2 on Windows (the same)" env NORNS_PLATFORM=windows lua5.3 linux/tests/look_page_test.lua
run "lua:M53 C2 on the Mac (SCREEN and THEME stay two entries, no LOOK)" env NORNS_PLATFORM=macos lua5.3 linux/tests/look_page_test.lua
FLH="$(mktemp -d)"
run "lua:M53 C3: SYSTEM > FILES (CLEAN UP and EXT FOLDERS as one page with two sections; the old pages by their own ids and from FILES, owner not leaked, saved values and the real tidy.sh)" env FONT_WIDTHS="$T/font_widths_liquid.txt" NORNS_HOME="$FLH" NORNS_TIDY="$REPO/linux/tidy.sh" NORNS_PLATFORM=linux lua5.3 linux/tests/files_page_test.lua
run "lua:M53 C3 on Windows (the same)" env FONT_WIDTHS="$T/font_widths_liquid.txt" NORNS_HOME="$(mktemp -d)" NORNS_TIDY="$REPO/linux/tidy.sh" NORNS_PLATFORM=windows lua5.3 linux/tests/files_page_test.lua
run "lua:M53 C3 on the Mac (CLEAN UP and EXT FOLDERS stay, no FILES)" env FONT_WIDTHS="$T/font_widths_liquid.txt" NORNS_HOME="$(mktemp -d)" NORNS_TIDY="$REPO/linux/tidy.sh" NORNS_PLATFORM=macos lua5.3 linux/tests/files_page_test.lua
run "lua:M53 C4: SYSTEM > PORTS on Windows (GRID and MIDI ROUTES sections over the old pages, serialosc row only when running, virtual grid, K3 opens the old page, DEVICES entries gone, widths)" env FONT_WIDTHS="$T/font_widths_liquid.txt" NORNS_PLATFORM=windows lua5.3 linux/tests/ports_page_test.lua
run "lua:M53 C4 on Linux (VIRMIDI state by the note's checks, no Windows-only rows, virtual grid, read only)" env FONT_WIDTHS="$T/font_widths_liquid.txt" NORNS_PLATFORM=linux lua5.3 linux/tests/ports_page_test.lua
run "windows:M57: SHARE GRID and SHARE ARC rows on SYSTEM > PORTS (places, off / on / blocked with the program named under the rows, K3 switches at once and tries again when blocked, independent switches, widths with the real font; M71: the same rows on Linux, one SHARE row for every real grid, none where there is no service)" env FONT_WIDTHS="$T/font_widths_liquid.txt" lua5.3 linux/tests/ports_share_test.lua
run "windows:M57: the OSC front (serialosc on 127.0.0.1:12002 for other programs): list, notify, add, remove, /sys/info, every LED message, keys and encoders out, loopback only, blocked by a held port, wipe on detach; M71: real slots (own id, name and port per grid, independent switches, remove and add on unplug and replug)" "$REPO/linux/tests/osc_front_test.sh"
run "windows:M57: the Windows CI probe of SHARE GRID / SHARE ARC (probe and check agree, steps registered, the OSC helpers of the probe, sources and flag in the Windows build)" "$REPO/linux/tests/windows_share_probe_test.sh"
run "lua:M53 C4 on the Mac (the SYSTEM list is exactly as it was, no PORTS)" env NORNS_PLATFORM=macos lua5.3 linux/tests/ports_page_test.lua
run "lua:M53 C5: colour nudge on a colour row of LOOK (E3 and the keys - and = step the hex code as one number: step 8, faster 64 and 512, stops at both ends, K3 keeps once, K2 and a second K2, E2 and leaving keep, the step saved in ui.conf and not a row, old pages by their own ids unchanged)" env NORNS_PLATFORM=linux lua5.3 linux/tests/colour_nudge_test.lua
run "lua:M53 C5 on Windows (the same)" env NORNS_PLATFORM=windows lua5.3 linux/tests/colour_nudge_test.lua
run "lua:M53 C5 on the Mac (no nudge, no nudge_step in ui.conf)" env NORNS_PLATFORM=macos lua5.3 linux/tests/colour_nudge_test.lua
run "box:right-click items, Ctrl+M and the menu size (source checks)" linux/tests/box_menu_test.sh
run "lua:clock params on the desktop (the bare clock_midi_out option of norns up to 2.7.3 next to the toggles clock_midi_out_1..16, kept in sync; the device unchanged)" bash -c "cd '$REPO' && NORNS_PLATFORM=linux lua5.3 linux/tests/clock_midi_out_test.lua && lua5.3 linux/tests/clock_midi_out_test.lua"
run "lua:an error in a script's grid key handler (logged with the traceback, shown on the window, the other handler runs, norns goes on; the device unchanged)" bash -c "cd '$REPO' && NORNS_PLATFORM=linux lua5.3 linux/tests/grid_key_guard_test.lua && lua5.3 linux/tests/grid_key_guard_test.lua"
run "c:midi frame (a script's bytes cut into whole MIDI messages for the JACK output)" bash -c "cc -std=gnu11 -Wall -I '$REPO/matron/src/platform/linux' '$REPO/linux/tests/midi_frame_test.c' -o '$T/midi_frame_test' && '$T/midi_frame_test'"
run "lua:ui settings and the UI page (hex parsing, text entry, save, load, damaged file, SYSTEM list)" env NORNS_PLATFORM=linux NORNS_HARDWARE_KEYS=1 lua5.3 linux/tests/ui_settings_test.lua
run "lua:screen presets" env NORNS_PLATFORM=linux NORNS_HARDWARE_KEYS=1 lua5.3 linux/tests/ui_screen_test.lua
run "lua:ui page with the computer keyboard (one press = one step, release changes nothing, rows, hex entry; real keyboard module and menu bindings)" env NORNS_PLATFORM=linux NORNS_HARDWARE_KEYS=1 lua5.3 linux/tests/ui_keys_test.lua
run "lua:SCREENSAVER setting (M34: OFF by default on Windows and Linux, saved in ui.conf and read back, the timer never darkens the screen when OFF, ON darkens after 15 minutes, OFF to ON starts the timer, ON to OFF while dark wakes the screen, Screen.sleep() and ping unchanged; macOS and the device keep the always-on screensaver and an unchanged ui.conf; the SCREEN page row exists on Windows and Linux only)" lua5.3 linux/tests/screensaver_test.lua
run "lua:MIDI MAP value functions (absolute steps, baseline, jump 40, pause 1.5 s, the three relative formats value by value, sensitivity and carry, the format suggestion, keys by CC and note, device name matching: mio and its ports, Push 2, iii grid)" lua5.3 linux/tests/midimap_value_test.lua
run "lua:MIDI MAP settings and presets (midimap.conf defaults, round trip, every damaged value, unknown keys kept, preset files, built-in PUSH 2 marked unverified, atomic save)" env NORNS_PLATFORM=linux lua5.3 linux/tests/midimap_settings_test.lua
run "lua:MIDI MAP layer and learn (through the real midi.lua and pmap: device and channel filters, ANY skips the iii grid and the keys window, the params MAP wins a clash, scripts get every message, held keys released, every way out of a learn)" env NORNS_PLATFORM=linux lua5.3 linux/tests/midimap_layer_test.lua
# the width of every row of our own pages at long values, measured with the real font metrics of the norns screen (the menu font, liquid.ttf at 8: cairo,
# linux/tests/font_widths_dump.c), docs/port/KNOWN-ISSUES.md 38. scripts' own drawing is not checked or changed
run "lua:page widths (FILES, CLEAN UP, DEVICES, SCREEN, THEME, AUDIO, MODS, SYSTEM, RESET, RESTART, TAPE, PICKER: no row wider than the screen or over another at long names, real font metrics)" env FONT_WIDTHS="$T/font_widths_liquid.txt" NORNS_PLATFORM=linux lua5.3 linux/tests/page_width_test.lua
run "lua:MIDI MAP page (rows and wording, views, preset row, device list with the mio, visible learn state, every handler redraws, SYSTEM list below THEME, every row at long values fits the screen)" env FONT_WIDTHS="$T/font_widths_liquid.txt" NORNS_PLATFORM=linux lua5.3 linux/tests/midimap_page_test.lua
run "lua:MIDI MAP page on the Mac (P2j: the old page is kept as core/menu/midimap_legacy.lua, nothing changes on the Mac)" env NORNS_PLATFORM=macos lua5.3 linux/tests/midimap_legacy_page_test.lua
run "lua:MIDI MAP top DEVICE and CHANNEL rows for all mappings (M32: a control, an arc encoder and every kind of action ignore another device or channel; own device or channel wins; GLOBAL and ANY; an old midimap.conf unchanged; saved in midimap.conf; presets leave it alone and carry no device; overlap)" env NORNS_PLATFORM=linux lua5.3 linux/tests/midimap_global_test.lua
run "windows:MIDI MAP top DEVICE and CHANNEL rows on Windows (M32: the same, with the Windows device names)" env NORNS_PLATFORM=windows lua5.3 linux/tests/midimap_global_test.lua
run "lua:menu number formats and handler errors (sizes with fractions, an error in a key or encoder handler is logged, shown and the page redrawn on the desktop, left alone on the device)" env NORNS_PLATFORM=linux lua5.3 linux/tests/menu_format_test.lua
run "lua:LEARN cancel by Esc (P2j: Esc cancels a pick, a listen and a confirm, is K2 again afterwards)" env NORNS_PLATFORM=linux NORNS_HARDWARE_KEYS=1 lua5.3 linux/tests/learn_cancel_key_test.lua
run "lua:arc keys through the real keyboard module (16 ticks, Shift 4, repeat, release nothing, inactive in menu or text entry or with a script reading keys, other keys untouched)" env NORNS_PLATFORM=linux NORNS_HARDWARE_KEYS=1 lua5.3 linux/tests/arc_keys_test.lua
SKM=matron/src/platform/macos; LNM=matron/src/platform/linux
cc -std=gnu11 -Wall -Wextra -DNORNS_LINUX_DESKTOP -DHAVE_VARIANT -I $SKM -I $LNM $(pkg-config --cflags cairo freetype2) linux/tests/midimap_hit_test.c $SKM/device_skin.c $LNM/box_style.c $LNM/toast_fit.c $LNM/box_palette.c -o "$T/mmhit" $(pkg-config --libs cairo freetype2) -lm 2> "$T/mmhit.err" || cat "$T/mmhit.err"
run "c:MIDI MAP hit test (K1-K3 and E1-E3 are hit alike in every style and pixel look, row shown or hidden, muted or not, three sizes)" "$T/mmhit"
cc -std=gnu11 -Wall -Wextra -I matron/src/platform/linux linux/tests/extras_layout_test.c matron/src/platform/linux/extras_layout.c -lm -o "$T/xlt" 2> "$T/xlt.err" || cat "$T/xlt.err"
run "c:extras layout (the grid, arc and keys windows go round the norns window, which is never moved or resized; on screen, clear of it and of each other, three screens, no room, an offset display)" "$T/xlt"
cc -std=gnu11 -Wall -Wextra -I matron/src/platform/linux linux/tests/pane_pos_test.c matron/src/platform/linux/pane_pos.c -o "$T/ppt" 2> "$T/ppt.err" || cat "$T/ppt.err"
run "c:M66 saved window places (a place that no screen shows moves back onto a screen, a visible one stays, a second monitor that is gone, bigger than the screen)" "$T/ppt"
cc -std=gnu11 -Wall -Wextra -I matron/src/platform/linux $(pkg-config --cflags sdl2) linux/tests/arc_keys_c_test.c matron/src/platform/linux/arc_keys.c -o "$T/akc" 2> "$T/akc.err" || cat "$T/akc.err"
cc -std=gnu11 -Wall -Wextra -I matron/src/platform/linux linux/tests/arc_input_test.c -o "$T/aic" -lm 2> "$T/aic.err" || cat "$T/aic.err"
run "c:virtual arc mouse numbers (up and down drag: 12 ticks a unit, a lap in 85, Shift, Ctrl, outside the window; wheel notch 2 ticks, a full turn of the pointer 256 ticks, Shift a quarter, Super four times, flipped wheel, the angle past the edge, fractions carried, the sum exact; same code on Linux and Windows)" "$T/aic"
cc -std=gnu11 -Wall -Wextra -I matron/src/platform/linux linux/tests/arc_trail_test.c -o "$T/atr" -lm 2> "$T/atr.err" || cat "$T/atr.err"
run "c:virtual arc TRAIL (M58: exponential decay on a fixed 200 Hz clock, release speed from the last 70 ms, no overshoot, fractions carried, ends under the threshold, each wheel alone, stop on press, a new drag takes over)" "$T/atr"
run "lua:arc GAIN scale and TRAIL setting (M58: 16 is the old 1, 64 the old 64, 1 to 15 finer by 0.8, saved values converted once, fractions carried, ARC TRAIL saved and pushed)" env NORNS_PLATFORM=linux lua5.3 linux/tests/arc_gain_test.lua
run "lua:arc settings live and the Push 2 touch (M60: a saved ARC TRAIL, ARC DRAG or accel reaches the window at once, the touch notes 0 to 7 of CC 71 to 78 hold and let go of A1 to A4 on the row's device and channel, nothing for other rows)" env NORNS_PLATFORM=linux lua5.3 linux/tests/arc_touch_test.lua
run "lua:ARC KEY (M62: the row, its learn, a CC above 0 or a note on is key 1 of the arc, HOLD and LATCH, device and channel rules, let go when the mapping goes, saved in midimap.conf and in preset files, no built-in default)" env NORNS_PLATFORM=linux lua5.3 linux/tests/arc_key_test.lua
cc -std=gnu11 -Wall -Wextra -I matron/src/platform/linux $(pkg-config --cflags cairo) linux/tests/varc_flat_test.c matron/src/platform/linux/varc_flat.c -o "$T/vft" $(pkg-config --libs cairo) -lm 2> "$T/vft.err" || cat "$T/vft.err"
run "c:flat virtual arc window (M59: the proportions, ring numbers and led 0 in all four rotations, hit tests of rings, key button and ROT, the key button beside ring 1 at every angle with equal gaps (M60), the saved rotation, the colours, an unlit led faint and a full one the lit colour)" "$T/vft"
cc -std=gnu11 -Wall -Wextra -I matron/src/platform/linux linux/tests/arc_button_test.c -o "$T/abt" 2> "$T/abt.err" || cat "$T/abt.err"
run "c:arc key button (M59: momentary with the left button, the right click latches and the next lets go, one down and one up for the program, shared with ring 1's push, other rings apart)" "$T/abt"
run "lua:SYSTEM > LOOK GRID LEDS, GRID, ARC LEDS and ARC (M59, M66: rows at the top of THEME, presets carry them, RESET WINDOWS; E3 nudge saved at once and the arc window told, K3 picker live and keep or give back, Ctrl step, hint, copy and paste, ui.conf keys, damaged values)" env NORNS_PLATFORM=linux lua5.3 linux/tests/look_colours_test.lua
run "lua:the four look colours on Windows (the same)" env NORNS_PLATFORM=windows lua5.3 linux/tests/look_colours_test.lua
run "lua:no grid or arc colour rows on the Mac (the SCREEN page and ui.conf as they were)" env NORNS_PLATFORM=macos lua5.3 linux/tests/look_colours_test.lua
cc -std=gnu11 -Wall -Wextra -DNORNS_LINUX_DESKTOP $(pkg-config --cflags cairo freetype2) -I matron/src/platform/common -I $LNM -I $SKM linux/tests/pin_state_test.c $LNM/window_actions.c -o "$T/pst" 2> "$T/pst.err" || cat "$T/pst.err"
run "c:PIN (always on top): starts off, one toggle for every window, a window opened later or again gets the state, off for all; the action is pin on Linux as on Windows" "$T/pst"
cc -std=gnu11 -Wall -Wextra -DNORNS_LINUX_DESKTOP -DNORNS_WINDOWS $(pkg-config --cflags cairo freetype2) -I matron/src/platform/common -I $LNM -I $SKM linux/tests/pin_state_test.c $LNM/window_actions.c -o "$T/pstw" 2> "$T/pstw.err" || cat "$T/pstw.err"
run "c:PIN on Windows: the action list has pin in the place of keys, 14 names, the neighbours did not move" "$T/pstw"
run "lua:PIN as a MIDI action on Windows (learned from a note with its port, one toggle per press, other port nothing, saved as act.pin, old act.keys lines read as pin)" env NORNS_PLATFORM=windows lua5.3 linux/tests/pin_action_test.lua
run "lua:PIN as a MIDI action on Linux (M25: the same as Windows; an old act.keys line is dropped with one log line, no pin mapping is made from it)" env NORNS_PLATFORM=linux lua5.3 linux/tests/pin_action_test.lua
run "lua:the Mac keeps the action keys (no pin)" env NORNS_PLATFORM=macos lua5.3 linux/tests/pin_action_test.lua
run "lua:built-in PUSH 2 preset (M26: the six controls, arcs A1-A4 and actions as verified, no UNVERIFIED, sens 5 on the current scale, midimap.conf and own presets untouched, old-name file ignored; Windows, Linux, Mac)" env NORNS_PLATFORM=linux lua5.3 linux/tests/midimap_push2_test.lua
run "lua:built-in PUSH 2 preset on Windows (the PIN action is kept)" env NORNS_PLATFORM=windows lua5.3 linux/tests/midimap_push2_test.lua
run "lua:built-in PUSH 2 preset on the Mac (no pin action, no log line about it)" env NORNS_PLATFORM=macos lua5.3 linux/tests/midimap_push2_test.lua
run "lua:PUSH 2 in the plug-in's norns (P2g: a new instance starts with PUSH 2 and the settings of the owner's file, the device is the host feed, a push 2 saved from the menu wins and is seen again, a CUSTOM mapping is left alone)" env NORNS_PLATFORM=windows VERDANDI_COMPANION_ACTIVE=1 lua5.3 linux/tests/midimap_push2_p2g_test.lua
run "lua:PUSH 2 in the Windows standalone (P2i: the preset picks the Push's (ALL PORTS) entry, never a numbered port such as Ableton Push 2 2, and ANY when no Push 2 is among the devices; the Linux standalone is unchanged)" env NORNS_PLATFORM=windows lua5.3 linux/tests/midimap_push2_p2g_test.lua
run "lua:PUSH 2 in the Linux standalone (P2i: unchanged, the devices stay as they were)" env NORNS_PLATFORM=linux lua5.3 linux/tests/midimap_push2_p2g_test.lua
run "lua:a lone relative encoder message (P2j: the steps a Push slow turn gives are the same however the messages are spread, one message at SENS 2 is a fifth of a step, at speed 1 every lone message is a step)" env NORNS_PLATFORM=windows lua5.3 linux/tests/push_slow_turn_test.lua
run "lua:MIDI MAP learn with every metro taken (M26: no error, time-outs, confirm and countdown work without a free metro, ticker restarts after a script change)" env NORNS_PLATFORM=linux lua5.3 linux/tests/midimap_metro_test.lua
run "lua:virtual arc as a script sees it (led, all, segment, relative levels, deltas and keys once each, wheel plus mapped encoder add up, a real arc next to it, remove and come back)" env NORNS_PLATFORM=linux lua5.3 linux/tests/arc_virtual_test.lua
run "lua:util.file_exists is true for a folder where io.open refuses one (Windows): a folder with and without a trailing slash, a file, a missing name, the unchanged Linux way; the old check fails for cheat codes 2's lib/nb/lib/" lua5.3 linux/tests/file_exists_dir_test.lua
run "lua:the native folder check of util.file_exists gets the real path (virtual /home/we translated; the first Windows CI run of the fix found it missing from the list)" lua5.3 linux/tests/file_exists_virtual_home_test.lua
run "lua:grid and arc removal without a port (a fifth grid, a callback that raises: the device always goes; the owner's grid.lua:205 error)" env NORNS_PLATFORM=linux lua5.3 linux/tests/grid_remove_test.lua
run "lua:script clear and load (two quick loads: the second reaches its engine; a failing step does not stop the clear; mod cleanup hooks once; the 15 s watchdog)" env NORNS_PLATFORM=linux lua5.3 linux/tests/script_clear_test.lua
run "lua:a script that wraps _norns.midi.event leaves nothing behind after a close (M51: no error per MIDI message, the handler is back, reopening does not stack wrappers, a failed load, a mod's handler kept; the Mac unchanged)" env NORNS_PLATFORM=linux lua5.3 linux/tests/midi_event_restore_test.lua
run "windows:a script that wraps _norns.midi.event leaves nothing behind after a close (M51, as on Linux)" env NORNS_PLATFORM=windows lua5.3 linux/tests/midi_event_restore_test.lua
run "mac:a script's wrapper of _norns.midi.event stays as upstream norns (M51: unchanged)" lua5.3 linux/tests/midi_event_restore_test.lua
hello_pace_ok() { gcc -std=gnu11 -Wall -o "$T/hello_pace_test" linux/tests/hello_pace_test.c && "$T/hello_pace_test"; }
run "linux:start-up animation pace (M52: 60 ticks a second by real time whatever showing a frame costs, at most 3 ticks at once, a stall is not made up for, nothing due early)" hello_pace_ok
run "linux:start-up animation changed for the Linux desktop only (M52: hello.cc for Windows, Mac and the norns device is exactly what it was; the guard of the pacing)" bash linux/tests/hello_views_test.sh
run "linux:the real norns on Xvfb reports the start-up animation (M52: one hello: line with the cost of showing a frame; no faster than its pace)" bash linux/tests/hello_probe_test.sh
run "lua:the load watchdog's metro is given back when the load ends (M51: a script has the 30 metros of upstream norns, not 29; load_stop too)" env NORNS_PLATFORM=linux lua5.3 linux/tests/metro_watchdog_test.lua
run "windows:the load watchdog's metro is given back when the load ends (M51, as on Linux)" env NORNS_PLATFORM=windows lua5.3 linux/tests/metro_watchdog_test.lua
run "mac:no watchdog metro, the pool is as before (M51: unchanged)" lua5.3 linux/tests/metro_watchdog_test.lua
run "lua:a slot chosen on SYSTEM > DEVICES (grid, MIDI, arc, HID) is written to system.state at once and restored at the start (M51: no script load, sleep or restart needed)" env NORNS_PLATFORM=linux lua5.3 linux/tests/devices_slots_save_test.lua
run "windows:a slot chosen on SYSTEM > DEVICES is written to system.state at once and restored at the start (M51, as on Linux)" env NORNS_PLATFORM=windows lua5.3 linux/tests/devices_slots_save_test.lua
run "mac:a slot chosen on SYSTEM > DEVICES writes nothing at the choice (M51: as upstream)" env NORNS_PLATFORM=macos lua5.3 linux/tests/devices_slots_save_test.lua
cc -std=gnu11 -Wall -Wextra -g -O0 -I matron/src/platform/linux linux/tests/crash_symbols_test.c matron/src/platform/linux/crash_symbols.c -o "$T/cst" 2> "$T/cst.err" || cat "$T/cst.err"
cp "$T/cst" "$T/cst_stripped" 2> /dev/null && strip "$T/cst_stripped" 2> /dev/null
cc -std=gnu11 -Wall -Wextra -I matron/src/platform/linux linux/tests/toast_fit_test.c matron/src/platform/linux/toast_fit.c -o "$T/tft" -lm 2> "$T/tft.err" || cat "$T/tft.err"
run "c:toast lines (words whole, long words cut, at most three lines, an ellipsis, UTF-8, proportional fonts, a space smaller than a character)" "$T/tft"
cc -std=gnu11 -Wall -Wextra -DNORNS_LINUX_DESKTOP -I $SKM -I $LNM $(pkg-config --cflags cairo freetype2) linux/tests/toast_width_test.c $SKM/device_skin.c $LNM/box_style.c $LNM/box_palette.c $LNM/toast_fit.c $LNM/screen_toast.c -o "$T/twt" $(pkg-config --libs cairo freetype2) -lm 2> "$T/twt.err" || cat "$T/twt.err"
run "c:no toast leaves its border (31 messages, five styles, both pixel fonts, the screen window at five sizes)" env NORNS_TEST_TTF="$REPO/resources/norns.ttf" "$T/twt"
run "c:crash symbols (our static functions found by address in the program's own file, a stripped copy gives no names and no crash)" bash -c "\"$T/cst\" && \"$T/cst_stripped\" stripped"
run "c:arc keys of the arc window (eight keys and no others, 16 ticks, Shift 4, ramp only if asked, a key up is nothing)" "$T/akc"
cc -std=gnu11 -Wall -Wextra -DNORNS_LINUX_DESKTOP -I $SKM -I $LNM $(pkg-config --cflags cairo freetype2) linux/tests/window_actions_test.c $LNM/window_actions.c -o "$T/wat" 2> "$T/wat.err" || cat "$T/wat.err"
run "c:window actions (the 14 names are lua's, in order; each is a control of the window, fullscreen or screenshot; unknown, empty, wrong-case names find nothing; the messages)" "$T/wat" lua/core/midimap_settings.lua
D="$(mktemp -d)"
run "lua:mods (glob through the virtual home, the page, enable, restart, a failing mod)" env HOME="$D" NORNS_PLATFORM=linux lua5.3 linux/tests/mods_test.lua
run "tidy:flatten dry run (a nested home is reported and nothing is changed; --apply refuses without the typed line)" linux/tests/tidy_flatten_test.sh
run "sc:virtual home in sclang and scsynth (fake engine, control run and fixed run)" linux/tests/sc_virtual_home_test.sh
run "sc:dronecaster (real engine from a clone) finds its drones and makes signal headless" linux/tests/dronecaster_test.sh
run "sc:scan-sc-paths (scripts whose sc files name the virtual home)" linux/tests/scan_sc_paths_test.sh
run "sc:launcher's sclang_conf.yaml (both Linux folders, the switches, an older conf written again with .old kept)" linux/tests/sc_conf_test.sh
run "sc:SynthDef compatibility (mx_malone builds on 3.14, scoped by name, nothing leaks; 3.13.0 and 3.14.1)" linux/tests/sc_synthdef_compat_test.sh
run "sc:the real nb_mxsynths mod in a headless norns on 3.14.1 (mx_malone builds, all 11 voices exist, the mod's files unchanged)" linux/tests/nb_mxsynths_test.sh
run "box:frame time while resizing (dragged drawing under budget; final image equals a cold direct draw; aluminium, tinted, pixel)" linux/tests/box_frame_test.sh
run "box:C side (palette, pixel style, hidden row, fonts, sizes; the aluminium style byte for byte; the Mac build)" linux/tests/box_c_test.sh
run "shell:stderr of a command is not part of what a script reads (sidecar_shell, desktop vs device build)" linux/tests/sidecar_stderr_test.sh
run "shell:commands with the virtual home from scripts (os.capture, popen, execute, system_cmd, spaces, look-alikes, a download sequence, mx.samples)" linux/tests/script_shell_test.sh
run "shell:scan-shell-paths (scripts whose shell commands name a norns path)" linux/tests/scan_shell_paths_test.sh
run "package:recommends curl and unzip" linux/tests/package_recommends_test.sh
run "tidy:flatten apply and undo (refusals, backup, checks, rollback, interrupted run, nothing of dust lost)" linux/tests/tidy_flatten_apply_test.sh
run "tidy:disable and restore with a manifest, list, remove-older (and what it never touches), log rotation, caps, crash report pruning" linux/tests/tidy_test.sh
CUH="$(mktemp -d)"
run "lua:SYSTEM > CLEAN UP page (asks before any change, restore, the age row, nothing of yours touched)" env NORNS_HOME="$CUH" NORNS_TIDY="$REPO/linux/tidy.sh" lua5.3 linux/tests/cleanup_page_test.lua
run "lua:M53 FILES lag: REMOVE >N DAYS with the keyboard keys (a release is no step, a step does not rescan, one count 0.3 s after the last step, K3 has the fresh count, the timer stops with the page)" env NORNS_HOME="$(mktemp -d)" NORNS_TIDY="$REPO/linux/tidy.sh" NORNS_PLATFORM=linux lua5.3 linux/tests/cleanup_age_keys_test.lua
run "lua:M53 FILES lag on Windows (the same)" env NORNS_HOME="$(mktemp -d)" NORNS_TIDY="$REPO/linux/tidy.sh" NORNS_PLATFORM=windows lua5.3 linux/tests/cleanup_age_keys_test.lua
run "package:the .deb version is the Windows number and the commit count (newer than every earlier package, grows with every commit, no epoch)" linux/tests/package_version_test.sh
run "package:the maintainer scripts (a running Verdandi stops an install, an upgrade and a removal with a plain message; nothing in a home folder is written, moved or deleted, purge included)" linux/tests/deb_scripts_test.sh
run "package:the version line (BUILD.txt in the package, norns.sh gives it to the program as VERDANDI_BUILD and says it first; a checkout shows none)" linux/tests/build_line_test.sh
run "release:the Linux package is published to linux-latest (only adds or replaces its own files, read back, the 403 workaround, never a Windows release) with a stand-in for gh" linux/tests/linux_release_publish_test.sh
run "release:the workflow that builds and publishes the Linux package (tag or by hand only, timeouts, write permission only for the release job, nothing Windows)" linux/tests/linux_package_workflow_test.sh
run "package:build output: status reads only, clean and clean cache, the newest 2 .deb kept" linux/tests/package_out_test.sh
run "branding:display name Verdandi Linux (window title, menu entry, deb description, manual, README), internal names unchanged" linux/tests/display_name_test.sh
run "window:MANUAL button (opens the page, or a note when it is missing)" linux/tests/manual_button_test.sh
run "boot:script and library folders from chunk names (norns loads the script)" env NB_DIR="$NB_DIR" linux/tests/chunkname_test.sh "$T/chunk"

PROBE_LOG="$T/probe.log"
NORNS_HOME="$(mktemp -d)"
ln -s "$REPO" "$NORNS_HOME/norns"
mkdir -p "$NORNS_HOME/dust/code/probe"
cat > "$NORNS_HOME/dust/code/probe/probe.lua" <<'LUA'
engine.name = "PolyPerc"
function init() print("PROBE script init ok") end
function key(n, z) print("PROBE key", n, z) end
function enc(n, d) print("PROBE enc", n, d) end
LUA
NORNS_HOME="$NORNS_HOME" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_boot.lua" "$PROBE_LOG" > /dev/null 2>&1
boot_ok() {
    local bad=0
    chk() { grep -q "$2" "$PROBE_LOG" || { echo "missing: $1"; bad=1; }; }
    chk "matron reached post-startup" "running post-startup"
    chk "engines listed by sclang (crone ready)" "PROBE engines.5"
    chk "script init" "PROBE script init ok"
    chk "script loaded with its engine" "PROBE loaded.probe.PolyPerc"
    chk "key event" "PROBE key.2.1"
    chk "encoder event" "PROBE enc.1"
    return $bad
}
run "boot:headless (xvfb, jackd dummy, crone, sclang, script)" boot_ok

# MIDI clock and notes through JACK MIDI: a test client plays a 120 BPM "DAW" into Verdandi:midi_in
# (start, a note, song position 16 beats, stop, continue, start again); every transport event prints the beat.
if cc -std=gnu11 "$REPO/linux/tests/jack_midi_clock_test.c" -o "$T/jack_midi_clock_test" $(pkg-config --cflags --libs jack) -lm 2> /dev/null; then
    JH="$(mktemp -d)"
    ln -s "$REPO" "$JH/norns"
    JLOG="$T/jackmidi.log"
    JMT="$T/jack_midi_clock_test" NORNS_HOME="$JH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_jackmidi.lua" "$JLOG" > /dev/null 2>&1
    jackmidi_ok() {
        local bad=0
        chk() { grep -q "$2" "$JLOG" || { echo "missing: $1"; bad=1; }; }
        chk "the JACK MIDI device is a norns MIDI device" "PROBE jack midi found.true"
        chk "clock source midi" "PROBE source.midi"
        chk "note on through JACK MIDI" "PROBE jack note.note_on.60.100"
        chk "note off through JACK MIDI" "PROBE jack note.note_off.60.0"
        # the transport events in order: start (beat near 0), continue (beat past the song position), start again (near 0)
        local starts stop
        starts="$(grep "PROBE transport start" "$JLOG" | awk '{print $4}' | tr '\n' ' ')"
        stop="$(grep "PROBE transport stop" "$JLOG" | head -1)"
        set -- $starts
        [ "$#" = 3 ] || { echo "missing: three start events (start, continue, start), got: $starts"; bad=1; }
        awk -v a="${1:-99}" 'BEGIN { exit !(a < 1.5) }' || { echo "start 1 should be near beat 0: ${1:-none}"; bad=1; }
        awk -v a="${2:-0}" 'BEGIN { exit !(a > 15.5) }' || { echo "continue must not reset the beat (after SPP 16): ${2:-none}"; bad=1; }
        awk -v a="${3:-99}" 'BEGIN { exit !(a < 1.5) }' || { echo "start 2 should be near beat 0: ${3:-none}"; bad=1; }
        [ -n "$stop" ] || { echo "missing: a stop event"; bad=1; }
        awk -v b="$(echo "$stop" | awk '{print $4}')" -v t="$(echo "$stop" | awk '{print $5}')" \
            'BEGIN { exit !(b > 15.5 && t > 119 && t < 121) }' || { echo "stop: beat after SPP > 15.5 and tempo 120 +-1 (frame-accurate times), got: $stop"; bad=1; }
        # no transport line may show an infinite or undefined beat or tempo (ticks with equal arrival times)
        if grep "PROBE transport" "$JLOG" | grep -qiE "inf|nan"; then echo "a transport event with an infinite or undefined beat/tempo"; bad=1; fi
        return $bad
    }
    run "clock:midi clock, start, SPP, stop, continue and notes through JACK MIDI" jackmidi_ok
else
    skip "clock:jack midi (no jack headers)"
fi

# the virtual MIDI device sends through JACK MIDI (the port Verdandi:midi_out): a listening client gets every message a script sends to it (notes, cc, program change, pitch bend, pressure,
# sysex, start / continue / stop, song position, 24 clock ticks 20 ms apart, in order) and nothing else; a note sent while nobody listens is dropped, a client that is not connected gets nothing,
# norns does not mind; the device list says "virtual" (the old name is gone)
if cc -std=gnu11 "$REPO/linux/tests/jack_midi_out_test.c" -o "$T/jack_midi_out_test" $(pkg-config --cflags --libs jack) 2> /dev/null; then
    JH2="$(mktemp -d)"
    ln -s "$REPO" "$JH2/norns"
    OLOG="$T/jackmidiout.log"
    CAP="$T/jack_midi_out_test" NORNS_HOME="$JH2" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_jackmidi_out.lua" "$OLOG" > /dev/null 2>&1
    jackmidiout_ok() {
        local bad=0 cap="$JH2/probe.marks.cap"
        chk() { grep -aq "$2" "$OLOG" || { echo "missing: $1"; bad=1; }; }
        chk "the virtual device is vport 1" "PROBE virtual vport.1"
        chk "the device list says virtual" "PROBE device.virtual"
        grep -aq "PROBE device.Verdandi JACK in" "$OLOG" && { echo "the old device name Verdandi JACK in is still in the list"; bad=1; }
        chk "the probe finished (norns did not mind the sends without a listener)" "PROBE jackmidi out done"
        grep -aq "jack_midi_out_test: connected" "$cap" || { echo "Verdandi:midi_out does not exist or could not be linked"; bad=1; }
        local want got nclock
        want="$(awk -F'\t' '$1 == "PROBE sent" { print $2 }' "$OLOG" | tr -d '\r')"
        got="$(grep -a '^EV ' "$cap" | awk '{ s = ""; for (i = 3; i <= NF; i++) s = s (i > 3 ? " " : "") $i; if (s != "f8") print s }')"
        [ "$(echo "$want" | wc -l)" -ge 12 ] || { echo "the probe sent fewer messages than it should ($(echo "$want" | wc -l))"; bad=1; }
        [ "$want" = "$got" ] || { echo "what arrived is not what was sent, in order. sent: $(echo $want | tr '\n' '|') arrived: $(echo $got | tr '\n' '|')"; bad=1; }
        nclock="$(grep -ac '^EV [0-9.]* f8$' "$cap")"
        [ "$nclock" = 24 ] || { echo "24 clock ticks expected, got $nclock"; bad=1; }
        # the clock ticks keep their spacing (20 ms): the mean within 2 ms, every gap within 8 ms of it
        grep -a '^EV [0-9.]* f8$' "$cap" | awk '{ t[NR] = $2 } END { n = 0; for (i = 2; i <= NR; i++) { g[n++] = t[i] - t[i-1]; s += g[n-1] } m = s / n; ok = (m > 18 && m < 22); for (i = 0; i < n; i++) if (g[i] < m - 8 || g[i] > m + 8) ok = 0; printf "clock gap mean %.2f ms\n", m > "/dev/stderr"; exit !ok }' 2> "$T/jackmidiout.gaps" || { echo "the clock ticks lost their spacing: $(cat "$T/jackmidiout.gaps")"; bad=1; }
        # nothing is sent at the end: nothing arrived after the last message of the burst plus a margin, and no extra event at all
        [ "$(grep -ac '^EV ' "$cap")" = "$(( $(echo "$want" | wc -l) + 24 ))" ] || { echo "the number of events is not the number sent (an extra or a missing message): $(grep -ac '^EV ' "$cap")"; bad=1; }
        grep -aq "jack_midi_out_test: done" "$cap" || { echo "the capture client did not finish"; bad=1; }
        grep -aq "listening, not connected" "$JH2/probe.marks.nolink" && grep -aq "done 0 events" "$JH2/probe.marks.nolink" || { echo "a client that is not connected must get nothing"; bad=1; }
        return $bad
    }
    run "midi:the virtual MIDI device sends through JACK MIDI (Verdandi:midi_out: notes, cc, program change, pitch bend, pressure, sysex, transport, clock spacing; silence when nothing is sent)" jackmidiout_ok
else
    skip "midi:jack midi out (no jack headers)"
fi

# Cheat Codes 2 in the real norns (needs a clone of the script with its nb submodule: CC2_DIR, or the network): a pattern recording ends without "invalid paramset index: clock_midi_out",
# the script's own reads and sets of the bare clock_midi_out work, an error in a grid key handler is on the window. skipped when the script cannot be had
CCLOG="$T/cc2clock.log"
"$REPO/linux/tests/cc2_clock_test.sh" "$CCLOG" > /dev/null 2>&1
if [ $? -eq 2 ]; then
    skip "script:Cheat Codes 2 ends a pattern recording (no clone: set CC2_DIR or allow github.com)"
else
    cc2_ok() {
        local bad=0
        chk() { grep -aq "$2" "$CCLOG" || { echo "missing: $1"; bad=1; }; }
        chk "the script loaded" "PROBE cc2 loaded.true.true"
        chk "the recording ended without an error (the handler of the grid pattern key)" "PROBE handler.true"
        grep -aq "invalid paramset index" "$CCLOG" && { echo "invalid paramset index in the log"; bad=1; }
        chk "the redraw of the grid works afterwards" "PROBE redraw after.true"
        chk "the script's read of the bare id" "PROBE bare reads.3"
        chk "the script's set of the bare id switched the slot off" "PROBE slot 2 after.0.1"
        chk "a grid key error is not fatal" "PROBE grid key.true"
        chk "and is on the window" "PROBE note.ERROR grid key.*boom in a grid key"
        return $bad
    }
    run "script:Cheat Codes 2 ends a pattern recording (clock_midi_out compatible), a grid key error shows" cc2_ok
fi

# SYSTEM > AUDIO per audio server mode (own jackd, PipeWire, a server we do not own, the macOS default)
for mode in jackd pipewire jack default; do
    run "lua:audio page ($mode)" lua5.3 linux/tests/audio_page_test.lua "$([ $mode = default ] && echo "" || echo $mode)"
done
# the ALSA card list tool: builds, runs, every line is four TAB separated fields (a container has no cards)
audio_tool_ok() {
    cc -O2 -Wall linux/audio_devices.c -o "$T/audio_devices" $(pkg-config --cflags --libs alsa) || return 1
    "$T/audio_devices" | awk -F'\t' 'NF != 4 { bad = 1 } END { exit bad }'
}
run "c:audio_devices (ALSA card list)" audio_tool_ok

# SYSTEM > AUDIO apply on our own jackd: norns restarts (the sidecar runs the restart action without sudo/systemd)
# and norns.sh restarts jackd with the new rate and period from audio.conf
RH="$(mktemp -d)"
ln -s "$REPO" "$RH/norns"
NORNS_HOME="$RH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_audio_restart.lua" "$T/audio-restart.log" > /dev/null 2>&1
audio_restart_ok() {
    local bad=0
    [ "$(cat "$RH/probe.marks.rate_before" 2> /dev/null)" = 48000 ] || { echo "rate before: not 48000"; bad=1; }
    [ "$(cat "$RH/probe.marks.rate_after" 2> /dev/null)" = 44100 ] || { echo "rate after the restart: not 44100 ($(cat "$RH/probe.marks.rate_after" 2> /dev/null))"; bad=1; }
    [ "$(cat "$RH/probe.marks.buf_after" 2> /dev/null)" = 256 ] || { echo "buffer after the restart: not 256"; bad=1; }
    [ "$(cat "$RH/probe.marks.crone" 2> /dev/null || echo 0)" -gt 0 ] || { echo "crone is not back"; bad=1; }
    grep -q "restarting audio" "$T/audio-restart.log" || { echo "norns.sh did not restart audio"; bad=1; }
    return $bad
}
run "audio:apply on our own jackd restarts it with the new settings" audio_restart_ok

# crone picks the sound card on a desktop: audio ports of one physical client (a physical MIDI port beside
# them is not taken), by name prefix if given; no physical ports: norns boots unconnected with a warning
run "audio:launcher decisions (stub pw-cli, pw-jack, wpctl)" "$REPO/linux/tests/launcher_test.sh"
connected() { # file port peer: is peer listed under port in jack_lsp -c output
    awk -v port="$2" -v peer="$3" '/^[^ \t]/ { cur = $0; next } { sub(/^[ \t]+/, ""); if (cur == port && $0 == peer) found = 1 } END { exit !found }' "$1"
}
if command -v jackd > /dev/null; then
    ALOG="$T/audio-two.log"
    "$REPO/linux/tests/audio_ports_test.sh" two-cards "$ALOG" > /dev/null 2>&1
    audio_two_ok() {
        local bad=0
        grep -q "PROBE audio in.Fake Card A" "$ALOG" || { echo "missing: input from the first card"; bad=1; }
        grep -q "PROBE audio out.Fake Card B" "$ALOG" || { echo "missing: output to the card named by NORNS_OUT_PORTS"; bad=1; }
        grep -q "PROBE audio warning.$" "$ALOG" || { echo "a warning where none is due"; bad=1; }
        connected "$ALOG.conn" "Fake Card A:capture_FL" "crone:input_1" || { echo "input 1 not from Fake Card A:capture_FL"; bad=1; }
        connected "$ALOG.conn" "Fake Card A:capture_FR" "crone:input_2" || { echo "input 2 not from Fake Card A:capture_FR"; bad=1; }
        connected "$ALOG.conn" "crone:output_1" "Fake Card B:playback_FL" || { echo "output 1 not to Fake Card B:playback_FL"; bad=1; }
        connected "$ALOG.conn" "crone:output_2" "Fake Card B:playback_FR" || { echo "output 2 not to Fake Card B:playback_FR"; bad=1; }
        connected "$ALOG.conn" "crone:output_1" "Fake Card A:playback_FL" && { echo "output also on the other card"; bad=1; }
        awk '/^[^ \t]/ { midi = ($0 ~ /midi_/); next } midi { found = 1 } END { exit !found }' "$ALOG.conn" && { echo "a MIDI port got connected"; bad=1; }
        return $bad
    }
    run "audio:crone picks one card by prefix, ignores physical MIDI ports" audio_two_ok
    NLOG="$T/audio-none.log"
    "$REPO/linux/tests/audio_ports_test.sh" none "$NLOG" > /dev/null 2>&1
    audio_none_ok() {
        local bad=0
        grep -q "PROBE audio done" "$NLOG" || { echo "norns did not boot without sound card ports"; bad=1; }
        grep -q "PROBE audio warning.no sound card input ports" "$NLOG" || { echo "missing: the input warning"; bad=1; }
        grep -q "no sound card output ports" "$NLOG" || { echo "missing: the output warning"; bad=1; }
        grep -q "cannot start audio" "$NLOG" && { echo "crone still refuses to start"; bad=1; }
        return $bad
    }
    run "audio:no physical ports: boots unconnected with a warning" audio_none_ok
else
    skip "audio: no jackd"
fi

# metros are threads: with a lot of static TLS (a desktop with GPU drivers: simulated by LD_PRELOAD) a 16 KiB stack
# cannot be created and the metro never ticked; a script metro must tick and nothing may print "pthread_create"
if cc -shared -fPIC -o "$T/tls_pressure.so" linux/tests/tls_pressure.c 2> /dev/null; then
    MH="$(mktemp -d)"
    ln -s "$REPO" "$MH/norns"
    MLOG="$T/metro.log"
    LD_PRELOAD="$T/tls_pressure.so" NORNS_HOME="$MH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_metro.lua" "$MLOG" > /dev/null 2>&1
    metro_ok() {
        local bad=0
        grep -aq "PROBE metro ticks.20" "$MLOG" || { echo "the script metro did not tick 20 times: $(grep -a 'PROBE metro ticks' "$MLOG")"; bad=1; }
        grep -aq "pthread_create" "$MLOG" && { echo "a metro thread could not be created ($(grep -ac pthread_create "$MLOG") messages)"; bad=1; }
        grep -aq "PROBE metro done" "$MLOG" || { echo "probe did not finish"; bad=1; }
        return $bad
    }
    run "metro:a script metro ticks under TLS pressure (24 KB static TLS)" metro_ok
fi

# MIC / SYS / APP / OFF / sink monitor by port flags and names (fake card, fake application streams "Vivaldi",
# "Vivaldi-73", "mpv", a late "Late App"): what feeds crone:input_1/2 in each state
peers() { # file port: what jack_lsp -c lists under port, one per line
    awk -v port="$2" '/^[^ \t]/ { cur = $0; next } cur == port { sub(/^[ \t]+/, ""); print }' "$1"
}
if command -v jackd > /dev/null; then
    ILOG="$T/input.log"
    "$REPO/linux/tests/input_test.sh" "$ILOG" > /dev/null 2>&1
    input_ok() {
        local bad=0 st
        want() { # state port expected-peer: present
            peers "$ILOG.$1" "$2" | grep -qx "$3" || { echo "$1: $2 is not fed by $3"; bad=1; }
        }
        not() { # state port peer: absent
            peers "$ILOG.$1" "$2" | grep -qx "$3" && { echo "$1: $2 is fed by $3, it must not be"; bad=1; }
        }
        only() { # state port count: how many peers
            [ "$(peers "$ILOG.$1" "$2" | wc -l)" = "$3" ] || { echo "$1: $2 has $(peers "$ILOG.$1" "$2" | wc -l) peers, want $3"; bad=1; }
        }
        grep -q "." "$ILOG.start" || { echo "no dump of the start state"; bad=1; }
        # (the start state is crone's own default: the card)
        want start crone:input_1 "Built-in Audio Analog Stereo:capture_FL"
        only off crone:input_1 0
        only off crone:input_2 0
        want mic crone:input_1 "Built-in Audio Analog Stereo:capture_FL"
        want mic crone:input_2 "Built-in Audio Analog Stereo:capture_FR"
        only mic crone:input_1 1
        for st in system system_late; do
            want $st crone:input_1 "Vivaldi:output_FL"
            want $st crone:input_2 "Vivaldi:output_FR"
            want $st crone:input_1 "Vivaldi-73:output_FL"
            want $st crone:input_1 "mpv:output_FL"
            not $st crone:input_1 "Built-in Audio Analog Stereo:capture_FL"
            not $st crone:input_1 "Built-in Audio Analog Stereo:monitor_FL"
            # Reaper's microphone capture stream is not an application
            not $st crone:input_1 "PipeWire ALSA [reaper]/ALSA Capture [reaper]:monitor_FL"
            not $st crone:input_2 "PipeWire ALSA [reaper]/ALSA Capture [reaper]:monitor_FR"
        done
        not app crone:input_1 "PipeWire ALSA [reaper]/ALSA Capture [reaper]:monitor_FL"
        want system_late crone:input_1 "Late App:output_FL"
        not system crone:input_1 "Late App:output_FL"
        want app crone:input_1 "Vivaldi:output_FL"
        want app crone:input_2 "Vivaldi-73:output_FR"
        not app crone:input_1 "mpv:output_FL"
        not app crone:input_1 "Late App:output_FL"
        want monitor crone:input_1 "Built-in Audio Analog Stereo:monitor_FL"
        want monitor crone:input_2 "Built-in Audio Analog Stereo:monitor_FR"
        only monitor crone:input_1 1
        want mic_again crone:input_1 "Built-in Audio Analog Stereo:capture_FL"
        only mic_again crone:input_1 1
        grep -q "PROBE apps.*Vivaldi" "$ILOG" || { echo "app list lacks Vivaldi"; bad=1; }
        grep -q "PROBE apps.*Vivaldi-73" "$ILOG" && { echo "app list shows the stream suffix"; bad=1; }
        grep -q "PROBE apps.*crone" "$ILOG" && { echo "app list shows norns itself"; bad=1; }
        grep -q "PROBE apps.*\(Capture\|reaper\)" "$ILOG" && { echo "app list shows a capture stream"; bad=1; }
        grep -q "PROBE input done" "$ILOG" || { echo "probe did not finish"; bad=1; }
        return $bad
    }
    run "input:MIC, SYS (all apps but norns), APP, sink monitor, OFF by port flags and names" input_ok
fi

# the internal clock at 120 BPM must run at 2 beats per second while the input is SYS in a graph with several clients.
# (the PipeWire flavor with WirePlumber is the bug of docs/port/KNOWN-ISSUES.md item 6, fixed in jack_client.cpp)
clock_rate_ok() { # log: RATE within 5% of 2.0
    awk '/^RATE/ { exit !($2 > 1.9 && $2 < 2.1) }' "$1.rate" || { echo "internal clock: $(cat "$1.rate" 2> /dev/null), want about 2.000 beats/s"; return 1; }
}
if command -v jackd > /dev/null; then
    CLOG="$T/clockrate-jackd.log"
    "$REPO/linux/tests/clock_rate_test.sh" jackd "$CLOG" > /dev/null 2>&1
    run "clock:internal clock 2 beats per second with SYS input in a busy jackd graph" clock_rate_ok "$CLOG"
fi
if command -v pipewire > /dev/null && command -v wireplumber > /dev/null && command -v pw-jack > /dev/null &&
    command -v dbus-run-session > /dev/null; then
    CLOGP="$T/clockrate-pipewire.log"
    "$REPO/linux/tests/clock_rate_test.sh" pipewire "$CLOGP" > /dev/null 2>&1
    run "clock:internal clock 2 beats per second with SYS input under PipeWire + WirePlumber" clock_rate_ok "$CLOGP"
else
    skip "clock: PipeWire flavor (needs pipewire, wireplumber, pw-jack, dbus-run-session)"
fi

# another process on the grid's serial port (serialosc-device): the check, from process lists given as data, and against fake
# processes with serialosc's command lines (no root, no real serialosc)
serialosc_unit_ok() {
    g++ -std=c++14 -I third-party/doctest -I matron/src linux/tests/serialosc_conflict_test.cpp -o "$T/serialosc_conflict_test" || return 1
    "$T/serialosc_conflict_test"
}
run "serialosc:conflict logic (process lists as data)" serialosc_unit_ok
dedupe_unit_ok() {
    g++ -std=c++14 -I third-party/doctest -I matron/src linux/tests/device_dedupe_test.cpp -o "$T/device_dedupe_test" || return 1
    "$T/device_dedupe_test"
}
run "devices:only a udev add is a new device, a node already listed is not added again (the same grid twice)" dedupe_unit_ok
run "lua:SYSTEM > DEVICES with serialosc (a SERIALOSC entry while the note is on, the guide in short lines, a question before it stops anything, a refusal shows the command)" env NORNS_PLATFORM=linux lua5.3 linux/tests/devices_serialosc_test.lua
mkdir -p "$T/stubsc"
printf '#!/bin/sh\necho "$@" >> "$STUB_LOG"\n[ "$STUB_RC" = 0 ] && exit 0 || exit 1\n' > "$T/stubsc/systemctl"
chmod +x "$T/stubsc/systemctl"
run "lua:stopping serialosc without a terminal (systemctl --no-ask-password stop, a stub: success and refusal)" bash -c "STUB_RC=0 STUB_LOG=$T/stub1.log PATH=$T/stubsc:\$PATH NORNS_PLATFORM=linux lua5.3 linux/tests/serialosc_stop_test.lua yes && STUB_RC=1 STUB_LOG=$T/stub2.log PATH=$T/stubsc:\$PATH NORNS_PLATFORM=linux lua5.3 linux/tests/serialosc_stop_test.lua no"
if command -v jackd > /dev/null; then
    SLOG="$T/serialosc.log"
    "$REPO/linux/tests/serialosc_test.sh" "$SLOG" > /dev/null 2>&1
    serialosc_ok() {
        local bad=0
        grep -aq "PROBE check without a device process.GRID: serialosc has this grid" "$SLOG" || { echo "serialoscd and the detector with a grid that norns has open were not reported"; bad=1; }
        grep -aq "PROBE note 1.nil" "$SLOG" || { echo "a note without a grid and without serialosc"; bad=1; }
        grep -aq "PROBE text 2.*serialosc has this grid" "$SLOG" || { echo "the conflict was not found: $(grep -a 'PROBE text 2' "$SLOG")"; bad=1; }
        grep -aq "PROBE note 2.*serialosc has this grid" "$SLOG" || { echo "no note on the device window: $(grep -a 'PROBE note 2' "$SLOG")"; bad=1; }
        [ "$(grep -ac "serialosc: .*sudo systemctl stop serialosc.service" "$SLOG")" = 1 ] || { echo "the log line must appear exactly once, found $(grep -ac "serialosc: .*sudo systemctl stop serialosc.service" "$SLOG")"; bad=1; }
        grep -aq "sudo systemctl start serialosc.service" "$SLOG" || { echo "the log line lacks the start command"; bad=1; }
        grep -aq "PROBE note 3.GRID: serialosc has this grid" "$SLOG" || { echo "the note went when only serialosc-device ended (serialoscd still runs)"; bad=1; }
        grep -aq "PROBE text 4.nil" "$SLOG" || { echo "the note is still reported after serialosc ended"; bad=1; }
        grep -aq "PROBE note 4.nil" "$SLOG" || { echo "the note stayed after serialosc was gone"; bad=1; }
        return $bad
    }
    run "serialosc:fake serialosc-device on the grid: one log line, a note, gone when it goes" serialosc_ok
    SLOG2="$T/serialosc-off.log"
    "$REPO/linux/tests/serialosc_test.sh" "$SLOG2" disabled > /dev/null 2>&1
    serialosc_off_ok() {
        grep -aq "PROBE note 2.nil" "$SLOG2" && ! grep -aq "sudo systemctl stop serialosc.service" "$SLOG2" || { echo "reported although NORNS_SERIALOSC_CHECK=0"; return 1; }
    }
    run "serialosc:NORNS_SERIALOSC_CHECK=0 turns the check off" serialosc_off_ok
    SLOG3="$T/serialosc-unopened.log"
    "$REPO/linux/tests/serialosc_test.sh" "$SLOG3" unopened > /dev/null 2>&1
    serialosc_unopened_ok() {
        local bad=0
        grep -aq "PROBE note 0.nil" "$SLOG3" || { echo "a note before serialosc ran"; bad=1; }
        grep -aq "PROBE note serialosc without a grid.nil" "$SLOG3" || { echo "a note for serialosc without any grid"; bad=1; }
        grep -aq "PROBE note 1.GRID: serialosc has this grid" "$SLOG3" || { echo "no note for serialosc-device processes that norns never opened: $(grep -a 'PROBE note 1' "$SLOG3")"; bad=1; }
        grep -aq "Stop it: sudo systemctl stop serialosc.service" "$SLOG3" || { echo "the note has no guide"; bad=1; }
        grep -aq "PROBE note 2.nil" "$SLOG3" || { echo "the note stayed after the serialosc-device processes ended (serialoscd and the detector still run, no grid is plugged in): $(grep -a -A1 'PROBE note 2' "$SLOG3")"; bad=1; }
        grep -aq "PROBE note 3.GRID: serialosc has this grid" "$SLOG3" || { echo "no note from the active unit and a plugged-in grid: $(grep -a 'PROBE note 3' "$SLOG3")"; bad=1; }
        grep -aq "PROBE note 4.nil" "$SLOG3" || { echo "the note stayed after the unit stopped"; bad=1; }
        [ "$(grep -ac "serialosc: .*sudo systemctl stop serialosc.service" "$SLOG3")" -le 2 ] || { echo "more than one log line per episode"; bad=1; }
        return $bad
    }
    run "serialosc:serialosc holds grids that norns never opened: the note shows, from the processes and from the unit, and goes by itself" serialosc_unopened_ok
fi

# SuperCollider plug-ins built for another machine than this one (a script's installer fetched a Raspberry Pi bundle: scsynth stops at the first
# bad file and SuperCollider does not start): the ELF header logic on fake headers, the scanner on a fake extension folder, and the note
# on the device window. report only: nothing is moved
plugin_unit_ok() {
    g++ -std=c++14 -I third-party/doctest -I matron/src linux/tests/plugin_arch_test.cpp -o "$T/plugin_arch_test" || return 1
    "$T/plugin_arch_test"
}
run "plugins:ELF header logic (fake headers as data)" plugin_unit_ok
plugin_check_ok() {
    local out
    out="$("$REPO/linux/tests/plugin_check_test.sh")" || { echo "$out" | grep FAIL; return 1; }
}
run "plugins:scanner on a fake extension folder (nothing is moved)" plugin_check_ok
# mi-UGens (docs/port/mi-ugens.md): the seed script, the stamp, the detection the catalog scripts use, the class check on real sclang logs, the info
run "mi-UGens:seed, stamp, update, left-alone cases, catalog detection" linux/tests/mi_seed_test.sh
run "mi-UGens:info from the stamp (CLEAN UP and manual)" env NORNS_PLATFORM=linux lua5.3 linux/tests/mi_info_test.lua
run "mi-UGens:missing-class and duplicate-class check on real sclang logs" env NORNS_PLATFORM=linux lua5.3 linux/tests/sc_class_check_test.lua
if command -v jackd > /dev/null; then
    run "launcher:logs, crash and cache folders in the home, the last runs of every log kept, no loose logs or hidden cache" linux/tests/launcher_logs_test.sh
    PLOG="$T/plugin-note.log"
    "$REPO/linux/tests/plugin_note_test.sh" "$PLOG" > /dev/null 2>&1
    plugin_note_ok() {
        local bad=0
        [ "$(grep -ac "^norns.sh: SuperCollider plug-in in .*/fake/ignore: Fake_scsynth.so (32-bit ARM); this machine is" "$PLOG")" = 1 ] || { echo "the log line must appear exactly once"; bad=1; }
        grep -aq "PROBE plugin note 1.PLUGINS: wrong-architecture plug-in, see SYSTEM > CLEAN UP" "$PLOG" || { echo "no note on the device window"; bad=1; }
        grep -aq "PROBE plugin note 2.nil" "$PLOG" || { echo "the note stayed after the file was moved away"; bad=1; }
        return $bad
    }
    run "plugins:norns.sh reports before sclang starts, note on the device window, gone when moved" plugin_note_ok
    PLOG2="$T/plugin-note-off.log"
    "$REPO/linux/tests/plugin_note_test.sh" "$PLOG2" disabled > /dev/null 2>&1
    plugin_off_ok() {
        grep -aq "PROBE plugin note 1.nil" "$PLOG2" && ! grep -aq "SuperCollider plug-in" "$PLOG2" || { echo "reported although NORNS_PLUGIN_CHECK=0"; return 1; }
    }
    run "plugins:NORNS_PLUGIN_CHECK=0 turns the check off" plugin_off_ok
fi

if command -v jackd > /dev/null; then
    CLOG="$T/class-note.log"
    "$REPO/linux/tests/class_note_test.sh" "$CLOG" > /dev/null 2>&1
    class_note_ok() {
        local bad=0
        grep -aq "PROBE class note 0.nil" "$CLOG" || { echo "a note before any finding"; bad=1; }
        grep -aq "PROBE class note 1.SUPERCOLLIDER: class problem, see SYSTEM > CLEAN UP" "$CLOG" || { echo "no note on the device window"; bad=1; }
        [ "$(grep -ac "^SuperCollider found classes twice (MiBeads" "$CLOG")" = 1 ] || { echo "the log line must appear exactly once"; bad=1; }
        grep -aq "PROBE class note 2.nil" "$CLOG" || { echo "the note stayed after a clean log"; bad=1; }
        return $bad
    }
    run "mi-UGens:class check note on the device window appears for a duplicate class and clears with a clean log" class_note_ok
fi
# self-healing for a foreign Raspberry Pi mi-UGens pack (docs/port/mi-ugens.md, KNOWN-ISSUES 37): the scanner on fake extension folders, the launcher step
# (moved aside only with the own pack intact, manifest, note, restore, idempotent, off), the note and the CLEAN UP line for a download while norns runs
mi_foreign_ok() {
    g++ -std=c++14 -I third-party/doctest -I matron/src -I matron/src/platform/linux linux/tests/mi_foreign_test.cpp matron/src/platform/linux/mi_foreign_note.cc -o "$T/mi_foreign_test" || return 1
    "$T/mi_foreign_test"
}
run "mi-UGens:foreign Raspberry Pi pack scanner (folder or files, Mi classes, the dust code folder, x86-64 copy, baseline for a download while norns runs)" mi_foreign_ok
run "mi-UGens:heal at start (own pack intact: moved aside with a manifest line and a note; missing or changed: nothing; x86-64 copy; off; restore; idempotent)" linux/tests/mi_heal_test.sh
if command -v jackd > /dev/null; then
    MHPACK="${NORNS_MI_TEST_PACK:-$REPO/build/package/cache/mi-ugens-pack/mi-UGens}"
    if [ -f "$MHPACK/.verdandi-stamp" ] && [ -x "$REPO/build/linux/mi_heal" ]; then
        MHLOG="$T/mi-heal-boot.log"
        "$REPO/linux/tests/mi_heal_boot_test.sh" "$MHLOG" > /dev/null 2>&1
        mi_heal_boot_ok() {
            local bad=0 l
            for l in "PROBE start note.A script installed a Raspberry Pi plug-in (arm-pack). Moved aside; Verdandi's own x86-64 copy is in use." "PROBE start note file gone.true" "PROBE start moved.true" \
                "PROBE start runtime note.nil" "PROBE runtime note.A script downloaded Raspberry Pi mi-UGens. SYSTEM > CLEAN UP moves them aside, then restart norns." \
                "PROBE runtime still there.true" "PROBE cleanup row.true" "PROBE not moved before the confirmation.true" "PROBE moved after the confirmation.true" \
                "PROBE runtime note after.nil" "PROBE sclang errors: 0"; do
                grep -aq "$l" "$MHLOG" || { echo "missing: $l"; bad=1; }
            done
            [ "$(grep -ac "^norns.sh: plugin heal: moved 1 " "$MHLOG")" = 1 ] || { echo "the launcher line must appear exactly once"; bad=1; }
            [ "$(grep -ac "^plugin heal: A script installed a Raspberry Pi plug-in (arm-pack). Moved aside" "$MHLOG")" = 1 ] || { echo "the note is logged once"; bad=1; }
            return $bad
        }
        run "mi-UGens:headless boot with a Raspberry Pi download next to the own pack: moved before sclang, note once, a later download noticed and moved after the CLEAN UP confirmation" mi_heal_boot_ok
    else
        skip "mi-UGens:heal boot (needs build/package/cache/mi-ugens-pack from 'linux/package.sh mi' and build/linux/mi_heal from linux/build.sh)"
    fi
fi
# NamAmp (docs/port/namamp.md): the seed, the cmp / cp shims, the start-up heal of any wrong-architecture plug-in, the runtime scan, the plug-in itself rendered offline, and the real princeton
# script in a headless boot (needs a clone: NORNS_PRINCETON=<dir>; skipped otherwise)
run "namamp:seed, stamp, update by serial, left-alone cases, off switch" linux/tests/namamp_seed_test.sh
run "namamp:cmp and cp shims answer princeton's pair for our intact copy only; every other call is the real program" linux/tests/namamp_shim_test.sh
run "plugin heal:wrong-architecture plug-ins moved aside at the start (manifest, one line, one note, restore, replacement noted, outside the home never moved, off)" linux/tests/plugin_heal_test.sh
run "namamp:the plug-in rendered offline with the bundled scsynth (models, silence, missing file, gain argument and namamp_gain)" linux/tests/namamp_render_test.sh
if command -v jackd > /dev/null; then
    NBLOG="$T/namamp-boot.log"
    "$REPO/linux/tests/namamp_boot_test.sh" "$NBLOG" > "$T/namamp-boot.skip" 2>&1
    nb_rc=$?
    if [ $nb_rc -eq 77 ]; then
        echo "$(sed -n 's/^SKIP namamp_boot_test: /SKIP  namamp:princeton headless boot - /p' "$T/namamp-boot.skip" | head -1)"
    else
        namamp_boot_ok() {
            local bad=0 l
            for l in "PROBE start note.A script installed Raspberry Pi plug-ins (other-script, princeton). Moved aside" "PROBE nam status.ok" "PROBE nam files.2.true" "PROBE sclang elf errors: 0" "PROBE nam available: 1" \
                "PROBE manifest: 3" "PROBE moved other: yes" "PROBE runtime note.A script installed a Raspberry Pi plug-in (late-pack)" "PROBE cleanup row.true" "PROBE not moved before the confirmation.true" \
                "PROBE moved after the confirmation.true" "PROBE runtime note after.nil"; do
                grep -aq "$l" "$NBLOG" || { echo "missing: $l"; bad=1; }
            done
            [ "$(grep -ac "^norns.sh: plugin heal: moved 2 " "$NBLOG")" = 1 ] || { echo "the heal line must appear exactly once"; bad=1; }
            [ "$(grep -ac "^norns.sh: NamAmp: seeded " "$NBLOG")" = 1 ] || { echo "the seed line must appear exactly once"; bad=1; }
            grep -aq "^norns: NamAmp.so: Verdandi's own x86-64 copy is in use" "$NBLOG" || { echo "the shim did not answer the script's cmp"; bad=1; }
            [ "$(grep -a '^PROBE ext_after' "$NBLOG" | cut -d: -f2)" = "$(grep -a '^PROBE pack sha' "$NBLOG" | cut -d: -f2)" ] || { echo "the seeded copy changed while the script ran"; bad=1; }
            [ "$(grep -a '^PROBE script_after' "$NBLOG" | cut -d: -f2)" = "$(grep -a '^PROBE arm sha' "$NBLOG" | cut -d: -f2)" ] && [ "$(grep -a '^PROBE script_before' "$NBLOG" | cut -d: -f2)" = "$(grep -a '^PROBE script_after' "$NBLOG" | cut -d: -f2)" ] || { echo "the script's own file in dust/ changed"; bad=1; }
            local off on
            off="$(grep -a '^PROBE peak off' "$NBLOG" | sed 's/.*PEAK \([0-9.]*\).*/\1/')"; on="$(grep -a '^PROBE peak on' "$NBLOG" | sed 's/.*PEAK \([0-9.]*\).*/\1/')"
            awk -v a="$off" -v b="$on" 'BEGIN { exit !(a > 0.05 && b > 0.0005 && b < a * 0.8) }' || { echo "no NAM signal: peak off $off, on $on"; bad=1; }
            return $bad
        }
        run "namamp:princeton boots headless with the Raspberry Pi file in place: moved aside, our copy seeded, the script sees NAM installed, signal, a later wrong-architecture plug-in is noted and moved after the confirmation" namamp_boot_ok
    fi
fi

# a headless boot with the Emplaitress mod enabled and the shipped pack: seeded, found, no download. needs the built pack (linux/package.sh mi) and a clone of
# the mod (NORNS_EMPLAITRESS=<dir>); skipped otherwise. the second boot turns the seeding off and must see the download (the check that this can fail)
if command -v jackd > /dev/null; then
    MPACK="${NORNS_MI_TEST_PACK:-$REPO/build/package/cache/mi-ugens-pack/mi-UGens}"
    if [ -f "$MPACK/.verdandi-stamp" ] && [ -f "${NORNS_EMPLAITRESS:-/nonexistent}/lib/mod.lua" ]; then
        MLOG="$T/mi-boot.log"; MLOG2="$T/mi-boot-off.log"
        "$REPO/linux/tests/mi_boot_test.sh" "$MLOG" > /dev/null 2>&1
        "$REPO/linux/tests/mi_boot_test.sh" "$MLOG2" off > /dev/null 2>&1
        mi_boot_ok() {
            local bad=0
            grep -aq "^norns.sh: mi-UGens: seeded " "$MLOG" || { echo "the pack was not seeded"; bad=1; }
            grep -aq "emplaitress found mi ugens" "$MLOG" || { echo "the Emplaitress mod did not find the pack"; bad=1; }
            grep -aq "installing mi-UGens" "$MLOG" && { echo "the mod tried to install the pack"; bad=1; }
            grep -aq "^PROBE downloads: none" "$MLOG" || { echo "something was downloaded: $(grep -a 'PROBE downloads' "$MLOG")"; bad=1; }
            grep -aq "^PROBE sclang: 0$" "$MLOG" || { echo "sclang.log has a class or ELF error"; bad=1; }
            grep -aq "installing mi-UGens" "$MLOG2" && ! grep -aq "^PROBE downloads: none" "$MLOG2" || { echo "with the seeding off the mod must try to download (the harness cannot see downloads)"; bad=1; }
            return $bad
        }
        run "mi-UGens:Emplaitress enabled in a headless boot finds the shipped pack, no download happens" mi_boot_ok
    else
        skip "mi-UGens:Emplaitress headless boot (needs build/package/cache/mi-ugens-pack from 'linux/package.sh mi' and NORNS_EMPLAITRESS=<clone of the mod>)"
    fi
fi

# the script twins on Linux (docs/port/phase-m29.md): the PortedPlugins pack (AnalogChew, AnalogLoss, AnalogDegrade and the rest of the collection) and the TwinGrain that the script carries
run "twins:PortedPlugins seed (stamp, seed into an empty home, update by serial, a changed or foreign copy left alone, the Raspberry Pi download of twins moved aside, a working second copy left alone, off switches)" linux/tests/portedplugins_seed_test.sh
run "twins:TwinGrain: the copy the script's own installer would make is made before sclang starts (the installer's load test, a foreign TwinGrain left alone, the skip marker, an update, off switch)" linux/tests/twins_grain_test.sh
# the checkout build as complete as the package (docs/port/phase-m35.md): the mi-UGens pack built by linux/build.sh, and the message when a build tool is missing
run "build:the mi-UGens pack of a checkout (built by linux/build.sh from the pin, x86_64, stamped, up to date; seeded into an empty home; norns.sh finds it; the real sclang finds MiPlaits and MiRings and scsynth renders them; the control without the pack)" linux/tests/mi_checkout_test.sh
run "build:a missing build tool (cmake, ninja, compiler, go, git) is named with the exact 'sudo apt install ...' command, an optional part never stops the build, setup-deps.sh installs every package named" linux/tests/tools_hint_test.sh
run "twins:the PortedPlugins build step for a checkout (headers, pinned tag, 22 plug-ins, what twins needs, stamp, up to date, classes defined elsewhere taken out, no network is a warning)" linux/tests/portedplugins_build_test.sh
run "twins:the pack in an empty home with the real sclang and scsynth (every class found, no duplicate class, the three UGens render, the installer's two halves; the control without the pack)" linux/tests/portedplugins_boot_test.sh
run "twins:the check for the next twins change, on the pinned list (every library shipped; an invented library and a bundled file that is missing fail with a plain message)" linux/tests/twins_check_test.sh
run "twins:the check against the CURRENT twins (goes red when twins starts to need a library nobody ships)" linux/tests/twins_check_test.sh live
twins_boot_ok() { # the real twins on a real headless norns, and the control with seeding off (the owner's log)
    local L1="$T/twins-boot.log" L2="$T/twins-boot-off.log" bad=0 rc
    "$REPO/linux/tests/twins_boot_test.sh" "$L1"; rc=$?
    [ $rc = 77 ] && return 77
    "$REPO/linux/tests/twins_boot_test.sh" "$L2" off > /dev/null 2>&1
    grep -aq "^norns.sh: PortedPlugins: seeded " "$L1" || { echo "the pack was not seeded"; bad=1; }
    grep -aq "^norns.sh: twins: copied twins' own TwinGrain" "$L1" || { echo "the TwinGrain of the script was not copied"; bad=1; }
    grep -aq "^\[installer\] all libraries installed\." "$L1" || { echo "twins' installer does not say 'all libraries installed'"; bad=1; }
    if grep -aq "^\[installer\] missing" "$L1"; then echo "twins' installer says a library is missing: $(grep -a '^\[installer\] missing' "$L1" | head -2 | tr '\n' '|')"; bad=1; fi
    grep -aq "^PROBE engine	twins" "$L1" || { echo "the engine twins did not load: $(grep -a '^PROBE engine' "$L1" | head -2 | tr '\n' '|')"; bad=1; }
    # the condition of the engine's own `useTG`, asked of a real sclang in the same home (the engine's own line "twins: grains via TwinGrain" is only posted when the engine has built its SynthDefs: that never happened on the CI runner in two runs, the same runner where the script does not reach init in boot:... tests, so it is only reported)
    grep -aq "^PROBE useTG: true" "$L1" || { echo "the engine would not take TwinGrain: $(grep -a 'PROBE useTG' "$L1")"; bad=1; }
    grep -aq "^PROBE sclang problems: 0$" "$L1" || { echo "sclang.log has a duplicate class, an ELF or a 'not installed' line"; bad=1; }
    grep -aq "^PROBE downloads: none" "$L1" || { echo "something was downloaded: $(grep -a 'PROBE downloads' "$L1")"; bad=1; }
    if grep -aq "^\[installer\] missing AnalogChew (class file: NO, server plugin: NO)" "$L2" && grep -aq "^\[installer\] missing TwinGrain" "$L2" && grep -aq "^PROBE engine	None" "$L2"; then :; else echo "the control (nothing seeded) must show the missing libraries of the owner's log and no engine"; bad=1; fi
    return $bad
}
run "twins:the real script twins on a norns with an empty extension folder: the launcher seeds the pack and copies TwinGrain, the installer says all libraries installed, the engine loads with TwinGrain, nothing is downloaded (control: seeding off shows the owner's log)" twins_boot_ok

# "sudo systemctl restart norns-*" from a script (a script's installer, os.execute): the shims in linux/shims turn it into a restart request,
# at once, without sudo or a password; other sudo commands get -n; the other systemctl commands go on unchanged
run "shims:sudo and systemctl for norns-* units (fake real programs)" "$REPO/linux/tests/shim_test.sh"
if command -v jackd > /dev/null; then
    HLOG="$T/shim-restart.log"
    "$REPO/linux/tests/shim_restart_test.sh" "$HLOG" > /dev/null 2>&1
    shim_restart_ok() {
        local bad=0
        grep -aq "PROBE sidecar which.*linux/shims/sudo .*linux/shims/systemctl" "$HLOG" || { echo "the sidecar does not see the shims on its PATH"; bad=1; }
        grep -aq "PROBE execute returned.true.0\.[0-9] s" "$HLOG" || { echo "os.execute did not return at once: $(grep -a 'PROBE execute' "$HLOG")"; bad=1; }
        [ "$(grep -ac "^norns: there is no systemd for norns on this build" "$HLOG")" = 1 ] || { echo "the shim's line must appear exactly once"; bad=1; }
        grep -aq "norns: a script asked for a restart" "$HLOG" || { echo "lua did not take the request"; bad=1; }
        grep -aq "norns.sh: restarting norns and sclang" "$HLOG" || { echo "norns.sh did not restart norns"; bad=1; }
        [ "$(cat "$HLOG.crone" 2> /dev/null || echo 0)" -gt 0 ] || { echo "norns is not back after the restart"; bad=1; }
        return $bad
    }
    run "shims:a script's sudo systemctl restart norns-* returns at once and norns restarts itself" shim_restart_ok
fi

# the screen's text placement (docs/port/KNOWN-ISSUES.md item 9): the real matron/src/hardware/screen.cc compiled into a test. the desktop build snaps the
# start of every text to a whole pixel as the device's cairo does (odd-width centered text no longer squished or blurred); the device build is untouched
screen_text_ok() { # variant: desktop | device
    local h inc libs d
    h="$(mktemp -d)"
    ln -s "$REPO" "$h/norns"
    inc="-I matron/src -I matron/src/hardware -I third-party/doctest $(pkg-config --cflags cairo freetype2 lua5.3)"
    libs="$(pkg-config --libs cairo freetype2 lua5.3) -lm"
    [ "$1" = desktop ] && d="-DNORNS_DESKTOP" || d="-DSCREEN_TEXT_DEVICE"
    g++ -std=c++14 $inc $d matron/src/hardware/screen.cc linux/tests/screen_text_test.cc -o "$T/screen_text_$1" $libs || return 1
    HOME="$h" "$T/screen_text_$1"
}
run "screen:text placement, desktop build (whole-pixel start, odd widths crisp)" screen_text_ok desktop
run "screen:text placement, device build (unchanged)" screen_text_ok device

# the optional MIDI auto-connect (midi_in_from= in audio.conf, or NORNS_MIDI_IN_FROM): a port matching a prefix is linked to
# Verdandi:midi_in, a link cut behind norns' back is made again, a client that appears later is linked, a port that does
# not match is not
if command -v jackd > /dev/null; then
    for sc in conf env; do
        GLOG="$T/midilink-$sc.log"
        MIDI_SCENARIO=$sc "$REPO/linux/tests/midi_autoconnect_test.sh" "$GLOG" > /dev/null 2>&1
        # (conf: the cut is only visible until the 2 s timer repairs it; on a loaded machine the snapshot can come after the repair: the scenario is run again, at most twice, when the cut was not seen)
        if [ $sc = conf ]; then
            for _retry in 1 2; do
                peers "$GLOG.cut" Verdandi:midi_in | grep -qx "Fake DAW:out" || break
                MIDI_SCENARIO=$sc "$REPO/linux/tests/midi_autoconnect_test.sh" "$GLOG" > /dev/null 2>&1
            done
        fi
        midilink_ok() {
            local bad=0
            has() { peers "$GLOG.$1" Verdandi:midi_in | grep -qx "$2"; }
            has start "Fake DAW:out" || { echo "start: Fake DAW:out is not linked"; bad=1; }
            has start "Other:out" && { echo "start: Other:out is linked, it does not match"; bad=1; }
            # (conf: only the 2 s timer can repair, so the cut is visible; env: a registration wakes the thread at once)
            [ $sc = conf ] && has cut "Fake DAW:out" && { echo "the test did not cut the link"; bad=1; }
            has repaired "Fake DAW:out" || { echo "the cut link was not made again within 4 s"; bad=1; }
            has late "Late DAW:out" || { echo "a client that appeared later was not linked"; bad=1; }
            has late "Other:out" && { echo "late: Other:out is linked"; bad=1; }
            grep -aq "PROBE midi_in_status.true.1" "$GLOG" || { echo "status: not 'true, 1 linked' at the start"; bad=1; }
            grep -aq "PROBE midi_in_status late.true.2" "$GLOG" || { echo "status: not 'true, 2 linked' at the end"; bad=1; }
            grep -aq "midi: connected Fake DAW:out" "$GLOG" || { echo "no log line for the first link"; bad=1; }
            grep -aq "midi: reconnected Fake DAW:out" "$GLOG" || { echo "no log line for the repaired link"; bad=1; }
            return $bad
        }
        run "midi:auto-connect to Verdandi:midi_in, repaired when cut ($sc)" midilink_ok
    done
    # M39 (docs/port/phase-m39.md): the default, with no midi_in_from anywhere: another program's virtual MIDI port ("Virtual RawMIDI") is linked by itself, when Verdandi starts, when it comes later, and after a
    # restart of that program (one line "connected", one "gone"); two such programs: one is linked; hardware (mio), the VirMIDI card and a plain client are never linked
    GLOG="$T/midilink-default.log"
    MIDI_SCENARIO=default "$REPO/linux/tests/midi_autoconnect_test.sh" "$GLOG" > /dev/null 2>&1
    midi_default_ok() {
        local bad=0
        has() { peers "$GLOG.$1" Verdandi:midi_in | grep -qx "$2"; }
        has start "Midi-Bridge:Client-128:(capture_0) Virtual RawMIDI" || { echo "start: Reaper's virtual port is not linked by itself"; bad=1; }
        has start "Other:out" && { echo "start: Other:out is linked"; bad=1; }
        has gone "Midi-Bridge:Client-128:(capture_0) Virtual RawMIDI" && { echo "gone: still linked?"; bad=1; }
        has back "Midi-Bridge:Client-131:(capture_0) Virtual RawMIDI" || { echo "back: the restarted program is not linked again"; bad=1; }
        grep -aq "midi: auto-connect to Verdandi:midi_in from Midi-Bridge:Client-\*Virtual RawMIDI (the default" "$GLOG" || { echo "the start line of the default is missing"; bad=1; }
        [ "$(grep -ac "midi: connected Midi-Bridge:Client-128:(capture_0) Virtual RawMIDI to Verdandi:midi_in" "$GLOG")" = 1 ] || { echo "not exactly one 'connected' line for the first link"; bad=1; }
        [ "$(grep -ac "midi: Midi-Bridge:Client-128:(capture_0) Virtual RawMIDI is gone" "$GLOG")" = 1 ] || { echo "not exactly one 'gone' line"; bad=1; }
        [ "$(grep -ac "midi: connected Midi-Bridge:Client-131:(capture_0) Virtual RawMIDI to Verdandi:midi_in" "$GLOG")" = 1 ] || { echo "not exactly one 'connected' line after the restart"; bad=1; }
        [ "$(grep -ac "midi: .*Virtual RawMIDI" "$GLOG")" -le 6 ] || { echo "too many midi lines about the port (a flood)"; bad=1; }
        return $bad
    }
    run "midi:default auto-connect of another program's virtual MIDI port (at start, after it was gone, one line each, nothing else linked)" midi_default_ok
    # M44 (docs/port/phase-m44.md): the owner's laptop (PipeWire) showed "gone" after each quit of Reaper and no line when it came back although the link was there: a link that is
    # there when Verdandi looks (made by the system, or by a jack_connect that said "no") was silent. now every link that is seen is said, with the port name
    GLOG="$T/midilink-restored.log"
    MIDI_SCENARIO=restored "$REPO/linux/tests/midi_autoconnect_test.sh" "$GLOG" > /dev/null 2>&1
    midi_restored_ok() {
        local bad=0 n
        has() { peers "$GLOG.$1" Verdandi:midi_in | grep -qx "$2"; }
        has back1 "Midi-Bridge:Client-131:(capture_0) Virtual RawMIDI" || { echo "back1: the link is not there (the fake links itself: the test is not set up)"; bad=1; }
        has back2 "Midi-Bridge:Client-132:(capture_0) Virtual RawMIDI" || { echo "back2: the link is not there"; bad=1; }
        has back3 "Midi-Bridge:Client-128:(capture_0) Virtual RawMIDI" || { echo "back3: the link is not there (the fake links itself: the test is not set up)"; bad=1; }
        n="$(grep -ac "midi: Midi-Bridge:Client-.*Virtual RawMIDI is gone" "$GLOG")"
        [ "$n" = 3 ] || { echo "'gone' lines: $n, 3 expected (three quits)"; bad=1; }
        [ "$(grep -ac "midi: connected Midi-Bridge:Client-128:(capture_0) Virtual RawMIDI to Verdandi:midi_in" "$GLOG")" = 1 ] || { echo "no 'connected' line for the first link (already there when seen)"; bad=1; }
        [ "$(grep -ac "midi: connected Midi-Bridge:Client-131:(capture_0) Virtual RawMIDI to Verdandi:midi_in" "$GLOG")" = 1 ] || { echo "no 'connected' line for the port that came back as Client-131"; bad=1; }
        [ "$(grep -ac "midi: connected Midi-Bridge:Client-132:(capture_0) Virtual RawMIDI to Verdandi:midi_in" "$GLOG")" = 1 ] || { echo "no 'connected' line for the port that came back as Client-132"; bad=1; }
        [ "$(grep -ac "midi: reconnected Midi-Bridge:Client-128:(capture_0) Virtual RawMIDI to Verdandi:midi_in" "$GLOG")" = 1 ] || { echo "no 'reconnected' line for Client-128 coming back after the others"; bad=1; }
        [ "$(grep -ac "midi: .*Virtual RawMIDI" "$GLOG")" -le 10 ] || { echo "too many midi lines about the port (a flood)"; bad=1; }
        return $bad
    }
    run "midi:every link that is seen is said, also one the system made (3 quits and returns, port names in the lines)" midi_restored_ok
    GLOG="$T/midilink-default2.log"
    MIDI_SCENARIO=default2 "$REPO/linux/tests/midi_autoconnect_test.sh" "$GLOG" > /dev/null 2>&1
    midi_default2_ok() {
        local bad=0 n
        n="$(peers "$GLOG.later" Verdandi:midi_in | grep -c "Virtual RawMIDI")"
        [ "$n" = 1 ] || { echo "two sources: $n linked, one expected"; bad=1; }
        peers "$GLOG.later" Verdandi:midi_in | grep -q "Client-128" || { echo "the first by name is not the one linked"; bad=1; }
        peers "$GLOG.later" Verdandi:midi_in | grep -q "mio\|VirMIDI" && { echo "hardware or the VirMIDI card is linked"; bad=1; }
        [ "$(grep -ac "midi: also found Midi-Bridge:Client-129" "$GLOG")" = 1 ] || { echo "the second source is not said exactly once"; bad=1; }
        return $bad
    }
    run "midi:default auto-connect with two sources links one, never hardware or the VirMIDI card" midi_default2_ok
    # M47 (docs/port/phase-m47.md): softcut's sound reaches crone's mixer: softcut:output_1/2 -> crone:input_3/4 (and crone:output_3/4 -> softcut:input_1/2) exist after the start, and a link that is taken away comes back
    # by itself (the owner's laptop, PipeWire: nothing linked softcut:output_1/2 to crone:input_3/4, the clips of Cheat Codes 2 and the loops of mlre played into nothing and no line in the log said so)
    SLNAME="audio:softcut is linked to crone after the start, and a link taken away comes back (logged with the port names)"
    softcut_links_scenario() {
        SLH="$(mktemp -d)"
        ln -s "$REPO" "$SLH/norns"
        SLLOG="$T/softcut-links.log"
        NORNS_HOME="$SLH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_softcut_links.lua" "$SLLOG" > /dev/null 2>&1
        for f in "$SLH"/probe.marks.*; do cp "$f" "$SLLOG.${f##*.marks.}" 2> /dev/null; done
    }
    ! wanted "$SLNAME" || softcut_links_scenario
    softcut_links_ok() {
        local bad=0
        sl() { peers "$SLLOG.$1" "$2" | grep -qx "$3"; }
        grep -aq "PROBE softcut links done" "$SLLOG" || { echo "the probe did not finish"; bad=1; }
        for ph in start back back2; do
            sl $ph crone:input_3 softcut:output_1 || { echo "$ph: softcut:output_1 is not linked to crone:input_3"; bad=1; }
            sl $ph crone:input_4 softcut:output_2 || { echo "$ph: softcut:output_2 is not linked to crone:input_4"; bad=1; }
            sl $ph softcut:input_1 crone:output_3 || { echo "$ph: crone:output_3 is not linked to softcut:input_1"; bad=1; }
            sl $ph softcut:input_2 crone:output_4 || { echo "$ph: crone:output_4 is not linked to softcut:input_2"; bad=1; }
        done
        grep -aq "crone: link softcut:output_1 to crone:input_3 is there" "$SLLOG" || { echo "no log line for the link softcut:output_1 to crone:input_3 at the start"; bad=1; }
        grep -aq "crone: linked again softcut:output_1 to crone:input_3 (it was gone)" "$SLLOG" || { echo "no log line when softcut:output_1 to crone:input_3 was made again"; bad=1; }
        grep -aq "crone: linked again crone:output_3 to softcut:input_1 (it was gone)" "$SLLOG" || { echo "no log line when crone:output_3 to softcut:input_1 was made again"; bad=1; }
        [ "$(grep -ac "crone: linked again" "$SLLOG")" -le 8 ] || { echo "too many 'linked again' lines (a flood)"; bad=1; }
        return $bad
    }
    run "$SLNAME" softcut_links_ok
    # the owner's case (nosound-norns.log: "Client::connect(): port failed for channel 1", "... channel 0", then "starting OSC interface", and nothing linked softcut:output_1/2 to crone:input_3/4): softcut's JACK client is made
    # 3 s AFTER the first attempt to link it (CRONE_TEST_SOFTCUT_LATE_MS, test hook), so the first attempt fails the same way; the keeper makes all four links when softcut's ports are there.
    # SLKEEP=off runs the same case without the keeper (CRONE_TEST_NO_KEEPER: what crone did before M47) for the proof file
    SLATENAME="audio:softcut's ports come late (the first link attempt fails): the keeper links all four softcut ports by itself"
    softcut_late_scenario() {
        SLL="$(mktemp -d)"
        ln -s "$REPO" "$SLL/norns"
        SLLLOG="$T/softcut-late.log"
        env VERDANDI_TEST_HOOKS=1 CRONE_TEST_SOFTCUT_LATE_MS=3000 ${SLKEEP:+CRONE_TEST_NO_KEEPER=1} NORNS_HOME="$SLL" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_softcut_late.lua" "$SLLLOG" > /dev/null 2>&1
        for f in "$SLL"/probe.marks.*; do cp "$f" "$SLLLOG.${f##*.marks.}" 2> /dev/null; done
    }
    ! wanted "$SLATENAME" || softcut_late_scenario
    softcut_late_ok() {
        local bad=0
        sl() { peers "$SLLLOG.$1" "$2" | grep -qx "$3"; }
        grep -aq "PROBE softcut late done" "$SLLLOG" || { echo "the probe did not finish"; bad=1; }
        grep -aq "Client::connect(): port failed for channel" "$SLLLOG" || { echo "the first attempt did not fail (the test is not set up: softcut was there at once)"; bad=1; }
        sl start crone:input_3 softcut:output_1 || { echo "softcut:output_1 is not linked to crone:input_3"; bad=1; }
        sl start crone:input_4 softcut:output_2 || { echo "softcut:output_2 is not linked to crone:input_4"; bad=1; }
        sl start softcut:input_1 crone:output_3 || { echo "crone:output_3 is not linked to softcut:input_1"; bad=1; }
        sl start softcut:input_2 crone:output_4 || { echo "crone:output_4 is not linked to softcut:input_2"; bad=1; }
        grep -aq "crone: linked softcut:output_1 to crone:input_3" "$SLLLOG" || { echo "no log line for the link made after the first attempt failed"; bad=1; }
        return $bad
    }
    run "$SLATENAME" softcut_late_ok
fi

# the virtual MIDI device as an ALSA sequencer port (client "Verdandi", port "Verdandi out"): the sequencer output logic with a fake sequencer (always), the real client without a kernel sequencer (says no, no crash) and,
# where /dev/snd/seq exists (a laptop: not the CI containers), an aseqdump-style receiver that gets what a script sends, in order, and nothing when nothing is sent (KNOWN-ISSUES: the feature needs the owner's check)
run "c:alsa sequencer output (bytes to events, order, bounded, drops counted and said every 10 s, a full or failing sequencer, the worker)" bash -c "cd '$REPO' && g++ -std=c++14 -I third-party/doctest -I third-party/readerwriterqueue -I matron/src/platform/linux linux/tests/aseq_pump_test.cpp -o '$T/aseq_pump_test' -lasound -lpthread && '$T/aseq_pump_test'"
run "c:alsa sequencer auto-connect (alsa_midi_out_to: prefixes, never itself or controllers, a port that appears later, a cut link, -EBUSY, errors said once; fake sequencer)" bash -c "cd '$REPO' && g++ -std=c++14 -I third-party/doctest -I crone/src -I matron/src/platform/linux linux/tests/aseq_link_test.cpp -o '$T/aseq_link_test' && '$T/aseq_link_test'"
run "lua:virmidi (the setting, snd-virmidi loaded or not, the notes, the Reaper entry, the load without a terminal: pkexec, never sudo, the command to type)" lua5.3 linux/tests/virmidi_test.lua
run "lua:SYSTEM > DEVICES > VIRMIDI (the entry only while the setting is on, the guide, the question, loading, failed, loaded, the Reaper entry, keep after a reboot)" env NORNS_PLATFORM=linux lua5.3 linux/tests/devices_virmidi_test.lua
run "package:virmidi examples (opt-in files only, nothing written to etc, nothing loaded by the package, named in the manual)" linux/tests/virmidi_files_test.sh
run "c:alsa sequencer client (off by NORNS_ALSA_MIDI=0, without a kernel sequencer, with one)" bash -c "cd '$REPO' && g++ -std=c++14 -I third-party/doctest -I third-party/readerwriterqueue -I crone/src -I matron/src -I matron/src/platform/linux linux/tests/aseq_out_test.cpp matron/src/platform/linux/aseq_out.cc -o '$T/aseq_out_test' -lasound -lpthread && '$T/aseq_out_test'"
if [ -e /dev/snd/seq ] && cc -std=gnu11 "$REPO/linux/tests/aseq_dump_test.c" -o "$T/aseq_dump_test" -lasound 2> /dev/null; then
    JH3="$(mktemp -d)"
    ln -s "$REPO" "$JH3/norns"
    ALOG="$T/aseqout.log"
    ASEQ="$T/aseq_dump_test" NORNS_HOME="$JH3" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_aseq_out.lua" "$ALOG" > /dev/null 2>&1
    aseqout_ok() {
        local bad=0 cap="$JH3/probe.marks.cap"
        grep -aq "PROBE jackmidi out done" "$ALOG" || { echo "the probe did not finish (norns did not mind the sends)"; bad=1; }
        grep -aq "aseq_dump_test: subscribed" "$cap" || { echo "the client Verdandi with the port Verdandi out was not found or could not be subscribed"; bad=1; }
        local want got nclock
        want="$(awk -F'\t' '$1 == "PROBE sent" { print $2 }' "$ALOG" | tr -d '\r')"
        got="$(grep -a '^EV ' "$cap" | awk '{ s = ""; for (i = 3; i <= NF; i++) s = s (i > 3 ? " " : "") $i; if (s != "f8") print s }')"
        [ "$want" = "$got" ] || { echo "what arrived is not what was sent, in order. sent: $(echo $want | tr '\n' '|') arrived: $(echo $got | tr '\n' '|')"; bad=1; }
        nclock="$(grep -ac '^EV [0-9.]* f8$' "$cap")"
        [ "$nclock" = 24 ] || { echo "24 clock ticks expected, got $nclock"; bad=1; }
        [ "$(grep -ac '^EV ' "$cap")" = "$(( $(echo "$want" | wc -l) + 24 ))" ] || { echo "the number of events is not the number sent"; bad=1; }
        grep -aq "listening, not subscribed" "$JH3/probe.marks.nolink" && grep -aq "done 0 events" "$JH3/probe.marks.nolink" || { echo "a listener that is not subscribed must get nothing"; bad=1; }
        return $bad
    }
    run "midi:the virtual MIDI device sends to the ALSA sequencer port Verdandi out (notes, cc, clock, start/stop, sysex in order, silence when nothing is sent)" aseqout_ok
else
    skip "midi:alsa sequencer output end to end (no /dev/snd/seq here: the owner's check is in HARDWARE-CHECKLIST.md)"
fi

# the JACK MIDI output under stress, on PipeWire's JACK layer (pw-jack, a private PipeWire without a sound card) and on jackd: dense notes, 2000-tick clock bursts, sysex of 100 to 20000 bytes, garbage, four senders,
# a client that connects, listens, disconnects and closes all the time. before the fix this was a SIGSEGV in PipeWire's libjack (the crash report of the installed package, KNOWN-ISSUES 35)
if command -v pw-jack > /dev/null && command -v pipewire > /dev/null && command -v jackd > /dev/null &&
    c++ -g -std=c++14 -I "$REPO/matron/src" -I "$REPO/matron/src/platform/linux" -I "$REPO/matron/src/device" -I "$REPO/third-party/readerwriterqueue" $(pkg-config --cflags libevdev libudev alsa lua5.3) \
        "$REPO/linux/tests/jack_midi_out_stress.cc" -o "$T/jack_midi_out_stress" $(pkg-config --cflags --libs jack lua5.3) -lpthread 2> "$T/stress-build.log"; then
    PWRT="$(mktemp -d)"
    chmod 700 "$PWRT"
    XDG_RUNTIME_DIR="$PWRT" pipewire > "$T/stress-pipewire.log" 2>&1 &
    PW_PID=$!
    sleep 2
    run "midi:the JACK MIDI output under stress on PipeWire's JACK layer (bursts, long sysex, a client connecting and disconnecting; no crash, no hang)" env XDG_RUNTIME_DIR="$PWRT" timeout 120 pw-jack "$T/jack_midi_out_stress" 8
    kill "$PW_PID" 2> /dev/null
    wait "$PW_PID" 2> /dev/null
    rm -rf "$PWRT"
    pkill -x jackd 2> /dev/null
    jackd -r -d dummy -r 48000 -p 1024 -C 0 -P 0 < /dev/null > "$T/stress-jackd.log" 2>&1 &
    JK_PID=$!
    for _ in $(seq 50); do jack_lsp > /dev/null 2>&1 && break; sleep 0.2; done
    run "midi:the JACK MIDI output under stress on jackd" timeout 120 "$T/jack_midi_out_stress" 8
    kill "$JK_PID" 2> /dev/null
    wait "$JK_PID" 2> /dev/null
else
    skip "midi:jack midi out stress (no pipewire, pw-jack or jackd, or it does not build)"
fi

# the optional output auto-connect (midi_out_to= in audio.conf, or NORNS_MIDI_OUT_TO): Verdandi:midi_out is linked to the MIDI inputs that match a prefix, a link cut behind norns' back is made again,
# a client that appears later is linked, an input that does not match is not
if command -v jackd > /dev/null && [ -x "$T/jack_midi_out_test" ]; then
    for sc in conf env; do
        OGLOG="$T/midioutlink-$sc.log"
        MIDI_SCENARIO=$sc CAP="$T/jack_midi_out_test" "$REPO/linux/tests/midi_out_link_test.sh" "$OGLOG" > /dev/null 2>&1
        if [ $sc = conf ]; then
            for _retry in 1 2; do
                peers "$OGLOG.cut" Verdandi:midi_out | grep -qx "Fake Synth:in" || break
                MIDI_SCENARIO=$sc CAP="$T/jack_midi_out_test" "$REPO/linux/tests/midi_out_link_test.sh" "$OGLOG" > /dev/null 2>&1
            done
        fi
        midioutlink_ok() {
            local bad=0
            has() { peers "$OGLOG.$1" Verdandi:midi_out | grep -qx "$2"; }
            has start "Fake Synth:in" || { echo "start: Fake Synth:in is not linked"; bad=1; }
            has start "Other Synth:in" && { echo "start: Other Synth:in is linked, it does not match"; bad=1; }
            [ $sc = conf ] && has cut "Fake Synth:in" && { echo "the test did not cut the link"; bad=1; }
            has repaired "Fake Synth:in" || { echo "the cut link was not made again within 4 s"; bad=1; }
            has late "Late Synth:in" || { echo "a client that appeared later was not linked"; bad=1; }
            has late "Other Synth:in" && { echo "late: Other Synth:in is linked"; bad=1; }
            grep -aq "midi: connected Verdandi:midi_out to Fake Synth:in" "$OGLOG" || { echo "no log line for the first link"; bad=1; }
            return $bad
        }
        run "midi:auto-connect from Verdandi:midi_out, repaired when cut ($sc)" midioutlink_ok
    done
fi


# the window on Xvfb: device skin, oled, mouse, keyboard, virtual grid and arc (needs xdotool, imagemagick)
if command -v xdotool > /dev/null && command -v convert > /dev/null; then
    WH="$(mktemp -d)"
    ln -s "$REPO" "$WH/norns"
    mkdir -p "$WH/dust/code/probe"
    cp "$REPO/linux/tests/scripts/window_probe.lua" "$WH/dust/code/probe/"
    WLOG="$T/window.log"
    DC="$REPO/linux/tests/detach_check.sh" VERDANDI_TEST_HOOKS=1 NORNS_HOME="$WH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_window.lua" "$WLOG" > /dev/null 2>&1
    wl() { grep -q "$1" "$WLOG"; }
    window_ok() {
        local bad=0
        chk() { grep -q "$2" "$WLOG" || { echo "missing: $1"; bad=1; }; }
        chk2() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1 (got: $(eval "${3:-true}" 2>&1 | tr '\n' '|'))"; bad=1; }; } # (a shell condition instead of a pattern of the log)
        chk "script started" "PROBE window init"
        chk "probe ran to the end" "PROBE window done"
        chk "mouse: K2 down" "PROBE key.2.1"
        chk "mouse: K2 up" "PROBE key.2.0"
        chk "mouse wheel: E2" "PROBE enc.2"
        chk "keyboard: 3 = K3 down" "PROBE key.3.1"
        chk "keyboard: 3 = K3 up" "PROBE key.3.0"
        chk "keyboard: w = E1" "PROBE enc.1"
        chk "grid and arc connected" "PROBE devices.virtual grid m0000001.monome arc virtual m0000002"
        chk "click on the grid window: down" "PROBE gridkey.[0-9]*.[0-9]*.1" # which cell is hit at a fixed pixel depends on the size of the grid window, which now fits the screen round the norns window instead of the old centred layout
        chk "click on the grid window: up" "PROBE gridkey.[0-9]*.[0-9]*.0"
        chk "arc wheel" "PROBE arcdelta.1.2"
        chk "arc key down" "PROBE arckey.1.1"
        chk "arc key up" "PROBE arckey.1.0"
        # M25: the KEYS button's slot is PIN (always on top), as on Windows: no keyboard window, no MIDI device of it; F7 toggles the state of every window
        chk2 "no keyboard window is opened by F7 (the slot is PIN): no window named keys, and no Verdandi keys MIDI device" 'grep -q "^keys0=0" "$WH/probe.marks" && grep -q "^keys1=0" "$WH/probe.marks" && ! grep -q "PROBE midi device.*Verdandi keys" "$WLOG"' 'cat "$WH/probe.marks"; grep "PROBE midi device" "$WLOG"'
        chk2 "PIN on: the state is on, the button is lit and the norns window says always on top" 'grep -q "pin report 1: state=1 lit=1 main=1/" "$WH/pin_report.log"' 'cat "$WH/pin_report.log"'
        chk2 "PIN off again: the state and the button are off" 'grep -q "pin report 2: state=0 lit=0 main=0/" "$WH/pin_report.log"' 'cat "$WH/pin_report.log"'
        chk2 "PIN on once more: the grid and arc windows that are open are on top too" 'grep -q "pin report 3: state=1 lit=1 main=1/[-0-9]* grid=1/[-0-9]* arc=1/" "$WH/pin_report.log"' 'cat "$WH/pin_report.log"'
        return $bad
    }
    run "window:mouse, keyboard, virtual grid and arc" window_ok
    # the oled shows the script's rectangle (about 8% of it is white), the grid shows the lit key
    oled_mean() { convert "$WH/window-device.png" -crop 440x200+230+420 -colorspace Gray -format "%[fx:mean]" info:; }
    window_pixels() { awk -v m="$(oled_mean)" 'BEGIN { exit !(m > 0.03 && m < 0.3) }'; }
    # M28: PIN while the window is not in view brings it up and turns PIN on (never off); in view it toggles (docs/port/phase-m28.md). the window is hidden with the test hook, the press is the MIDI action's
    pin_bringup_scenario() {
        PH="$(mktemp -d)"
        ln -s "$REPO" "$PH/norns"
        PLOG="$T/pin-bringup.log"
        VERDANDI_TEST_HOOKS=1 NORNS_HOME="$PH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_pin_bringup.lua" "$PLOG" > /dev/null 2>&1
        pr() { grep -a "^pin report $1: " "$PH/pin_report.log" 2> /dev/null | tail -1; }
        bringup_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1 (got: $(cat "$PH/pin_report.log" 2> /dev/null | tr '\n' '|'))"; bad=1; }; }
            chk "the probe ran" 'grep -q "PROBE pin bringup done" "$PLOG" && grep -q "PROBE pinup window_test hide.true" "$PLOG"'
            chk "start: in view, PIN off" 'pr 1 | grep -q "state=0 lit=0 .* view=in$"'
            chk "the window is hidden: not in view" 'pr 2 | grep -q "state=0 lit=0 .* view=out$"'
            chk "a press while hidden: the window is back in view and PIN is ON" 'pr 3 | grep -q "state=1 lit=1 main=1/.* view=in$"'
            chk "a press in view toggles: PIN off" 'pr 4 | grep -q "state=0 lit=0 main=0/.* view=in$"'
            chk "a press in view toggles: PIN on" 'pr 5 | grep -q "state=1 lit=1 main=1/.* view=in$"'
            chk "hidden while PIN is on: not in view, PIN still on" 'pr 6 | grep -q "state=1 lit=1 .* view=out$"'
            chk "a press while hidden and PIN is on: back in view, PIN stays ON (not toggled off)" 'pr 7 | grep -q "state=1 lit=1 main=1/.* view=in$"'
            chk "the next press in view toggles it off" 'pr 8 | grep -q "state=0 lit=0 main=0/.* view=in$"'
            return $bad
        }
        run "window:PIN brings the window up when it is not in view (hidden, with PIN off and on: PIN ends on), and toggles when it is in view" bringup_ok
    }
    pin_bringup_scenario
    run "window:oled pixels" window_pixels
    # M41 (docs/port/phase-m41.md): the virtual grid window itself, on Xvfb with the real mouse and keyboard (xdotool): ROTATE at all four positions (the window changes shape, a click at the turned place reaches the
    # script at the right key), the rotation saved and put back at the next start (a bad file is 0), a size change while turned, shift multi-press (nothing sent while shift is held, the burst in order when it is
    # let go, Esc lets the keys go, a plain click lets them go, keys pending when the focus goes are never sent), plain clicks and drags as before. the script prints grid keys 1-based: device key (1,0) is "2,1"
    vgrid_view_scenario() {
        VH="$(mktemp -d)"
        ln -s "$REPO" "$VH/norns"
        mkdir -p "$VH/dust/code/probe"
        cp "$REPO/linux/tests/scripts/window_probe.lua" "$VH/dust/code/probe/"
        VLOG="$T/vgrid-view.log"
        VP="$REPO/linux/tests/vgrid_pane_check.sh" NORNS_HOME="$VH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_vgrid_view.lua" "$VLOG" > /dev/null 2>&1
        cp "$VH/probe.marks" "$T/vgrid-view.marks" 2> /dev/null
        # the second start: the saved rotation (1) is put back
        VLOG2="$T/vgrid-view2.log"
        rm -f "$VH/probe.marks"
        VP="$REPO/linux/tests/vgrid_pane_check.sh" VP_ROT=1 NORNS_HOME="$VH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_vgrid_view2.lua" "$VLOG2" > /dev/null 2>&1
        cp "$VH/probe.marks" "$T/vgrid-view2.marks" 2> /dev/null
        # the third start: a bad file is 0
        VLOG3="$T/vgrid-view3.log"
        rm -f "$VH/probe.marks"
        printf 'zzz\n' > "$VH/.vgrid-rotation"
        VP="$REPO/linux/tests/vgrid_pane_check.sh" VP_ROT=0 NORNS_HOME="$VH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_vgrid_view2.lua" "$VLOG3" > /dev/null 2>&1
        cp "$VH/probe.marks" "$T/vgrid-view3.marks" 2> /dev/null
    }
    VGNAME="window:virtual grid ROTATE and shift multi-press (the window turns and keeps its rotation, the keys the script sees are the ones clicked, shift collects and its release sends, Esc and a plain click let go, focus lost sends nothing, a bad file is 0)"
    ! wanted "$VGNAME" || vgrid_view_scenario
    # the keys and the marks of a log, in order, one line: "2,1,1 2,1,0 mark clicked-r0 ..."
    vgrid_seq() { sed 's/\x1b\[[0-9;]*m//g' "$1" | awk -F'\t' '/^PROBE gridkey\t/ { printf "%s,%s,%s ", $2, $3, $4 } /^PROBE mark / { sub(/^PROBE mark /, ""); printf "[%s] ", $0 }'; }
    vgrid_view_ok() {
        local bad=0 M="$T/vgrid-view.marks" got want
        mk() { sed -n "s/^$1=//p" "$2" | tail -1; }
        wide() { local s; s="$(mk "$1" "$M")"; [ -n "$s" ] && [ "${s%x*}" -gt "${s#*x}" ]; }
        tall() { local s; s="$(mk "$1" "$M")"; [ -n "$s" ] && [ "${s%x*}" -lt "${s#*x}" ]; }
        [ "$(mk n_open "$M")" = 1 ] || { echo "the grid window did not open (or opened twice)"; bad=1; }
        wide r0 || { echo "rotation 0: the 128 window is not wide: $(mk r0 "$M")"; bad=1; }
        [ -z "$(mk r0_rot "$M")" ] || { echo "a file was written before ROTATE was pressed"; bad=1; }
        tall r1 && [ "$(mk r1_rot "$M")" = 1 ] || { echo "ROTATE once: the window is not tall or the file is not 1: $(mk r1 "$M") $(mk r1_rot "$M")"; bad=1; }
        wide r2 && [ "$(mk r2_rot "$M")" = 2 ] || { echo "ROTATE twice: the window is not wide or the file is not 2: $(mk r2 "$M") $(mk r2_rot "$M")"; bad=1; }
        tall r3 && [ "$(mk r3_rot "$M")" = 3 ] || { echo "ROTATE three times: not tall or the file is not 3: $(mk r3 "$M") $(mk r3_rot "$M")"; bad=1; }
        wide r0b && [ "$(mk r0b_rot "$M")" = 0 ] || { echo "ROTATE four times: not wide or the file is not 0: $(mk r0b "$M") $(mk r0b_rot "$M")"; bad=1; }
        tall r1b && [ "$(mk r1b_rot "$M")" = 1 ] || { echo "ROTATE a fifth time: not tall or the file is not 1"; bad=1; }
        [ "$(mk s64_rot "$M")" = 1 ] && [ "$(mk s128_rot "$M")" = 1 ] && [ "$(mk end_rot "$M")" = 1 ] || { echo "the rotation did not survive the size switch"; bad=1; }
        got="$(vgrid_seq "$VLOG")"
        want="2,1,1 2,1,0 [clicked-r0] 4,3,1 4,3,0 13,6,1 13,6,0 8,7,1 8,7,0 1,8,1 1,8,0 [rotated-to-1] 3,4,1 3,4,0 6,2,1 6,2,0 [before-shift-up] 3,3,1 4,3,1 5,3,1 6,3,1 [after-shift-up] 3,3,0 4,3,0 5,3,0 6,3,0 [after-esc] 2,2,1 3,2,1 [chord-2] 2,2,0 3,2,0 8,8,1 8,8,0 [after-plain-click] [after-focus-lost] 9,5,1 9,5,0 10,5,1 10,5,0 [after-plain-drag] "
        [ "$got" = "$want" ] || { echo "the keys the script saw are not what was clicked"; echo "  got:  $got"; echo "  want: $want"; bad=1; }
        grep -aq "PROBE vgrid view done" "$VLOG" || { echo "the probe did not finish"; bad=1; }
        # the next start
        M="$T/vgrid-view2.marks"
        tall b0 || { echo "the next start: the saved rotation 1 is not put back (window $(mk b0 "$M"))"; bad=1; }
        [ "$(vgrid_seq "$VLOG2")" = "2,1,1 2,1,0 " ] || { echo "the next start: the click at the turned place did not reach key (1,0): $(vgrid_seq "$VLOG2")"; bad=1; }
        M="$T/vgrid-view3.marks"
        wide b0 || { echo "a bad rotation file: the window is not the plain one (window $(mk b0 "$M"))"; bad=1; }
        [ "$(vgrid_seq "$VLOG3")" = "2,1,1 2,1,0 " ] || { echo "a bad rotation file: the click did not reach key (1,0): $(vgrid_seq "$VLOG3")"; bad=1; }
        return $bad
    }
    run "$VGNAME" vgrid_view_ok
    # M43 (docs/port/phase-m43.md): Ctrl stage and fire with the real mouse and keyboard, and the switch between a (test) real grid and the virtual grid, on Xvfb. the script prints every key with the time it arrived
    vgrid_chord_scenario() {
        CH="$(mktemp -d)"
        ln -s "$REPO" "$CH/norns"
        mkdir -p "$CH/dust/code/probe"
        cp "$REPO/linux/tests/scripts/grid_time_probe.lua" "$CH/dust/code/probe/"
        CLOG="$T/vgrid-chord.log"
        VERDANDI_TEST_HOOKS=1 VP="$REPO/linux/tests/vgrid_pane_check.sh" NORNS_HOME="$CH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_vgrid_chord.lua" "$CLOG" > /dev/null 2>&1
    }
    VCNAME="window:virtual grid Ctrl chord and the switch between a real grid and the virtual grid (staged keys send nothing, Ctrl up: the key-downs in the same instant and the key-ups after the hold time, Esc and focus lost send nothing, a latched key stays down while a chord fires, the virtual grid takes port 1 at once with the picture on it, the real grid takes over again with the picture, no stuck key, announced, five more rounds)"
    ! wanted "$VCNAME" || vgrid_chord_scenario
    vgrid_chord_ok() {
        local bad=0
        local CLEAN="$T/vgrid-chord.clean"
        sed 's/\x1b\[[0-9;]*m//g' "$CLOG" > "$CLEAN"
        # the keys and marks of the log: "x,y,z,t" words and [marks], one line
        local seq
        seq="$(sed 's/\x1b\[[0-9;]*m//g' "$CLEAN" | awk -F'[\t ]' '/^PROBE gridkey/ { printf "%s,%s,%s,%s ", $3, $4, $5, $6 } /^PROBE mark / { printf "[%s] ", $3 }')"
        # between two marks: the words
        seg() { echo "$seq" | awk -v a="[$1]" -v b="[$2]" '{ on = 0; for (i = 1; i <= NF; i++) { if ($i == b) on = 0; if (on) print $i; if ($i == a) on = 1 } }'; }
        spread() { awk -F, '{ if (NR == 1 || $4 < lo) lo = $4; if (NR == 1 || $4 > hi) hi = $4 } END { printf "%d", (hi - lo) * 1000 }'; }
        local fired downs ups
        fired="$(seg staged fired)"
        downs="$(echo "$fired" | awk -F, '$3 == 1' )"; ups="$(echo "$fired" | awk -F, '$3 == 0')"
        [ "$(echo "$downs" | grep -c .)" = 4 ] || { echo "the chord: not four key-downs (got $(echo "$downs" | grep -c .))"; bad=1; }
        [ "$(echo "$downs" | spread)" -le 30 ] || { echo "the chord: the four key-downs are $(echo "$downs" | spread) ms apart (tolerance 30 ms)"; bad=1; }
        [ "$(echo "$ups" | grep -c .)" = 4 ] || { echo "the chord: not four key-ups"; bad=1; }
        [ "$(echo "$ups" | spread)" -le 30 ] || { echo "the chord: the four key-ups are $(echo "$ups" | spread) ms apart"; bad=1; }
        local hold
        hold="$(echo "$fired" | awk -F, '$3 == 1 { d = $4 } $3 == 0 && !u { u = $4 } END { printf "%d", (u - d) * 1000 }')"
        { [ "$hold" -ge 85 ] && [ "$hold" -le 400 ]; } || { echo "the chord: held $hold ms (wanted about 100)"; bad=1; }
        [ "$(echo "$downs" | awk -F, '{printf "%s,%s ", $1, $2}')" = "3,5 5,5 7,5 9,5 " ] || { echo "the chord: the keys are not the staged ones in order: $(echo "$downs" | awk -F, '{printf "%s,%s ", $1, $2}')"; bad=1; }
        [ -z "$(seg plain-click staged)" ] || { echo "staging sent something: $(seg plain-click staged | tr '\n' ' ')"; bad=1; }
        [ "$(seg fired fired-two | awk -F, '$3 == 1' | wc -l)" = 2 ] || { echo "a staged key clicked again was not taken out (two key-downs wanted)"; bad=1; }
        [ -z "$(seg fired-two after-esc)" ] || { echo "Esc did not clear the staged keys: $(seg fired-two after-esc | tr '\n' ' ')"; bad=1; }
        [ -z "$(seg after-esc after-focus-lost)" ] || { echo "focus lost did not clear the staged keys: $(seg after-esc after-focus-lost | tr '\n' ' ')"; bad=1; }
        [ "$(seg fired-with-latch latch-released | awk -F, '$1 == 11 && $3 == 0' | wc -l)" = 1 ] && [ "$(seg latched fired-with-latch | awk -F, '$1 == 11 && $3 == 0' | wc -l)" = 0 ] || { echo "the latched key did not stay down while the chord fired"; bad=1; }
        # the switch
        grep -aq "PROBE port1 virtual grid m0000001 port2 fake real grid m0000001" "$CLEAN" || { echo "the virtual grid did not take port 1 at once (and the real grid port 2)"; bad=1; }
        grep -aq "PROBE virtleds 2,2=15 15,7=9" "$CLEAN" || { echo "the picture was not on the virtual grid when it took over: $(grep -a 'PROBE virtleds' "$CLEAN" | head -1)"; bad=1; }
        grep -aq "PROBE realleds *$" "$CLEAN" || { echo "the real grid that was left is not dark: $(grep -a 'PROBE realleds' "$CLEAN" | sed -n 2p)"; bad=1; }
        [ "$(seg held switched-to-real | awk -F, '$1 == 15 && $2 == 7 && $3 == 0' | wc -l)" = 1 ] || { echo "no key-up for the key held on the virtual grid when it was switched off (stuck key)"; bad=1; }
        grep -aq "PROBE port1 fake real grid m0000001 port2 nil" "$CLEAN" || { echo "the real grid did not take port 1 back"; bad=1; }
        [ "$(grep -a 'PROBE realleds' "$CLEAN" | tail -1 | sed 's/.*realleds //;s/\x1b.*//')" = "2,2=15 15,7=9 " ] || { echo "the picture is not on the real grid after the switch back: $(grep -a 'PROBE realleds' "$CLEAN" | tail -1)"; bad=1; }
        [ "$(grep -ac 'PROBE gridadd fake real grid m0000001 16x8 port1=fake real grid' "$CLEAN")" -ge 7 ] || { echo "the real grid was not announced (size 16x8) after each switch back"; bad=1; }
        local r
        for r in 1 2 3 4 5; do
            grep -aq "PROBE round $r open port1 virtual grid m0000001 virt 2 real 0" "$CLEAN" || { echo "round $r: opening: port 1 is not the virtual grid with the picture and a dark real grid"; bad=1; }
            grep -aq "PROBE round $r closed port1 fake real grid m0000001 virt -1 real 2" "$CLEAN" || { echo "round $r: closing: the real grid does not have port 1 and the picture"; bad=1; }
        done
        [ "$(seg switched-to-real real-key | awk -F, '$3 == 1' | wc -l)" = 1 ] || { echo "a key of the real grid did not reach the script after the switch back"; bad=1; }
        sed 's/\x1b\[[0-9;]*m//g' "$CLEAN" | grep -aE "failed|attempt to|stack traceback|error" | grep -v "ALSA\|SCRIPT ERROR\|load failed\|stdin" | head -3 | grep . && { echo "errors in the log"; bad=1; }
        return $bad
    }
    run "$VCNAME" vgrid_chord_ok
    # M45 (docs/port/phase-m45.md): the owner's case in the real program: a real grid in slot 2, slot 1 none; the virtual grid window five times open and closed: the slots stay, the real grid's picture is not touched
    S2NAME="window:virtual grid on and off five times with the real grid in slot 2 (slot 1 none): the slots stay as set, nothing is written to the real grid"
    vgrid_slot2_scenario() {
        S2="$(mktemp -d)"
        ln -s "$REPO" "$S2/norns"
        S2LOG="$T/vgrid-slot2.log"
        VERDANDI_TEST_HOOKS=1 NORNS_HOME="$S2" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_grid_slot2.lua" "$S2LOG" > /dev/null 2>&1
    }
    ! wanted "$S2NAME" || vgrid_slot2_scenario
    vgrid_slot2_ok() {
        local bad=0 start n
        grep -aq "PROBE grid slot2 done" "$S2LOG" || { echo "the probe did not finish"; bad=1; }
        start="$(grep -a 'PROBE realleds start' "$S2LOG" | head -1 | sed 's/.*realleds start //')"
        [ -n "$start" ] || { echo "the real grid has no picture at the start (the test is not set up)"; bad=1; }
        grep -aq "PROBE slots start none|fake re|none|none real on port 2" "$S2LOG" || { echo "setup: the real grid is not in slot 2: $(grep -a 'PROBE slots start' "$S2LOG")"; bad=1; }
        for n in 1 2 3 4 5; do
            grep -aq "PROBE round $n open slots virtual|fake re|none|none real on port 2 virt " "$S2LOG" || { echo "round $n open: slots or the real grid's port are wrong: $(grep -a "PROBE round $n open slots" "$S2LOG")"; bad=1; }
            grep -aq "PROBE round $n closed slots none|fake re|none|none real on port 2 virt -1" "$S2LOG" || { echo "round $n closed: slot 1 is not none again or the real grid left slot 2: $(grep -a "PROBE round $n closed slots" "$S2LOG")"; bad=1; }
            [ "$(grep -a "PROBE round $n open realleds" "$S2LOG" | sed 's/.*realleds //')" = "$start" ] || { echo "round $n open: the real grid's picture was changed"; bad=1; }
            [ "$(grep -a "PROBE round $n closed realleds" "$S2LOG" | sed 's/.*realleds //')" = "$start" ] || { echo "round $n closed: the real grid's picture was changed (it is not in slot 1: nothing is copied to it)"; bad=1; }
        done
        return $bad
    }
    run "$S2NAME" vgrid_slot2_ok
    # M71 (docs/port/phase-m71.md): SHARE of real grids in the real program, with two fake grids (a 128 and a 256) and the front on 127.0.0.1:12002 (norns' own OSC input is "the other program"): a blocked
    # port names the program, two grids shared at once, LEDs and keys both ways, removed from scripts and given back, unplug and replug while shared, ten times on and off, all off
    SHNAME="window:SHARE of real grids (two at once, LEDs and keys both ways, removed from scripts and given back, unplug and replug, ten times on and off, a blocked port names the program)"
    share_real_scenario() {
        SH="$(mktemp -d)"
        ln -s "$REPO" "$SH/norns"
        SHLOG="$T/share-real.log"
        VERDANDI_TEST_HOOKS=1 NORNS_HOME="$SH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_share_real.lua" "$SHLOG" > /dev/null 2>&1
    }
    ! wanted "$SHNAME" || share_real_scenario
    share_real_ok() {
        local bad=0
        pl() { grep -a "^PROBE $1" "$SHLOG" | head -1 | sed "s/^PROBE $1 *//"; }
        chk() { [ "$(pl "$1")" = "$2" ] || { echo "$1: wanted '$2', got '$(pl "$1")'"; bad=1; }; }
        grep -aq "PROBE done" "$SHLOG" || { echo "the probe did not finish"; bad=1; }
        chk "fake" "1 2"
        chk "devices" "2 true true"
        chk "real" "2 m1000001 m1000002 off off 16x8 16x16"
        chk "script connected" "true"
        chk "script keys before" "2"
        chk "blocked set" "-1 blocked: python3 blocked: python3"
        chk "blocked still in list" "true true"
        chk "share 1" "1 on"
        chk "share 2" "1 on"
        chk "removed from scripts" "0 false false false"
        chk "slot name kept" "fake128 m1000001"
        chk "listed" "2 true"
        pl "ids" | grep -Eq '^m1000001:[0-9]+,m1000002:[0-9]+$' || { echo "ids: each shared grid is a device of its own with its own id and port: $(pl ids)"; bad=1; }
        chk "leds 128" "2"
        chk "leds 256" "256"
        chk "keys to other" "3 1 1"
        chk "script keys while shared" "2"
        chk "share 1 off" "0 off"
        chk "given back" "1 true false true"
        chk "leds 128 after" "0"
        chk "leds 256 still" "256"
        chk "keys after give back" "0 4"
        chk "share 1 on" "1 on"
        chk "unplug" "true"
        chk "unplugged" "on 0 1 false 0"
        chk "replug" "true"
        chk "replugged" "on 1 1 false 0"
        chk "led after replug" "1"
        chk "keys after replug" "2"
        chk "ten times" "off 1 true true 0"
        chk "after ten times keys" "0 6"
        chk "off 2" "0"
        chk "all off" "2 off off 0"
        chk "m72 script leds" "3"
        chk "m72 share on" "1"
        chk "m72 dark at once" "0"
        chk "m72 other program lights" "1"
        chk "m72 share off" "0"
        chk "m72 script layout back" "3"
        return $bad
    }
    run "$SHNAME" share_real_ok
    # M46 (docs/port/phase-m46.md): the RIGHT mouse button latches a key of the virtual grid down (documented, in the hint line of the window): it stays down after the button is let go, a second right click lets it go
    # (one key-up), a left click on a latched key lets it go, a key held by the Shift latch is let go by a right click once (no second key-up later), Ctrl held changes nothing for the right button
    RCNAME="window:virtual grid right click latches a key (stays down, second right click lets go, left click lets go, Shift latch, Ctrl)"
    vgrid_rclick_scenario() {
        RC="$(mktemp -d)"
        ln -s "$REPO" "$RC/norns"
        mkdir -p "$RC/dust/code/probe"
        cp "$REPO/linux/tests/scripts/grid_time_probe.lua" "$RC/dust/code/probe/"
        RCLOG="$T/vgrid-rclick.log"
        VERDANDI_TEST_HOOKS=1 VP="$REPO/linux/tests/vgrid_pane_check.sh" NORNS_HOME="$RC" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_vgrid_rclick.lua" "$RCLOG" > /dev/null 2>&1
    }
    ! wanted "$RCNAME" || vgrid_rclick_scenario
    vgrid_rclick_ok() {
        local bad=0 seq
        seq="$(sed 's/\x1b\[[0-9;]*m//g' "$RCLOG" | awk -F'[\t ]' '/^PROBE gridkey/ { printf "%s,%s,%s ", $3, $4, $5 } /^PROBE mark / { printf "[%s] ", $3 }')"
        seg() { echo "$seq" | tr ' ' '\n' | awk -v a="[$1]" -v b="[$2]" '{ if ($1 == b) on = 0; if (on && $1 != "") print $1; if ($1 == a) on = 1 }'; }
        n() { grep -cx "$2" <<< "$1" || true; }
        grep -aq "PROBE vgrid rclick done" "$RCLOG" || { echo "the probe did not finish"; bad=1; }
        [ "$(seg start rclick-1 | tr '\n' ' ')" = "5,4,1 " ] || { echo "one right click: not exactly one key-down, and nothing after it (key stays down): $(seg start rclick-1 | tr '\n' ' ')"; bad=1; }
        [ "$(seg rclick-1 rclick-2 | tr '\n' ' ')" = "5,4,0 " ] || { echo "the second right click: not exactly one key-up: $(seg rclick-1 rclick-2 | tr '\n' ' ')"; bad=1; }
        [ "$(seg rclick-2 two-latched | tr '\n' ' ')" = "7,4,1 9,4,1 " ] || { echo "two right clicks: not two key-downs that stay: $(seg rclick-2 two-latched | tr '\n' ' ')"; bad=1; }
        [ "$(seg two-latched plain-left-elsewhere | tr '\n' ' ')" = "13,7,1 13,7,0 " ] || { echo "a plain left click elsewhere touched the latched keys: $(seg two-latched plain-left-elsewhere | tr '\n' ' ')"; bad=1; }
        [ "$(seg plain-left-elsewhere left-on-latched | tail -1)" = "7,4,0" ] || { echo "a left click on a latched key did not let it go: $(seg plain-left-elsewhere left-on-latched | tr '\n' ' ')"; bad=1; }
        [ "$(seg left-on-latched right-unlatch-last | tr '\n' ' ')" = "9,4,0 " ] || { echo "the right click on the last latched key: $(seg left-on-latched right-unlatch-last | tr '\n' ' ')"; bad=1; }
        [ "$(seg right-unlatch-last shift-latched | tr '\n' ' ')" = "11,3,1 " ] || { echo "the Shift latch (M41) did not hold its key: $(seg right-unlatch-last shift-latched | tr '\n' ' ')"; bad=1; }
        [ "$(seg shift-latched right-on-shift-latched | tr '\n' ' ')" = "11,3,0 " ] || { echo "a right click on a Shift-latched key: not exactly one key-up: $(seg shift-latched right-on-shift-latched | tr '\n' ' ')"; bad=1; }
        [ "$(seg right-on-shift-latched plain-left-after | tr '\n' ' ')" = "15,8,1 15,8,0 " ] || { echo "the plain left click after it sent a second key-up for the key or something else: $(seg right-on-shift-latched plain-left-after | tr '\n' ' ')"; bad=1; }
        [ "$(seg plain-left-after right-with-ctrl | tr '\n' ' ')" = "4,6,1 " ] || { echo "a right click with Ctrl held did not latch exactly one key-down: $(seg plain-left-after right-with-ctrl | tr '\n' ' ')"; bad=1; }
        [ "$(seg right-with-ctrl right-with-ctrl-off | tr '\n' ' ')" = "4,6,0 " ] || { echo "the next right click did not let the key go: $(seg right-with-ctrl right-with-ctrl-off | tr '\n' ' ')"; bad=1; }
        return $bad
    }
    run "$RCNAME" vgrid_rclick_ok
    # M25: the size and place of the main window are kept (<home>/main-window.conf) and put back at the next start, as on Windows; a place that no screen shows is not used, a size above the screen's is cut to it
    # M25: PIN on a desktop that cannot keep a window on top (anything but SDL's x11 driver, Wayland above all): it does not pretend
    run "window:PIN says it cannot when the video driver is not x11 (Wayland has no always-on-top request: state off, button dark, one plain sentence in the log)" linux/tests/pin_unavailable_test.sh
    run "window:main window size and place are kept and put back (a place that is off every screen, a monitor that was to the left, a size above the screen, a damaged file)" linux/tests/window_state_test.sh
    cp "$WH/window-device.png" "$WH/window-devices.png" "${SHOT_DIR:-/dev/null}" 2> /dev/null

    # the in-window menu and the file dialogs, once with a stub zenity answering, once against a mock of the
    # desktop portal (a service on a private session bus: the real portals need a desktop, see
    # docs/port/HARDWARE-CHECKLIST.md)
    menu_scenario() { # picker (zenity|portal)
        local picker="$1"
        MH="$(mktemp -d)"
        ln -s "$REPO" "$MH/norns"
        mkdir -p "$MH/dust/code/probe" "$MH/stub"
        # not under /tmp: files there are volatile and get copied, not linked (dust_import_volatile)
        MI="$(mktemp -d -p /var/tmp)"
        cp "$REPO/linux/tests/scripts/window_probe.lua" "$MH/dust/code/probe/"
        echo "RIFF" > "$MI/picked.wav"
        MLOG="$T/menu-$picker.log"
        if [ "$picker" = zenity ]; then
            printf '#!/bin/sh\nprintf "%%s\\n" "$@" >> "%s/zenity.args"\necho "%s/picked.wav"\n' "$MH" "$MI" > "$MH/stub/zenity"
            chmod +x "$MH/stub/zenity"
            PATH="$MH/stub:$PATH" NORNS_PICKER=zenity NORNS_HOME="$MH" "$REPO/linux/tests/norns_probe.sh" \
                "$REPO/linux/tests/probe_menu.lua" "$MLOG" > /dev/null 2>&1
        else
            # a private session bus with the mock on it; the probe (and norns) run inside
            dbus-run-session -- bash -c '
                '"$PY"' "$0/linux/tests/mock_portal.py" "$1/portal.log" "$2/picked.wav" &
                MOCK=$!
                sleep 1
                NORNS_PICKER=portal NORNS_HOME="$1" "$0/linux/tests/norns_probe.sh" "$0/linux/tests/probe_menu.lua" "$3" > /dev/null 2>&1
                kill $MOCK' "$REPO" "$MH" "$MI" "$MLOG" > /dev/null 2>&1
        fi
        ml() { grep -q "$1" "$MLOG"; }
        menu_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1"; bad=1; }; }
            chk "menu opened and closed" 'ml "PROBE menu done"'
            chk "screenshot png in dust" 'ls "$MH"/dust/Verdandi*.png'
            chk "gif in dust" 'ls "$MH"/dust/Verdandi*.gif'
            chk "the script's file dialog: audio from outside dust is linked into dust" '[ -L "$MH/dust/audio/mac/picked.wav" ]'
            chk "lua file dialog answered" 'ml "PROBE chosen.$MH/dust/audio/mac/picked.wav"'
            if [ "$picker" = zenity ]; then
                chk "zenity asked for a file (the script's dialog)" 'grep -q -- "--file-selection" "$MH/zenity.args"'
                chk "no dialog asked for several files: the Import items are gone (M27)" '! grep -q -- "--multiple" "$MH/zenity.args"'
            else
                chk "no OpenFile for several files: the Import items are gone (M27)" '! grep -q "\"multiple\": true" "$MH/portal.log"'
                chk "portal got OpenFile for one file" 'grep -q "\"multiple\": false" "$MH/portal.log"'
                chk "portal got a start folder" 'grep -q "\"current_folder\": \"/" "$MH/portal.log"'
            fi
            chk "Ctrl+Q ended norns" 'grep -q "norns gone" "$MH/probe.marks"'
            return $bad
        }
        if [ "$picker" = zenity ]; then
            run "window:menu, screenshot, gif, file dialog (zenity stub), quit; no import dialog" menu_ok
        else
            run "window:file dialog through the portal (mock portal on a private bus)" menu_ok
        fi
        if [ "$picker" = zenity ]; then
            menu_pixels() { # the open menu is dark where the device is light
                convert "$MH/menu-open.png" -crop 100x60+400+500 -colorspace Gray -format "%[fx:mean]" info: | awk '{ exit !($1 < 0.2) }'
            }
            run "window:menu drawn" menu_pixels
        fi
        rm -rf "$MI"
    }
    menu_scenario zenity
    PY=""
    for cand in python3 python3.12; do
        "$cand" -I -c "import gi" 2> /dev/null && PY="$cand" && break
    done
    if [ -n "$PY" ] && command -v dbus-run-session > /dev/null; then
        menu_scenario portal
    else
        skip "portal mock (python3 gi and dbus-run-session not installed)"
    fi
    # "Open the file dialog when a script loads a file": off by default (norns's own browser only), ticked in the window's menu (the dialog opens),
    # unticked (no dialog), saved in ui.conf, and after a restart the menu shows the tick and the dialog opens. a stub zenity counts the dialogs
    dialog_scenario() {
        DH="$(mktemp -d)"
        ln -s "$REPO" "$DH/norns"
        mkdir -p "$DH/dust/code/probe" "$DH/stub"
        DI="$(mktemp -d -p /var/tmp)"
        cp "$REPO/linux/tests/scripts/window_probe.lua" "$DH/dust/code/probe/"
        echo "RIFF" > "$DI/picked.wav"
        printf '#!/bin/sh\nprintf "%%s\\n" "$@" >> "%s/zenity.args"\necho "%s/picked.wav"\n' "$DH" "$DI" > "$DH/stub/zenity"
        chmod +x "$DH/stub/zenity"
        DLOG1="$T/dialog1.log"
        DLOG2="$T/dialog2.log"
        PATH="$DH/stub:$PATH" NORNS_PICKER=zenity NORNS_HOME="$DH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_file_dialog.lua" "$DLOG1" > /dev/null 2>&1
        cp "$DH/ui.conf" "$T/dialog-ui.conf" 2> /dev/null
        PATH="$DH/stub:$PATH" NORNS_PICKER=zenity NORNS_HOME="$DH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_file_dialog_restart.lua" "$DLOG2" > /dev/null 2>&1
        mark() { sed -n "s/^$1=//p" "$DH/probe.marks" 2> /dev/null | tail -1; }
        # the menu row of the item (x 300..600, y 173..199) in the three menu pictures
        row() { convert "$DH/$1" -crop 300x26+300+173 +repage -colorspace Gray -depth 8 gray:- | md5sum | cut -d' ' -f1; }
        rest() { convert "$DH/$1" -fill black -draw "rectangle 300,173 600,199" -colorspace Gray -depth 8 gray:- | md5sum | cut -d' ' -f1; }
        dialog_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1 (marks: $(tr '\n' ' ' < "$DH/probe.marks" 2> /dev/null))"; bad=1; }; }
            chk "the probe ran" 'grep -q "PROBE file dialog done" "$DLOG1" && grep -q "PROBE file dialog restart done" "$DLOG2"'
            chk "default: norns's own browser is up" 'grep -q "PROBE browser up.true" "$DLOG1"'
            chk "default: no system dialog opened" '[ "$(mark default_dialogs)" = 0 ]'
            chk "ticking in the menu saves file_dialog=1" '[ "$(mark saved_on)" = yes ]'
            chk "ticked: one dialog opened" '[ "$(mark ticked_dialogs)" = 1 ]'
            chk "ticked: the file it chose reaches the script" 'grep -q "PROBE fs result.*audio/mac/picked.wav" "$DLOG1"'
            chk "ticked: the browser is closed after the choice" 'grep -q "PROBE browser after dialog.false" "$DLOG1"'
            chk "unticking in the menu saves file_dialog=0" '[ "$(mark saved_off)" = yes ]'
            chk "unticked: no further dialog, without a restart" '[ "$(mark unticked_dialogs)" = 1 ]'
            chk "ui.conf has file_dialog=1 at the end" 'grep -q "^file_dialog=1" "$T/dialog-ui.conf"'
            chk "the menu shows the tick: the item's row differs between off and on" '[ "$(row menu-off.png)" != "$(row menu-on.png)" ]'
            chk "...and nothing else in the picture differs" '[ "$(rest menu-off.png)" = "$(rest menu-on.png)" ]'
            chk "after a restart the menu shows the tick without a click" '[ "$(row menu-restart.png)" = "$(row menu-on.png)" ]'
            chk "after a restart the dialog opens (the setting was loaded)" '[ "$(mark restart_dialogs)" = 2 ]'
            return $bad
        }
        run "window:file dialog only when ticked in the menu (off by default, saved, tick after a restart)" dialog_ok
        rm -rf "$DI"
    }
    dialog_scenario
    # M27: ext folders on Linux, in the real norns (docs/port/phase-m27.md): the functions are registered, a dropped folder becomes an ext folder (the event the window system sends, VERDANDI_TEST_HOOKS), the file browser's listing sees
    # it, a dropped file is refused and nothing is imported, the old import links (dust/audio/mac) are listed and removed with the original and a copy untouched, removing an ext folder takes away the link only, and with no folder chooser
    # (NORNS_PICKER=none) the page gets a plain sentence
    ext_scenario() {
        EH="$(mktemp -d)"
        ln -s "$REPO" "$EH/norns"
        ELOG="$T/ext-folders.log"
        VERDANDI_TEST_HOOKS=1 NORNS_PICKER=none NORNS_HOME="$EH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_ext_folders.lua" "$ELOG" > /dev/null 2>&1
        mark() { sed -n "s/^$1=//p" "$EH/probe.marks" 2> /dev/null | tail -1; }
        ext_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1 (marks: $(tr '\n' ' ' < "$EH/probe.marks" 2> /dev/null))"; bad=1; }; }
            chk "the probe ran" 'grep -q "PROBE ext folders done" "$ELOG"'
            chk "the ext functions are registered on Linux (list, add, remove, pick, sync, the old-link pair, the drop hook)" 'grep -q "PROBE ext registered.true.true.true.true.true.true.true" "$ELOG"'
            chk "SYSTEM > EXT FOLDERS exists on Linux" 'grep -q "PROBE ext system page.true" "$ELOG"'
            chk "the old import link is listed, the copy next to it is not" 'grep -q "PROBE legacy list.1.old.wav.ok" "$ELOG"'
            chk "a dropped folder becomes an ext folder" 'grep -q "PROBE drop folder.1.\[ext\] Drops Samples.ok" "$ELOG"'
            chk "a dropped file is refused: still one ext folder" 'grep -q "PROBE drop file.1\$" "$ELOG"'
            chk "a dropped file is not imported or copied (dust/audio has only the link and mac, dust/code is empty)" '[ "$(mark file_not_imported)" = yes ] && ! grep -q "dropped-file" "$EH/audio-after-drop.txt"'
            chk "the file browser's listing shows the folder as [ext] Drops Samples/" 'grep -q "PROBE browser sees.true" "$ELOG"'
            chk "the page opens from lua (the right-click item calls it; FILES since M53 C3, EXTRA where there is no FILES)" 'grep -q "PROBE page.FILES" "$ELOG"'
            chk "the old page EXTRA still opens by its own id" 'grep -q "PROBE old page by id.EXTRA" "$ELOG"'
            chk "a copy in the import folder is refused, never removed" 'grep -q "PROBE legacy refuse copy.false" "$ELOG" && [ "$(mark copy_stays)" = yes ]'
            chk "an old import link is removed: the link goes, the original stays" '[ "$(mark legacy_link_gone)" = yes ] && [ "$(mark legacy_original_stays)" = yes ]'
            chk "an ext folder is removed: the link goes, the files stay" '[ "$(mark ext_link_gone)" = yes ] && [ "$(mark ext_files_stay)" = yes ]'
            chk "no folder chooser: one plain sentence, no crash" 'grep -q "PROBE pick answer.true.no folder window: install zenity" "$ELOG"'
            return $bad
        }
        run "window:ext folders on Linux (registered, a dropped folder is added, a dropped file refused, old import links listed and removed, files never touched, no chooser: a plain sentence)" ext_ok
    }
    ext_scenario
    # the box styles in the real window (docs/port/box-style-plan.md): the pixel style from box.conf, "Show the page buttons" in the menu (saved, the row gone and not clickable, the page keys
    # still work), Ctrl+M mutes with the row hidden (the MUTE chip shows, the output level goes to -inf and back), the colours tint the aluminium style, and after a restart the look is still there
    box_scenario() {
        BH="$(mktemp -d)"
        ln -s "$REPO" "$BH/norns"
        mkdir -p "$BH/dust/code/probe"
        cp "$REPO/linux/tests/scripts/window_probe.lua" "$BH/dust/code/probe/"
        printf 'style=pixel\npreset=DARK\nbox=2C2E33\nkeys=444853\nencoders=5D6270\nbuttons=3A3D45\nfont=E4E6EA\nshow_buttons=1\n' > "$BH/box.conf"
        BLOG1="$T/box1.log"; BLOG2="$T/box2.log"
        NORNS_HOME="$BH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_box.lua" "$BLOG1" > /dev/null 2>&1
        cp "$BH/box.conf" "$T/box-after.conf" 2> /dev/null
        NORNS_HOME="$BH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_box_restart.lua" "$BLOG2" > /dev/null 2>&1
        mark() { sed -n "s/^$1=//p" "$BH/probe.marks" 2> /dev/null | tail -1; }
        # the window is centred on Xvfb's 1280 x 800 screen: a layout point (u, v) is the screen pixel (160 + u, 85 + v)
        px() { convert "$BH/$1" -format "%[hex:u.p{$2,$3}]" info:; }
        box_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1"; bad=1; }; }
            chk "the probe ran" 'grep -q "PROBE box done" "$BLOG1" && grep -q "PROBE box restart done" "$BLOG2"'
            chk "pixel style from box.conf: the box face is the BOX colour" '[ "$(px pix-shown.png 676 300)" = 2C2E33 ]'
            chk "pixel style: a button face is the BUTTONS colour (MIX), the shown row" '[ "$(px pix-shown.png 202 125)" = 3A3D45 ]'
            chk "pixel style: the window is not the aluminium one (the surround is the darker shade of the box)" '[ "$(px pix-shown.png 150 90)" != "" ]'
            chk "the menu item saves show_buttons=0" '[ "$(mark saved_hidden)" = yes ]'
            chk "hidden row: no button pixels where MIX and MUTE were" '[ "$(px pix-hidden.png 202 125)" = 2C2E33 ] && [ "$(px pix-hidden.png 1020 125)" = 2C2E33 ]'
            chk "hidden row: a click where MIX was opens nothing" 'grep -q "PROBE click on the hidden MIX, menu mode.false" "$BLOG1"'
            chk "hidden row: F1 still opens a page" 'grep -q "PROBE F1 with the row hidden, menu mode.true" "$BLOG1"'
            chk "F5 leaves the menu again" 'grep -q "PROBE F5 back, menu mode.false" "$BLOG1"'
            chk "Ctrl+M mutes with the row hidden (the output level is -inf)" 'grep -q "PROBE output level muted.-inf" "$BLOG1"'
            chk "the MUTE chip is drawn while muted although the row is hidden" '[ "$(px pix-muted.png 1020 125)" = E4E6EA ] && [ "$(px pix-muted.png 202 125)" = 2C2E33 ]'
            chk "Ctrl+M again unmutes (the level is back) and the chip goes" 'grep -q "PROBE output level unmuted.0.0" "$BLOG1" && [ "$(px pix-unmuted.png 1020 125)" = 2C2E33 ]'
            chk "the colours tint the aluminium style: a blue box" '[ "$(px alu-blue.png 676 300)" = 678FB9 ]'
            chk "box.conf: aluminium, 3B6EA8, the look is DARK~" 'grep -q "PROBE box.conf.aluminium.3B6EA8.DARK.DARK~" "$BLOG1"'
            chk "box.conf has the style, the colour and the hidden row" 'grep -q "^style=aluminium" "$T/box-after.conf" && grep -q "^box=3B6EA8" "$T/box-after.conf" && grep -q "^show_buttons=0" "$T/box-after.conf"'
            chk "after a restart: the style, the colour and the label are remembered" 'grep -q "PROBE restart.aluminium.3B6EA8.DARK.false" "$BLOG2"'
            chk "after a restart: the blue box is drawn and the row is still hidden" '[ "$(px restart.png 676 300)" = 678FB9 ]'
            return $bad
        }
        run "window:box styles (pixel from box.conf, hide the row from the menu, Ctrl+M with the row hidden, tinted aluminium, remembered after a restart)" box_ok
        rm -rf "$BH"
    }
    box_scenario
    # the colour picker in the real window (docs/port/colour-picker-plan.md): K3 on a colour row opens it, the box changes live while it is open and no file is written, K2 gives the colour back, K3 keeps it once
    picker_scenario() {
        PH="$(mktemp -d)"
        ln -s "$REPO" "$PH/norns"
        mkdir -p "$PH/dust/code/probe"
        cp "$REPO/linux/tests/scripts/window_probe.lua" "$PH/dust/code/probe/"
        printf 'style=pixel\npreset=DARK\nbox=2C2E33\nkeys=444853\nencoders=5D6270\nbuttons=3A3D45\nfont=E4E6EA\nshow_buttons=1\n' > "$PH/box.conf"
        PLOG="$T/picker.log"
        NORNS_HOME="$PH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_picker.lua" "$PLOG" > /dev/null 2>&1
        pmark() { sed -n "s/^$1=//p" "$PH/probe.marks" 2> /dev/null | tail -1; }
        ppx() { convert "$PH/$1" -format "%[hex:u.p{$2,$3}]" info:; }
        picker_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1"; bad=1; }; }
            local live kept
            live="$(sed -n 's/^PROBE picker live[[:space:]]//p' "$PLOG" | tail -1)"
            kept="$(sed -n 's/^PROBE picker keep[[:space:]]//p' "$PLOG" | tail -1)"
            chk "the probe ran" 'grep -q "PROBE picker kept" "$PLOG"'
            chk "K3 on the KEYS row opens the picker" 'grep -q "PROBE picker open.true.PICKER" "$PLOG"'
            chk "the key (K1, layout 100 188) is the KEYS colour before" '[ "$(ppx pk-before.png 260 273)" = 444853 ]'
            chk "opening the picker changes nothing: the key is still 444853 and no file was written" '[ "$(ppx pk-open.png 260 273)" = 444853 ] && [ "$(pmark conf_same_open)" = yes ]'
            chk "live: the key is drawn with the picked colour ($live) while the picker is open" '[ -n "$live" ] && [ "$(ppx pk-live.png 260 273)" = "$live" ] && [ "$live" != 444853 ]'
            chk "live: box.conf is not written" '[ "$(pmark conf_same_live)" = yes ]'
            chk "K2: the picker is closed, the page is back, the stored colour is the old one" 'grep -q "PROBE picker cancelled.false.BOX.444853" "$PLOG"'
            chk "K2: the key shows the old colour again and no file was written" '[ "$(ppx pk-cancel.png 260 273)" = 444853 ] && [ "$(pmark conf_same_cancel)" = yes ]'
            chk "K3: the page is back and the colour is stored" 'grep -q "PROBE picker kept.BOX.$kept" "$PLOG" && [ -n "$kept" ]'
            chk "K3: the key shows it and box.conf has it" '[ "$(ppx pk-kept.png 260 273)" = "$kept" ] && grep -q "^keys=$kept" "$PH/box.conf"'
            return $bad
        }
        run "window:colour picker (opens from a colour row, the box changes live without a file, K2 gives it back, K3 keeps it once)" picker_ok
        mkdir -p "${SHOT_DIR:-/dev/null}" 2> /dev/null
        cp "$PH/pk-live.png" "${SHOT_DIR:-/dev/null}/picker-live.png" 2> /dev/null
        cp "$PH/pk-live.png" "$T/picker-live-full.png" 2> /dev/null
        rm -rf "$PH"
    }
    picker_scenario
    # MIDI MAP in the real window (docs/port/midi-map-plan.md): a pick is armed from the page, a click on E2 picks it (and does not turn it), a controller playing into Verdandi:midi_in through JACK MIDI is learned,
    # then it drives E2 for the script, which also receives every message, and a CC key presses K2
    midimap_scenario() {
        if ! cc -std=gnu11 "$REPO/linux/tests/midimap_send.c" -o "$T/midimap_send" $(pkg-config --cflags --libs jack) 2> /dev/null; then
            skip "window:MIDI MAP (the JACK sender did not build)"
            return
        fi
        MH="$(mktemp -d)"
        ln -s "$REPO" "$MH/norns"
        mkdir -p "$MH/dust/code/probe"
        cp "$REPO/linux/tests/scripts/window_probe.lua" "$MH/dust/code/probe/"
        printf 'style=pixel\npreset=DARK\nbox=2C2E33\nkeys=444853\nencoders=5D6270\nbuttons=3A3D45\nfont=E4E6EA\nshow_buttons=1\n' > "$MH/box.conf"
        MLOG="$T/midimap.log"
        MMS="$T/midimap_send" NORNS_HOME="$MH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_midimap.lua" "$MLOG" > /dev/null 2>&1
        mmpx() { convert "$MH/$1" -format "%[hex:u.p{$2,$3}]" info:; }
        midimap_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1"; bad=1; }; }
            chk "the probe ran" 'grep -q "PROBE midimap done" "$MLOG"'
            chk "K3 on LEARN arms a pick" 'grep -q "PROBE learn state.pick" "$MLOG"'
            chk "a click on E2 in the window picks it (LISTEN, target e2) and does not turn it" 'grep -q "PROBE picked.listen.e2" "$MLOG" && ! grep -q "PROBE enc.2" <(sed -n "1,/PROBE picked/p" "$MLOG")'
            chk "the controller playing through JACK MIDI is learned: CC 71, two's complement, ANY device" 'grep -q "PROBE learned.idle.cc.71.rel2c.ANY" "$MLOG"'
            chk "the script received every message while it was learned and mapped" '[ "$(grep -c "PROBE script.cc.71" "$MLOG")" -ge 9 ] && grep -q "PROBE script.cc.9.5" "$MLOG"'
            chk "a mapped CC turns E2 for the script (E2 up)" 'grep -q "PROBE enc.2.1" "$MLOG"'
            chk "an unmapped CC (9) did nothing to the encoders" '! grep -q "PROBE enc.[13]" "$MLOG"'
            chk "a CC key presses and releases K2 for the script" 'grep -q "PROBE key.2.1" "$MLOG" && grep -q "PROBE key.2.0" "$MLOG"'
            chk "midimap.conf has the mapping" 'grep -q "^e2.num=71" "$MH/midimap.after" && grep -q "^e2.mode=rel2c" "$MH/midimap.after" && grep -q "^k2.num=85" "$MH/midimap.after"'
            chk "the pick is visible: the banner (white) and the window toast differ from the idle page" '[ "$(mmpx mm-listen.png 710 425)" = FFFFFF ] && [ "$(mmpx mm-idle.png 710 425)" != FFFFFF ]'
            return $bad
        }
        run "window:MIDI MAP (pick armed from the page, a click on E2 picks it, learned from JACK MIDI, drives E2 and K2 for the script that also sees every message)" midimap_ok
        mkdir -p "${SHOT_DIR:-/dev/null}" 2> /dev/null
        cp "$MH/mm-listen.png" "${SHOT_DIR:-/dev/null}/midimap-learn.png" 2> /dev/null
        cp "$MH/mm-listen.png" "$T/midimap-learn-full.png" 2> /dev/null
        rm -rf "$MH"
    }
    midimap_scenario
    # the MIDI actions in the real window (docs/port/midi-actions-plan.md): pads of a controller through JACK MIDI do what the buttons do (the mouse and the MIDI path give the same result: the TAPE page, MUTE, the keys
    # window; also with the row of buttons hidden), the screenshot is a file, fullscreen needs the detached screen, detach docks and undocks, the master switch OFF stops the actions but not E2 and K2, Ctrl+Shift+M works from the
    # norns window and the screen window, the menu item (17th, F10 and Return) ticks and unticks and is saved, and after a restart the menu and the actions follow the saved switch
    actions_scenario() {
        if [ ! -x "$T/midimap_send" ] && ! cc -std=gnu11 "$REPO/linux/tests/midimap_send.c" -o "$T/midimap_send" $(pkg-config --cflags --libs jack) 2> /dev/null; then
            skip "window:MIDI actions (the JACK sender did not build)"
            return
        fi
        AH="$(mktemp -d)"
        ln -s "$REPO" "$AH/norns"
        mkdir -p "$AH/dust/code/probe"
        cp "$REPO/linux/tests/scripts/window_probe.lua" "$AH/dust/code/probe/"
        printf 'style=pixel\npreset=DARK\nbox=2C2E33\nkeys=444853\nencoders=5D6270\nbuttons=3A3D45\nfont=E4E6EA\nshow_buttons=1\n' > "$AH/box.conf"
        ALOG="$T/actions1.log"
        ALOG2="$T/actions2.log"
        rm -f "$AH/pin_report.log"
        VERDANDI_TEST_HOOKS=1 MMS="$T/midimap_send" DC="$REPO/linux/tests/detach_check.sh" NORNS_HOME="$AH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_actions.lua" "$ALOG" > /dev/null 2>&1
        cp "$AH/midimap.conf" "$T/actions-midimap.conf" 2> /dev/null
        for _ in $(seq 1 60); do pgrep -x norns > /dev/null || break; sleep 1; done # the first norns must be gone, or the second start only raises its window
        MMS="$T/midimap_send" DC="$REPO/linux/tests/detach_check.sh" NORNS_HOME="$AH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_actions_restart.lua" "$ALOG2" > /dev/null 2>&1
        amark() { sed -n "s/^$1=//p" "$AH/probe.marks" 2> /dev/null | tail -1; }
        alg() { grep -a -- "PROBE $2" "$1" | tail -1 | sed "s/.*PROBE $2[[:space:]]*//; s/[[:space:]][[:space:]]*/ /g"; }
        apic() { convert "$AH/$1" -colorspace Gray -depth 8 gray:- | md5sum | cut -d' ' -f1; }
        # the tick of the menu item: where the ON and OFF pictures differ (a small region), in the picture of the restart moved by how far the window moved (it does not start where it was)
        tickreg() { compare -metric AE "$AH/menu-on.png" "$AH/menu-off.png" -compose src "$AH/tick-diff.png" > /dev/null 2>&1; convert "$AH/tick-diff.png" -format "%@" info: 2> /dev/null; }
        pcrop() { # file dx dy
            local g w h x y; g="$(tickreg)"; w="${g%%x*}"; h="${g#*x}"; h="${h%%+*}"; x="${g#*+}"; x="${x%%+*}"; y="${g##*+}"
            convert "$AH/$1" -crop "${w}x${h}+$((x + $2))+$((y + $3))" +repage -colorspace Gray -depth 8 gray:- | md5sum | cut -d' ' -f1
        }
        wpos() { local g; g="$(amark "$1")"; g="${g#*+}"; echo "${g%%+*} ${g##*+}"; } # win geometry mark -> X Y
        restart_dx() { local a b; a="$(wpos win1)"; b="$(wpos win2)"; echo $(( ${b% *} - ${a% *} )) $(( ${b#* } - ${a#* } )); }
        actions_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1 (marks: $(tr '\n' ' ' < "$AH/probe.marks" 2> /dev/null | cut -c1-600))"; bad=1; }; }
            chk "the probes ran" 'grep -aq "PROBE actions done" "$ALOG" && grep -aq "PROBE actions restart done" "$ALOG2"'
            chk "the actions were set and the switch started ON" '[ "$(alg "$ALOG" start)" = "true 8" ]'
            chk "TAPE: the MIDI note and the mouse give the same state (the menu open on the TAPE page)" '[ -n "$(alg "$ALOG" "mouse tape")" ] && [ "$(alg "$ALOG" "mouse tape")" = "$(alg "$ALOG" "midi tape")" ] && alg "$ALOG" "midi tape" | grep -q "true.TAPE"'
            chk "MUTE: the MIDI note and the mouse give the same level, muted then unmuted" '[ "$(alg "$ALOG" "mouse mute1")" = "$(alg "$ALOG" "midi mute1")" ] && [ "$(alg "$ALOG" "mouse mute2")" = "$(alg "$ALOG" "midi mute2")" ] && [ "$(alg "$ALOG" "mouse mute1")" != "$(alg "$ALOG" "mouse mute2")" ]'
            chk "PIN: the mouse and the MIDI note turn it on (1) and off (0) alike" 'pn() { sed -n "s/^pin report $1: state=\\([01]\\) lit=\\([01]\\).*/\\1\\2/p" "$AH/pin_report.log" | tail -1; }; [ "$(pn 11)" = 11 ] && [ "$(pn 12)" = 00 ] && [ "$(pn 13)" = 11 ] && [ "$(pn 14)" = 00 ]' 'cat "$AH/pin_report.log"'
            chk "the row of buttons hidden: MUTE by MIDI still works, with the same levels" '[ "$(alg "$ALOG" "hidden mute1")" = "$(alg "$ALOG" "mouse mute1")" ] && [ "$(alg "$ALOG" "hidden mute2")" = "$(alg "$ALOG" "mouse mute2")" ]'
            chk "the screenshot action makes one file" '[ "$(amark shots_after)" = "$(( $(amark shots_before) + 1 ))" ]'
            chk "fullscreen with the screen docked: no screen window appears and norns lives" '[ "$(amark docked_screens)" = 0 ] && [ "$(amark docked_alive)" = yes ]'
            chk "the switch OFF: no mapped action fires (not MUTE, not TAPE) ..." '[ "$(alg "$ALOG" "off mute" | cut -d" " -f1)" = "$(alg "$ALOG" "mouse mute2")" ] && alg "$ALOG" "off mute" | grep -q "false\."'
            chk "... while E2 and K2 mappings keep working" 'grep -aq "PROBE enc.2.1" "$ALOG" && grep -aq "PROBE key.2.1" "$ALOG" && grep -aq "PROBE key.2.0" "$ALOG"'
            chk "Ctrl+Shift+M in the norns window turns it on and saves actions=1" '[ "$(alg "$ALOG" "shortcut norns")" = true ] && [ "$(amark conf_shortcut_on)" = yes ]'
            chk "then the pad mutes and unmutes again" '[ "$(alg "$ALOG" "on mute")" = "$(alg "$ALOG" "mouse mute1")" ] && [ "$(alg "$ALOG" "on unmute")" = "$(alg "$ALOG" "mouse mute2")" ]'
            chk "detach by MIDI opens the screen window (1)" '[ "$(amark detached_screens)" = 1 ]'
            chk "fullscreen by MIDI: the saved state says fullscreen=1, again fullscreen=0" '[[ "$(amark conf_fs_on)" == *fullscreen=1* && "$(amark conf_fs_off)" == *fullscreen=0* ]]'
            chk "Ctrl+Shift+M in the screen window turns it off and on" '[ "$(alg "$ALOG" "shortcut screen off")" = false ] && [ "$(alg "$ALOG" "shortcut screen on")" = true ]'
            chk "detach by MIDI again docks the screen (0)" '[ "$(amark redocked_screens)" = 0 ]'
            chk "the menu item: Return unticks it, the switch is off and midimap.conf says actions=0" '[ "$(alg "$ALOG" "menu off")" = false ] && [ "$(amark conf_menu_off)" = yes ] && grep -q "^actions=0" "$T/actions-midimap.conf"'
            chk "the tick is seen: the menu picture differs between ON and OFF" '[ "$(apic menu-on.png)" != "$(apic menu-off.png)" ]'
            chk "after a restart the switch is off and the actions are still set" '[ "$(alg "$ALOG2" "restart state")" = "false 38" ]'
            chk "after a restart the menu shows the tick OFF without a click (the item's tick region looks as in the OFF picture, not as in the ON picture)" 'read dx dy <<< "$(restart_dx)"; [ "$(pcrop menu-restart.png $dx $dy)" = "$(pcrop menu-off.png 0 0)" ] && [ "$(pcrop menu-restart.png $dx $dy)" != "$(pcrop menu-on.png 0 0)" ]'
            chk "after a restart the pad does nothing while OFF (restart: $(alg "$ALOG2" "restart pad off"), unmuted level: $(alg "$ALOG" "mouse mute2"); log: $(grep -a "PROBE restart" "$ALOG2" | tr '\n\t' '  ' | cut -c1-300))" '[ "$(alg "$ALOG2" "restart pad off")" = "$(alg "$ALOG" "mouse mute2")" ]'
            chk "the menu item turns it on again and the pad mutes" '[ "$(alg "$ALOG2" "restart menu on")" = true ] && [ "$(alg "$ALOG2" "restart pad on")" = "$(alg "$ALOG" "mouse mute1")" ]'
            chk "the capture of the ACTIONS list exists" '[ -s "$AH/actions-list.png" ]'
            return $bad
        }
        run "window:MIDI actions (pads do what the buttons do: same effect as the mouse, hidden row, screenshot, fullscreen, detach, master switch by page, shortcut and menu tick, saved and restored)" actions_ok
        mkdir -p "${SHOT_DIR:-/dev/null}" 2> /dev/null
        cp "$AH/actions-list.png" "${SHOT_DIR:-/dev/null}/actions-list-real.png" 2> /dev/null
        cp "$AH/actions-list.png" "$T/actions-list-full.png" 2> /dev/null
        rm -rf "$AH"
    }
    actions_scenario
    # quick script changes with the virtual grid and arc open and a mapped controller playing (docs/port/KNOWN-ISSUES.md 29): the last script starts every time, no error in the clear or the removal of devices
    rapid_scenario() {
        if [ ! -x "$T/midimap_send" ]; then
            skip "window:quick script changes (the JACK sender did not build)"
            return
        fi
        RH="$(mktemp -d)"
        ln -s "$REPO" "$RH/norns"
        mkdir -p "$RH/dust/code/probe"
        cp "$REPO/linux/tests/scripts/rapid_a.lua" "$REPO/linux/tests/scripts/rapid_b.lua" "$REPO/linux/tests/scripts/window_probe.lua" "$RH/dust/code/probe/"
        RLOG="$T/rapid.log"
        MMS="$T/midimap_send" NORNS_HOME="$RH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_rapid_load.lua" "$RLOG" > /dev/null 2>&1
        rapid_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1"; bad=1; }; }
            chk "the probe ran" 'grep -aq "PROBE rapid done" "$RLOG"'
            chk "after five quick changes the last script (a) started and no load is pending" 'grep -aq "PROBE last.false.rapid_a" "$RLOG" && [ "$(grep -a "PROBE init" "$RLOG" | tail -n 3 | grep -c "init a")" -ge 1 ]'
            chk "after devices came and went during three more changes the last script (b) is running" 'grep -aq "PROBE last2.false.rapid_b" "$RLOG"'
            chk "no error in the clear or in a device removal (no traceback, no grid.lua / arc.lua error, no failed step)" '! grep -aE "attempt to index|stack traceback|script clear: .* failed|hook: .* failed|remove failed" "$RLOG"'
            chk "a call through the pointer of a removed grid is ignored and said (no write into freed memory), and the removed device is gone from grid.devices" 'grep -aq "PROBE grid devices after close.true" "$RLOG" && grep -aq "this grid or arc is gone" "$RLOG" && grep -aq "PROBE grid rows of a gone grid.0" "$RLOG"'
            chk "clicks on the window after the churn did not crash it" 'grep -aq "PROBE clicks done" "$RLOG"'
            chk "no crash report" '[ -z "$(ls "$RH"/logs/crash 2>/dev/null)" ]'
            return $bad
        }
        run "window:quick script changes (five loads before the engine of the one before is reported, devices coming and going, a controller playing: the last script starts, no error)" rapid_ok
        rm -rf "$RH"
    }
    rapid_scenario
    # the serialosc note in the real window (docs/port/KNOWN-ISSUES.md 33): the toast pill on the box and on the detached screen window and the guide on the norns screen; every line the page draws is measured with the real font
    toast_scenario() {
        TH2="$(mktemp -d)"
        ln -s "$REPO" "$TH2/norns"
        mkdir -p "$TH2/dust/code/probe"
        cp "$REPO/linux/tests/scripts/window_probe.lua" "$TH2/dust/code/probe/"
        TLOG2="$T/toast.log"
        DC="$REPO/linux/tests/detach_check.sh" NORNS_HOME="$TH2" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_toast.lua" "$TLOG2" > /dev/null 2>&1
        toast_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1"; bad=1; }; }
            chk "the probe ran" 'grep -aq "PROBE toast done" "$TLOG2"'
            chk "the list of SYSTEM > DEVICES fits the screen (widest line 128 or less)" '[ "$(grep -a "PROBE devices list widest" "$TLOG2" | tail -n 1 | awk "{print \$NF}" | cut -d. -f1)" -le 128 ]'
            chk "every line of the SERIALOSC guide fits the screen" '[ "$(grep -a "PROBE guide widest" "$TLOG2" | tail -n 1 | awk "{print \$(NF-1)}" | cut -d. -f1)" -le 128 ]'
            chk "every line of the question fits the screen" '[ "$(grep -a "PROBE question widest" "$TLOG2" | tail -n 1 | awk "{print \$(NF-1)}" | cut -d. -f1)" -le 128 ]'
            chk "the captures exist" '[ -s "$TH2/serialosc-note.png" ] && [ -s "$TH2/serialosc-devices.png" ] && [ -s "$TH2/serialosc-screen.png" ]'
            return $bad
        }
        run "window:the serialosc note fits its border (the toast on the box and on the screen window, the guide on the norns screen, measured)" toast_ok
        mkdir -p "${SHOT_DIR:-/dev/null}" 2> /dev/null
        cp "$TH2/serialosc-note.png" "${SHOT_DIR:-/dev/null}/serialosc-note.png" 2> /dev/null
        cp "$TH2/serialosc-devices.png" "${SHOT_DIR:-/dev/null}/serialosc-devices.png" 2> /dev/null
        cp "$TH2/serialosc-screen.png" "$T/serialosc-screen-full.png" 2> /dev/null
        rm -rf "$TH2"
    }
    toast_scenario
    # the virtual grid (F6), keys (F7) and arc (F8) windows: the norns window keeps its size and position while they open and close again and again, from the norns window and from their own window, also with the detached
    # screen window open; each closes with the key that opens it (F7 did not close the keys window: its key events never reached norns)
    window_toggle_scenario() {
        TH="$(mktemp -d)"
        ln -s "$REPO" "$TH/norns"
        mkdir -p "$TH/dust/code/probe"
        cp "$REPO/linux/tests/scripts/window_probe.lua" "$TH/dust/code/probe/"
        printf 'style=pixel\npreset=DARK\nbox=2C2E33\nkeys=444853\nencoders=5D6270\nbuttons=3A3D45\nfont=E4E6EA\nshow_buttons=1\n' > "$TH/box.conf"
        TLOG="$T/toggle.log"
        NORNS_HOME="$TH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_toggle.lua" "$TLOG" > /dev/null 2>&1
        toggle_ok() {
            grep -q "PROBE toggle done" "$TLOG" || { echo "missing: the probe ran"; return 1; }
            python3 -I - "$TH/probe.marks" << 'PY'
import sys
m = dict(l.rstrip("\n").split("=", 1) for l in open(sys.argv[1]) if "=" in l)
bad = []
base = m.get("base")
if base is None or not base.startswith("800x516+"):
    bad.append("the norns window could not be set to 800 x 516 (base=%s)" % base)
for k, v in m.items():
    if k.endswith("_main") and v != base:
        bad.append("the norns window changed at %s: %s instead of %s" % (k, v, base))
    elif "keys" in k and not k.endswith("_main"):
        # M25: F7 is PIN (always on top) on Linux as on Windows: no keyboard window opens, whatever the count of windows named keys is at "open" or "closed"
        if v != "0":
            bad.append("%s: %s window(s) named keys, wanted 0 (F7 is PIN, it opens no window)" % (k, v))
    elif "_open" in k and not k.endswith("_main") and v != "1":
        bad.append("%s: %s window(s), wanted 1 (the key did not open it)" % (k, v))
    elif "_closed" in k and not k.endswith("_main") and v != "0":
        bad.append("%s: %s window(s), wanted 0 (the key did not close it)" % (k, v))
for need in ("grid_open1", "arc_open2", "keys_closed1", "keys_closed2", "all_open_keys", "all_closed_keys", "d_keys_closed1", "d_arc_closed2", "d_grid_open2"):
    if need not in m:
        bad.append("no mark %s" % need)
if m.get("detached") != "1" or m.get("d_screen_still") != "1":
    bad.append("the detached screen window was not open (detached=%s, still=%s)" % (m.get("detached"), m.get("d_screen_still")))
for b in bad:
    print("missing: " + b)
sys.exit(1 if bad else 0)
PY
        }
        run "window:grid, keys and arc windows open and close with F6, F7, F8 again and again (from the norns window and from their own window, with the screen detached) and the norns window keeps its size and position" toggle_ok
        rm -rf "$TH"
    }
    window_toggle_scenario
    # the virtual arc from the keyboard and from MIDI in the real window (docs/port/arc-plan.md): 5/6 T/Y G/H B/N with the arc window in front (tier 1) and with the norns window in front (tier 2), a held key repeats and
    # its release steps nothing, no other key and no key in the menu turns it, a click on a ring while a learn is armed picks it, a CC played through JACK MIDI is learned and turns that ring, a closed window is not turned
    arc_scenario() {
        if [ ! -x "$T/midimap_send" ]; then
            skip "window:arc (the JACK sender did not build)"
            return
        fi
        AH="$(mktemp -d)"
        ln -s "$REPO" "$AH/norns"
        mkdir -p "$AH/dust/code/probe"
        cp "$REPO/linux/tests/scripts/window_probe.lua" "$AH/dust/code/probe/"
        printf 'style=pixel\npreset=DARK\nbox=2C2E33\nkeys=444853\nencoders=5D6270\nbuttons=3A3D45\nfont=E4E6EA\nshow_buttons=1\n' > "$AH/box.conf"
        ALOG="$T/arc.log"
        MMS="$T/midimap_send" NORNS_HOME="$AH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_arc.lua" "$ALOG" > /dev/null 2>&1
        # the arc deltas between two markers of the log, one "ring delta" per line
        between() { sed -n "/$1/,/$2/p" "$ALOG" | sed -n 's/^PROBE arcdelta[[:space:]]*\([0-9]*\)[[:space:]]*\(-*[0-9]*\)$/\1 \2/p' | tr '\n' ','; }
        arc_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1 (got: $(eval "${3:-true}"))"; bad=1; }; }
            chk "the probe ran" 'grep -q "PROBE arc done" "$ALOG"'
            chk "tier 1, the arc window in front: 5, y, shift+g, b = ring 1 left, 2 right, 3 left fine, 4 left" '[ "$(between "PROBE window init" "PROBE tier1 done")" = "1 -16,2 16,3 -4,4 -16," ]' 'between "PROBE window init" "PROBE tier1 done"'
            chk "tier 2, the norns window in front: 6 and n" '[ "$(between "PROBE tier1 done" "PROBE tier2 done")" = "1 16,4 16," ]' 'between "PROBE tier1 done" "PROBE tier2 done"'
            chk "a held key repeats, in steps of 16, and nothing comes after the release" '[ "$(between "PROBE tier2 done" "PROBE hold done" | tr "," "\n" | grep -c "^2 -16$")" -ge 3 ] && [ "$(between "PROBE tier2 done" "PROBE hold done" | tr "," "\n" | grep -vc "^2 -16$")" = 0 ] && [ -z "$(between "PROBE hold done" "PROBE other keys done")" ]'
            chk "the keys 1 and 2 do not turn the arc" '[ -z "$(between "PROBE hold done" "PROBE other keys done")" ]'
            chk "with a text entry open and the arc window in front the keys 5 y 6 are typed into the entry and turn nothing" 'grep -q "PROBE entry text.5y6.true" "$ALOG" && [ -z "$(between "PROBE other keys done" "PROBE entry text")" ]' 'between "PROBE other keys done" "PROBE entry text"'
            chk "after the entry the key 5 turns ring 1 again" '[ "$(between "PROBE entry text" "PROBE after entry done")" = "1 -16," ]' 'between "PROBE entry text" "PROBE after entry done"'
            chk "in the menu the keys are not the arc (H there is the colour picker's)" '[ -z "$(between "PROBE after entry done" "PROBE menu keys done")" ]'
            chk "a learn is armed from the page" 'grep -q "PROBE learn state.pick" "$ALOG"'
            chk "a click on ring 3 picks it and does not turn it" 'grep -q "PROBE picked.listen.a3" "$ALOG" && [ -z "$(between "PROBE learn state" "PROBE picked")" ]'
            chk "the controller played through JACK MIDI is learned for A3: CC 76, offset binary" 'grep -q "PROBE learned.idle.cc.76.relob" "$ALOG"'
            chk "the learned CC turns ring 3: 8 ticks a unit, the right way" '[ "$(between "PROBE learned" "PROBE arc closed done")" = "3 8,3 -8,3 16," ]' 'between "PROBE learned" "PROBE arc closed done"'
            chk "with the arc window closed a mapped CC turns nothing" '[ "$(between "PROBE learned" "PROBE arc done")" = "3 8,3 -8,3 16," ]' 'between "PROBE learned" "PROBE arc done"'
            chk "WATCH shows what the unit sends: CC 76, offset binary, six values" 'grep -q "PROBE watch.76.relob.LOOKS LIKE REL OFS.6" "$ALOG"'
            chk "midimap.conf has the arc mapping" 'grep -q "^a3.num=76" "$AH/midimap.after" && grep -q "^a3.mode=relob" "$AH/midimap.after" && grep -q "^a3.gain=8" "$AH/midimap.after"'
            return $bad
        }
        run "window:virtual arc from the keyboard (both windows, hold, release) and from MIDI (learn by clicking the ring, ticks, closed window)" arc_ok
        mkdir -p "${SHOT_DIR:-/dev/null}" 2> /dev/null
        cp "$AH/watch-real.png" "${SHOT_DIR:-/dev/null}/arc-watch.png" 2> /dev/null
        rm -rf "$AH"
    }
    arc_scenario

    # the left-button drag in the real arc window with real mouse events (xdotool), Windows 0.10.5 (docs/port/phase-m14.md): ARC DRAG up and down (up clockwise, 12 ticks a pixel, a lap of 1024 in 85 pixels; Shift is not here, see probe_arc_drag.lua),
    # round the ring, the drag goes on outside the window until the button is let go, nothing turns after the release, ring 3 only turns ring 3, the right button and the wheel as before, the window never moves
    # M66 (docs/port/phase-m66.md): the places of the grid and arc windows in the real program: saved per window when the owner moves it, put back when it is closed and opened, moved back onto the screen when it was
    # left far off every screen, kept over a restart, RESET WINDOWS deletes the files and the windows go back to the automatic places (the move is made by the CI hook _norns.pane_test: xdotool under Xvfb has no window manager to drag with)
    window_pos_scenario() {
        WH="$(mktemp -d)"
        ln -s "$REPO" "$WH/norns"
        mkdir -p "$WH/dust/code/probe"
        cp "$REPO/linux/tests/scripts/window_probe.lua" "$WH/dust/code/probe/"
        export VERDANDI_TEST_HOOKS=1
        NORNS_HOME="$WH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_window_pos.lua" "$T/window-pos.log" > /dev/null 2>&1
        cp "$WH/pane_report.log" "$T/pane1.log" 2> /dev/null
        NORNS_HOME="$WH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_window_pos2.lua" "$T/window-pos2.log" > /dev/null 2>&1
        unset VERDANDI_TEST_HOOKS
        rep() { grep -a "pane report $1:" "$WH/pane_report.log" | tail -1; }
        fld() { rep "$1" | sed -n "s/.* $2=\([^ ]*\).*/\1/p"; }
        pos_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1 (got: $(eval "${3:-true}"))"; bad=1; }; }
            chk "the probe ran" 'grep -q "PROBE pos done" "$T/window-pos.log" && grep -q "PROBE pos2 done" "$T/window-pos2.log"' 'tail -3 "$T/window-pos.log"'
            chk "both windows opened on the automatic places, nothing saved" '[ "$(fld 1 grid_saved)" = "-" ] && [ "$(fld 1 arc_saved)" = "-" ] && [ "$(fld 1 grid)" != "-" ] && [ "$(fld 1 arc)" != "-" ]' 'rep 1'
            chk "the owner moves the windows: each place is saved" '[ "$(fld 2 grid_saved)" = "211,143" ] && [ "$(fld 2 arc_saved)" = "433,301" ]' 'rep 2'
            chk "each window has its own file with its place" 'grep -q "^x=211" "$WH/probe.marks.gridconf" && grep -q "^y=143" "$WH/probe.marks.gridconf" && grep -q "^x=433" "$WH/probe.marks.arcconf" && grep -q "^y=301" "$WH/probe.marks.arcconf"' 'cat "$WH/probe.marks.gridconf" "$WH/probe.marks.arcconf"'
            chk "closed and opened again: they open where they were left" '[ "$(fld 3 grid | cut -d, -f1,2)" = "211,143" ] && [ "$(fld 3 arc | cut -d, -f1,2)" = "433,301" ]' 'rep 3'
            chk "a place far off every screen (20000, 15000): the window opens on the screen" '[ "$(fld 4 grid | cut -d, -f1)" -lt 1280 ] && [ "$(fld 4 grid | cut -d, -f2)" -lt 800 ] && [ "$(fld 4 grid | cut -d, -f1)" -ge 0 ]' 'rep 4'
            chk "the file keeps what the owner left" 'grep -q "^x=20000" "$WH/probe.marks.gridconf_far"' 'cat "$WH/probe.marks.gridconf_far"'
            chk "after a restart the arc window opens where it was left and the grid window is on the screen" '[ "$(fld 11 arc | cut -d, -f1,2)" = "433,301" ] && [ "$(fld 11 grid | cut -d, -f1)" -lt 1280 ]' 'rep 11'
            chk "RESET WINDOWS: no place saved, no place in any file (M68: the sizes stay), the windows are not where the owner left the arc" '[ "$(fld 12 grid_saved)" = "-" ] && [ "$(fld 12 arc_saved)" = "-" ] && [ "$(cat "$WH/probe.marks.confcount")" = "0" ] && [ "$(fld 12 arc | cut -d, -f1,2)" != "433,301" ]' 'rep 12; cat "$WH/probe.marks.confcount"'
            chk "M67 RESET WINDOWS keeps the sizes the owner made (grid 920x600, arc 640x380) and the key count, only the corners go back" '[ "$(fld 13 grid | cut -d, -f3)" = "920x600" ] && [ "$(fld 13 arc | cut -d, -f3)" = "640x380" ] && [ "$(fld 12 grid | cut -d, -f3)" = "920x600" ] && [ "$(fld 12 arc | cut -d, -f3)" = "640x380" ] && [ "$(fld 12 gridkeys)" = "$(fld 13 gridkeys)" ] && [ "$(fld 12 gridkeys)" -gt 0 ] && [ "$(fld 12 arc | cut -d, -f1,2)" != "$(fld 13 arc | cut -d, -f1,2)" ]' 'rep 13; rep 12'
            # M68 (docs/port/phase-m68.md): the size the owner made is remembered, with the layout units of its shape. sz N name = "WxH" of the window, un = its units, sv = the saved "WxH@UWxUH"
            sz() { fld "$1" "$2" | cut -d, -f3; }
            sv() { fld "$1" "$2_size"; }
            near2() { awk -v a="$1" -v b="$2" -v t="${3:-2}" 'BEGIN { split(a, A, "x"); split(b, B, "x"); d1 = A[1] - B[1]; d2 = A[2] - B[2]; if (d1 < 0) d1 = -d1; if (d2 < 0) d2 = -d2; exit !(d1 <= t && d2 <= t) }'; }
            chk "M68 the owner drags the windows to a size: it is saved with the units of the shape (grid 936x574 of 780x478, arc 757x264 of 688x240) in the same files as the places" '[ "$(sv 21 grid)" = "936x574@780x478" ] && [ "$(sv 21 arc)" = "757x264@688x240" ] && grep -q "^w=936" "$WH/probe.marks.gridconf_sz" && grep -q "^uw=780" "$WH/probe.marks.gridconf_sz" && grep -q "^uh=478" "$WH/probe.marks.gridconf_sz" && grep -q "^x=" "$WH/probe.marks.gridconf_sz" && grep -q "^w=757" "$WH/probe.marks.arcconf_sz" && grep -q "^uw=688" "$WH/probe.marks.arcconf_sz"' 'rep 21; cat "$WH/probe.marks.gridconf_sz" "$WH/probe.marks.arcconf_sz"'
            chk "M68 closed and opened again with the buttons: the windows have the sizes the owner made" 'near2 "$(sz 22 grid)" 936x574 && near2 "$(sz 22 arc)" 757x264' 'rep 22'
            chk "M68 256 keys (another shape, 780x830 units): the owner scale 1.2 applied and the window kept on the 1280x800 screen (clamped, the same shape as 936x996)" '[ "$(fld 23 gridkeys)" = 256 ] && [ "$(fld 23 grid_u)" = "780x830" ] && [ "$(sz 23 grid | cut -dx -f2)" -le 772 ] && awk -v s="$(sz 23 grid)" "BEGIN { split(s, A, \"x\"); r = A[1] / A[2]; exit !(r > 0.93 && r < 0.95) }" && [ "$(sv 23 grid)" = "936x574@780x478" ]' 'rep 23'
            chk "M68 back to 128 keys (the shape that was saved): the size as the owner left it" '[ "$(fld 24 gridkeys)" = 128 ] && near2 "$(sz 24 grid)" 936x574' 'rep 24'
            chk "M68 ROT of the grid with its window open: the shape stands up (428x830 units), the scale stays (0.9: about 385x747), a close and open keeps it" '[ "$(fld 25 grid_u)" = "428x830" ] && near2 "$(sz 25 grid)" 385x747 && near2 "$(sz 26 grid)" 385x747 && [ "$(fld 26 grid_u)" = "428x830" ]' 'rep 25; rep 26'
            chk "M68 four ROTs: the first shape and the size the owner made (702x430); the arc: ROT stands it up (208x720 units, 1.1 times would be 229x792: the screen allows 772, so about 223x772) and four ROTs bring it back to the owner scale (757x264)" '[ "$(fld 27 grid_u)" = "780x478" ] && near2 "$(sz 27 grid)" 702x430 && [ "$(fld 28 arc_u)" = "208x720" ] && near2 "$(sz 28 arc)" 223x772 3 && near2 "$(sz 29 arc)" 757x264 3' 'rep 27; rep 28; rep 29'
            chk "M68 after a restart the windows open at the sizes the owner left (grid 702x430, arc 757x264)" 'near2 "$(sz 11 grid)" 702x430 && near2 "$(sz 11 arc)" 757x264 4' 'rep 11; cat "$WH/probe.marks.gridconf_sz2" "$WH/probe.marks.arcconf_sz2"'
            chk "M68 RESET WINDOWS: the files hold no place any more (no x=), and still the sizes (w= in both); the grid file has the size the owner made last (920x600 of 780x478)" '[ "$(cat "$WH/probe.marks.confcount")" = "0" ] && [ "$(cat "$WH/probe.marks.sizecount")" = "2" ] && grep -q "^w=920" "$WH/probe.marks.gridconf_reset" && grep -q "^uw=780" "$WH/probe.marks.gridconf_reset" && ! grep -q "^x=" "$WH/probe.marks.gridconf_reset"' 'cat "$WH/probe.marks.gridconf_reset"; cat "$WH/probe.marks.confcount" "$WH/probe.marks.sizecount"'
            chk "M68 a real size event (xdotool windowsize on the grid window, no hook): the window is 800x500 and the size is remembered and saved (800x500 of 780x478)" 'near2 "$(sz 15 grid)" 800x500 && [ "$(sv 15 grid)" = "800x500@780x478" ] && grep -q "^w=800" "$WH/probe.marks.gridconf_xdo" && grep -q "^h=500" "$WH/probe.marks.gridconf_xdo"' 'rep 15; cat "$WH/probe.marks.gridconf_xdo"'
            chk "M68 after RESET WINDOWS a window closed and opened again has the size the owner made, with no saved place (grid 920x600, arc 640x380)" 'near2 "$(sz 14 grid)" 920x600 && near2 "$(sz 14 arc)" 640x380 && [ "$(fld 14 grid_saved)" = "-" ] && [ "$(fld 14 arc_saved)" = "-" ]' 'rep 14'
            return "$bad"
        }
        run "window:M66 window places (saved per window, put back, off-screen moved back, kept over a restart, RESET WINDOWS)" pos_ok
        rm -rf "$WH"
    }
    window_pos_scenario

    arc_drag_scenario() {
        DH="$(mktemp -d)"
        ln -s "$REPO" "$DH/norns"
        mkdir -p "$DH/dust/code/probe"
        cp "$REPO/linux/tests/scripts/window_probe.lua" "$DH/dust/code/probe/"
        DLOG="$T/arc-drag.log"
        NORNS_HOME="$DH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_arc_drag.lua" "$DLOG" > /dev/null 2>&1
        # the arc deltas of one ring between two markers: "sum count minimum maximum"
        dsum() { sed -n "/$1/,/$2/p" "$DLOG" | awk -v r="$3" -F'\t' '$1 == "PROBE arcdelta" && $2 == r { s += $3; n++; if (n == 1 || $3 < mn) mn = $3; if (n == 1 || $3 > mx) mx = $3 } END { printf "%d %d %d %d", s, n, mn, mx }'; }
        inr() { local v="$(dsum "$1" "$2" "$3" | cut -d" " -f1)"; [ "$v" -ge "$4" ] && [ "$v" -le "$5" ]; }
        drag_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1 (got: $(eval "${3:-true}"))"; bad=1; }; }
            chk "the probe ran" 'grep -q "PROBE arc drag done" "$DLOG"'
            chk "new settings drag up and down on Linux too (M25)" 'grep -q "^PROBE default.updown" "$DLOG"'
            chk "round the ring: a quarter turn of the pointer is about 64 ticks, clockwise" 'inr "PROBE default" "PROBE circle done" 1 56 72' 'dsum "PROBE default" "PROBE circle done" 1'
            chk "the setting reaches the window (UP/DOWN)" 'grep -q "^PROBE setting.updown.true" "$DLOG"'
            chk "up 86 pixels (a third of the window height): about one lap, 1032 ticks, every message clockwise" 'inr "PROBE setting" "PROBE up done" 1 1020 1044 && [ "$(dsum "PROBE setting" "PROBE up done" 1 | cut -d" " -f3)" -gt 0 ]' 'dsum "PROBE setting" "PROBE up done" 1'
            chk "down 86 pixels: the same the other way, every message counter-clockwise" 'inr "PROBE up done" "PROBE down done" 1 -1044 -1020 && [ "$(dsum "PROBE up done" "PROBE down done" 1 | cut -d" " -f4)" -lt 0 ]' 'dsum "PROBE up done" "PROBE down done" 1'
            chk "the pointer leaves the window (50 pixels above it) and the drag goes on: 200 pixels, 2400 ticks" 'inr "PROBE shift done" "PROBE outside done" 1 2388 2412 && [ "$(sed -n "s/.*Y=\([0-9]*\).*/\1/p" "$DH/probe.marks.geom0")" -ge 60 ]' 'dsum "PROBE shift done" "PROBE outside done" 1; cat "$DH/probe.marks.geom0"'
            chk "after the release moving over the ring turns nothing" '[ "$(dsum "PROBE outside done" "PROBE free move done" 1 | cut -d" " -f2)" = 0 ]' 'dsum "PROBE outside done" "PROBE free move done" 1'
            chk "ring 3 dragged down 20 pixels: -240 on ring 3, nothing on ring 1" 'inr "PROBE free move done" "PROBE ring3 done" 3 -252 -228 && [ "$(dsum "PROBE free move done" "PROBE ring3 done" 1 | cut -d" " -f2)" = 0 ]' 'dsum "PROBE free move done" "PROBE ring3 done" 3'
            chk "the right button is still the push button (a key down and up, a move with it held turns nothing) and a wheel notch is still 2" '[ "$(sed -n "/PROBE ring3 done/,/PROBE push wheel done/p" "$DLOG" | grep -c "PROBE arckey")" = 2 ] && [ "$(dsum "PROBE ring3 done" "PROBE push wheel done" 1)" = "2 1 2 2" ]' 'dsum "PROBE ring3 done" "PROBE push wheel done" 1'
            chk "round the ring again: down on the right side of ring 1 is clockwise, about 19 ticks" 'inr "PROBE push wheel done" "PROBE circle again done" 1 12 26' 'dsum "PROBE push wheel done" "PROBE circle again done" 1'
            chk "Ctrl is the four times faster turn (M25): one wheel notch with Ctrl held is 8 ticks, without it 2" '[ "$(dsum "PROBE circle again done" "PROBE ctrl wheel done" 1 | cut -d" " -f1)" = 8 ] && [ "$(dsum "PROBE ctrl wheel done" "PROBE plain wheel done" 1 | cut -d" " -f1)" = 2 ]' 'dsum "PROBE circle again done" "PROBE ctrl wheel done" 1; dsum "PROBE ctrl wheel done" "PROBE plain wheel done" 1'
            chk "the arc window never moved" '[ -s "$DH/probe.marks.geom0" ] && [ "$(cat "$DH/probe.marks.geom0")" = "$(cat "$DH/probe.marks.geom1")" ]' 'cat "$DH/probe.marks.geom0" "$DH/probe.marks.geom1"'
            chk "midimap.conf has the setting (arc_drag=updown while it was on, circle after)" 'grep -q "^arc_drag=updown" "$DH/midimap.during" && grep -q "^arc_drag=circle" "$DH/midimap.after"'
            # M59 (docs/port/phase-m59.md): the trail, the key button and ROT with real mouse events
            kcount() { sed -n "/$1/,/$2/p" "$DLOG" | grep -a -c "$3"; }
            T1="$(printf 'PROBE arckey\t1\t1')"; T0="$(printf 'PROBE arckey\t1\t0')"
            wh() { sed -n "s/.*$2=\([0-9]*\).*/\1/p" "$DH/probe.marks.$1" | head -1; }
            ctl="$(dsum "PROBE flick 1 start" "PROBE trail ended" 1 | cut -d" " -f1)"
            chk "the probe ran to the end of the M59 part" 'grep -q "PROBE arc m59 done" "$DLOG"'
            chk "a flick and the release: the wheel goes on by itself (a trail, LONGEST) and turns more than the drag did (control $ctl ticks)" '[ "$ctl" -ge 90 ]' 'echo "$ctl"'
            chk "the trail stops by itself: nothing turns in the last seconds" '[ "$(dsum "PROBE trail ended" "PROBE trail still" 1 | cut -d" " -f2)" = 0 ]' 'dsum "PROBE trail ended" "PROBE trail still" 1'
            chk "a left click on the ring mid-trail stops it at once (turns before it: less than the control; none after it)" '[ "$(dsum "PROBE flick 2 start" "PROBE after left press" 1 | cut -d" " -f1)" -le $((ctl - 15)) ] && [ "$(dsum "PROBE pressed left settled" "PROBE after left press" 1 | cut -d" " -f2)" = 0 ]' 'dsum "PROBE flick 2 start" "PROBE after left press" 1; dsum "PROBE pressed left settled" "PROBE after left press" 1'
            chk "a right click on the ring (its push) mid-trail stops it at once" '[ "$(dsum "PROBE flick 3 start" "PROBE after right press" 1 | cut -d" " -f1)" -le $((ctl - 15)) ] && [ "$(dsum "PROBE pressed right settled" "PROBE after right press" 1 | cut -d" " -f2)" = 0 ]' 'dsum "PROBE flick 3 start" "PROBE after right press" 1; dsum "PROBE pressed right settled" "PROBE after right press" 1'
            chk "a click on the key button is no press on a wheel: the trail goes on (more turns after it)" '[ "$(dsum "PROBE pressed button settled" "PROBE after button press" 1 | cut -d" " -f1)" -ge 10 ]' 'dsum "PROBE pressed button settled" "PROBE after button press" 1'
            chk "the key button, left button: key 1 down and up, momentary" '[ "$(kcount "PROBE after button press" "PROBE button left" "$T1")" = 1 ] && [ "$(kcount "PROBE after button press" "PROBE button left" "$T0")" = 1 ]' 'sed -n "/PROBE after button press/,/PROBE button left/p" "$DLOG" | grep -a arckey'
            chk "the key button, right click: the first holds the key down and nothing else, the next lets it go" '[ "$(kcount "PROBE button left" "PROBE button latched" "$T1")" = 1 ] && [ "$(kcount "PROBE button left" "PROBE button latched" "$T0")" = 0 ] && [ "$(kcount "PROBE button latched" "PROBE button released" "$T0")" = 1 ] && [ "$(kcount "PROBE button latched" "PROBE button released" "$T1")" = 0 ]' 'sed -n "/PROBE button left/,/PROBE button released/p" "$DLOG" | grep -a arckey'
            chk "ROT 90: the window stands up (narrower than high)" '[ "$(wh geom90 WIDTH)" -lt "$(wh geom90 HEIGHT)" ]' 'cat "$DH/probe.marks.geom90"'
            chk "ROT 90: the program sees ring 1 and ring 4 turned by their wheel notches (2 each) and the key button as key 1" '[ "$(dsum "PROBE rot 90" "PROBE rot 90 events" 1 | cut -d" " -f1)" = 2 ] && [ "$(dsum "PROBE rot 90" "PROBE rot 90 events" 4 | cut -d" " -f1)" = 2 ] && [ "$(kcount "PROBE rot 90" "PROBE rot 90 events" "$T1")" = 1 ] && [ "$(kcount "PROBE rot 90" "PROBE rot 90 events" "$T0")" = 1 ]' 'dsum "PROBE rot 90" "PROBE rot 90 events" 1; dsum "PROBE rot 90" "PROBE rot 90 events" 4'
            chk "ROT 180: the same ring numbers (ring 1 now on the right), the same key" '[ "$(dsum "PROBE rot 180" "PROBE rot 180 events" 1 | cut -d" " -f1)" = 2 ] && [ "$(dsum "PROBE rot 180" "PROBE rot 180 events" 4 | cut -d" " -f1)" = 2 ] && [ "$(kcount "PROBE rot 180" "PROBE rot 180 events" "$T1")" = 1 ]' 'dsum "PROBE rot 180" "PROBE rot 180 events" 1'
            chk "ROT is saved as its own file (2 after two clicks, 0 after four) and four clicks give the first window size back" '[ "$(cat "$DH/varc.rot2")" = 2 ] && [ "$(cat "$DH/varc.rot0")" = 0 ] && [ "$(wh geom0again WIDTH)" = "$(wh geom0 WIDTH)" ] && [ "$(wh geom0again HEIGHT)" = "$(wh geom0 HEIGHT)" ]' 'cat "$DH/varc.rot2" "$DH/varc.rot0"; cat "$DH/probe.marks.geom0again"'
            # M62: ARC KEY (a MIDI button as the arc's round button, HOLD and LATCH) and ARC TRAIL 64 (no friction) in the real window
            chk "ARC KEY, HOLD: key 1 goes down with the device button and up with its release (one each)" '[ "$(kcount "PROBE m62 hold start" "PROBE m62 hold down" "$T1")" = 1 ] && [ "$(kcount "PROBE m62 hold start" "PROBE m62 hold down" "$T0")" = 0 ] && [ "$(kcount "PROBE m62 hold down" "PROBE m62 hold done" "$T0")" = 1 ]' 'sed -n "/PROBE m62 hold start/,/PROBE m62 hold done/p" "$DLOG" | grep -a arckey'
            chk "ARC KEY, LATCH: the first press holds the key (one down, no up), the next lets it go (one up), the releases do nothing" '[ "$(kcount "PROBE m62 hold done" "PROBE m62 latch 1" "$T1")" = 1 ] && [ "$(kcount "PROBE m62 hold done" "PROBE m62 latch 1" "$T0")" = 0 ] && [ "$(kcount "PROBE m62 latch 1" "PROBE m62 latch done" "$T0")" = 1 ] && [ "$(kcount "PROBE m62 latch 1" "PROBE m62 latch done" "$T1")" = 0 ]' 'sed -n "/PROBE m62 hold done/,/PROBE m62 latch done/p" "$DLOG" | grep -a arckey'
            chk "ARC TRAIL 64: five seconds after the release the wheel still turns (no friction)" '[ "$(dsum "PROBE n64 early" "PROBE n64 late" 1 | cut -d" " -f2)" -ge 100 ]' 'dsum "PROBE n64 early" "PROBE n64 late" 1'
            chk "ARC TRAIL 64: a click on the ring stops it at once, nothing turns after" '[ "$(dsum "PROBE n64 pressed settled" "PROBE n64 after" 1 | cut -d" " -f2)" = 0 ]' 'dsum "PROBE n64 pressed settled" "PROBE n64 after" 1'
            chk "ARC TRAIL 64: a script loaded while it trails gets nothing from it" '[ "$(dsum "PROBE n64b loaded" "PROBE n64b after" 1 | cut -d" " -f2)" = 0 ]' 'dsum "PROBE n64b loaded" "PROBE n64b after" 1'
            # M65 (docs/port/phase-m65.md): the touch path is a flywheel. the wheel is let go when the turns stop (the touch note off, which a Push 2 sends 80 to 170 ms late, is ignored): it coasts at once at the speed of the turns, with the
            # friction of the number, over a minimum speed; a touch note on stops it, a turn the other way reverses it, a controller with no touch notes coasts all the same
            chk "M65: a flick, the touch note off 0.1 s after the last turn: the wheel is let go at the last turn and coasts (the log says so, the touch off is logged as ignored, and the wheel turns by itself)" 'grep -aq "arc trail: let go, ring 1, number 31, [0-9]* ms after the last turn, flywheel speed [0-9]\{3,\} ticks/s (minimum 300): COAST started" "$DLOG" && grep -aq "arc trail: touch off, ring 1 (ignored), coasting" "$DLOG" && [ "$(dsum "PROBE m65 flick turned" "PROBE m65 flick after" 1 | cut -d" " -f1)" -ge 1000 ]' 'grep -a "arc trail:" "$DLOG" | tail -6; dsum "PROBE m65 flick turned" "PROBE m65 flick after" 1'
            chk "M65: one small turn is under the minimum speed: no coast, no extra ticks, and the log says so" 'grep -aq "flywheel speed [0-9]\{1,3\} ticks/s (minimum 300): under the minimum speed" "$DLOG" && [ "$(dsum "PROBE m65 slow released" "PROBE m65 slow after" 1 | cut -d" " -f2)" = 0 ]' 'grep -a "arc trail:" "$DLOG" | tail -6; dsum "PROBE m65 slow released" "PROBE m65 slow after" 1'
            chk "M65: a touch note on 0.15 s into the coast stops it at once for the scripts (the log says so; no turn after it has settled: ticks sent just before the touch can still be on their way to the script when the probe marks it)" 'grep -aq "arc trail: ring 1 coast stopped by the touch at" "$DLOG" && [ "$(dsum "PROBE m65 grab settled" "PROBE m65 grab after" 1 | cut -d" " -f2)" = 0 ]' 'grep -a "arc trail:" "$DLOG" | tail -6; dsum "PROBE m65 grab settled" "PROBE m65 grab after" 1'
            chk "M65: no touch notes at all: the flick coasts, and 15 turns the other way 0.15 s into it reverse the wheel (it ends coasting the other way)" 'grep -aq "flywheel speed -[0-9]\{3,\} ticks/s (minimum 300): COAST started" "$DLOG" && [ "$(dsum "PROBE m65 reversed" "PROBE m65 reverse after" 1 | cut -d" " -f1)" -le -300 ]' 'grep -a "arc trail:" "$DLOG" | tail -6; dsum "PROBE m65 reversed" "PROBE m65 reverse after" 1'
            # M60: ARC TRAIL changed while norns runs (the page saves through S.set_arc_trail, nothing else tells the window)
            chk "ARC TRAIL set to OFF while running: a flick has no trail (about the drag's 64 ticks)" 'inr "PROBE live off start" "PROBE live off done" 1 30 110' 'dsum "PROBE live off start" "PROBE live off done" 1'
            chk "ARC TRAIL set to LONGEST while running: the next flick trails (as long as the control, about)" '[ "$(dsum "PROBE live on start" "PROBE live on done" 1 | cut -d" " -f1)" -ge $((ctl * 7 / 10)) ]' 'dsum "PROBE live on start" "PROBE live on done" 1'
            return $bad
        }
        run "window:arc drag with real mouse events (up and down, outside the window, round the ring, ring 3, right button, wheel, window stays)" drag_ok
        rm -rf "$DH"
    }
    arc_drag_scenario

    # the arc window after fast mapped turns (Windows 0.10.5): the old way (VERDANDI_ARC_THROTTLE=0, one full draw for every turn) keeps drawing long after the last turn; the new way ends within a few frames. 1500 turns in a tight loop
    arc_lag_scenario() {
        LH="$(mktemp -d)"
        ln -s "$REPO" "$LH/norns"
        mkdir -p "$LH/dust/code/probe"
        cp "$REPO/linux/tests/scripts/window_probe.lua" "$LH/dust/code/probe/"
        VERDANDI_ARC_THROTTLE=0 NORNS_HOME="$LH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_arc_lag.lua" "$T/arc-lag-old.log" > /dev/null 2>&1
        NORNS_HOME="$LH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_arc_lag.lua" "$T/arc-lag-new.log" > /dev/null 2>&1
        lagline() { grep -a "arc display" "$1" | head -1; }
        lag_of() { lagline "$1" | sed -n 's/.*the last draw ended \([0-9]*\) ms after the last turn.*/\1/p'; }
        draws_of() { lagline "$1" | sed -n 's/.*turns, \([0-9]*\) draws.*/\1/p'; }
        lag_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1 (got: $(eval "${3:-true}"))"; bad=1; }; }
            echo "old way: $(lagline "$T/arc-lag-old.log")"
            echo "new way: $(lagline "$T/arc-lag-new.log")"
            chk "the old way draws once for every turn and is still drawing more than a second after the last turn (that is the trail)" '[ "$(draws_of "$T/arc-lag-old.log")" -ge 1500 ] && [ "$(lag_of "$T/arc-lag-old.log")" -gt 1000 ]' 'lagline "$T/arc-lag-old.log"'
            chk "the new way draws far fewer times and its last draw ends within 400 ms of the last turn (M65: the drawn knob follows the turns smoothly on the frame clock and lands on the script position about 0.2 s after a burst of 1500 turns; it was 100 ms when it was drawn at once)" '[ "$(draws_of "$T/arc-lag-new.log")" -lt 150 ] && [ "$(lag_of "$T/arc-lag-new.log")" -le 400 ]' 'lagline "$T/arc-lag-new.log"'
            return $bad
        }
        run "window:arc window after fast mapped turns (old way: a trail of seconds; new way: the last draw within 400 ms)" lag_ok
        rm -rf "$LH"
    }
    arc_lag_scenario
    # the pixel looks in the real window (docs/port/retro-look-plan.md): from box.conf, switched live from the THEME page's PIXEL LOOK row, each look is another picture, saved, remembered after a restart, and the
    # colour picker changes a colour live in a retro look
    retro_scenario() {
        RH="$(mktemp -d)"
        ln -s "$REPO" "$RH/norns"
        mkdir -p "$RH/dust/code/probe"
        cp "$REPO/linux/tests/scripts/window_probe.lua" "$RH/dust/code/probe/"
        printf 'style=pixel\npixel_look=retro\npreset=DARK\nbox=2C2E33\nkeys=444853\nencoders=5D6270\nbuttons=3A3D45\nfont=E4E6EA\nshow_buttons=1\n' > "$RH/box.conf"
        RLOG1="$T/retro1.log"; RLOG2="$T/retro2.log"
        NORNS_HOME="$RH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_retro.lua" "$RLOG1" > /dev/null 2>&1
        cp "$RH/probe.marks" "$RH/marks1" 2> /dev/null
        NORNS_HOME="$RH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_retro_restart.lua" "$RLOG2" > /dev/null 2>&1
        rpx() { convert "$RH/$1" -format "%[hex:u.p{$2,$3}]" info:; }
        rdiff() { [ "$(compare -metric AE "$RH/$1" "$RH/$2" null: 2>&1 | cut -d' ' -f1)" != 0 ]; }
        retro_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1"; bad=1; }; }
            local live
            live="$(sed -n 's/^PROBE picker live[[:space:]]\([0-9A-F]*\).*/\1/p' "$RLOG1" | tail -1)"
            chk "the probe ran" 'grep -q "PROBE before restart" "$RLOG1"'
            chk "box.conf pixel_look=retro is read at start" 'grep -q "PROBE start look.retro" "$RLOG1"'
            chk "E3 on PIXEL LOOK: selects pixel, 8-bit, 16-bit in turn, shown live, nothing kept (RETRO stays the kept look)" 'grep -q "PROBE look after E3 left.pixel.kept.retro" "$RLOG1" && grep -q "PROBE look after E3 right x2.8-bit.kept.retro" "$RLOG1" && grep -q "PROBE look after E3 right.16-bit.kept.retro" "$RLOG1"'
            chk "every look is another picture (6 pairs)" 'rdiff rt-pixel.png rt-retro.png && rdiff rt-pixel.png rt-8bit.png && rdiff rt-pixel.png rt-16bit.png && rdiff rt-retro.png rt-8bit.png && rdiff rt-retro.png rt-16bit.png && rdiff rt-8bit.png rt-16bit.png'
            chk "PIXEL in the window: the box face is the BOX colour and a key is the KEYS colour" '[ "$(rpx rt-pixel.png 676 300)" = 2C2E33 ] && [ "$(rpx rt-pixel.png 260 273)" = 444853 ]'
            chk "the retro looks keep the colours: the key is the KEYS colour" '[ "$(rpx rt-retro.png 260 273)" = 444853 ] && [ "$(rpx rt-8bit.png 260 273)" = 444853 ]'
            chk "the choice is saved in box.conf" '[ "$(sed -n "s/^saved_16bit=//p" "$RH/marks1" | tail -1)" = yes ]'
            chk "a look with the COLOUR colours: the key is the COLOUR keys colour in RETRO" '[ "$(rpx rt-retro-colour.png 260 273)" = F2B63D ]'
            chk "the picker changes the key live in RETRO ($live) and the look stays retro" '[ -n "$live" ] && [ "$(rpx rt-picker-live.png 260 273)" = "$live" ] && grep -q "PROBE picker live.*retro" "$RLOG1"'
            chk "after a restart the look is remembered (8-bit) and drawn" 'grep -q "PROBE restart look.8-bit" "$RLOG2" && rdiff rt-restart.png rt-retro-colour.png'
            return $bad
        }
        run "window:pixel looks (PIXEL RETRO 8-BIT 16-BIT from box.conf and the THEME row, live, saved, the colours and the picker work with them, remembered after a restart)" retro_ok
        rm -rf "$RH"
    }
    retro_scenario
    # the detachable screen window (docs/port/detach-plan.md), under Xvfb with no window manager: F9, the menu item and the placeholder, the picture crisp at
    # whole scales and inside a block when in between, the keyboard from the screen window, the shortcuts, F11, F10, close, the saved state, a damaged state file
    detach_scenario() {
        XH="$(mktemp -d)"
        ln -s "$REPO" "$XH/norns"
        mkdir -p "$XH/dust/code/probe" "$XH/stub"
        cp "$REPO/linux/tests/scripts/window_probe.lua" "$XH/dust/code/probe/"
        printf 'brightness=0.8\ncolour=yellow\ncontrast=0.5\n' > "$XH/ui.conf"
        XI="$(mktemp -d -p /var/tmp)"
        echo "RIFF" > "$XI/picked.wav"
        printf '#!/bin/sh\nprintf "%%s\\n" "$@" >> "%s/zenity.args"\necho "%s/picked.wav"\n' "$XH" "$XI" > "$XH/stub/zenity"
        chmod +x "$XH/stub/zenity"
        D1="$T/detach1.log"; D2="$T/detach2.log"; D3="$T/detach3.log"
        probe_run() { PATH="$XH/stub:$PATH" NORNS_PICKER=zenity NORNS_HOME="$XH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/$1" "$2" > /dev/null 2>&1; }
        probe_run probe_detach.lua "$D1"
        cp "$XH/probe.marks" "$XH/marks1" 2> /dev/null
        cp "$XH/screen-window.conf" "$XH/conf1" 2> /dev/null
        rm -f "$XH/probe.marks"
        probe_run probe_detach_restart.lua "$D2"
        cp "$XH/probe.marks" "$XH/marks2" 2> /dev/null
        rm -f "$XH/probe.marks"
        printf 'detached=1\nw=abc\nh=oops\n' > "$XH/screen-window.conf"
        probe_run probe_detach_damaged.lua "$D3"
        cp "$XH/probe.marks" "$XH/marks3" 2> /dev/null
        m1() { sed -n "s/^$1=//p" "$XH/marks1" 2> /dev/null | tail -1; }
        m2() { sed -n "s/^$1=//p" "$XH/marks2" 2> /dev/null | tail -1; }
        m3() { sed -n "s/^$1=//p" "$XH/marks3" 2> /dev/null | tail -1; }
        sm() { convert "$1" -filter point -resize 128x64! "$2"; } # the middle of every screen pixel's block
        same() { [ "$(compare -metric AE "$1" "$2" null: 2>&1)" = 0 ]; }
        hexpx() { convert "$1" -format "%[hex:u.p{$2,$3}]" info:; }
        near() { # hex colour, r g b, tolerance
            local h="$1" r g b
            r=$((16#${h:0:2})); g=$((16#${h:2:2})); b=$((16#${h:4:2}))
            [ $((r > $2 ? r - $2 : $2 - r)) -le "$5" ] && [ $((g > $3 ? g - $3 : $3 - g)) -le "$5" ] && [ $((b > $4 ? b - $4 : $4 - b)) -le "$5" ]
        }
        detach_ok() {
            local bad=0 f="$XH"
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1"; bad=1; }; }
            chk "the probe ran to the end" 'grep -q "PROBE detach done" "$D1"'
            chk "docked at start: no screen window" '[ "$(m1 windows_start)" = 0 ]'
            chk "F9 in the box: one screen window" '[ "$(m1 windows_detached)" = 1 ]'
            chk "the screen window opens at 695 x 367 (5 x, with its black margin) by default" '[[ "$(m1 screen_default)" == 695x367+* ]]'
            # the picture: the same screen pixels as the docked screenshot (look included: yellow)
            sm "$f/shot-docked.png" "$f/s-docked.png"; convert "$f/screen-default.png" -crop 640x320+27+23 +repage "$f/p-default.png" 2> /dev/null; sm "$f/p-default.png" "$f/s-default.png"
            chk "the docked screenshot exists (512 x 256)" '[ "$(identify -format %wx%h "$f/shot-docked.png")" = 512x256 ]'
            chk "the screen window shows the same 128 x 64 pixels as the screenshot, 5 x" 'same "$f/s-docked.png" "$f/s-default.png"'
            chk "the picture sits in a black margin: 27 px at the sides and 23 above and below at 5 x (4.30 and 7.29 percent of the picture)" '[ "$(hexpx "$f/screen-default.png" 26 100)" = 000000 ] && [ "$(hexpx "$f/screen-default.png" 20 100)" = 000000 ] && [ "$(hexpx "$f/screen-default.png" 27 100)" = 000000 ] && [ "$(hexpx "$f/screen-default.png" 150 22)" = 000000 ] && [ "$(hexpx "$f/screen-default.png" 150 23)" = 000000 ]'
            chk "the tint is on in both (yellow: the white rectangle has no blue)" 'h="$(hexpx "$f/s-docked.png" 10 10)"; [ $((16#${h:4:2})) -lt 40 ] && [ $((16#${h:0:2})) -gt 150 ]'
            # the box while detached: the placeholder where the screen was, everything else drawn
            chk "docked box: the script's picture is on the screen" 'near "$(hexpx "$f/box-docked.png" 134 375)" 255 208 0 140'
            chk "detached box: a dark placeholder where the screen was" 'near "$(hexpx "$f/box-detached.png" 134 375)" 22 23 26 14'
            chk "no SCREEN button on the box: the place above the bezel is bare aluminium, docked and detached" 'near "$(hexpx "$f/box-docked.png" 573 293)" 214 216 220 30 && near "$(hexpx "$f/box-detached.png" 573 293)" 214 216 220 30'
            chk "detached box: the buttons and knobs are still there (a light box around)" 'near "$(hexpx "$f/box-detached.png" 800 300)" 204 205 209 40'
            # keyboard and mouse
            chk "2 in the screen window is K2 (down and up)" 'grep -q "PROBE key.2.1" "$D1" && grep -q "PROBE key.2.0" "$D1"'
            chk "no other key or encoder came from the screen window (a click and the wheel are not controls)" '[ "$(grep -c "PROBE key" "$D1")" = 2 ] && [ "$(grep -c "PROBE enc" "$D1")" = 0 ]'
            chk "F6 in the screen window opens the grid" '[ "$(m1 grid_open)" = 1 ]'
            chk "a cell press reaches the script while the screen is detached" '[ "$(grep -c "PROBE gridkey.[0-9]*.[0-9]*.1" "$D1")" -ge 1 ]'
            chk "...and again while the screen window is hidden" '[ "$(grep -c "PROBE gridkey.[0-9]*.[0-9]*.1" "$D1")" -ge 2 ]'
            chk "F6 again closes the grid" '[ "$(m1 grid_closed)" = 0 ]'
            # shortcuts
            chk "Ctrl+Shift+S in the screen window gives the same picture as docked" 'same "$f/shot-docked.png" "$f/shot-detached.png"'
            chk "a GIF recorded while detached is the same as one recorded docked (size, first frame; a still script is one frame)" '[ -s "$f/gif-docked.gif" ] && [ -s "$f/gif-detached.gif" ] && [ "$(identify "$f/gif-docked.gif" | head -1 | cut -d" " -f3)" = "$(identify "$f/gif-detached.gif" | head -1 | cut -d" " -f3)" ] && convert "$f/gif-docked.gif[0]" "$f/gif-d0.png" && convert "$f/gif-detached.gif[0]" "$f/gif-x0.png" && same "$f/gif-d0.png" "$f/gif-x0.png"'
            chk "Ctrl+O in the screen window opens no import dialog any more (M27)" '! grep -q -- "--multiple" "$f/zenity.args" 2> /dev/null'
            # sizes
            convert "$f/screen-700.png" -crop 644x322+28+39 +repage "$f/p700.png" 2> /dev/null
            chk "in between (700 x 400): inside every block the pixel is the screen's level" 'sm "$f/p700.png" "$f/s-700.png"; same "$f/s-docked.png" "$f/s-700.png"'
            chk "in between: the picture is 644 x 322 in a 700 x 400 window, black all round" '[ "$(hexpx "$f/screen-700.png" 10 5)" = 000000 ] && [ "$(hexpx "$f/screen-700.png" 10 394)" = 000000 ] && [ "$(hexpx "$f/screen-700.png" 28 100)" = 000000 ] && [ "$(hexpx "$f/screen-700.png" 28 150)" = 000000 ]'
            convert "$f/screen-1024.png" -crop 1024x512+44+37 +repage "$f/p1024.png" 2> /dev/null
            sm "$f/p1024.png" "$f/s-1024.png"; convert "$f/s-1024.png" -filter point -resize 1024x512! "$f/b-1024.png"
            chk "8 x (a 1112 x 587 window: the picture 1024 x 512 and its margin): the same pixels" 'same "$f/s-docked.png" "$f/s-1024.png"'
            chk "8 x: every 8 x 8 block is one flat colour (nearest neighbour, nothing blurred)" 'same "$f/p1024.png" "$f/b-1024.png"'
            chk "8 x: the margin is 44 px at the sides (4.30 percent of 1024) and 37 above and below (7.29 percent of 512)" '[ "$(hexpx "$f/screen-1024.png" 75 100)" = 000000 ] && [ "$(hexpx "$f/screen-1024.png" 76 100)" != 000000 ] && [ "$(hexpx "$f/screen-1024.png" 100 68)" = 000000 ] && [ "$(hexpx "$f/screen-1024.png" 100 69)" != 000000 ]'
            # a window as big as the display (what fullscreen draws), and the saved fullscreen state
            convert "$f/screen-big.png" -crop 1152x576+49+42 +repage "$f/pbig.png" 2> /dev/null
            sm "$f/pbig.png" "$f/s-big.png"; convert "$f/s-big.png" -filter point -resize 1152x576! "$f/b-big.png"
            chk "a 1251 x 660 window is 9 x, flat blocks, centred in its margin" 'same "$f/s-docked.png" "$f/s-big.png" && same "$f/pbig.png" "$f/b-big.png" && [ "$(hexpx "$f/screen-big.png" 5 5)" = 000000 ]'
            chk "F11 saves fullscreen=1 and F11 again fullscreen=0, back at the windowed size" '[[ "$(m1 conf_fs_on)" == *fullscreen=1* && "$(m1 conf_fs_off)" == *fullscreen=0* && "$(m1 screen_back)" == 695x367+* ]]'
            # the menu from the screen window
            chk "F10 in the screen window opens the box's menu (dark menu over the box)" 'v="$(convert "$f/box-menu.png" -crop 100x60+256+431 +repage -colorspace Gray -format "%[fx:mean]" info:)"; awk -v v="$v" "BEGIN { exit !(v < 0.2) }"'
            # placeholder, button, close
            chk "a click on the placeholder brings the screen back" '[ "$(m1 windows_after_placeholder)" = 0 ]'
            chk "F9 from the box detaches it again" '[ "$(m1 windows_after_f9)" = 1 ]'
            chk "the menu item 'Screen in its own window' detaches it, F9 from the box brings it back" '[ "$(m1 windows_after_menu)" = 1 ] && [ "$(m1 windows_after_menu_off)" = 0 ]'
            chk "the close button of the screen window re-docks it, norns keeps running" '[ "$(m1 windows_after_close)" = 0 ] && [ "$(m1 alive_after_close)" = yes ]'
            chk "the box's close button quits norns with the screen window open" '[ "$(m1 alive_after_box_close)" = no ]'
            chk "the state was saved at quit: detached, 1024 x 512, framed off (Shift+F11), a place" 'c="$(m1 conf_after_quit)"; [[ "$c" == *detached=1* && "$c" == *w=1024* && "$c" == *h=512* && "$c" == *x=* && "$c" == *y=* && "$c" == *border=0* ]]'
            # restart with that state
            chk "restart: the screen window is there at once" '[ "$(m2 restart_windows)" = 1 ]'
            chk "restart: at the saved size" '[[ "$(m2 restart_geom)" == 1024x512+* ]]'
            chk "restart: the box shows the placeholder" 'near "$(hexpx "$f/restart-box.png" 134 375)" 22 23 26 14'
            chk "restart: F9 brings it back and the state says docked" '[ "$(m2 restart_docked)" = 0 ] && [[ "$(m2 restart_conf)" == *detached=0* ]]'
            # a damaged file
            chk "damaged file: the defaults for the bad values (695 x 367) and detached is read" '[ "$(m3 damaged_windows)" = 1 ] && [[ "$(m3 damaged_geom)" == 695x367+* ]]'
            chk "damaged file: a log line for each bad value" 'grep -q "screen-window.conf: w=.abc" "$D3" && grep -q "screen-window.conf: h=.oops" "$D3"'
            return $bad
        }
        run "window:detached screen (F9, button, placeholder, crisp scales, keys, shortcuts, F11, F10, close, saved state)" detach_ok
        rm -rf "$XI"
    }
    detach_scenario
    # a second start of the launcher while Verdandi runs (docs: the Linux manual): no second norns, no dialog, the window (and the screen window) brought to the front; a start
    # after a crash is not blocked. no window manager here: "to the front" is the stacking order (a magenta window covers the display) and the keyboard focus
    second_start_scenario() {
        SH="$(mktemp -d)"
        ln -s "$REPO" "$SH/norns"
        mkdir -p "$SH/dust/code/probe" "$SH/stub"
        cp "$REPO/linux/tests/scripts/window_probe.lua" "$SH/dust/code/probe/"
        printf '#!/bin/sh\nprintf "%%s\\n" "$*" >> "%s/zenity.log"\n' "$SH" > "$SH/stub/zenity"
        chmod +x "$SH/stub/zenity"
        S1="$T/second1.log"; S2="$T/second2.log"
        NORNS_HOME="$SH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_second_start.lua" "$S1" > /dev/null 2>&1
        cp "$SH/probe.marks" "$SH/marks1" 2> /dev/null
        rm -f "$SH/probe.marks"
        pkill -9 -x norns 2> /dev/null; pkill -x jackd 2> /dev/null; sleep 1
        # what a crashed norns leaves: a request nobody answered, an old answer
        echo stale > "$SH/.norns-raise"; echo ok > "$SH/.norns-raise.done"
        NORNS_HOME="$SH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_second_start_fresh.lua" "$S2" > /dev/null 2>&1
        cp "$SH/probe.marks" "$SH/marks2" 2> /dev/null
        k1() { sed -n "s/^$1=//p" "$SH/marks1" 2> /dev/null | tail -1; }
        k2() { sed -n "s/^$1=//p" "$SH/marks2" 2> /dev/null | tail -1; }
        hexpx() { convert "$1" -format "%[hex:u.p{$2,$3}]" info:; }
        second_ok() {
            local bad=0 f="$SH"
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1"; bad=1; }; }
            chk "the probe ran to the end" 'grep -q "PROBE second start done" "$S1"'
            chk "(sanity) another window is in front of the box before the second start" '[ "$(hexpx "$f/before-docked.png" 800 400)" = FF00FF ]'
            chk "the second start exits 0 and says the window was brought to the front" '[ "$(k1 docked_rc)" = 0 ] && grep -q "brought to the front" "$f/second-docked.out"'
            chk "no second norns was started" '[ "$(k1 docked_norns)" = 1 ] && [ "$(k1 detached_norns)" = 1 ]'
            chk "no dialog was shown" '[ "$(k1 docked_dialogs)" = 0 ] && [ "$(k1 detached_dialogs)" = 0 ]'
            chk "the box is in front of the other window afterwards (the stacking order changed)" '[ "$(hexpx "$f/after-docked.png" 800 400)" != FF00FF ]'
            chk "the box has the keyboard focus (the other window had it before)" '[ -n "$(k1 main_id)" ] && [ "$(k1 focus_before_docked)" != "$(k1 main_id)" ] && [ "$(k1 focus_after_docked)" = "$(k1 main_id)" ]'
            chk "the launcher left no control file behind" '[ -z "$(k1 files_after_docked)" ]'
            chk "(sanity) with the screen detached, another window covers both before" '[ "$(hexpx "$f/before-detached.png" 50 30)" = FF00FF ] && [ "$(hexpx "$f/before-detached.png" 800 400)" = FF00FF ]'
            chk "detached: the second start worked too" '[ "$(k1 detached_rc)" = 0 ]'
            chk "detached: both the box and the screen window are in front of the other window" '[ "$(hexpx "$f/after-detached.png" 800 400)" != FF00FF ] && [ "$(hexpx "$f/after-detached.png" 50 30)" != FF00FF ]'
            chk "after a crash (kill -9, control files left) a new start boots normally" 'grep -q "PROBE fresh start done" "$S2" && grep -q "PROBE window init" "$S2"'
            chk "...its matron cleared the old request and answer" '[ -z "$(k2 files_after_start)" ]'
            chk "...and a second start still raises it" '[ "$(k2 fresh_second_rc)" = 0 ] && [ "$(k2 fresh_second_norns)" = 1 ]'
            return $bad
        }
        run "window:second start brings Verdandi to the front (no second copy, no dialog, screen window too, start after a crash)" second_ok
    }
    second_start_scenario
    # the screen's look: yellow, brightness 0.4, contrast 0.5 from ui.conf; window, screenshot and gif show the same colours (docs/port/ui-settings-plan.md)
    ui_look_scenario() {
        UH="$(mktemp -d)"
        ln -s "$REPO" "$UH/norns"
        mkdir -p "$UH/dust/code/probe"
        cp "$REPO/linux/tests/scripts/ui_look_probe.lua" "$UH/dust/code/probe/"
        printf 'brightness=0.4\ncolour=yellow\ncontrast=0.5\n' > "$UH/ui.conf"
        NORNS_HOME="$UH" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_ui_look.lua" "$T/ui-look.log" > /dev/null 2>&1
        # the window is at 144,69 on the screen; the screen (512 x 256) at 74,335 in it (4 px per screen pixel)
        px() { convert "$UH/ui-window.png" -format "%[hex:u.p{$(($1 + 144 + 74)),$(($2 + 69 + 335))}]" info: 2> /dev/null; }
        want() { python3 -I -c "import sys; sys.path.insert(0, '$REPO/docs/port/ui-previews'); import ui_tint as u; print('%02X%02X%02X' % u.mapped($1 * 17, u.parse_hex('FFD000'), 0.4, 0.5))"; }
        ui_look_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1"; bad=1; }; }
            chk "the probe ran" 'grep -q "PROBE ui_look done" "$T/ui-look.log"'
            chk "window: level 15 is yellow at 0.4 ($(want 15))" '[ "$(px 42 42)" = "$(want 15)" ]'
            chk "window: level 4 ($(want 4))" '[ "$(px 242 42)" = "$(want 4)" ]'
            chk "window: level 1 ($(want 1))" '[ "$(px 402 42)" = "$(want 1)" ]'
            chk "window: black stays black" '[ "$(px 500 42)" = "000000" ]'
            shot="$(ls "$UH"/dust/Verdandi*.png 2> /dev/null | head -1)"
            chk "a screenshot was saved" '[ -n "$shot" ]'
            # the screenshot is the window's screen, pixel for pixel
            convert "$UH/ui-window.png" -crop 512x256+$((144 + 74))+$((69 + 335)) +repage "$UH/win-screen.png"
            chk "the screenshot equals the window's screen pixel for pixel" '[ "$(compare -metric AE "$shot" "$UH/win-screen.png" null: 2>&1)" = 0 ]'
            gif="$(ls "$UH"/dust/Verdandi*.gif 2> /dev/null | head -1)"
            chk "a gif was saved" '[ -n "$gif" ]'
            gs="$(identify -format "%w" "$gif[0]" 2> /dev/null)"
            gscale=$((gs / 128))
            gpx() { convert "$gif[0]" -format "%[hex:u.p{$(($1 * gscale + gscale / 2)),$(($2 * gscale + gscale / 2))}]" info: 2> /dev/null; }
            chk "gif: level 15 as in the window" '[ "$(gpx 10 10)" = "$(want 15)" ]'
            chk "gif: level 4 as in the window" '[ "$(gpx 60 10)" = "$(want 4)" ]'
            chk "gif: level 1 as in the window" '[ "$(gpx 100 10)" = "$(want 1)" ]'
            chk "gif: black stays black" '[ "$(gpx 120 60)" = "000000" ]'
            return $bad
        }
        run "window:the look from ui.conf (yellow, 0.4, contrast 0.5): window, screenshot and gif agree" ui_look_ok
        cp "$UH/ui-window.png" "${SHOT_DIR:-/dev/null}" 2> /dev/null
    }
    ui_look_scenario
    # mods: a mod found in dust/code/*/lib/mod.lua, enabled in dust/data/system.mods, is loaded at start and listed on SYSTEM > MODS; a mod with an error is reported
    mods_scenario() {
        MD="$(mktemp -d)"
        ln -s "$REPO" "$MD/norns"
        mkdir -p "$MD/dust/code/fakemod/lib" "$MD/dust/code/badmod/lib" "$MD/dust/code/notamod/lib" "$MD/dust/data"
        printf 'local mod = require "core/mods"\nprint("FAKEMOD loaded as " .. tostring(mod.this_name))\nmod.hook.register("system_post_startup", "fakemod", function() print("FAKEMOD post_startup hook ran") end)\n' > "$MD/dust/code/fakemod/lib/mod.lua"
        printf 'error("boom in the mod")\n' > "$MD/dust/code/badmod/lib/mod.lua"
        echo "x = 1" > "$MD/dust/code/notamod/lib/other.lua"
        MODS_FILE="$MD/dust/data/system.mods" lua5.3 -e 'package.path = "lua/lib/?.lua;" .. package.path; require("tabutil").save({"fakemod", "badmod"}, os.getenv("MODS_FILE"))'
        NORNS_HOME="$MD" "$REPO/linux/tests/norns_probe.sh" "$REPO/linux/tests/probe_mods.lua" "$T/mods.log" > /dev/null 2>&1
        mods_ok() {
            local bad=0
            chk() { eval "$2" > /dev/null 2>&1 || { echo "missing: $1"; bad=1; }; }
            chk "the probe ran" 'grep -q "PROBE mods done" "$T/mods.log"'
            chk "one line per mod found" 'grep -q "mod found: fakemod" "$T/mods.log" && grep -q "mod found: badmod" "$T/mods.log"'
            chk "a folder without lib/mod.lua is not a mod" '! grep -q "mod found: notamod" "$T/mods.log"'
            chk "fakemod loaded at start" 'grep -q "FAKEMOD loaded as fakemod" "$T/mods.log" && grep -q "PROBE mods loaded fakemod.true" "$T/mods.log"'
            chk "its post_startup hook ran" 'grep -q "FAKEMOD post_startup hook ran" "$T/mods.log"'
            chk "the failing mod is reported with its error, norns went on" 'grep -q "mod failed: badmod" "$T/mods.log" && grep -q "boom in the mod" "$T/mods.log" && grep -q "PROBE mods loaded fakemod.true.badmod.false" "$T/mods.log"'
            chk "SYSTEM > MODS lists both" 'grep -q "PROBE mods page.badmod,fakemod" "$T/mods.log"'
            return $bad
        }
        run "window:mods (found by their lib mod.lua, enabled ones loaded at start, a failing one reported, SYSTEM > MODS lists them)" mods_ok
    }
    mods_scenario
else
    skip "window (xdotool and imagemagick not installed)"
fi

# the package in a clean Ubuntu 24.04 root (heavy: debootstrap, apt, a headless boot as a normal user). needs root, debootstrap,
# network and a built .deb (linux/package.sh all). NORNS_PACKAGE_TEST=0 skips, =1 makes a missing .deb a failure
pkg_name="package:clean root install, boot as a normal user, metadata, privacy scan"
pkg_cmd() { # 77 = skipped (no root, no debootstrap, no .deb); NORNS_PACKAGE_TEST=1 makes that a failure
    "$REPO/linux/tests/package_test.sh"
    local rc=$?
    [ "$rc" -eq 77 ] && [ "${NORNS_PACKAGE_TEST:-auto}" = 1 ] && return 1
    return "$rc"
}
if [ "${NORNS_PACKAGE_TEST:-auto}" = 0 ]; then
    skip "$pkg_name (NORNS_PACKAGE_TEST=0)"
else
    run "$pkg_name" pkg_cmd
fi
# M36: install, start, upgrade over an older .deb with the home untouched, remove, the version numbers (the workflow runs the same checks in a docker ubuntu:24.04). needs root, debootstrap, network and two .debs
# (the newest two in build/package: linux/package.sh all, and the one before it); skipped without
upg_name="package:upgrade over an older .deb in a clean root (home untouched, packs seeded once, a running Verdandi refuses, remove keeps the home, the version numbers agree)"
upg_cmd() { "$REPO/linux/tests/deb_upgrade_test.sh"; local rc=$?; [ "$rc" -eq 77 ] && [ "${NORNS_PACKAGE_TEST:-auto}" = 1 ] && return 1; return "$rc"; }
if [ "${NORNS_PACKAGE_TEST:-auto}" = 0 ]; then skip "$upg_name (NORNS_PACKAGE_TEST=0)"; else run "$upg_name" upg_cmd; fi
# opt-in (about 10 minutes): the whole build in a fresh root, started like "sudo linux/package.sh clean-root" by an account that does not
# exist in that root, then the install test on the result. NORNS_CLEAN_ROOT_TEST=1
if [ "${NORNS_CLEAN_ROOT_TEST:-0}" = 1 ]; then
    run "package:clean-root build end to end (as another account), then install test" bash -c '
        id hostbuilder >/dev/null 2>&1 || useradd -m hostbuilder
        SUDO_USER=hostbuilder linux/package.sh clean-root && linux/tests/package_test.sh build/package/clean-root/verdandi_*.deb'
else
    skip "package:clean-root build end to end (opt-in, about 10 minutes: NORNS_CLEAN_ROOT_TEST=1)"
fi
echo
echo "RESULT${SHARD:+ shard $SHARD}: passed ${PASSED}, failed ${#FAILED[@]}, known failures ${#KNOWNFAIL[@]}, skipped ${#SKIPPED[@]}, on the known-failures list but passing ${#NOWPASS[@]}"
echo "known failures: $((${#KNOWN[@]} + ${#KNOWNFAIL[@]}))  unexpected failures: ${#FAILED[@]}"
for n in "${FAILED[@]}"; do echo "UNEXPECTED FAILURE: ${n:0:170}"; done
[ ${#FAILTAILS[@]} -gt 0 ] && { echo "---- the last lines of each unexpected failure ----"; for n in "${FAILTAILS[@]}"; do echo "$n"; done; }
for n in "${KNOWNFAIL[@]}"; do echo "KNOWN FAILURE: ${n:0:170}"; done
for n in "${SKIPPED[@]}"; do echo "SKIPPED: ${n:0:170}"; done
if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
    {
        echo "### linux tests${SHARD:+ (shard $SHARD)}: $PASSED passed, ${#FAILED[@]} failed, ${#KNOWNFAIL[@]} known failures, ${#SKIPPED[@]} skipped"
        for n in "${FAILED[@]}"; do echo "- FAILED: $n"; done
        for n in "${NOWPASS[@]}"; do echo "- passes now, take it off the known-failures list: $n"; done
        for n in "${KNOWNFAIL[@]}"; do echo "- known failure: $n"; done
        for n in "${SKIPPED[@]}"; do echo "- skipped: $n"; done
    } >> "$GITHUB_STEP_SUMMARY"
fi
for n in "${NOWPASS[@]}"; do echo "::notice title=known failure passes now::$n is on linux/tests/known-failures.txt and passed: take it off the list"; done
[ ${#FAILED[@]} -eq 0 ]
