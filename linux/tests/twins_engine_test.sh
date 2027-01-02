#!/bin/bash
# windows/twins/twins-engine.c (the decision before sclang starts whether the engine of the script twins is there for this script) on Linux, with a made-up twins source (no file of twins itself is in this repository:
# the script has no licence). TWINS_ENGINE_WORKER_CMD stands for the build worker.
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
SRC="$HERE/../../windows/twins"
T="$(mktemp -d)"
trap 'rm -rf "$T"' EXIT
fails=0
ok() { echo "ok   $1"; }
bad() { echo "FAIL $1"; fails=$((fails + 1)); }
check() { if eval "$2"; then ok "$1"; else bad "$1 ($2)"; fi; }
gcc -Wall -Wextra -O1 -o "$T/te" "$SRC/twins-engine.c" || { echo "does not compile"; exit 1; }
E="$T/te"

mkscript() { # dir
    local d="$1"
    mkdir -p "$d/lib/plugin"
    printf 'int main(){}\r\n' > "$d/lib/plugin/Twins.cpp"
    printf 'TwinVoice : MultiOutUGen {}\n' > "$d/lib/plugin/Twins.sc.in"
    printf '#!/bin/sh\necho build\n' > "$d/lib/plugin/build.sh"
    printf '#pragma once\nstatic int a;\n' > "$d/lib/plugin/a.h"
    printf '#pragma once\nstatic int b;\n' > "$d/lib/plugin/b.h"
    printf 'enum { V_run };\n' > "$d/lib/plugin/keys.h"
    cat > "$d/lib/engine_twins.sc" <<'SC'
Engine_twins : CroneEngine {
	classvar <vk, <gk;
	*initClass {
		vk = #[run, buf,
			norm];
		gk = #[report_rate, master];
	}
	alloc { mem = Array.fill(3, { |i| Buffer.alloc(s, [32768, 32768, 3538944][i], 1) }); }
}
SC
}
H="$T/home"
S="$T/state"
mkscript "$H/dust/code/twins"
SCR="$H/dust/code/twins"

h0="$($E hash "$SCR")"
check "hash is 64 hex digits" '[ ${#h0} -eq 64 ]'
sed -i 's/$/\r/' "$SCR/lib/plugin/a.h"
check "line ends do not change the hash (CRLF)" '[ "$($E hash "$SCR")" = "$h0" ]'
sed -i 's/\r$//' "$SCR/lib/plugin/a.h"
printf '#pragma once\nstatic int changed;\n' > "$SCR/lib/plugin/keys.h"
check "the generated keys.h does not count" '[ "$($E hash "$SCR")" = "$h0" ]'
printf '\n// a comment in the engine outside the lists\n' >> "$SCR/lib/engine_twins.sc"
check "text of the engine outside vk, gk and the sizes does not count" '[ "$($E hash "$SCR")" = "$h0" ]'
echo '// x' >> "$SCR/lib/plugin/a.h"
h1="$($E hash "$SCR")"
check "a changed header changes the hash" '[ "$h1" != "$h0" ]'
cp "$SCR/lib/plugin/a.h" "$T/a.h"; sed -i '$d' "$SCR/lib/plugin/a.h"
check "the header back: the same hash" '[ "$($E hash "$SCR")" = "$h0" ]'
echo '// y' >> "$SCR/lib/plugin/Twins.cpp"; check "Twins.cpp counts" '[ "$($E hash "$SCR")" != "$h0" ]'; sed -i '$d' "$SCR/lib/plugin/Twins.cpp"
echo '// y' >> "$SCR/lib/plugin/Twins.sc.in"; check "Twins.sc.in counts" '[ "$($E hash "$SCR")" != "$h0" ]'; sed -i '$d' "$SCR/lib/plugin/Twins.sc.in"
echo '// y' >> "$SCR/lib/plugin/build.sh"; check "build.sh counts" '[ "$($E hash "$SCR")" != "$h0" ]'; sed -i '$d' "$SCR/lib/plugin/build.sh"
echo 'int z;' > "$SCR/lib/plugin/c.h"; check "a new header counts" '[ "$($E hash "$SCR")" != "$h0" ]'; rm "$SCR/lib/plugin/c.h"
sed -i 's/norm\]/norm, extra]/' "$SCR/lib/engine_twins.sc"; check "a new name in vk counts" '[ "$($E hash "$SCR")" != "$h0" ]'; sed -i 's/norm, extra\]/norm]/' "$SCR/lib/engine_twins.sc"
sed -i 's/3538944/3538945/' "$SCR/lib/engine_twins.sc"; check "the size MEM counts" '[ "$($E hash "$SCR")" != "$h0" ]'; sed -i 's/3538945/3538944/' "$SCR/lib/engine_twins.sc"
check "back to the start: the same hash" '[ "$($E hash "$SCR")" = "$h0" ]'

