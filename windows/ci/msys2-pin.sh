#!/usr/bin/env bash
# windows/ci/msys2-pin.sh (M49): the MSYS2 UCRT64 packages of the Windows build are pinned. the build used to install the newest packages on every run: on 2026-11-29 MSYS2's SDL2 became sdl2-compat and the same
# source gave a norns.exe that did not start. now windows/ci/msys2-packages.lock names every package (the exact version, the sha256 of its file, and which job needs it) and the build installs exactly those.
# run in the MSYS2 UCRT64 shell (bash). docs: docs/port/PINS.md.
#   msys2-pin.sh install <set>   download the files of the lock's packages of <set> (norns or asio), check their sha256, install them in one `pacman -U`, then check
#   msys2-pin.sh check [<set>]   compare what is installed with the lock; stop (exit 1) naming every package that differs: the pinned version and the installed one
#   msys2-pin.sh list            print the installed UCRT64 packages in the lock's format, with the sha256 of their files in the pacman cache (for the "update pins" workflow)
# environment:
#   MSYS2_LOCK       the lock file (default: windows/ci/msys2-packages.lock next to this script)
#   PIN_CACHE        where the files are downloaded to (default: $RUNNER_TEMP/msys2-pins or /tmp/msys2-pins)
#   PIN_URLS         the places to download from, space separated, tried in this order ({repo} is not used: the file name is appended). default: the MSYS2 archive and its mirror. a cache of our own can be put first
#   PIN_REQUIRE_SHA  1: a lock line without a sha256 ("-") is an error (default 1); 0: the sha256 of such a file is printed ("PIN-LEARN") and the install goes on (the first run that fills the lock)
#   PACMAN, CURL     the commands (tests replace them)
# shellcheck disable=SC2329
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
LOCK="${MSYS2_LOCK:-$HERE/msys2-packages.lock}"
PACMAN="${PACMAN:-pacman}"
CURL="${CURL:-curl}"
CACHE="${PIN_CACHE:-${RUNNER_TEMP:-/tmp}/msys2-pins}"
URLS="${PIN_URLS:-https://repo.msys2.org/mingw/ucrt64 https://mirror.msys2.org/mingw/ucrt64}"
PREFIX_UCRT="mingw-w64-ucrt-x86_64-"

die() { echo "$*" >&2; exit 1; }

# the lock: "ucrt64 <name> <version> <sha256 or -> <sets, comma separated>"
lock_lines() { grep -E '^ucrt64 ' "$LOCK" 2> /dev/null; }
[ -f "$LOCK" ] || die "msys2-pin: the lock file $LOCK does not exist"

installed() { # name version, one per line: the installed UCRT64 packages
    "$PACMAN" -Q 2> /dev/null | grep -E "^${PREFIX_UCRT}" | sort
}

cmd_check() {
    local jset="${1:-}" bad=0 name ver n1 v1 line found installed_tmp
    installed_tmp="$(mktemp)"
    installed > "$installed_tmp"
    # every installed UCRT64 package must be in the lock with the same version
    while read -r name ver; do
        line="$(lock_lines | awk -v n="$name" '$2 == n { print; exit }')"
        if [ -z "$line" ]; then
            echo "PIN MISMATCH: $name: installed $ver, but it is not in the lock (the set of packages changed: a new dependency?)"
            bad=$((bad + 1))
            continue
        fi
        set -- $line
        if [ "$3" != "$ver" ]; then
            echo "PIN MISMATCH: $name: pinned $3, installed $ver"
            bad=$((bad + 1))
        fi
    done < "$installed_tmp"
    # every package of the set must be installed
    if [ -n "$jset" ]; then
        while read -r _ n1 v1 _ sets; do
            case ",$sets," in *",$jset,"*) ;; *) continue ;; esac
            found="$(awk -v n="$n1" '$1 == n { print $2; exit }' "$installed_tmp")"
            if [ -z "$found" ]; then
                echo "PIN MISMATCH: $n1: pinned $v1, not installed"
                bad=$((bad + 1))
            fi
        done < <(lock_lines)
    fi
    rm -f "$installed_tmp"
    if [ "$bad" -gt 0 ]; then
        echo "msys2-pin: $bad package(s) differ from $LOCK: the build stops here (the same source must give the same program). to take newer packages on purpose: the workflow 'windows-update-pins' (docs/port/PINS.md)"
        return 1
    fi
    echo "msys2-pin: the installed UCRT64 packages are exactly the ones of $(basename "$LOCK") ($(installed | wc -l) packages)"
}

