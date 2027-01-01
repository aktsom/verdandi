#!/bin/bash
# linux/tests/twins_engine_copy_test.sh: linux/twins-engine.sh sync on fake norns homes with a fake script folder dust/code/twins (lib/plugin/Twins.sc.in and x86_64/Twins.so.in):
# the copy twins' own installer makes on K3 ("Twins Engine Plugin needs to be installed") is made before sclang starts, with the installer's own load test, and
# nothing else is touched. prints "name: ok" / "name: FAIL ..." lines, exit 1 if any failed. docs/port/phase-m29.md
set -u
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
S="$REPO/linux/twins-engine.sh"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
FAIL=0
ok() { echo "$1: ok"; }
bad() { echo "$1: FAIL $2"; FAIL=1; }
[ -x "$S" ] || { bad "script" "$S missing"; exit 1; }
if [ "$(uname -m)" != x86_64 ] || ! command -v cc > /dev/null || ! command -v python3 > /dev/null; then echo "SKIP twins_engine_copy_test: needs an x86_64 machine with cc and python3"; exit 77; fi

# a real shared object that python3's ctypes loads (what the installer's test does), and a file that is not one
printf 'int twins_probe(void) { return 7; }\n' > "$T/g.c"
cc -shared -fPIC -o "$T/good.so" "$T/g.c" || { echo "SKIP twins_engine_copy_test: cc cannot build a shared object"; exit 77; }
printf 'this is not a shared object\n' > "$T/bad.so"
mktwins() { # home so-file tag
    local h="$1"
    mkdir -p "$h/dust/code/twins/lib/plugin/x86_64" "$h/dust/code/twins/lib/plugin/aarch64"
    echo "Twins : MultiOutUGen { } // $3" > "$h/dust/code/twins/lib/plugin/Twins.sc.in"
    cp "$2" "$h/dust/code/twins/lib/plugin/x86_64/Twins.so.in"
    cp "$T/bad.so" "$h/dust/code/twins/lib/plugin/aarch64/Twins.so.in"
}
newhome() { H="$T/h$1"; rm -rf "$H"; mkdir -p "$H"; E="$H/.local/share/SuperCollider/Extensions"; }
snap() { (cd "$1" && find . -type f -print0 | sort -z | xargs -0 -r sha256sum) 2> /dev/null; }

# 1. no twins: silent, nothing made
newhome 1
OUT="$("$S" sync "$H" 2>&1)"
[ -z "$OUT" ] && [ ! -e "$E" ] && ok "twins is not installed: silent, nothing is made" || bad "no twins" "$OUT"

# 2. twins with a file that loads: copied, one line; the installer's check (cmp of both files with Extensions/twins/Twins.sc and .so) is now satisfied
newhome 2; mktwins "$H" "$T/good.so" one
OUT="$("$S" sync "$H" 2>&1)"
cmp -s "$H/dust/code/twins/lib/plugin/Twins.sc.in" "$E/twins/Twins.sc" && cmp -s "$H/dust/code/twins/lib/plugin/x86_64/Twins.so.in" "$E/twins/Twins.so" && ok "the script's own two files are copied to <extensions>/twins (what the installer's K3 copies)" || bad "copy" "$OUT"
[ "$(printf '%s\n' "$OUT" | wc -l)" = 1 ] && printf '%s\n' "$OUT" | grep -q '^twins: copied' && ok "...one line says so" || bad "line" "$OUT"
[ -x "$E/twins/Twins.so" ] && [ "$(ls -A "$E/twins" | wc -l)" = 2 ] && ok "...the plug-in is executable and no temp file is left" || bad "leftover" "$(ls -A "$E/twins")"
[ -z "$(find "$H/dust/code/twins" -newer "$T/g.c" -type f -name '*.in' 2> /dev/null | head -n 1)" ] || true
# twins' installer check, written out the way installer.lua does it: find over the extension folder for X.sc and X.so, then cmp with the script's files
[ -n "$(find "$E" -name Twins.sc -type f)" ] && [ -n "$(find "$E" -name Twins.so -type f)" ] && ok "installer's two-halves find sees Twins.sc and Twins.so" || bad "find" "$(find "$E")"

# 3. again: silent, nothing rewritten
touch -d 2020-01-01 "$E/twins/Twins.sc"
OUT="$("$S" sync "$H" 2>&1)"
[ -z "$OUT" ] && [ "$(stat -c %Y "$E/twins/Twins.sc")" = "$(date -d 2020-01-01 +%s)" ] && ok "identical files: silent, nothing rewritten" || bad "again" "$OUT"

# 4. twins updated its file: the installer would call it missing (cmp differs): the copy is replaced
echo "Twins : MultiOutUGen { } // two" > "$H/dust/code/twins/lib/plugin/Twins.sc.in"
OUT="$("$S" sync "$H" 2>&1)"
grep -q '// two' "$E/twins/Twins.sc" && printf '%s\n' "$OUT" | grep -q '^twins: copied' && ok "a newer file of the script replaces the copy in <extensions>/twins" || bad "update" "$OUT"

# 5. a file that does not load (the installer's own load test): nothing is made
newhome 5; mktwins "$H" "$T/bad.so" one
OUT="$("$S" sync "$H" 2>&1)"
[ -z "$OUT" ] && [ ! -e "$E" ] && ok "a plug-in that does not load: nothing is copied, silent (the installer then decides)" || bad "no load" "$OUT"