# prepare: the script's files are not touched; keys.h is made; the .symver line goes
printf '#define OLD(f) __asm__(".symver " #f "," #f "@GLIBC_2.2.5")\nint q;\n' > "$SCR/lib/plugin/dsp.h"
h0="$($E hash "$SCR")"
out="$($E prepare "$SCR" "$T/prep")"
check "prepare prints the sizes" 'echo "$out" | grep -q -- "-DVOX=32768 -DMEM=3538944"'
check "prepare made keys.h with the names of vk and gk" 'grep -q "^V_norm,$" "$T/prep/keys.h" && grep -q "^NV};$" "$T/prep/keys.h" && grep -q "^G_master,$" "$T/prep/keys.h"'
check "prepare took the .symver line out" 'grep -q "^#define OLD(f)$" "$T/prep/dsp.h" && ! grep -q symver "$T/prep/dsp.h"'
check "prepare did not touch the script" 'grep -q symver "$SCR/lib/plugin/dsp.h"'
check "prepare copies Twins.cpp and the headers, not keys.h of the script" '[ -f "$T/prep/Twins.cpp" ] && [ -f "$T/prep/a.h" ] && ! grep -q changed "$T/prep/keys.h"'

# sync: no pack yet -> the build is started (the worker command), nothing placed
export TWINS_ENGINE_WORKER_CMD="touch $T/worker-started"
$E sync "$H" "$T/app" "$S" > /dev/null; rc=$?
check "no engine yet: exit 10, the worker was started" '[ $rc -eq 10 ] && [ -f "$T/worker-started" ]'
check "status says needs-build with the source hash" 'grep -q "^state=needs-build" "$S/status.txt" && grep -q "^src=$h0" "$S/status.txt"'
check "nothing placed in the home" '[ ! -e "$H/extensions/TwinsEngine" ] && [ ! -e "$H/.local/share/SuperCollider/Extensions/twins" ]'

# a build finishes: publish, then sync places the pair
printf 'MZ-fake-scx' > "$T/Twins.scx"
$E publish "$S" "$T/Twins.scx" "$h0"; check "publish writes the pack with the manifest last" '[ -f "$S/TwinsEngine/twins-engine.txt" ] && grep -q "^hash=$h0" "$S/TwinsEngine/twins-engine.txt" && [ -f "$S/TwinsEngine/PACK-ID.txt" ]'
rm -f "$T/worker-started"
$E sync "$H" "$T/app" "$S" > /dev/null; rc=$?
check "engine matches: exit 0, no worker" '[ $rc -eq 0 ] && [ ! -f "$T/worker-started" ]'
check "the pair is in place: the scx and the class file of the script's own Twins.sc.in" '[ -f "$H/extensions/TwinsEngine/Twins.scx" ] && cmp -s "$SCR/lib/plugin/Twins.sc.in" "$H/.local/share/SuperCollider/Extensions/twins/Twins.sc"'
check "status ok, built = src" 'grep -q "^state=ok" "$S/status.txt" && grep -q "^built=$h0" "$S/status.txt"'
check "nothing was written into the script folder (git stays clean)" '[ -z "$(cd "$SCR" && find . -newer "$T/Twins.scx" -type f | head -1)" ]'
$E sync "$H" "$T/app" "$S" > /dev/null; check "a second sync changes nothing and is ok" '[ $? -eq 0 ]'