fetch_one() { # file-name sha256-or-dash: download into the cache, verify. echoes the path
    local f="$1" want="$2" u got
    mkdir -p "$CACHE"
    if [ ! -s "$CACHE/$f" ]; then
        for u in $URLS; do
            if "$CURL" -fsSL --retry 3 --retry-delay 3 -o "$CACHE/$f.part" "$u/$f"; then
                mv "$CACHE/$f.part" "$CACHE/$f"
                echo "   $f from $u" >&2
                break
            fi
            rm -f "$CACHE/$f.part"
        done
    fi
    [ -s "$CACHE/$f" ] || { echo "msys2-pin: could not download $f from any of: $URLS" >&2; return 1; }
    got="$(sha256sum "$CACHE/$f" | cut -d' ' -f1)"
    if [ "$want" = "-" ]; then
        echo "PIN-LEARN: sha256 $f $got" >&2
        if [ "${PIN_REQUIRE_SHA:-1}" = 1 ]; then
            echo "msys2-pin: the lock has no sha256 for $f (PIN_REQUIRE_SHA=1)" >&2
            return 1
        fi
    elif [ "$got" != "$want" ]; then
        echo "msys2-pin: $f has the sha256 $got, the lock says $want: the file at the source is not the one that was pinned" >&2
        return 1
    fi
    echo "$CACHE/$f"
}

# the runner image of the build the lock was made from (information only): a different image is said, not stopped on (the compiler and the SDK of the SuperCollider job come from it)
image_note() {
    local want
    want="$(sed -n 's/^# runner image of that build.*windows-2022 \([0-9.]*\).*$/\1/p' "$LOCK" | head -n 1)"
    if [ -n "${ImageVersion:-}" ] && [ -n "$want" ]; then
        if [ "$ImageVersion" = "$want" ]; then echo "msys2-pin: runner image $ImageVersion (the one of the lock)"
        else echo "msys2-pin: NOTE: runner image $ImageVersion, the lock was made on $want (not pinned: the label windows-2022 moves; the packages are)"; fi
    fi
}

cmd_install() {
    image_note
    local jset="${1:?install needs a set: norns or asio}" files=() name ver sha sets f p n=0
    while read -r _ name ver sha sets; do
        case ",$sets," in *",$jset,"*) ;; *) continue ;; esac
        f="${name}-${ver}-any.pkg.tar.zst"
        p="$(fetch_one "$f" "$sha")" || exit 1
        files+=("$p")
        n=$((n + 1))
    done < <(lock_lines)
    [ "$n" -gt 0 ] || die "msys2-pin: the lock has no package for the set '$jset'"
    echo "msys2-pin: installing $n pinned packages of the set '$jset'"
    "$PACMAN" -U --noconfirm --needed "${files[@]}" || die "msys2-pin: pacman -U failed"
    cmd_check "$jset"
}

cmd_list() { # the installed packages in the lock's format; the sha256 is that of the file in pacman's cache
    local name ver f sha
    while read -r name ver; do
        f="/var/cache/pacman/pkg/${name}-${ver}-any.pkg.tar.zst"
        if [ -f "$f" ]; then sha="$(sha256sum "$f" | cut -d' ' -f1)"; else sha="-"; fi
        echo "ucrt64 $name $ver $sha"
    done < <(installed)
}

case "${1:-}" in
    install) shift; cmd_install "$@" ;;
    check) shift; cmd_check "$@" ;;
    list) cmd_list ;;
    *) die "usage: msys2-pin.sh install <set> | check [<set>] | list" ;;
esac
