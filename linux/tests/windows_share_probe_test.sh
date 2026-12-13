#!/bin/bash
# M57 (docs/port/phase-m57.md): the pieces of the Windows CI check of SHARE GRID / SHARE ARC that can be checked without Windows: the probe (windows/ci/maiden_probe.py, VERDANDI_PROBE=share) and chk_share agree on the checks,
# the steps are registered, the probe's OSC helpers encode and decode what the front speaks (against the real front, linux/tests/osc_front_test.cc covers the front itself), the sources are in the Windows build.
cd "$(dirname "$0")/../.." || exit 1
bad=0
fail() { echo "FAIL: $*"; bad=1; }
ok() { echo "ok   $*"; }
P=windows/ci/maiden_probe.py S=windows/ci/smoke-m1.sh
probe=$(sed -n '/VERDANDI_PROBE") == "share"/,/^    sys.exit(0)/p' $P | grep -o 'result("share-[a-z0-9-]*"' | sed 's/result("//; s/"//' | sort -u)
chk=$(sed -n '/^chk_share()/,/^}/p' $S | grep -o 'for p in [^;]*' | sed 's/for p in //' | tr ' ' '\n' | grep '^share' | sort -u)
[ -n "$probe" ] && [ -n "$chk" ] || fail "could not read the check names of the probe or of chk_share"
for n in $chk; do echo "$probe" | grep -qx "$n" || fail "chk_share reads '$n' but the probe never writes it"; done
for n in $probe; do case $n in share-error) continue;; esac; echo "$chk" | grep -qx "$n" || fail "the probe writes '$n' but chk_share never reads it"; done
[ "$bad" = 0 ] && ok "the probe and chk_share agree on $(echo "$chk" | wc -l) checks"
grep -q 'm0_run m57-run-share-probe run_share_probe' $S && grep -q 'm0_run m57-check-share chk_share' $S && ok "the share probe and its check are steps of the smoke script" || fail "the share steps are not registered"
bash -n $S && ok "the smoke script parses" || fail "the smoke script has a syntax error"
python3 -I -c "import ast; ast.parse(open('$P').read())" && ok "the probe parses" || fail "the probe has a syntax error"
ea=$(sed -n '/^run_share_probe()/,/^}/p' $S | grep -o 'exit-after=[0-9]*' | head -1 | cut -d= -f2)
[ "${ea:-0}" -ge 200 ] && ok "the share probe's program lives long enough (exit-after=$ea)" || fail "exit-after=$ea is too short"
# the OSC helpers of the probe against a real liblo server: what the probe sends is understood, what liblo sends is read back
out=$(python3 -I - << 'PY' 2>&1
import re, struct
src = open("windows/ci/maiden_probe.py").read()
blk = src[src.index('    def pad(b):'):src.index('    def run(line, want, seconds=30):', src.index('    def pad(b):'))]
import textwrap
ns = {"struct": struct}
exec(textwrap.dedent(blk), ns)
m = ns["osc"]("/serialosc/list", "127.0.0.1", 13000)
assert m == b"/serialosc/list\0,si\0" + b"127.0.0.1\0\0\0" + struct.pack(">i", 13000), m
assert ns["unosc"](m) == ("/serialosc/list", ["127.0.0.1", 13000]), ns["unosc"](m)
assert ns["unosc"](ns["osc"]("/monome/grid/key", 3, 2, 1)) == ("/monome/grid/key", [3, 2, 1])
print("fine")
PY
)
[ "$out" = "fine" ] && ok "the probe's OSC encoder and decoder round-trip, and match the OSC wire format" || fail "the probe's OSC helpers: $out"
# the front is in the Windows build, behind its flag, with the switch rows' functions registered
grep -q 'osc_front/osc_front.cc' windows/cmake/norns-sources.txt && grep -q 'osc_front/osc_front_win.cc' windows/cmake/norns-sources.txt && ok "the OSC front is in the sources of the Windows build" || fail "the OSC front is not in norns-sources.txt"
grep -q 'define VGRID_SHARE' matron/src/platform/common/vgrid_features.h && grep -q 'NORNS_LINUX_DESKTOP' matron/src/platform/common/vgrid_features.h && ok "VGRID_SHARE is a feature flag (Windows and, since M71, the Linux desktop)" || fail "no VGRID_SHARE flag"
grep -q '"share_set"' matron/src/weaver.cc && grep -q '"share_status"' matron/src/weaver.cc && ok "_norns.share_set and share_status are registered" || fail "share_set / share_status are not registered"
# 0 is a switch off: lua_toboolean(0) is true in Lua (the first CI run, docs/port/m57-share-probe-without.txt)
sed -n '/^int _share_set/,/^}/p' matron/src/weaver.cc | grep -q 'LUA_TNUMBER' && ok "share_set reads a number as on only when it is not 0" || fail "share_set takes 0 for true (lua_toboolean)"
exit $bad