# the script changes (a twins update): the pair is taken away BOTH, a build is started
echo '// update' >> "$SCR/lib/plugin/effects.h"
h2="$($E hash "$SCR")"
$E sync "$H" "$T/app" "$S" > /dev/null; rc=$?
check "source changed: exit 10, worker started" '[ $rc -eq 10 ] && [ -f "$T/worker-started" ]'
check "the class file and the scx are both gone (never loaded with a mismatching engine)" '[ ! -e "$H/.local/share/SuperCollider/Extensions/twins/Twins.sc" ] && [ ! -e "$H/extensions/TwinsEngine/Twins.scx" ]'
check "the pack of the state folder (the old build) is kept for the log" '[ -f "$S/TwinsEngine/Twins.scx" ]'

# a build is running (the lock): nothing is started twice
rm -f "$T/worker-started"; echo held > "$S/build.lock"
$E sync "$H" "$T/app" "$S" > /dev/null; rc=$?
check "a lock held: exit 10, state building, no second worker" '[ $rc -eq 10 ] && [ ! -f "$T/worker-started" ] && grep -q "^state=building" "$S/status.txt"'
rm -f "$S/build.lock"

# a compile failure of this very source is not started again by itself; a new source is
cat > "$S/status.txt" <<EOT
state=failed
src=$h2
fail_kind=compile
fail_src=$h2
detail=the compiler said no
time=1
EOT
$E sync "$H" "$T/app" "$S" > /dev/null; rc=$?
check "a compile failure of the same source: no new build by itself (exit 11)" '[ $rc -eq 11 ] && [ ! -f "$T/worker-started" ] && grep -q "^state=failed" "$S/status.txt"'
$E start "$SCR" "$T/app" "$S" > /dev/null; rc=$?
check "'start' (the screen's try again) starts it anyway" '[ $rc -eq 10 ] && [ -f "$T/worker-started" ]'
rm -f "$T/worker-started"
echo '// update 2' >> "$SCR/lib/plugin/effects.h"
$E sync "$H" "$T/app" "$S" > /dev/null; rc=$?
check "another source after a failure: the build is started" '[ $rc -eq 10 ] && [ -f "$T/worker-started" ]'

# no worker possible
rm -f "$T/worker-started"; unset TWINS_ENGINE_WORKER_CMD
$E sync "$H" "$T/app" "$S" > /dev/null; rc=$?
check "the worker cannot be started: failed with a reason, exit 11" '[ $rc -eq 11 ] && grep -q "^state=failed" "$S/status.txt" && grep -q "could not be started" "$S/status.txt"'

# a foreign Twins.sc (no marker of ours) is never removed
mkdir -p "$H/.local/share/SuperCollider/Extensions/twins"; echo foreign > "$H/.local/share/SuperCollider/Extensions/twins/Twins.sc"
$E sync "$H" "$T/app" "$S" > /dev/null
check "a class file that is not ours stays" 'grep -q foreign "$H/.local/share/SuperCollider/Extensions/twins/Twins.sc"'

# an engine source that is not twins'
mkdir -p "$T/h2/dust/code/twins/lib/plugin"; : > "$T/h2/dust/code/twins/lib/plugin/Twins.cpp"
$E sync "$T/h2" "$T/app" "$S" > /dev/null; rc=$?
check "a broken source (no Twins.sc.in): failed with the reason" '[ $rc -eq 11 ] && grep -q "Twins.sc.in" "$S/status.txt"'
mkdir -p "$T/h3"; $E sync "$T/h3" "$T/app" "$S" > /dev/null; rc=$?
check "no twins in the home: exit 1" '[ $rc -eq 1 ]'

