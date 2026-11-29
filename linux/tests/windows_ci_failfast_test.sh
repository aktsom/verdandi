#!/bin/bash
# M48 (docs/port/phase-m48.md): the Windows CI stops at once when norns.exe does not start, and says where a step was when the job was stopped. run from the repo root (run_all.sh):
#   - windows/ci/preflight.sh: a program that writes "Verdandi Windows build" passes in seconds; one that writes nothing fails after PREFLIGHT_WAIT seconds, says so and what it can see, and leaves no process behind
#   - windows/ci/lib.sh m0_run notes the running step and removes the note when the step ends; windows/ci/show-failures.sh prints "STOPPED WHILE RUNNING: step <name>" when the note is still there
#   - smoke-m1.sh calls the preflight in both parts and stops the job; the ASIO step has the tighter limit
set -u
REPO="$(cd "$(dirname "$0")/../.." && pwd)"
T="$(mktemp -d)"
trap 'rm -rf "$T"; pkill -f "preflight_fake_program" 2> /dev/null' EXIT
fails=0
check() { if ! eval "$1"; then echo "FAIL $2"; fails=$((fails + 1)); fi; }

# a fake program: Verdandi --headless --exit-after=N --home=H. mode good: writes the first line of norns.exe; mode bad: writes nothing and stays (a program that hangs in its loader)
APP="$T/app"
mkdir -p "$APP"
cat > "$APP/Verdandi" << 'EOS'
#!/bin/bash
# preflight_fake_program
for a in "$@"; do case "$a" in --home=*) H="${a#--home=}" ;; esac; done
mkdir -p "$H/logs"
if [ "$FAKE_MODE" = good ]; then echo "Verdandi Windows build 0.10.22 fake" > "$H/logs/norns.log"; fi
if [ "$FAKE_MODE" = bad ]; then mkdir -p "$H/logs/crash"; printf 'norns CRASHED: exception 0xC0000005 at norns.exe+0x1234\n' > "$H/logs/crash/crash-1.txt"; fi
sleep 120
EOS
chmod +x "$APP/Verdandi"

WORK="$T/work"
mkdir -p "$WORK"
EXE=""
native() { printf '%s' "$1"; }
seed_home() { mkdir -p "$1/logs"; }
# shellcheck source=/dev/null
[ -f "$REPO/windows/ci/preflight.sh" ] && . "$REPO/windows/ci/preflight.sh"

check 'declare -F preflight_norns > /dev/null' "windows/ci/preflight.sh has preflight_norns"
if declare -F preflight_norns > /dev/null; then
    export FAKE_MODE=good PREFLIGHT_WAIT=10 PREFLIGHT_RUN=40
    t0=$SECONDS
    out="$(preflight_norns 2>&1)"; rc=$?
    check '[ "$rc" = 0 ]' "a program that writes its first line passes (rc $rc: $out)"
    check '[ $((SECONDS - t0)) -le 8 ]' "and quickly ($((SECONDS - t0)) s)"
    check 'echo "$out" | grep -q "found: norns.exe wrote its first line"' "and says so"
    check '! pgrep -f preflight_fake_program > /dev/null' "no process is left behind (good)"
    export FAKE_MODE=bad PREFLIGHT_WAIT=3
    t0=$SECONDS
    out="$(preflight_norns 2>&1)"; rc=$?
    check '[ "$rc" != 0 ]' "a program that writes nothing fails the preflight"
    check '[ $((SECONDS - t0)) -le 15 ]' "after PREFLIGHT_WAIT seconds, not minutes ($((SECONDS - t0)) s)"
    check 'echo "$out" | grep -q "NOT FOUND: norns.exe wrote nothing to norns.log within 3 s"' "and says what is wrong"
    check 'echo "$out" | grep -q "norns.log (all of it)" && echo "$out" | grep -q "empty or missing"' "and shows norns.log (empty)"
    check 'echo "$out" | grep -q "norns CRASHED: exception 0xC0000005"' "and prints the crash report matron wrote (logs/crash/*.txt)"
    check '! pgrep -f preflight_fake_program > /dev/null' "no process is left behind (bad)"
fi

# lib.sh and show-failures.sh: where a step was when the job was stopped
export M0_OUT="$T/m0-out"
(
    . "$REPO/windows/ci/lib.sh"
    m0_run quick true > /dev/null 2>&1
    [ ! -e "$M0_OUT/running.txt" ] || echo "STILL-THERE"
) > "$T/lib.out" 2>&1
check '! grep -q STILL-THERE "$T/lib.out"' "m0_run removes its note when the step ends"
mkdir -p "$M0_OUT/logs" "$M0_OUT/status"
printf 'm1-run-something\t%s\n' "$(( $(date +%s) - 125 ))" > "$M0_OUT/running.txt"
printf 'line one of the step\nlast line of the step\n' > "$M0_OUT/logs/m1-run-something.log"
out="$("$REPO/windows/ci/show-failures.sh" 2>&1)"
check 'echo "$out" | grep -q "STOPPED WHILE RUNNING: step m1-run-something, started 12[0-9] s ago"' "show-failures says which step was running (got: $(echo "$out" | head -3 | tr '\n' ' '))"
check 'echo "$out" | grep -q "last line of the step"' "and shows the end of its log"
rm -f "$M0_OUT/running.txt"
out="$("$REPO/windows/ci/show-failures.sh" 2>&1)"
check 'echo "$out" | grep -q "no failed steps in this job"' "no note, no failure: it says so"

# the wiring
check 'grep -q "preflight_norns" "$REPO/windows/ci/smoke-m1.sh" && grep -q "m31-preflight-asio" "$REPO/windows/ci/smoke-m1.sh"' "smoke-m1.sh runs the preflight in the main part and in the ASIO part"
check 'grep -B2 -A3 "preflight_norns" "$REPO/windows/ci/smoke-m1.sh" | grep -q "exit 1"' "and stops the job when it fails"
check 'grep -A1 "the ASIO cases with the stub driver" "$REPO/.github/workflows/windows-m1.yml" | grep -q "timeout-minutes: 40"' "the ASIO step has a 40 minute limit (the healthy run takes 17)"

if [ "$fails" -gt 0 ]; then echo "windows_ci_failfast_test: $fails failed"; exit 1; fi
echo "windows_ci_failfast_test: all passed"
