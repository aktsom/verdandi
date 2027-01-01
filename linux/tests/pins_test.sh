#!/bin/bash
# M49 (docs/port/PINS.md): what the Windows build takes from outside is pinned: git commits and file hashes (windows/ci/pins.env, pin-lib.sh), the candidate lock of the workflow windows-update-pins (merge-lock.py,
# checks-green.sh), the actions by commit, the Go version exact. run from the repo root (run_all.sh). PINS_ALLOW_UNKNOWN=1: a "-" (not learned yet) in pins.env is allowed.
set -u
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
CI="$REPO/windows/ci"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
fails=0
check() { if ! eval "$1"; then echo "FAIL $2"; fails=$((fails + 1)); fi; }

# 1. pin-lib.sh: a git clone and a file
check '[ -f "$CI/pin-lib.sh" ] && [ -f "$CI/pins.env" ]' "windows/ci/pin-lib.sh and pins.env exist"
if [ -f "$CI/pin-lib.sh" ]; then
    git init -q "$T/src" && git -C "$T/src" -c user.name=t -c user.email=t@t commit -q --allow-empty -m one && git -C "$T/src" config uploadpack.allowAnySHA1InWant true
    C1="$(git -C "$T/src" rev-parse HEAD)"
    git -C "$T/src" -c user.name=t -c user.email=t@t commit -q --allow-empty -m two
    C2="$(git -C "$T/src" rev-parse HEAD)"
    git clone -q --depth 1 "file://$T/src" "$T/clone"          # HEAD is C2 (a branch that moved on)
    printf 'X_COMMIT=-\nX_SHA=-\n' > "$T/pins.env"
    export PINS_FILE="$T/pins.env"
    . "$CI/pin-lib.sh"
    out="$(pin_commit "thing" "$T/clone" "$C2" 2>&1)"; rc=$?
    check '[ "$rc" = 0 ] && echo "$out" | grep -q "is at the pinned commit"' "pin_commit: the pinned commit is accepted ($out)"
    out="$(pin_commit "thing" "$T/clone" "$C1" 2>&1)"; rc=$?
    check '[ "$rc" = 0 ] && [ "$(git -C "$T/clone" rev-parse HEAD)" = "$C1" ]' "pin_commit: a branch that moved is fetched back to the pinned commit ($out)"
    out="$(pin_commit "thing" "$T/clone" "1111111111111111111111111111111111111111" 2>&1)"; rc=$?
    check '[ "$rc" != 0 ] && echo "$out" | grep -q "PIN MISMATCH: thing: pinned commit 1111111111111111111111111111111111111111, got "' "pin_commit: another commit stops the build and says both ($out)"
    out="$(pin_commit "thing" "$T/clone" "-" 2>&1)"; rc=$?
    check '[ "$rc" = 0 ] && echo "$out" | grep -q "PIN-LEARN: thing commit "' "pin_commit: an unknown pin prints the value to learn ($out)"
    printf 'hello' > "$T/file"
    H="$(sha256sum "$T/file" | cut -d' ' -f1)"
    out="$(pin_sha256 "a file" "$T/file" "$H" 2>&1)"; rc=$?
    check '[ "$rc" = 0 ]' "pin_sha256: the pinned file is accepted ($out)"
    out="$(pin_sha256 "a file" "$T/file" "0000000000000000000000000000000000000000000000000000000000000000" 2>&1)"; rc=$?
    check '[ "$rc" != 0 ] && echo "$out" | grep -q "PIN MISMATCH: a file: pinned sha256 0000.*got $H"' "pin_sha256: another file stops the build and says both ($out)"
    unset PINS_FILE
fi

# 2. pins.env as it is in the repository
. "$CI/pins.env"
for v in SC3P_COMMIT MIUGENS_COMMIT PORTEDPLUGINS_COMMIT SC_COMMIT LIBMONOME_COMMIT; do
    val="${!v}"
    check '[[ "$val" =~ ^[0-9a-f]{40}$ ]] || { [ "$val" = "-" ] && [ "${PINS_ALLOW_UNKNOWN:-0}" = 1 ]; }' "pins.env: $v is a commit hash (it is '$val')"
done
for v in FFTW_SHA256 MINGIT_SHA256 BUSYBOX_SHA256; do
    val="${!v}"
    check '[[ "$val" =~ ^[0-9a-f]{64}$ ]] || { [ "$val" = "-" ] && [ "${PINS_ALLOW_UNKNOWN:-0}" = 1 ]; }' "pins.env: $v is a sha256 (it is '$val')"
done
check '[[ "$MINGIT_URL" == https://github.com/git-for-windows/git/releases/download/v* ]]' "pins.env: MinGit is a named release, not the latest"

# 3. the scripts use the pins
check 'grep -q "pin-lib.sh" "$CI/build-sc.sh" && grep -q "pin_commit" "$CI/build-sc.sh" && grep -q "pin_sha256" "$CI/build-sc.sh"' "build-sc.sh pins the SuperCollider commit and the FFTW file"
check 'grep -q "SC3P_COMMIT" "$CI/build-sc3plugins.sh" && grep -q "MIUGENS_COMMIT" "$CI/build-sc3plugins.sh" && grep -q "PORTEDPLUGINS_COMMIT" "$CI/build-sc3plugins.sh" && grep -q "SC_COMMIT" "$CI/build-sc3plugins.sh"' "build-sc3plugins.sh pins the four sources"
check 'grep -q "LIBMONOME_COMMIT" "$CI/msys2-deps.sh"' "msys2-deps.sh pins libmonome"
check '! grep -q "releases/latest" "$CI/fetch-tools.sh" && grep -q "MINGIT_URL" "$CI/fetch-tools.sh" && grep -q "BUSYBOX_SHA256" "$CI/fetch-tools.sh"' "fetch-tools.sh takes the pinned MinGit and busybox, not the latest"

