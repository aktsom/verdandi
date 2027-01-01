#!/bin/bash
# the script twins carries its own SuperCollider engine inside its folder (lib/plugin: the C++ source, the class file Twins.sc.in and a prebuilt x86_64/aarch64/armv7l Twins.so.in; the UGens TwinVoice and TwinFx).
# the twins repository has no licence, so Verdandi does not ship a copy of it. what twins' own installer does on K3 ("Twins Engine Plugin needs to be installed") is a plain copy of the two files of the script
# into <extensions>/twins/Twins.sc and Twins.so, after a load test; this does that same copy for the user before sclang starts, on the user's machine, so that the screen does not come up for a file the user
# already has (and there is no "restart" to press). It replaced linux/twins-grain.sh, which did the same for the older engine (TwinGrain). docs/port/phase-twins-engine.md, DECISIONS.md D-TWINS-3.
#
#   twins-engine.sh sync <norns home>
#       - twins is not installed (dust/code/twins), the script has no x86_64 file, this machine is not x86_64, no python3, or the file does not load (the installer's own test: python3 ctypes.CDLL):
#         nothing happens, silent
#       - another Twins.sc / Twins.so exists in the extension folders or dust/code (outside the script's own lib/plugin folder and outside <extensions>/twins): left alone, one line (two copies make
#         sclang stop: duplicate class)
#       - <extensions>/twins/Twins.sc and .so already are byte for byte the script's files: silent
#       - else they are written (temp names, then renamed), one line says so. The engine of an older twins (TwinGrain.sc, TwinGrain.so, TwinGrain_scsynth.so) in that folder, which is the installer's own
#         folder, is removed with it, exactly as twins' installer does when it installs the new engine (an old TwinGrain next to the new engine is not used by anything)
#       never touches anything else, never needs a network. NORNS_TWINS_ENGINE=0 (or twins_engine=0 in audio.conf; the old name twins_grain=0 is honoured too) turns it off. always exits 0.
set -u

enabled() {
    local v
    for v in "${NORNS_TWINS_ENGINE:-}" "${NORNS_TWINS_GRAIN:-}"; do
        case "$(printf '%s' "$v" | tr 'A-Z' 'a-z')" in 0 | off | false | no) return 1 ;; esac
    done
    return 0
}

cmd_sync() {
    local home="$1"
    enabled || return 0
    local tw="$home/dust/code/twins" ext="$home/.local/share/SuperCollider/Extensions"
    local sc="$tw/lib/plugin/Twins.sc.in" so="$tw/lib/plugin/x86_64/Twins.so.in"
    [ -f "$sc" ] && [ -f "$so" ] || return 0
    # only an x86_64 machine takes the x86_64 file (the installer reads the machine of scsynth; this build is x86_64 only)
    [ "$(uname -m)" = x86_64 ] || return 0
    command -v python3 > /dev/null 2>&1 || return 0
    python3 -c 'import ctypes,sys; ctypes.CDLL(sys.argv[1])' "$so" > /dev/null 2>&1 || return 0
    local other r
    for r in "$ext" /usr/local/share/SuperCollider/Extensions /usr/share/SuperCollider/Extensions "$home/dust/code"; do
        [ -d "$r" ] || continue
        other="$(find "$r" -type f \( -name 'Twins.sc' -o -name 'Twins.so' \) -not -path "$ext/twins/*" -not -path "$tw/lib/plugin/*" 2> /dev/null | head -n 1)"
        if [ -n "$other" ]; then
            echo "twins: $other exists, so twins' own engine was not copied (two copies make SuperCollider stop: duplicate class)"
            return 0
        fi
    done
    local d="$ext/twins"
    if cmp -s "$sc" "$d/Twins.sc" && cmp -s "$so" "$d/Twins.so"; then
        return 0
    fi
    mkdir -p "$d" 2> /dev/null || { echo "twins: cannot write to $d"; return 0; }
    local t1 t2
    t1="$(mktemp "$d/.Twins.sc.XXXXXX" 2> /dev/null)" && t2="$(mktemp "$d/.Twins.so.XXXXXX" 2> /dev/null)" || { echo "twins: cannot write to $d"; return 0; }
    if cp "$sc" "$t1" 2> /dev/null && cp "$so" "$t2" 2> /dev/null && chmod 755 "$t2" && mv -f "$t2" "$d/Twins.so" && mv -f "$t1" "$d/Twins.sc"; then
        echo "twins: copied twins' own engine (lib/plugin of the script) to $d, the copy its installer would make"
        local old
        for old in TwinGrain.sc TwinGrain.so TwinGrain_scsynth.so; do
            [ -f "$d/$old" ] && rm -f "${d:?}/$old"
        done
    else
        echo "twins: could not copy the engine to $d"
    fi
    for t in "$t1" "$t2"; do
        [ -f "$t" ] && rm -f "${t:?}"
    done
    return 0
}

case "${1:-}" in
sync) cmd_sync "${2:?usage: twins-engine.sh sync <norns home>}" ;;
*) echo "usage: twins-engine.sh sync <norns home>" >&2; exit 2 ;;
esac
exit 0
