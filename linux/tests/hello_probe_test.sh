#!/bin/bash
# linux/tests/hello_probe_test.sh (M52): the real norns on Xvfb runs the start-up animation by real time and says what showing a frame costs. the log has one line
#   hello: N ticks in S s (R ticks/s), F frames shown, showing a frame took A ms on average, M ms at most
# written at the end of the animation (Linux desktop only). here: the line is there, the animation did not run faster than the 60 ticks a second it is paced to (before M52 it ran at the speed of the
# 5 ms sleep, about 200 a second, on a machine where showing a frame is quick), and the numbers go to the report of the run (the cost on the CI machine, Xvfb: software only, not the owner's laptop).
set -u
HERE="$(cd "$(dirname "$0")" && pwd)"
REPO="$(cd "$HERE/../.." && pwd)"
FAILS=0
ok() { echo "  ok    $1"; }
bad() { echo "  FAIL  $1"; FAILS=$((FAILS + 1)); }
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
H="$T/home"
mkdir -p "$H" && ln -s "$REPO" "$H/norns"
printf '%s\n' "#sleep 1" > "$T/cmds.lua"
NORNS_MAIDEN="$T/none" NORNS_HOME="$H" "$HERE/norns_probe.sh" "$T/cmds.lua" "$T/run.log" > /dev/null 2>&1
LINE="$(grep -a '^hello: ' "$T/run.log" | tail -1)"
if [ -z "$LINE" ]; then
    bad "no 'hello:' line in the log (the animation did not report)"
else
    ok "$LINE"
    RATE="$(echo "$LINE" | sed -n 's/.*(\([0-9.]*\) ticks\/s).*/\1/p')"
    TICKS="$(echo "$LINE" | sed -n 's/^hello: \([0-9]*\) ticks.*/\1/p')"
    # a start-up that takes a moment: the rate is meaningful. the cap (60 a second, a little room for the timer) is what must hold
    if [ "${TICKS:-0}" -ge 60 ]; then
        awk -v r="$RATE" 'BEGIN { exit !(r <= 64.0) }' && ok "the animation did not run faster than its pace ($RATE ticks/s, at most 64)" || bad "the animation ran at $RATE ticks/s, more than the pace of 60 a second"
    else
        echo "  note  fewer than 60 ticks ran ($TICKS: SuperCollider answered at once): the rate is not checked"
    fi
fi
[ $FAILS -eq 0 ] && echo "hello_probe_test: all passed" || echo "hello_probe_test: $FAILS failed"
[ $FAILS -eq 0 ]
