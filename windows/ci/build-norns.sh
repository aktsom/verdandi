#!/usr/bin/env bash
# windows/ci/build-norns.sh (M1): norns.exe and Verdandi.exe, and the DLLs they need, in $OUT (default ./m1-norns). run in the MSYS2 UCRT64 shell after windows/ci/msys2-deps.sh
# (DEPS_STEPS="packages lua libmonome"): the packages, Lua 5.3 and libmonome are in $PREFIX.
#   PREFIX   the prefix of msys2-deps.sh (default ./m0-work/prefix)     OUT   where the result goes     BLD   the CMake build folder
# every step is recorded for the report (lib.sh). a compile error does not stop the other files from compiling (ninja -k 0), so one run shows all of them.
# shellcheck disable=SC2329
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=windows/ci/lib.sh
. "$HERE/lib.sh"
REPO="$(cd "$HERE/../.." && pwd)"
PREFIX="${PREFIX:-$PWD/m0-work/prefix}"
# shellcheck source=windows/ci/collect-sdl3.sh
. "$HERE/collect-sdl3.sh"
OUT="${OUT:-$PWD/m1-norns}"
BLD="${BLD:-$REPO/build/win}"
export PATH="$PREFIX/bin:$PATH"
export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig:${PKG_CONFIG_PATH:-}"

configure() {
    local wprefix="$PREFIX"
    if command -v cygpath > /dev/null 2>&1; then wprefix="$(cygpath -m "$PREFIX")"; fi
    cmake -S "$REPO/windows/cmake" -B "$BLD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$wprefix" \
        -DVERDANDI_VERSION_HASH="$(git -C "$REPO" rev-parse HEAD 2> /dev/null | cut -c1-7)"
}

build() {
    cmake --build "$BLD" -- -k 0
}

# M22: the UTF-8 code page manifest, as an object file for the programs that are not built by CMake (the launcher, the shims)
utf8_manifest() {
    mkdir -p "$BLD"
    (cd "$REPO/windows/manifest" && windres verdandi-utf8.rc -O coff -o "$BLD/verdandi-utf8.o")
}

launcher() {
    mkdir -p "$BLD"
    utf8_manifest || return 1
    gcc -municode -mwindows -O2 -Wall -Wextra "$REPO/windows/launcher/verdandi.c" "$BLD/verdandi-utf8.o" -o "$BLD/Verdandi.exe" -static -lws2_32 -liphlpapi
}

# M9: nice.exe, sudo.exe and systemctl.exe (one source, the program's name chooses what it does): scripts written for a norns call them (docs/port/phase-m9.md)
shims_build() {
    mkdir -p "$BLD"
    [ -f "$BLD/verdandi-utf8.o" ] || utf8_manifest || return 1
    local n
    for n in nice sudo systemctl; do
        gcc -municode -mwindows -O2 -Wall -Wextra -I "$REPO/windows/shims" "$REPO/windows/shims/shim_win.c" "$BLD/verdandi-utf8.o" -o "$BLD/$n.exe" -static || return 1
    done
}

# the DLLs of norns.exe that are not Windows's own (ldd lists them recursively); the result is a flat folder
collect() {
    mkdir -p "$OUT"
    cp "$BLD/norns.exe" "$BLD/Verdandi.exe" "$BLD/ws-wrapper.exe" "$BLD/nice.exe" "$BLD/sudo.exe" "$BLD/systemctl.exe" "$OUT/" || return 1
    local n=0 dll
    while read -r dll; do
        [ -f "$dll" ] && cp -u "$dll" "$OUT/" && n=$((n + 1))
    done < <(ldd "$BLD/norns.exe" | awk '/=> \// { print $3 }' | grep -i -E '^/(ucrt64|mingw64|usr)/' | sort -u)
    # M48: SDL2.dll may be sdl2-compat, which loads SDL3.dll at run time (ldd does not list it): windows/ci/collect-sdl3.sh
    collect_sdl3 "$OUT" || return 1
    echo "copied $n DLLs:"
    find "$OUT" -maxdepth 1 -name '*.dll' | sort
    # M48: sizes and the versions of the packages they came from, so that two runs of the same source can be compared (windows-m1 failed on the code of a green build when MSYS2 had new packages: the folder was 0.8 MB smaller)
    echo "sizes (bytes) of the files in the folder:"
    (cd "$OUT" && ls -l -- *.exe *.dll | awk '{ printf "%10d  %s\n", $5, $NF }')
    echo "the MSYS2 packages of the toolchain and the libraries (pacman -Q):"
    pacman -Q 2> /dev/null | grep -E '^mingw-w64-ucrt-x86_64-' | sort
    gcc --version 2> /dev/null | head -n 1
    # M19: PortAudio must be a DLL that norns.exe imports (the ASIO zip is the same norns.exe with another libportaudio-2.dll): if it were linked in, the ASIO zip's DLL would never run
    echo "the DLLs norns.exe imports:"
    objdump -p "$BLD/norns.exe" | grep -i "DLL Name" | sort -u
    if objdump -p "$BLD/norns.exe" | grep -i -q "DLL Name: libportaudio"; then
        echo "found: norns.exe imports libportaudio-2.dll (the ASIO build's DLL can take its place)"
    else
        echo "NOT FOUND: norns.exe does not import a PortAudio DLL: it is linked in. the ASIO zip's DLL would not run"
        return 1
    fi
    find "$OUT" -maxdepth 1 -type f -size +1k | wc -l
}

# M4: two Link instances in one process find each other and follow a tempo (the real Link library with the MinGW toolchain, on the runner's network). exit 2 = the runner's network did not carry the discovery:
# said in the report, not a failure of the program
link_pair() {
    local inc="$REPO/third-party/link"
    g++ -std=c++14 -w -DLINK_PLATFORM_WINDOWS=1 -D_WIN32_WINNT=0x0601 -I "$inc/include" -I "$inc/modules/asio-standalone/asio/include" \
        "$REPO/windows/ci/link_pair_probe.cpp" -o "$BLD/link_pair_probe.exe" -lws2_32 -lwinmm -liphlpapi -lmswsock || return 1
    local rc=0
    timeout 60 "$BLD/link_pair_probe.exe" || rc=$?
    if [ "$rc" = 2 ]; then echo "NOTE: no Link peer was found on this runner's network: the discovery needs multicast; not a failure of the program"; return 0; fi
    return "$rc"
}

m0_init
m0_run norns-configure configure || exit 0
m0_run norns-build build
m0_run launcher-build launcher
m0_run shims-build shims_build
m0_run m4-link-pair link_pair
if [ -f "$BLD/norns.exe" ] && [ -f "$BLD/Verdandi.exe" ]; then
    m0_run norns-collect collect
else
    m0_skip norns-collect "norns.exe or Verdandi.exe was not built"
fi
exit 0