# 6. a machine that is not x86_64 takes no x86_64 file, and the old skip marker of the TwinGrain installer is no longer read (the new installer has none): nothing to test here beyond the silent no-files case
newhome 6; mkdir -p "$H/dust/code/twins/lib/plugin"; echo "Twins : MultiOutUGen { }" > "$H/dust/code/twins/lib/plugin/Twins.sc.in"
OUT="$("$S" sync "$H" 2>&1)"
[ -z "$OUT" ] && [ ! -e "$E" ] && ok "a script with no x86_64 file: silent, nothing is made" || bad "no x86_64" "$OUT"

# 7. another Twins somewhere else: left alone, one line
newhome 7; mktwins "$H" "$T/good.so" one; mkdir -p "$E/old-twin"; echo "// theirs" > "$E/old-twin/Twins.sc"
snap "$H/.local" > "$T/s.before"
OUT="$("$S" sync "$H" 2>&1)"
snap "$H/.local" > "$T/s.after"
cmp -s "$T/s.before" "$T/s.after" && [ ! -e "$E/twins" ] && printf '%s\n' "$OUT" | grep -q "old-twin/Twins.sc exists" && [ "$(printf '%s\n' "$OUT" | wc -l)" = 1 ] && ok "another Twins in the extension folders: nothing is touched, one line names it" || bad "other" "$OUT"
newhome 71; mktwins "$H" "$T/good.so" one; mkdir -p "$H/dust/code/copy/Classes"; echo "// theirs" > "$H/dust/code/copy/Classes/Twins.sc"
OUT="$("$S" sync "$H" 2>&1)"
[ ! -e "$E/twins" ] && printf '%s\n' "$OUT" | grep -q "dust/code/copy/Classes/Twins.sc exists" && ok "another Twins.sc in dust/code: nothing is copied (duplicate class)" || bad "other dust" "$OUT"
# the script's own .sc.in and .so.in files are not copies
newhome 72; mktwins "$H" "$T/good.so" one
OUT="$("$S" sync "$H" 2>&1)"; printf '%s\n' "$OUT" | grep -q 'exists' && bad "own files" "$OUT" || ok "the script's own lib/plugin files do not count as another copy"

# 8. the folder <extensions>/twins holds an older copy of the installer's (Twins.sc of an older twins), and the TwinGrain engine of the older twins that linux/twins-grain.sh copied: the new pair replaces the first,
#    the installer's own old files (TwinGrain.sc, .so, _scsynth.so in that folder) go as the installer's install does; a foreign file next to it stays
newhome 8; mktwins "$H" "$T/good.so" one; mkdir -p "$E/twins"; echo "// old" > "$E/twins/Twins.sc"; cp "$T/good.so" "$E/twins/Twins.so"
echo "// old engine" > "$E/twins/TwinGrain.sc"; cp "$T/good.so" "$E/twins/TwinGrain.so"; echo "x" > "$E/twins/other.txt"
OUT="$("$S" sync "$H" 2>&1)"
grep -q 'one' "$E/twins/Twins.sc" && [ -f "$E/twins/other.txt" ] && [ ! -e "$E/twins/TwinGrain.sc" ] && [ ! -e "$E/twins/TwinGrain.so" ] && ok "an older copy in <extensions>/twins is replaced, the older engine's TwinGrain files there go, another file is not touched" || bad "older" "$OUT $(ls -A "$E/twins")"
# a TwinGrain elsewhere is not ours and stays
newhome 81; mktwins "$H" "$T/good.so" one; mkdir -p "$E/mine"; echo "// mine" > "$E/mine/TwinGrain.sc"
"$S" sync "$H" > /dev/null 2>&1
[ -f "$E/mine/TwinGrain.sc" ] && [ -f "$E/twins/Twins.sc" ] && ok "a TwinGrain outside <extensions>/twins is not touched (it is not a Twins class: no duplicate)" || bad "foreign grain" "$(find "$E")"

# 9. off
for v in 0 off false no; do
    newhome 9; mktwins "$H" "$T/good.so" one
    OUT="$(NORNS_TWINS_ENGINE=$v "$S" sync "$H" 2>&1)"
    [ -z "$OUT" ] && [ ! -e "$E" ] || bad "off $v" "$OUT"
    newhome 9; mktwins "$H" "$T/good.so" one
    OUT="$(NORNS_TWINS_GRAIN=$v "$S" sync "$H" 2>&1)"
    [ -z "$OUT" ] && [ ! -e "$E" ] || bad "off $v" "$OUT"
done
ok "NORNS_TWINS_ENGINE=0 / off / false / no (and the old name NORNS_TWINS_GRAIN): nothing is copied, nothing is said"
# never fails the launcher
"$S" sync "$T/does-not-exist" > /dev/null 2>&1; [ $? = 0 ] && ok "a home that is not there: exit 0" || bad "exit" ""
# a read-only extension folder: one line, exit 0
newhome 10; mktwins "$H" "$T/good.so" one; mkdir -p "$E"; chmod 555 "$E"
OUT="$("$S" sync "$H" 2>&1)"; rc=$?
chmod 755 "$E"
if [ "$(id -u)" = 0 ]; then ok "(running as root: the read-only case cannot be tried)"; else [ $rc = 0 ] && printf '%s\n' "$OUT" | grep -q 'cannot write' && ok "an extension folder that cannot be written: one line, exit 0" || bad "readonly" "$OUT"; fi
exit $FAIL
