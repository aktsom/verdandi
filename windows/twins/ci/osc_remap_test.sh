#!/usr/bin/env bash
# windows/twins/ci/osc_remap_test.sh: CroneEngine's prRemapReplyAddrs (sc/core/CroneEngine.sc) in a real sclang: an engine that keeps a NetAddr("127.0.0.1", 10111) in an instance variable (as the engine of twins does)
#   - with VERDANDI_PORT_REMOTE=<port>  (the plug-in): the address is pointed at this instance's port; a NetAddr to another port or host is left alone
#   - without it (standalone, every other norns): nothing changes
# env: SC_TREE (folder with sclang), SC_CLASSLIB (its class library). Not a test of twins: the test engine is made up here.
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO="$(cd "$HERE/../../.." && pwd)"
EXE=""; case "$(uname -s)" in MINGW* | MSYS* | CYGWIN*) EXE=".exe" ;; esac
SCLANG="${SC_TREE:?}/sclang$EXE"
native() { if command -v cygpath > /dev/null 2>&1; then cygpath -m "$1"; else printf '%s' "$1"; fi; }
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/cls"
cat > "$T/cls/Engine_remaptest.sc" <<'SC'
Engine_remaptest : CroneEngine {
	var s, <lua, <other, <fixed;
	alloc {
		lua = NetAddr("127.0.0.1", 10111);
		other = NetAddr("127.0.0.1", 57120);
		fixed = NetAddr("192.168.1.5", 10111);
	}
}
SC
cat > "$T/job.scd" <<'SCD'
(
var e = Engine_remaptest.new(nil, { |eng|
	8.do({ |i| ("SLOT " ++ i ++ ": " ++ eng.instVarAt(i).class ++ " " ++ (if(eng.instVarAt(i).isKindOf(NetAddr), { eng.instVarAt(i).port }, { "" }))).postln });
	("NAMES: " ++ [Object, CroneEngine, Engine_remaptest].collect({ |c| c.instVarNames }) ).postln;
	("REMAP-LUA: " ++ eng.lua.port).postln;
	("REMAP-OTHER: " ++ eng.other.port).postln;
	("REMAP-FIXED: " ++ eng.fixed.ip ++ ":" ++ eng.fixed.port).postln;
	0.exit;
});
)
SCD
cat > "$T/sclang.cfg" <<EOF2
includePaths:
  - $(native "${SC_CLASSLIB:?}")
  - $(native "$REPO/sc/core")
  - $(native "$REPO/sc/engines")
  - $(native "$REPO/windows/ci/sc-smoke")
  - $(native "$T/cls")
excludeDefaultPaths: true
EOF2
fails=0
run() { # label, env value (or "-")
    local out
    if [ "$2" = "-" ]; then out="$(cd "$T" && env -u VERDANDI_PORT_REMOTE timeout 120 "$SCLANG" -D -l "$(native "$T/sclang.cfg")" "$(native "$T/job.scd")" 2>&1)"
    else out="$(cd "$T" && VERDANDI_PORT_REMOTE="$2" timeout 120 "$SCLANG" -D -l "$(native "$T/sclang.cfg")" "$(native "$T/job.scd")" 2>&1)"; fi
    echo "$out" | grep -E "REMAP-|osc:|SLOT|NAMES"
    eval "$3" "\"\$out\"" || { echo "FAIL $1"; fails=$((fails + 1)); return; }
    echo "ok   $1"
}
lua_is() { echo "$2" | grep -q "REMAP-LUA: $1"; }
run "plug-in: the 10111 address goes to this instance's port" 20003 'f() { echo "$1" | grep -q "REMAP-LUA: 20003" && echo "$1" | grep -q "REMAP-OTHER: 57120" && echo "$1" | grep -q "REMAP-FIXED: 192.168.1.5:10111"; }; f'
run "standalone (no variable): nothing changes" - 'f() { echo "$1" | grep -q "REMAP-LUA: 10111" && echo "$1" | grep -q "REMAP-OTHER: 57120"; }; f'
run "the variable says 10111 itself: nothing changes" 10111 'f() { echo "$1" | grep -q "REMAP-LUA: 10111"; }; f'
[ "$fails" = 0 ] && echo "osc remap test: all passed" || { echo "osc remap test: $fails FAILED"; exit 1; }
