#!/bin/bash
# M49 (docs/port/PINS.md): the MSYS2 packages of the Windows build are pinned (windows/ci/msys2-pin.sh and windows/ci/msys2-packages.lock). run from the repo root (run_all.sh). a fake pacman and a fake curl stand in for MSYS2:
#   check: the installed versions equal the lock -> ok; a deliberately changed lock entry (or a newer installed package, or one that is not in the lock, or a pinned one that is missing) -> the build stops and the message
#   names the package, the pinned version and the installed version; install: a wrong sha256 stops, the right one installs exactly the set's files in one pacman -U, a dash needs PIN_REQUIRE_SHA=0 and prints the sha256 to learn
set -u
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
PIN="$REPO/windows/ci/msys2-pin.sh"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
fails=0
check() { if ! eval "$1"; then echo "FAIL $2"; fails=$((fails + 1)); fi; }

check '[ -f "$PIN" ]' "windows/ci/msys2-pin.sh exists"
[ -f "$PIN" ] || { echo "msys2_pin_test: $fails failed"; exit 1; }

P=mingw-w64-ucrt-x86_64
mkdir -p "$T/bin" "$T/src" "$T/cache"
# the fake pacman: -Q prints $T/installed; -U records its arguments
cat > "$T/bin/pacman" << 'EOS'
#!/bin/bash
case "$1" in
    -Q) cat "$FAKE_INSTALLED" ;;
    -U) shift; printf '%s\n' "$@" > "$FAKE_PACMAN_U" ;;
esac
EOS
# the fake curl: -o <file> <url>: copies the file named like the url's last part from $FAKE_SRC (the first url fails when FAKE_FAIL_FIRST is set and the url has "first")
cat > "$T/bin/curl" << 'EOS'
#!/bin/bash
out=""; url=""
while [ $# -gt 0 ]; do case "$1" in -o) out="$2"; shift 2 ;; -*) shift ;; *) url="$1"; shift ;; esac; done
case "$url" in *first*) [ -n "${FAKE_FAIL_FIRST:-}" ] && exit 22 ;; esac
f="${url##*/}"
[ -f "$FAKE_SRC/$f" ] || exit 22
cp "$FAKE_SRC/$f" "$out"
EOS
chmod +x "$T/bin/pacman" "$T/bin/curl"
export PACMAN="$T/bin/pacman" CURL="$T/bin/curl" FAKE_INSTALLED="$T/installed" FAKE_PACMAN_U="$T/pacman_u" FAKE_SRC="$T/src" PIN_CACHE="$T/cache"

# two packages in the set norns, one of them also in asio
printf 'content-zlib' > "$T/src/$P-zlib-1.4-2-any.pkg.tar.zst"
printf 'content-sdl3' > "$T/src/$P-sdl3-3.4.20-1-any.pkg.tar.zst"
SZ="$(sha256sum "$T/src/$P-zlib-1.4-2-any.pkg.tar.zst" | cut -d' ' -f1)"
SS="$(sha256sum "$T/src/$P-sdl3-3.4.20-1-any.pkg.tar.zst" | cut -d' ' -f1)"
mklock() { # zlib-version zlib-sha sdl3-sha
    printf '# test lock\nucrt64 %s-zlib %s %s norns,asio\nucrt64 %s-sdl3 3.4.20-1 %s norns\n' "$P" "$1" "$2" "$P" "$3" > "$T/test.lock"
}
export MSYS2_LOCK="$T/test.lock"
printf '%s-zlib 1.4-2\n%s-sdl3 3.4.20-1\nmsys2-runtime 3.6-1\n' "$P" "$P" > "$T/installed"

# 1. check: equal -> ok (an msys package is not looked at)
mklock 1.4-2 "$SZ" "$SS"
out="$("$PIN" check norns 2>&1)"; rc=$?
check '[ "$rc" = 0 ]' "check: the installed versions equal the lock (rc $rc: $out)"
# 2. a deliberately changed lock entry: the message names the package, the pinned and the installed version
mklock 1.4-1 "$SZ" "$SS"
out="$("$PIN" check norns 2>&1)"; rc=$?
check '[ "$rc" = 1 ]' "check: a changed lock entry stops the build (rc $rc)"
check 'echo "$out" | grep -q "PIN MISMATCH: $P-zlib: pinned 1.4-1, installed 1.4-2"' "and the message names the package, the pinned version and the installed version ($out)"
# 3. an installed package that is not in the lock
mklock 1.4-2 "$SZ" "$SS"
printf '%s-zlib 1.4-2\n%s-sdl3 3.4.20-1\n%s-newdep 9.9-1\n' "$P" "$P" "$P" > "$T/installed"
out="$("$PIN" check norns 2>&1)"; rc=$?
check '[ "$rc" = 1 ] && echo "$out" | grep -q "PIN MISMATCH: $P-newdep: installed 9.9-1, but it is not in the lock"' "check: a package that is not in the lock stops the build ($out)"
# 4. a pinned package of the set that is not installed
printf '%s-zlib 1.4-2\n' "$P" > "$T/installed"
out="$("$PIN" check norns 2>&1)"; rc=$?
check '[ "$rc" = 1 ] && echo "$out" | grep -q "PIN MISMATCH: $P-sdl3: pinned 3.4.20-1, not installed"' "check <set>: a pinned package that is missing stops the build ($out)"
out="$("$PIN" check asio 2>&1)"; rc=$?
check '[ "$rc" = 0 ]' "check asio: sdl3 is not needed there (rc $rc: $out)"

