#!/bin/bash
# M48 (docs/port/phase-m48.md): the Windows build must carry SDL3.dll when SDL2.dll is sdl2-compat (windows/ci/collect-sdl3.sh). on 2026-11-29 the CI's text for the message box that stopped norns.exe was
# "Failed loading SDL3 library.": MSYS2's SDL2 had become sdl2-compat, which loads SDL3.dll at run time; ldd never lists it, so the zip had none. run from the repo root (run_all.sh)
set -u
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
fails=0
check() { if ! eval "$1"; then echo "FAIL $2"; fails=$((fails + 1)); fi; }

[ -f "$REPO/windows/ci/collect-sdl3.sh" ] && . "$REPO/windows/ci/collect-sdl3.sh"
check 'declare -F collect_sdl3 > /dev/null' "windows/ci/collect-sdl3.sh has collect_sdl3"
if declare -F collect_sdl3 > /dev/null; then
    TC="$T/toolchain"; mkdir -p "$TC"
    printf 'MZ fake SDL3' > "$TC/SDL3.dll"
    # 1. sdl2-compat (its SDL2.dll names SDL3.dll): SDL3.dll is copied
    O1="$T/o1"; mkdir -p "$O1"
    printf 'MZ ... SDL3.dll ... LoadLibrary' > "$O1/SDL2.dll"
    out="$(SDL3_SEARCH="$TC" collect_sdl3 "$O1" 2>&1)"; rc=$?
    check '[ "$rc" = 0 ] && [ -f "$O1/SDL3.dll" ]' "sdl2-compat: SDL3.dll is copied next to SDL2.dll (rc $rc, $out)"
    check 'echo "$out" | grep -q "SDL3.dll copied from"' "and it says so"
    # 2. sdl2-compat and no SDL3.dll in the toolchain: the step fails and says what is missing
    O2="$T/o2"; mkdir -p "$O2"
    printf 'MZ ... SDL3.dll ...' > "$O2/SDL2.dll"
    out="$(SDL3_SEARCH="$T/empty" collect_sdl3 "$O2" 2>&1)"; rc=$?
    check '[ "$rc" != 0 ] && [ ! -f "$O2/SDL3.dll" ]' "no SDL3.dll in the toolchain: the step fails (rc $rc)"
    check 'echo "$out" | grep -q "NOT FOUND: SDL2.dll is sdl2-compat"' "and says what is missing"
    # 3. the real SDL2: nothing to copy, no failure
    O3="$T/o3"; mkdir -p "$O3"
    printf 'MZ the real SDL2' > "$O3/SDL2.dll"
    out="$(SDL3_SEARCH="$T/empty" collect_sdl3 "$O3" 2>&1)"; rc=$?
    check '[ "$rc" = 0 ] && [ ! -f "$O3/SDL3.dll" ]' "the real SDL2 and no SDL3.dll: nothing is copied, no failure (rc $rc)"
    # 4. SDL2.dll names SDL3.dll as UTF-16 text only: it still counts (the file is copied; with none in the toolchain it fails)
    O4="$T/o4"; mkdir -p "$O4"
    printf 'MZ S\000D\000L\0003\000.\000d\000l\000l\000 x' > "$O4/SDL2.dll"
    out="$(SDL3_SEARCH="$T/empty" collect_sdl3 "$O4" 2>&1)"; rc=$?
    check '[ "$rc" != 0 ]' "UTF-16 name of SDL3.dll in SDL2.dll and no SDL3.dll in the toolchain: the step fails (rc $rc)"
fi
check 'grep -q "collect_sdl3" "$REPO/windows/ci/build-norns.sh"' "build-norns.sh calls collect_sdl3"
if [ "$fails" -gt 0 ]; then echo "windows_sdl3_test: $fails failed"; exit 1; fi
echo "windows_sdl3_test: all passed"
