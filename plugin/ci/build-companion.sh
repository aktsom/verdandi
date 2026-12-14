#!/usr/bin/env bash
# Builds norns-companion.exe (plugin stage P1) in the MSYS2 UCRT64 shell, after windows/ci/msys2-deps.sh (the same packages, Lua and libmonome as the standalone's norns.exe).
# It uses windows/cmake/CMakeLists.txt with -DVERDANDI_BUILD_COMPANION=ON in a build folder of its own; the standalone's norns.exe is not built here and the standalone's scripts are not touched.
#   PREFIX  the prefix of msys2-deps.sh (default ./m0-work/prefix)   OUT  where the result goes (default ./p1-companion)
set -eu
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
PREFIX="${PREFIX:-$PWD/m0-work/prefix}"
OUT="${OUT:-$PWD/p1-companion}"
BLD="${BLD:-$REPO/build/win-companion}"
export PATH="$PREFIX/bin:$PATH"
export PKG_CONFIG_PATH="$PREFIX/lib/pkgconfig:${PKG_CONFIG_PATH:-}"
wprefix="$PREFIX"
if command -v cygpath > /dev/null 2>&1; then wprefix="$(cygpath -m "$PREFIX")"; fi
cmake -S "$REPO/windows/cmake" -B "$BLD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$wprefix" -DVERDANDI_BUILD_COMPANION=ON \
    -DVERDANDI_VERSION_HASH="$(git -C "$REPO" rev-parse HEAD 2> /dev/null | cut -c1-7)"
cmake --build "$BLD" --target norns-companion -- -k 0
mkdir -p "$OUT"
cp "$BLD/norns-companion.exe" "$OUT/"
n=0
while read -r dll; do
    [ -f "$dll" ] && cp -u "$dll" "$OUT/" && n=$((n + 1))
done < <(ldd "$BLD/norns-companion.exe" | awk '/=> \// { print $3 }' | grep -i -E '^/(ucrt64|mingw64|usr)/' | sort -u)
echo "copied $n DLLs"
echo "the DLLs norns-companion.exe imports:"
objdump -p "$BLD/norns-companion.exe" | grep -i "DLL Name" | sort -u | tee "$OUT/imports.txt"
# the companion owns no sound card: no PortAudio, no ASIO, no WASAPI loopback may be linked in
if grep -i -E 'portaudio|asio' "$OUT/imports.txt"; then
    echo "FAIL: norns-companion.exe imports a sound card library"
    exit 1
fi
echo "ok: no PortAudio or ASIO import"
if grep -i -q 'winmm' "$OUT/imports.txt"; then
    echo "note: WinMM is linked (the MIDI layer of the shared sources) but the companion never opens a MIDI port: see the log line 'plug-in companion: no MIDI hardware is opened'"
fi
# the strings of the sound card code must not be in the program either
if strings -a "$OUT/norns-companion.exe" | grep -q -i 'Pa_OpenStream\|ASIOInit'; then
    echo "FAIL: PortAudio or ASIO code is inside norns-companion.exe"
    exit 1
fi
ls -l "$OUT"