# 5. install: the right sha256 -> one pacman -U with exactly the files of the set
mklock 1.4-2 "$SZ" "$SS"
printf '%s-zlib 1.4-2\n%s-sdl3 3.4.20-1\n' "$P" "$P" > "$T/installed"
rm -rf "$T/cache"; mkdir -p "$T/cache"; rm -f "$T/pacman_u"
out="$("$PIN" install asio 2>&1)"; rc=$?
check '[ "$rc" = 0 ] && [ "$(wc -l < "$T/pacman_u")" = 3 ]' "install asio: one pacman -U with the files of the set (rc $rc, $(cat "$T/pacman_u" 2> /dev/null | tr '\n' ' '))"
check 'grep -q -- "--needed" "$T/pacman_u" && grep -q "zlib-1.4-2-any.pkg.tar.zst" "$T/pacman_u" && ! grep -q "sdl3" "$T/pacman_u"' "and only the zlib file (sdl3 is not in the set asio)"
rm -rf "$T/cache"; mkdir -p "$T/cache"; rm -f "$T/pacman_u"
"$PIN" install norns > /dev/null 2>&1
check 'grep -q "sdl3-3.4.20-1-any.pkg.tar.zst" "$T/pacman_u" && grep -q "zlib" "$T/pacman_u"' "install norns: both files"
# 6. a wrong sha256 stops
mklock 1.4-2 "0000000000000000000000000000000000000000000000000000000000000000" "$SS"
rm -rf "$T/cache"; mkdir -p "$T/cache"; rm -f "$T/pacman_u"
out="$("$PIN" install norns 2>&1)"; rc=$?
check '[ "$rc" != 0 ] && [ ! -f "$T/pacman_u" ] && echo "$out" | grep -q "has the sha256 .*, the lock says 0000"' "install: a file with another sha256 than the lock stops before anything is installed ($out)"
# 7. a dash: needs PIN_REQUIRE_SHA=0, prints the sha256
mklock 1.4-2 - -
rm -rf "$T/cache"; mkdir -p "$T/cache"; rm -f "$T/pacman_u"
out="$("$PIN" install norns 2>&1)"; rc=$?
check '[ "$rc" != 0 ] && echo "$out" | grep -q "no sha256 for"' "install: a lock line without sha256 is an error by default ($out)"
rm -rf "$T/cache"; mkdir -p "$T/cache"; rm -f "$T/pacman_u"
out="$(PIN_REQUIRE_SHA=0 "$PIN" install norns 2>&1)"; rc=$?
check '[ "$rc" = 0 ] && echo "$out" | grep -q "PIN-LEARN: sha256 $P-zlib-1.4-2-any.pkg.tar.zst $SZ"' "install with PIN_REQUIRE_SHA=0 prints the sha256 to put in the lock ($out)"
# 8. the second url is used when the first fails
mklock 1.4-2 "$SZ" "$SS"
rm -rf "$T/cache"; mkdir -p "$T/cache"; rm -f "$T/pacman_u"
out="$(FAKE_FAIL_FIRST=1 PIN_URLS="https://first.example/ucrt64 https://second.example/ucrt64" "$PIN" install norns 2>&1)"; rc=$?
check '[ "$rc" = 0 ] && echo "$out" | grep -q "from https://second.example/ucrt64"' "install: the next place is used when the first does not have the file ($out)"
out="$(PIN_URLS="https://nowhere.example/x" FAKE_SRC="$T/none" "$PIN" install norns 2>&1)"; rc=$?
rm -rf "$T/cache"; mkdir -p "$T/cache"
out="$(FAKE_SRC="$T/none" "$PIN" install norns 2>&1)"; rc=$?
check '[ "$rc" != 0 ] && echo "$out" | grep -q "could not download"' "install: a file that no place has stops the build ($out)"

# 9. the real lock file
unset MSYS2_LOCK
L="$REPO/windows/ci/msys2-packages.lock"
check '[ -f "$L" ]' "windows/ci/msys2-packages.lock exists"
n="$(grep -c '^ucrt64 ' "$L")"
check '[ "$n" -ge 80 ]' "the lock has the packages of the build ($n)"
check '[ "$(grep "^ucrt64 " "$L" | awk "{print \$2}" | sort | uniq -d | wc -l)" = 0 ]' "no package twice"
check '! grep "^ucrt64 " "$L" | awk "NF != 5" | grep -q .' "every line has five fields"
check 'grep -q "^ucrt64 mingw-w64-ucrt-x86_64-sdl3 " "$L" && grep -q "^ucrt64 mingw-w64-ucrt-x86_64-sdl2-compat " "$L"' "SDL3 and sdl2-compat are in the lock (the zip needs SDL3.dll)"
check 'grep -E "^ucrt64 .*[ ,]asio(,|\$)" "$L" | grep -q gcc' "the set asio has the compiler"

# 10. the workflows use it
W="$REPO/.github/workflows/windows-m1.yml"
check 'grep -q "msys2-pin.sh install norns" "$W" && grep -q "msys2-pin.sh install asio" "$W"' "windows-m1.yml installs the pinned packages in the norns job and in the asio job"
check '! grep -E "install: .*mingw-w64-ucrt-x86_64" "$W" | grep -q .' "no job lets setup-msys2 install UCRT64 packages by name any more"
check 'grep -q "msys2-pin.sh check" "$W"' "windows-m1.yml checks the installed versions against the lock"
if [ "$fails" -gt 0 ]; then echo "msys2_pin_test: $fails failed"; exit 1; fi
echo "msys2_pin_test: all passed"
