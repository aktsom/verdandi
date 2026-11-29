#!/usr/bin/env bash
# windows/ci/pin-lib.sh (M49): sourced by the Windows build scripts. what the build takes from outside is pinned in windows/ci/pins.env; these functions check it and say so loudly.
#   pin_commit <what> <dir> <commit>     <dir> is a git clone: make it be <commit> (a branch that moved is fetched back to it) or stop with "PIN MISMATCH: <what>: pinned commit X, got Y"
#   pin_sha256 <what> <file> <sha256>    stop with "PIN MISMATCH: ..." when the file is not the pinned one
# a value of "-" prints "PIN-LEARN: <what> <value>" and goes on (the run that fills pins.env). PINS_FILE replaces pins.env (tests).
# shellcheck disable=SC2329
PIN_LIB_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=windows/ci/pins.env
. "${PINS_FILE:-$PIN_LIB_DIR/pins.env}"

pin_commit() {
    local what="$1" dir="$2" want="${3:--}" got
    got="$(git -C "$dir" rev-parse HEAD 2> /dev/null)" || { echo "PIN MISMATCH: $what: $dir is not a git clone"; return 1; }
    if [ "$want" = "-" ] || [ -z "$want" ]; then
        echo "PIN-LEARN: $what commit $got"
        return 0
    fi
    if [ "$got" != "$want" ]; then
        # a branch or tag that moved: take exactly the pinned commit (GitHub serves any commit by its hash)
        if git -C "$dir" fetch -q --depth 1 origin "$want" 2> /dev/null && git -C "$dir" checkout -q "$want" 2> /dev/null; then
            git -C "$dir" submodule update -q --init --recursive --depth 1 2> /dev/null || true
            got="$(git -C "$dir" rev-parse HEAD)"
        fi
    fi
    if [ "$got" != "$want" ]; then
        echo "PIN MISMATCH: $what: pinned commit $want, got $got (the source changed: to take it on purpose use the workflow windows-update-pins, docs/port/PINS.md)"
        return 1
    fi
    echo "pin: $what is at the pinned commit $want"
}

pin_sha256() {
    local what="$1" file="$2" want="${3:--}" got
    got="$(sha256sum "$file" | cut -d' ' -f1)"
    if [ "$want" = "-" ] || [ -z "$want" ]; then
        echo "PIN-LEARN: $what sha256 $got"
        return 0
    fi
    if [ "$got" != "$want" ]; then
        echo "PIN MISMATCH: $what: pinned sha256 $want, got $got (the file at its source changed: to take it on purpose use the workflow windows-update-pins, docs/port/PINS.md)"
        return 1
    fi
    echo "pin: $what has the pinned sha256 $want"
}
