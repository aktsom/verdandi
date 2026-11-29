#!/usr/bin/env bash
# windows/ci/collect-sdl3.sh (M48): sourced by build-norns.sh. MSYS2's SDL2 package became sdl2-compat (2.32.74): SDL2.dll is the SDL2 API over SDL3 and loads SDL3.dll with LoadLibrary at run time, so
# ldd (the link-time imports) never lists it. a zip built since then had no SDL3.dll: SDL2.dll showed the message box "Failed loading SDL3 library." (an Error box that waits for a click) before
# norns.exe wrote its first line (found on 2026-11-29: the stack of norns.exe in the preflight, then the text of the box). collect_sdl3 <folder>: when <folder>/SDL2.dll names SDL3.dll it copies the
# toolchain's SDL3.dll and its own imports next to it (returns 1 and says so when there is none); a real SDL2 needs nothing.
#   SDL3_SEARCH  where to look for SDL3.dll, space-separated folders (default: the toolchain's bin folders)
# shellcheck disable=SC2329

collect_sdl3() {
    local out="$1" dll cand sdl3="" n=0 dir names=0
    # SDL2.dll names SDL3.dll as text (ASCII or UTF-16) when it is sdl2-compat
    if grep -a -q "SDL3.dll" "$out/SDL2.dll" 2> /dev/null || LC_ALL=C grep -a -q -P 'S\x00D\x00L\x003\x00\.\x00d\x00l\x00l' "$out/SDL2.dll" 2> /dev/null; then names=1; fi
    for dir in ${SDL3_SEARCH:-"$(dirname "$(command -v gcc 2> /dev/null)")" "${MSYSTEM_PREFIX:-/ucrt64}/bin" /ucrt64/bin}; do
        cand="$dir/SDL3.dll"
        if [ -f "$cand" ]; then
            sdl3="$cand"
            break
        fi
    done
    if [ -z "$sdl3" ]; then
        if [ "$names" = 1 ]; then
            echo "NOT FOUND: SDL2.dll is sdl2-compat and loads SDL3.dll at run time, and there is no SDL3.dll in the toolchain (pacman -S mingw-w64-ucrt-x86_64-sdl3)"
            return 1
        fi
        echo "SDL2.dll is the real SDL2 (it does not name SDL3.dll) and the toolchain has no SDL3.dll: nothing more to copy"
        return 0
    fi
    # the toolchain has SDL3.dll (the package sdl2-compat depends on): it goes into the folder, used or not (a few MB, zlib license)
    cp -u "$sdl3" "$out/" && n=$((n + 1))
    while read -r dll; do
        [ -f "$dll" ] && cp -u "$dll" "$out/" && n=$((n + 1))
    done < <(ldd "$sdl3" 2> /dev/null | awk '/=> \// { print $3 }' | grep -i -E '^/(ucrt64|mingw64|usr)/' | sort -u)
    echo "found: SDL3.dll copied from $sdl3 with $((n - 1)) of its imports (SDL2.dll names SDL3.dll: $names)"
    return 0
}