# 4. the workflows
for W in "$REPO/.github/workflows/windows-m1.yml" "$REPO/.github/workflows/windows-update-pins.yml"; do
    bad="$(grep -E '^\s*-?\s*uses: [^.][^ ]*@' "$W" | grep -v -E '@[0-9a-f]{40}( |$)' | grep -v 'uses: \./' | head -3)"
    check '[ -z "$bad" ]' "$(basename "$W"): every action is pinned by its commit (not: $bad)"
done
check 'grep -E "go-version: " "$REPO/.github/workflows/windows-m1.yml" | grep -q -E "[0-9]+\.[0-9]+\.[0-9]+"' "windows-m1.yml: the Go version is exact"
check 'grep -q "windows-update-pins" "$REPO/.github/workflows/windows-update-pins.yml" && grep -q "workflow_dispatch" "$REPO/.github/workflows/windows-update-pins.yml" && ! grep -q "^  push:" "$REPO/.github/workflows/windows-update-pins.yml"' "the update workflow is started by hand only"
check 'grep -q "candidate_lock" "$REPO/.github/workflows/windows-m1.yml" && grep -q "!inputs.candidate_lock" "$REPO/.github/workflows/windows-m1.yml"' "windows-m1.yml takes a candidate lock and publishes nothing with it"
check 'grep -q "needs.check.outputs.green == .true." "$REPO/.github/workflows/windows-update-pins.yml"' "the lock is committed only when every check of the run is green"

# 5. merge-lock.py
printf 'ucrt64 mingw-w64-ucrt-x86_64-gcc 16.2.0-7 aaa norns\nucrt64 mingw-w64-ucrt-x86_64-zlib 1.4-2 bbb norns\n' > "$T/old.lock"
printf 'ucrt64 mingw-w64-ucrt-x86_64-gcc 16.3.0-1 %s\nucrt64 mingw-w64-ucrt-x86_64-zlib 1.4-2 %s\nucrt64 mingw-w64-ucrt-x86_64-newdep 1.0-1 %s\n' "$(printf 'c%.0s' $(seq 64))" "$(printf 'd%.0s' $(seq 64))" "$(printf 'e%.0s' $(seq 64))" > "$T/norns.list"
printf 'ucrt64 mingw-w64-ucrt-x86_64-gcc 16.3.0-1 %s\n' "$(printf 'c%.0s' $(seq 64))" > "$T/asio.list"
out="$(python3 "$CI/merge-lock.py" "$T/norns.list" "$T/asio.list" "$T/old.lock" "$T/new.lock" "$T/changes.txt" 20261201.1.1 2>&1)"; rc=$?
check '[ "$rc" = 0 ] && grep -q "ucrt64 mingw-w64-ucrt-x86_64-gcc 16.3.0-1 .* norns,asio,twins" "$T/new.lock" && grep -q "ucrt64 mingw-w64-ucrt-x86_64-zlib 1.4-2 .* norns,twins$" "$T/new.lock"' "merge-lock.py: the new lock has the sets ($out)"
check 'grep -q "updated  gcc: 16.2.0-7 -> 16.3.0-1" "$T/changes.txt" && grep -q "added    newdep 1.0-1" "$T/changes.txt"' "merge-lock.py: the changes say what was updated and added ($(cat "$T/changes.txt" 2> /dev/null | tr '\n' ' '))"
printf 'ucrt64 mingw-w64-ucrt-x86_64-gcc 16.3.0-1 -\n' > "$T/norns2.list"
python3 "$CI/merge-lock.py" "$T/norns2.list" "$T/asio.list" "$T/old.lock" "$T/n2.lock" "$T/c2.txt" > "$T/o2.txt" 2>&1; rc=$?
check '[ "$rc" = 1 ] && grep -q "no sha256 for mingw-w64-ucrt-x86_64-gcc" "$T/o2.txt"' "merge-lock.py: a package without a sha256 is a problem"

# 6. checks-green.sh
mkdir -p "$T/st"; for i in $(seq 1 120); do echo "PASS " > "$T/st/s$i.status"; done
out="$(GITHUB_OUTPUT="$T/go" "$CI/checks-green.sh" "$T/st" 2>&1)"; rc=$?
check '[ "$rc" = 0 ] && grep -q "green=true" "$T/go"' "checks-green.sh: 120 PASS is green ($out)"
echo "FAIL exit 1" > "$T/st/s7.status"
out="$(GITHUB_OUTPUT="$T/go2" "$CI/checks-green.sh" "$T/st" 2>&1)"; rc=$?
check '[ "$rc" != 0 ] && grep -q "green=false" "$T/go2" && echo "$out" | grep -q "not green: s7"' "checks-green.sh: one FAIL is not green ($out)"
out="$(NONBLOCKING_CHECKS="s7" "$CI/checks-green.sh" "$T/st" 2>&1)"; rc=$?
check '[ "$rc" = 0 ]' "checks-green.sh: a nonblocking check does not count"
rm -f "$T/st"/s1[0-9][0-9].status "$T/st"/s[3-9][0-9].status
out="$("$CI/checks-green.sh" "$T/st" 2>&1)"; rc=$?
check '[ "$rc" != 0 ] && echo "$out" | grep -q "only .* status files"' "checks-green.sh: a run with few status files is not green ($out)"

if [ "$fails" -gt 0 ]; then echo "pins_test: $fails failed"; exit 1; fi
echo "pins_test: all passed"
