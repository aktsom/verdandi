#!/bin/bash
# linux/tests/hello_views_test.sh (M52): the start-up animation changed for the Linux desktop only. matron/src/hello.cc is evaluated for the Windows build, the Mac build and the norns device build (unifdef: the
# conditionals are resolved, the text stays) and compared with what the file said before M52 (linux/tests/fixtures/hello_view_*.txt, made from the file of commit 98246fe9): all three must be identical.
# and the Linux view must be the one that differs (the pacing is in it), so that the test cannot pass because the guard fell off.
set -u
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
cd "$REPO"
FAILS=0
ok() { echo "  ok    $1"; }
bad() { echo "  FAIL  $1"; FAILS=$((FAILS + 1)); }
if ! command -v unifdef > /dev/null; then echo "  skip  unifdef is not installed (apt install unifdef)"; exit 0; fi
F="${HELLO_SRC:-matron/src/hello.cc}"
chk() { # name flags fixture
    if unifdef $2 $F | diff -u "linux/tests/fixtures/$3" - > /tmp/hello_views.$$ 2>&1; then ok "$1: hello.cc is exactly what it was before M52"; else bad "$1: hello.cc differs from before M52"; head -20 /tmp/hello_views.$$; fi
    rm -f /tmp/hello_views.$$
}
chk "Windows" "-DNORNS_DESKTOP -DNORNS_LINUX_DESKTOP -DNORNS_WINDOWS -UHELLO_PACED" hello_view_windows.txt
chk "Mac" "-DNORNS_DESKTOP -UNORNS_LINUX_DESKTOP -UNORNS_WINDOWS -UHELLO_PACED" hello_view_mac.txt
chk "norns device" "-UNORNS_DESKTOP -UNORNS_LINUX_DESKTOP -UNORNS_WINDOWS -UHELLO_PACED" hello_view_device.txt
if unifdef -DNORNS_DESKTOP -DNORNS_LINUX_DESKTOP -UNORNS_WINDOWS -DHELLO_PACED $F | grep -q "hello_pace_due\|paced_due"; then ok "Linux: the paced loop is in the Linux view"; else bad "Linux: the paced loop is not in the Linux view"; fi
# the guard of HELLO_PACED itself: Linux desktop and not Windows (the Mac and the device have neither macro)
grep -q '^#ifdef NORNS_LINUX_DESKTOP$' $F && grep -q '^#ifndef NORNS_WINDOWS$' $F && grep -q '^#define HELLO_PACED 1$' $F && ok "HELLO_PACED is defined only where NORNS_LINUX_DESKTOP is and NORNS_WINDOWS is not" || bad "HELLO_PACED is not behind the right guard"
[ $FAILS -eq 0 ] && echo "hello_views_test: all passed" || echo "hello_views_test: $FAILS failed"
[ $FAILS -eq 0 ]