# ---- a file in use (a running scsynth holds the engine file; TW_TEST_INUSE makes the remove and the rename of that name fail as "in use", as Windows does for a loaded DLL)
H4="$T/u/home"; S4="$T/u/state"; SC4="$H4/dust/code/twins"; mkdir -p "$H4" "$S4"; mkscript "$SC4"
export TWINS_ENGINE_WORKER_CMD="touch $T/worker-started-u"
hu0="$($E hash "$SC4")"
printf 'OLD-scx' > "$T/u/old.scx"; $E publish "$S4" "$T/u/old.scx" "$hu0"
$E sync "$H4" "$T/app" "$S4" > /dev/null
check "in use, start: the first engine is in place" 'cmp -s "$T/u/old.scx" "$H4/extensions/TwinsEngine/Twins.scx" && grep -q "^state=ok" "$S4/status.txt"'
# the script is updated and a new engine is built (published) while the old one is still loaded
echo '// update' >> "$SC4/lib/plugin/effects.h"; hu1="$($E hash "$SC4")"
export TW_TEST_INUSE=Twins.scx
out="$($E sync "$H4" "$T/app" "$S4")"; rc=$?
check "the source changed while the old engine is loaded: a build is started (10)" '[ $rc -eq 10 ] && [ -f "$T/worker-started-u" ]'
check "the files that could not be removed are said so (no 'was taken away')" 'echo "$out" | grep -q "could not be taken away" && ! echo "$out" | grep -q "was taken away"'
check "the class file is gone, so the old engine file can not be used by a class" '[ ! -e "$H4/.local/share/SuperCollider/Extensions/twins/Twins.sc" ] && [ -e "$H4/extensions/TwinsEngine/Twins.scx" ]'
printf 'NEW-scx' > "$T/u/new.scx"; TW_TEST_INUSE= $E publish "$S4" "$T/u/new.scx" "$hu1"   # (the build saves into the state folder, where nothing is in use)
out="$($E sync "$H4" "$T/app" "$S4")"; rc=$?
check "built, the old engine file is in use: exit 12, NOT failed" '[ $rc -eq 12 ] && ! grep -q "^state=failed" "$S4/status.txt"'
check "the status says built, restart" 'grep -q "^state=built-restart" "$S4/status.txt" && grep -q "restart" "$S4/status.txt"'
check "the log says built, restart needed" 'echo "$out" | grep -q "built, restart needed"'
check "no mismatching pair: the class file is not put in next to the old engine file" '[ ! -e "$H4/.local/share/SuperCollider/Extensions/twins/Twins.sc" ] && grep -q OLD-scx "$H4/extensions/TwinsEngine/Twins.scx"'
# the next start: the program that held the file is gone
unset TW_TEST_INUSE
$E sync "$H4" "$T/app" "$S4" > /dev/null; rc=$?
check "the next start (nothing holds the file): exit 0, the new engine file and the class file are in, status ok" '[ $rc -eq 0 ] && grep -q NEW-scx "$H4/extensions/TwinsEngine/Twins.scx" && cmp -s "$SC4/lib/plugin/Twins.sc.in" "$H4/.local/share/SuperCollider/Extensions/twins/Twins.sc" && grep -q "^state=ok" "$S4/status.txt"'
# an error that is NOT "in use" (a folder that is read-only) stays a failure
unset TWINS_ENGINE_WORKER_CMD
mkdir -p "$T/u/ro/dust/code"; cp -r "$SC4" "$T/u/ro/dust/code/twins"; mkdir -p "$T/u/ro/extensions"; chmod a-w "$T/u/ro/extensions"
if [ "$(id -u)" != "0" ]; then
    $E sync "$T/u/ro" "$T/app" "$S4" > /dev/null; rc=$?
    check "a folder that cannot be written (not 'in use') is a failed copy (11)" '[ $rc -eq 11 ] && grep -q "fail_kind=copy" "$S4/status.txt"'
    chmod u+w "$T/u/ro/extensions"
else echo "skip a read-only folder test (running as root)"; fi

# the sidecar's job allows breakaway (the CI test jobrun.c uses the same header, so the flags it runs under are the ones of the sidecar)
check "sidecar_job.h: kill on close AND breakaway allowed" 'grep -q "JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE | JOB_OBJECT_LIMIT_BREAKAWAY_OK" "$HERE/../../matron/src/platform/windows/sidecar_job.h"'
check "the sidecar uses those flags (and no other)" 'grep -q "LimitFlags = SIDECAR_JOB_LIMIT_FLAGS" "$HERE/../../matron/src/platform/windows/sidecar_shell_win.cpp" && ! grep -q "LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;" "$HERE/../../matron/src/platform/windows/sidecar_shell_win.cpp"'
check "the tool asks for breakaway and says so when it is refused" 'grep -q "CREATE_BREAKAWAY_FROM_JOB" "$SRC/twins-engine.c" && grep -q "could not leave the job" "$SRC/twins-engine.c"'

echo
if [ "$fails" -gt 0 ]; then echo "twins engine test: $fails FAILED"; exit 1; fi
echo "twins engine test: all passed"
