#!/usr/bin/env bash
# windows/ci/smoke-m1.sh (M1): start the built program headless and look at what it did. bash (Git Bash on the runner).
#   ZIP   Verdandi-windows-<version>-<hash>.zip (assemble-m1.sh)     WORK   a scratch folder (default: a temp folder)     SMOKE_SECONDS   how long the program runs (default 90)
# the program is unpacked into a folder whose name has SPACES, started with the launcher in its headless mode (SDL dummy video driver, no dialogs; the null audio driver is always used in M1), with a
# seeded system.state that makes norns resume the script smoke/verdandi_smoke.lua, which draws, saves its screen as a PNG and prints VERDANDI_SMOKE_OK. then the logs and the picture are checked.
# what this proves: the exe starts, matron boots Lua, sclang compiles the class library with norns's classes, scsynth runs with no audio device, the sidecar and the logs work, a script runs and draws.
# what it does not: how the window looks and feels (the owner's checklist).
# shellcheck disable=SC2329
set -u
HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=windows/ci/lib.sh
. "$HERE/lib.sh"
ZIP="${ZIP:?ZIP is not set}"
WORK="${WORK:-$(mktemp -d)}"
SECONDS_RUN="${SMOKE_SECONDS:-90}"
PYTHON="${PYTHON:-$(command -v python3 || command -v python || command -v py)}"
EXE=""
case "$(uname -s)" in MINGW* | MSYS* | CYGWIN*) EXE=".exe" ;; esac
native() { if command -v cygpath > /dev/null 2>&1; then cygpath -w "$1"; else printf '%s' "$1"; fi; }

APPPARENT="$WORK/Verdandi test folder"
APP="$APPPARENT/Verdandi" # (set again by unpack: the zip holds one folder, Verdandi-<version>-<hash>)
HOMEDIR="$WORK/user home"
LOGS="$HOMEDIR/logs"

# the zip holds one folder, Verdandi-<version>-<hash> (m0_run runs a step in a subshell: the main script calls this again after unpack)
set_app() { APP="$(find "$APPPARENT" -maxdepth 1 -mindepth 1 -type d -name 'Verdandi*' | head -n 1)"; }

unpack() {
    rm -rf "$APPPARENT" "$HOMEDIR"
    mkdir -p "$APPPARENT"
    if command -v 7z > /dev/null 2>&1; then 7z x "$ZIP" "-o$APPPARENT" -y > /dev/null; else unzip -q -o "$ZIP" -d "$APPPARENT"; fi
    set_app
    [ -n "$APP" ] && [ -f "$APP/Verdandi$EXE" ] || { echo "no Verdandi$EXE in a folder of $APPPARENT"; return 1; }
    echo "unpacked: $APP"
    [ -f "$APP/BUILD.txt" ] && head -n 1 "$APP/BUILD.txt"
}

seed() { seed_home "$HOMEDIR"; }
seed_home() { # a home folder in which norns resumes the smoke script
    local H="$1"
    mkdir -p "$H/dust/code/verdandi_smoke" "$H/dust/data/verdandi_smoke"
    cp "$APP/smoke/verdandi_smoke.lua" "$H/dust/code/verdandi_smoke/verdandi_smoke.lua"
    # M6: a script that brought plug-ins for another system (a Raspberry Pi ELF file and a Mac Mach-O file named .scx) and one real Windows x86-64 plug-in (a PE header): the first two must be moved aside
    mkdir -p "$H/dust/code/plugin_test/Extensions"
    printf '\177ELF\002\001\001\000plug-in for the raspberry pi' > "$H/dust/code/plugin_test/Extensions/PiOnly.scx"
    printf '\317\372\355\376plug-in for the mac' > "$H/dust/code/plugin_test/Extensions/MacOnly.scx"
    # M22: a sample (a 480-frame, 48 kHz, mono 16-bit wav, written here) for the script's audio.file_info
    mkdir -p "$H/dust/audio"
    "$PYTHON" -c "
import struct, sys, wave
w = wave.open(sys.argv[1], 'wb'); w.setnchannels(1); w.setsampwidth(2); w.setframerate(48000)
w.writeframes(b''.join(struct.pack('<h', (i * 64) % 20000) for i in range(480))); w.close()" "$H/dust/audio/utf8_sample.wav"
    "$PYTHON" -c "
import sys
b=bytearray(512); b[0:2]=b'MZ'; b[0x3c]=0x80; b[0x80:0x84]=b'PE\0\0'; b[0x84]=0x64; b[0x85]=0x86
open(sys.argv[1],'wb').write(bytes(b))" "$H/dust/code/plugin_test/Extensions/WinX64.scx"
    # norns resumes the last script when it shut down cleanly (lua/core/state.lua): the seeded state says so. the script paths are the virtual /home/we ones
    cat > "$H/dust/data/system.state" <<'ST'
-- norns system state (seeded by the smoke test)
norns.state.clean_shutdown = true
norns.state.script = '/home/we/dust/code/verdandi_smoke/verdandi_smoke.lua'
norns.state.name = 'verdandi_smoke'
norns.state.shortname = 'verdandi_smoke'
norns.state.path = '/home/we/dust/code/verdandi_smoke/'
norns.state.data = '/home/we/dust/data/verdandi_smoke/'
ST
}

run_program() {
    local rc
    # a hard limit well above the run time of the program itself
    if command -v timeout > /dev/null 2>&1; then
        timeout -k 10 $((SECONDS_RUN + 60)) "$APP/Verdandi$EXE" --headless --exit-after="$SECONDS_RUN" --home="$(native "$HOMEDIR")"
    else
        "$APP/Verdandi$EXE" --headless --exit-after="$SECONDS_RUN" --home="$(native "$HOMEDIR")"
    fi
    rc=$?
    echo "launcher exit code $rc"
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    return 0
}

has() { # file pattern what
    if grep -q -E "$2" "$1" 2> /dev/null; then echo "found: $3"; else echo "NOT FOUND: $3 (pattern '$2' in $1)"; return 1; fi
}
chk_launcher() { has "$LOGS/launcher.log" "norns.exe started" "norns.exe started" && has "$LOGS/launcher.log" "sclang.exe started" "sclang.exe started"; }
chk_lua() { has "$LOGS/norns.log" "norns.startup_status.ok|startup_status" "matron's Lua reached the start-up handshake with the SuperCollider side"; }
chk_script() { has "$LOGS/norns.log" "VERDANDI_SMOKE init" "the smoke script was resumed and its init ran" && has "$LOGS/norns.log" "VERDANDI_SMOKE_OK" "the smoke script drew and exported its screen"; }
chk_keyboard() { has "$LOGS/norns.log" "VERDANDI_SMOKE keyboard device yes" "the window keyboard is a HID device" && has "$LOGS/norns.log" "VERDANDI_SMOKE key event A" "a key event reaches keyboard.code"; }
# the shared Lua must not run Linux tools on Windows: "'ls' is not recognized" and the like, and no metro_stop spam, and no select.lua error
chk_noise() {
    if grep -n -E "norns CRASHED|is not recognized|pthread_cancel|menu key handler error|failed to read from stdin|unknown \(0\)" "$LOGS/norns.log" | head -10 | grep .; then return 1; fi
    echo "none of: not recognized, pthread_cancel, menu key handler error, failed to read from stdin, unknown (0)"
}
# M2: the audio chain on the runner (it has no sound card, so null audio or a card, whichever it is, is reported)
chk_audio() {
    has "$LOGS/norns.log" "^audio: PortAudio .*host APIs:" "PortAudio and its host APIs are listed in the log" \
        && has "$LOGS/norns.log" "^audio: output chosen: .*input: .*block " "the choice (output, input, rate, block) is in the log" \
        && has "$LOGS/norns.log" "^audio: input is OFF at the start" "the input is OFF at the start (no feedback)" \
        && has "$LOGS/norns.log" "VERDANDI_SMOKE_AUDIO .*input=off" "norns reports the input as off" \
        && { { grep -a -q "ASIO" "$APP/$(cat "$APP/PORTAUDIO-DLL.txt" 2> /dev/null || echo libportaudio-2.dll)" && echo "found: this is the ASIO build: the PortAudio DLL that norns.exe imports ($(cat "$APP/PORTAUDIO-DLL.txt" 2> /dev/null)) contains the ASIO host API (PortAudio lists it in the log only when an ASIO driver is installed: a runner has none)" && has "$LOGS/norns.log" "the ASIO host API is built into this file" "the PortAudio that RUNS is the ASIO build (M19: the DLL of the zip was once not the one that was loaded)"; }; } \
        && has "$LOGS/norns.log" "^audio: (device '|null audio|.*null audio is used)" "the audio decision (device or null audio) is in the log" \
        && has "$LOGS/norns.log" "^audio bridge: '.*' ready" "norns.exe made the audio bridge" \
        && has "$LOGS/sclang.log" "SC_BridgeAudioDriver: the first block was computed" "scsynth computed its first block from the bridge" \
        && has "$LOGS/norns.log" "VERDANDI_SMOKE_AUDIO mode=(device|null|fallback) .*scsynth=true" "scsynth is attached to the bridge" \
        && awk '/VERDANDI_SMOKE_AUDIO mode=/ { for (i = 1; i <= NF; i++) { split($i, kv, "="); v[kv[1]] = kv[2] }; if (v["blocks_to_scsynth"] + 0 > 50 && v["blocks_from_scsynth"] + 0 > 50 && v["drops"] + 0 <= 5) ok = 1 } END { exit ok ? 0 : 1 }' "$LOGS/norns.log" \
        && echo "found: blocks flow both ways (more than 50 in 3 s) with at most 5 drops (underruns are reported, not judged: a loaded runner)"
}
chk_audio_numbers() { grep -h -E "^audio: |^audio bridge: |VERDANDI_SMOKE_AUDIO" "$LOGS/norns.log" 2> /dev/null | head -20; }
# the list of devices (all host APIs), with no program running: norns.exe alone, VERDANDI_AUDIO_LIST=1
list_audio() {
    local out
    out=$(cd "$APP" && VERDANDI_AUDIO_LIST=1 HOME="$HOMEDIR" timeout 60 "./norns$EXE" 2>&1) || true
    echo "$out" | head -20
    echo "$out" | grep -q -E "^[0-9]+ devices"
}
# a device that does not exist: no hang, a plain note, null audio, and the bridge still works
run_fallback() {
    local h2="$WORK/user home fallback"
    rm -rf "$h2"
    mkdir -p "$h2"
    # (an output that is not there, an input that is not there, channels: all of audio.conf's M3 keys at once)
    printf 'output=wasapi:No Such Speakers 4711\ninput=wasapi:No Such Microphone 4711\nrate=48000\nblock=128\nout_first=1\nin_l=3\nin_r=4\n' > "$h2/audio.conf"
    if command -v timeout > /dev/null 2>&1; then
        timeout -k 10 120 "$APP/Verdandi$EXE" --headless --exit-after=45 --home="$(native "$h2")"
    else
        "$APP/Verdandi$EXE" --headless --exit-after=45 --home="$(native "$h2")"
    fi
    echo "launcher exit code $?"
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$h2/logs" "$M0_OUT/m2-fallback-logs" 2> /dev/null || true
    return 0
}
chk_fallback() {
    local l="$WORK/user home fallback/logs/norns.log"
    has "$l" "not found.*null audio is used|null audio is used" "a device that does not exist is said in plain words, with null audio instead" \
        && has "$l" "^audio: output chosen: 'wasapi:No Such Speakers 4711', input: 'wasapi:No Such Microphone 4711'" "the log says what was chosen: output and input" \
        && has "$l" "^audio: channels: .*input left 3 right 4" "and the channels" \
        && has "$l" "^audio bridge: '.*' ready" "the bridge was made anyway" \
        && has "$WORK/user home fallback/logs/sclang.log" "SC_BridgeAudioDriver: audio from norns.exe" "scsynth still runs, on the bridge" \
        && [ -f "$WORK/user home fallback/audio.conf.failed" ] && echo "found: audio.conf.failed (the AUDIO page says it)"
}
# M3: an ASIO driver that does not exist (in the ASIO build this goes through the ASIO host API, in the WASAPI-only build through the same "not found" path): a plain note, never a hang.
# and the input switch with VERDANDI_SMOKE_INPUT=1: MIC and SYS answer yes or no on a runner that may have no input, OFF always works, nothing crashes
IN_HOME="$WORK/user home input"
run_input() {
    rm -rf "$IN_HOME"
    # a freshly seeded home (the first version copied system.state from the first run's home: after that run norns had rewritten it, no script was resumed, and the probe never ran)
    seed_home "$IN_HOME"
    printf 'output=asio:No Such Driver 4711\ninput=asio:No Such Driver 4711\nrate=48000\nblock=128\n' > "$IN_HOME/audio.conf"
    # M6: a plug-in pack in the program folder that the launcher must copy to <home>\extensions
    # M7 round 4: the situation of the owner's report on 0.8.2, prepared before the program starts: (1) our OLD pack in extensions\\mi-UGens (it has a PACK-ID.txt) with the classes, (2) a Linux-style copy of the same classes in the per-user
    # folder as the emplaitress mod unpacks it (no marker, a Linux plug-in file), so every Mi* class is defined twice; (3) the pack of the first release in extensions\\sc3-plugins (SOURCE-REVISION.txt and plugins\\, no marker) must be
    # replaced; (4) a folder of the owner's own in extensions must not be touched. the launcher has to put the shipped packs in their places, move the old copies to disabled\\ and start sclang without a duplicate class
    PER_USER="$IN_HOME/.local/share/SuperCollider/Extensions"
    if [ -d "$APP/extensions-seed/mi-UGens/Classes" ]; then
        mkdir -p "$IN_HOME/extensions/mi-UGens/Classes" "$IN_HOME/extensions/mi-UGens/plugins" "$PER_USER/mi-UGens/Classes" "$PER_USER/mi-UGens/plugins"
        cp "$APP/extensions-seed/mi-UGens/Classes"/*.sc "$IN_HOME/extensions/mi-UGens/Classes/" && cp "$APP/extensions-seed/mi-UGens/Classes"/*.sc "$PER_USER/mi-UGens/Classes/"
        echo "old-L1" > "$IN_HOME/extensions/mi-UGens/PACK-ID.txt"; echo x > "$IN_HOME/extensions/mi-UGens/plugins/Old.txt"
        printf '\177ELF\002\001\001\000' > "$PER_USER/mi-UGens/plugins/MiPlaits.scx"
    fi
    mkdir -p "$IN_HOME/extensions/sc3-plugins/plugins" "$IN_HOME/extensions/MyOwnExt" && echo oldrev > "$IN_HOME/extensions/sc3-plugins/SOURCE-REVISION.txt" && echo x > "$IN_HOME/extensions/sc3-plugins/plugins/Old.txt" && echo "MyOwnExt { }" > "$IN_HOME/extensions/MyOwnExt/MyOwnExt.sc"
    # M7 round 3: the class also scans a /home/we path at the start of sclang (the virtual home of the Windows build: dronecaster compiles its drones from such a path)
    mkdir -p "$APP/extensions-seed/SmokePack" && printf 'SmokePack {\n\t*smoke { ^42 }\n\t*initClass { StartUp.add { ("VT_VHOME " ++ PathName("/home/we/dust/code/plugin_test").entries.size).postln; ("VT_VHOME_GLOB " ++ "/home/we/dust/code/plugin_test/*".pathMatch.size).postln; } }\n}\n' > "$APP/extensions-seed/SmokePack/SmokePack.sc"
    # M7 round 3: a maiden.exe of ANOTHER program folder holds maiden's port when the program starts (an earlier build left running): the launcher must stop it and start its own
    STALE="$WORK/stale maiden folder"
    rm -rf "$STALE"; mkdir -p "$STALE"
    if [ -d "$APP/maiden" ]; then
        cp -r "$APP/maiden"/. "$STALE/" 2> /dev/null
        (cd "$STALE" && ./maiden.exe server --host 127.0.0.1 --port 5000 --app app/build --data "$(native "$IN_HOME")/dust" --doc "$(native "$IN_HOME")/doc" --config maiden.yaml > /dev/null 2>&1 &)
        sleep 3
        echo "stale maiden started from $STALE: $(tasklist //FI 'IMAGENAME eq maiden.exe' 2> /dev/null | grep -c maiden.exe) maiden.exe process(es)"
    fi
    # M9: the installer of the script twins, as its author wrote it (pinned): the smoke script runs it against the real tools (windows/pack/smoke/verdandi_smoke.lua, VERDANDI_SMOKE_TWINS)
    TWINS_REPO="${TWINS_REPO:-danielrigler/twins}"
    TWINS_SHA="${TWINS_SHA:-5dc6206aaae83f3b2a167acdd185578f93079e9a}"
    mkdir -p "$IN_HOME/dust/data/verdandi_smoke"
    if curl -fsSL --retry 3 "https://raw.githubusercontent.com/$TWINS_REPO/$TWINS_SHA/lib/installer/installer.lua" -o "$IN_HOME/dust/data/verdandi_smoke/installer.lua"; then
        echo "twins installer.lua fetched ($TWINS_SHA): $(wc -l < "$IN_HOME/dust/data/verdandi_smoke/installer.lua") lines"
    else
        echo "NOT FETCHED: the twins installer (the twins checks will say so)"
    fi
    # M6: maiden and the consoles are asked from outside while the program runs (windows/ci/maiden_probe.py)
    PROBE_OUT="$M0_OUT/m6-probe.txt"
    rm -f "$PROBE_OUT"
    if [ -n "$PYTHON" ]; then "$PYTHON" "$(native "$HERE/maiden_probe.py")" "$(native "$IN_HOME")" "$(native "$PROBE_OUT")" > "$M0_OUT/m6-probe.log" 2>&1 & fi
    if command -v timeout > /dev/null 2>&1; then
        VERDANDI_SMOKE_INPUT=1 timeout -k 10 260 "$APP/Verdandi$EXE" --headless --exit-after=190 --home="$(native "$IN_HOME")"
    else
        VERDANDI_SMOKE_INPUT=1 "$APP/Verdandi$EXE" --headless --exit-after=190 --home="$(native "$IN_HOME")"
    fi
    echo "launcher exit code $?"
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$IN_HOME/logs" "$M0_OUT/m3-input-logs" 2> /dev/null || true
    return 0
}
chk_input() {
    local l="$IN_HOME/logs/norns.log"
    # the lines that explain a failure, always in the report: what the program decided, what the probe printed, whether the script ran at all
    echo "--- relevant lines of norns.log ($l):"
    grep -a -E "^audio: |VERDANDI_SMOKE|SCRIPT|script clear|norns.state|error|ERROR" "$l" 2> /dev/null | head -60
    echo "--- system.state of this home:"; head -n 12 "$IN_HOME/dust/data/system.state" 2> /dev/null
    echo "--- launcher.log (last 15):"; tail -n 15 "$IN_HOME/logs/launcher.log" 2> /dev/null
    echo "---"
    has "$l" "^audio: output chosen: 'asio:No Such Driver 4711'" "the ASIO choice is in the log" \
        && has "$l" "null audio is used|not found, using the default device" "an ASIO driver that is not there is said in plain words (null audio, or the default device)" \
        && has "$l" "VERDANDI_SMOKE_INPUT start ok=true state=off" "the input is off at the start" \
        && has "$l" "VERDANDI_SMOKE_INPUT mic ok=false state=off note=\\[MIC: " "MIC without an input device says no, with the reason" \
        && has "$l" "VERDANDI_SMOKE_INPUT sys-2s ok=true state=(system|off)" "SYS answers (loopback or a note), and the program runs on" \
        && has "$l" "VERDANDI_SMOKE_INPUT off ok=true state=off" "OFF always works" \
        && has "$l" "VERDANDI_SMOKE_INPUT measured=-[12]" "the measurement with no input does not invent a number (no signal, or still waiting)" \
        && has "$l" "VERDANDI_SMOKE_APPLY rc=[0-2] msg=" "a live change to a device that does not exist is answered (reverted or silent), no hang" \
        && has "$l" "VERDANDI_SMOKE_APPLY after: mode=(device|fallback|null)" "and norns and the script run on afterwards" \
        && has "$l" "VERDANDI_SMOKE_INPUT_DONE" "the whole input run finished" \
        && ! grep -q "norns CRASHED" "$l"
}
# M6: maiden, the consoles, the tools, the plug-in heal and the seeded pack
chk_maiden() {
    echo "--- the probe (windows/ci/maiden_probe.py):"; cat "$M0_OUT/m6-probe.txt" 2> /dev/null; echo "--- maiden.log (last 15):"; tail -n 15 "$IN_HOME/logs/maiden.log" 2> /dev/null
    echo "---"
    has "$IN_HOME/logs/launcher.log" "maiden started: http://127.0.0.1:5000/maiden" "the launcher started maiden on 127.0.0.1" \
        && has "$M0_OUT/m6-probe.txt" "PROBE maiden-api ok" "maiden's API answers" \
        && has "$M0_OUT/m6-probe.txt" "PROBE maiden-web ok" "the web app is served" \
        && has "$M0_OUT/m6-probe.txt" "PROBE maiden-install ok" "a script with an accented, spaced name was installed from a zip into dust/code"
}
chk_repl() {
    has "$M0_OUT/m6-probe.txt" "PROBE repl-norns ok" "the norns console (websocket 5555, ws-wrapper.exe around norns.exe) ran a line of Lua" \
        && has "$M0_OUT/m6-probe.txt" "PROBE repl-origin ok" "a page from another site gets no console" \
        && has "$M0_OUT/m6-probe.txt" "PROBE repl-sclang ok" "the sclang console (websocket 5556) evaluated a line" \
        && has "$M0_OUT/m6-probe.txt" "PROBE repl-ugens ok" "SynthDefs with MiPlaits.ar, MiBraids.ar and Decimator.ar were built (the classes of the packs are known to sclang)" \
        && has "$M0_OUT/m6-probe.txt" "PROBE repl-server ok" "the server answered after a SynthDef with Decimator.ar was added"
}
chk_tools() {
    local l="$IN_HOME/logs/norns.log"
    grep -a -E "VERDANDI_SMOKE_TOOLS" "$l" 2> /dev/null | head -10
    has "$l" "VERDANDI_SMOKE_TOOLS git \\[git version" "git (MinGit) runs through the program's own PATH" \
        && has "$l" "VERDANDI_SMOKE_TOOLS busybox ok" "busybox sh: cp and cmp work (scripts that copy files)" \
        && has "$l" "VERDANDI_SMOKE_TOOLS applets .*unzip.*wget" "busybox has unzip and wget" \
        && has "$l" "VERDANDI_SMOKE_TOOLS submodule ok" "git clones a repository with a submodule (nb voices)"
}
# M7: the plug-in packs: copied with their class files and marker, an older copy replaced (moved to disabled), the owner's own folder untouched, sclang started cleanly with them (no class missing, none twice, no initClass failure)
chk_packs() {
    local H="$IN_HOME" S="$IN_HOME/logs/sclang.log" bad=0 f U="$IN_HOME/.local/share/SuperCollider/Extensions"
    grep -a -E "plug-in pack|duplicate" "$H/logs/launcher.log" 2> /dev/null | head -12
    # mi-UGens lives in the per-user folder (where scripts and mods look for it), sc3-plugins in extensions
    for f in "$U/mi-UGens/PACK-ID.txt" "$U/mi-UGens/PACK-TARGET.txt" "$U/mi-UGens/Classes/MiPlaits.sc" "$U/mi-UGens/UNITS.txt" "$H/extensions/sc3-plugins/PACK-ID.txt" "$H/extensions/sc3-plugins/UNITS.txt" "$H/extensions/sc3-plugins/classes/DistortionUGens/sc/DistortionPlugins.sc"; do
        [ -f "$f" ] && echo "found: ${f#"$H"/}" || { echo "NOT FOUND: ${f#"$H"/}"; bad=1; }
    done
    ls "$U"/mi-UGens/plugins/*.scx > /dev/null 2>&1 && echo "found: Windows plug-in files in the per-user mi-UGens" || { echo "NOT FOUND: .scx in the per-user mi-UGens"; bad=1; }
    [ ! -d "$H/extensions/mi-UGens" ] && echo "found: no second copy of mi-UGens in extensions" || { echo "NOT FOUND (must be absent): extensions/mi-UGens"; bad=1; }
    [ -f "$H/disabled/mi-UGens-moved/plugins/Old.txt" ] && echo "found: our old pack in extensions was moved to disabled/mi-UGens-moved (nothing deleted)" || { echo "NOT FOUND: disabled/mi-UGens-moved"; bad=1; }
    ls -d "$H"/disabled/mi-UGens-replaced* > /dev/null 2>&1 && echo "found: the Linux-style copy a mod unpacked was replaced and moved to disabled/mi-UGens-replaced" || { echo "NOT FOUND: disabled/mi-UGens-replaced"; bad=1; }
    [ -f "$H/disabled/sc3-plugins-replaced/plugins/Old.txt" ] && echo "found: the first release's sc3-plugins was replaced (old copy in disabled/sc3-plugins-replaced)" || { echo "NOT FOUND: disabled/sc3-plugins-replaced"; bad=1; }
    [ -f "$H/extensions/MyOwnExt/MyOwnExt.sc" ] && echo "found: the owner's own folder in extensions was not touched" || { echo "NOT FOUND: MyOwnExt untouched"; bad=1; }
    has "$S" "Class tree inited" "sclang initialised its class tree with the packs" || bad=1
    # (the pack check line of VerdandiPackCheck.sc is not an error: it is left out)
    if grep -a -v "^### plug-in packs" "$S" | grep -a -n -E "Class '?[A-Za-z0-9_]+'? not found|duplicate Class found|Library has not been compiled|### initClass of" | head -5 | grep -q .; then
        echo "NOT FOUND (must be absent): class not found / duplicate / failed compile / initClass failure in sclang.log:"; grep -a -v "^### plug-in packs" "$S" | grep -a -n -E "Class '?[A-Za-z0-9_]+'? not found|duplicate Class found|Library has not been compiled|### initClass of" | head -10; bad=1
    else
        echo "found: no 'Class not found', no 'duplicate Class', no failed compile, no initClass failure in sclang.log"
    fi
    echo "--- the pack check line of sclang:"; grep -a "plug-in packs" "$S" | head -3
    grep -a -q "plug-in packs" "$S" || { echo "NOT FOUND: the pack check line (VerdandiPackCheck.sc ran)"; bad=1; }
    has "$M0_OUT/m6-probe.txt" "PROBE repl-modcheck ok" "the emplaitress mod's own check (find MiPlaits.sc in the per-user folder) succeeds: it will not download or unpack a copy" || bad=1
    return "$bad"
}
# M7 round 3: scsynth itself, with the packs' folder in SC_PLUGIN_PATH, loads every plug-in (-N: no audio device; the plug-ins are loaded when the world is made): any load error is a line "*** ERROR: LoadLibrary '<file>' err '...'"
# (a missing DLL: FFTW, libsamplerate), "API version" (the wrong SuperCollider) or "ERROR: open directory failed". the job fails on every one
PLUGIN_LOG="$M0_OUT/m7-scsynth-plugins.log"
run_plugin_load() {
    local sc="$APP/supercollider/scsynth$EXE"
    [ -f "$sc" ] || { echo "no scsynth at $sc"; return 1; }
    mkdir -p "$M0_OUT"
    (cd "$IN_HOME" && SC_PLUGIN_PATH="$(native "$IN_HOME/extensions");$(native "$IN_HOME/.local/share/SuperCollider/Extensions")" limited_scsynth "$sc" -N _ _ "$(native "$M0_OUT/plugin-load.wav")" 48000 WAV int16 -V 2 < /dev/null) > "$PLUGIN_LOG" 2>&1
    echo "scsynth exit code $?; $(wc -l < "$PLUGIN_LOG") lines in $PLUGIN_LOG"
    return 0
}
limited_scsynth() { if command -v timeout > /dev/null 2>&1; then timeout -k 5 90 "$@"; else "$@"; fi; }
chk_plugin_load() {
    local bad=0
    sed -n 1,12p "$PLUGIN_LOG" 2> /dev/null
    if grep -a -n -E "\*\*\* ERROR|ERROR: |API version|not installed|Could not load|could not load|open directory failed" "$PLUGIN_LOG" | head -20 | grep -q .; then
        echo "NOT FOUND (must be absent): plug-in load errors of scsynth:"; grep -a -n -E "\*\*\* ERROR|ERROR: |API version|not installed|Could not load|could not load|open directory failed" "$PLUGIN_LOG" | head -30; bad=1
    else
        echo "found: scsynth loaded every plug-in of the packs without one error line"
    fi
    return "$bad"
}
# the real server and sclang.log after SynthDefs with the UGens of the packs were sent (probe repl-plugins): nothing may say "not installed"
chk_plugins_server() {
    local S="$IN_HOME/logs/sclang.log" bad=0 f
    has "$M0_OUT/m6-probe.txt" "PROBE repl-plugins ok" "the real server started a synth of each of MiPlaits, MiBraids, Decimator, MoogLadder and SawDPW (5 nodes, 0 failures)" || bad=1
    if grep -a -n -E "not installed|exception in GraphDef_Recv|\*\*\* ERROR: LoadLibrary|FAILURE IN SERVER /(s_new|d_recv)" "$S" | head -10 | grep -q .; then
        echo "NOT FOUND (must be absent): the server could not use a plug-in:"; grep -a -n -E "not installed|exception in GraphDef_Recv|\*\*\* ERROR: LoadLibrary|FAILURE IN SERVER /(s_new|d_recv)" "$S" | head -20; bad=1
    else
        echo "found: no 'not installed', no GraphDef_Recv exception and no LoadLibrary error in sclang.log"
    fi
    grep -a -q "scsynth plug-in folders besides its own" "$IN_HOME/logs/launcher.log" && echo "found: the launcher put the extension folders on the plug-in path (SC_PLUGIN_PATH)" || { echo "NOT FOUND: the SC_PLUGIN_PATH line in launcher.log"; bad=1; }
    [ -d "$IN_HOME/.local/share/SuperCollider/Extensions" ] && echo "found: the per-user extensions folder of a real norns was created" || { echo "NOT FOUND: .local/share/SuperCollider/Extensions"; bad=1; }
    for f in "VT_VHOME [1-9]" "VT_VHOME_GLOB [1-9]"; do
        has "$S" "$f" "sclang resolved /home/we ($f): PathName and pathMatch found the entries of dust/code/plugin_test" || bad=1
    done
    return "$bad"
}
# the stale maiden of another folder was stopped, ours served, and nothing is left when the program ended
chk_maiden_stale() {
    local L="$IN_HOME/logs/launcher.log" bad=0
    if [ ! -d "$WORK/stale maiden folder/app" ] && [ ! -f "$WORK/stale maiden folder/maiden.exe" ]; then echo "no stale maiden was prepared (no maiden in the zip): skipped"; return 77; fi
    grep -a -E "maiden:" "$L" | head -5
    grep -a -q "maiden: a maiden.exe (process .*holds port .*stopping it" "$L" && echo "found: the launcher stopped the maiden.exe of another folder" || { echo "NOT FOUND: 'a maiden.exe ... holds port ... stopping it' in launcher.log"; bad=1; }
    grep -a -q "maiden started: http://127.0.0.1" "$L" && echo "found: the launcher started its own maiden" || { echo "NOT FOUND: maiden started"; bad=1; }
    if command -v tasklist > /dev/null 2>&1 && tasklist //FI 'IMAGENAME eq maiden.exe' 2> /dev/null | grep -q maiden.exe; then echo "NOT FOUND (must be absent): a maiden.exe is still running after the program ended"; bad=1; else echo "found: no maiden.exe is left after the program ended"; fi
    grep -a -q "maiden stopped with the round" "$L" && echo "found: maiden ended with the round (launcher.log)" || { echo "NOT FOUND: 'maiden stopped with the round'"; bad=1; }
    return "$bad"
}
# M7 round 4: sclang that cannot compile, on purpose: two folders of the OWNER'S (neither is a pack Verdandi ships) define the same class. the launcher must move nothing, say so in launcher.log and (through
# VERDANDI_LAUNCH_NOTE) in norns.log, and when the round ends say in plain words what failed (the first two paths) and what to do. sclang really fails here: that is the point
FAIL_HOME="$WORK/user home failing"
run_failing() {
    rm -rf "$FAIL_HOME"
    seed_home "$FAIL_HOME"
    mkdir -p "$FAIL_HOME/extensions/OwnA" "$FAIL_HOME/extensions/OwnB"
    echo "OwnClash : Object { }" > "$FAIL_HOME/extensions/OwnA/A.sc"
    echo "OwnClash : Object { }" > "$FAIL_HOME/extensions/OwnB/B.sc"
    if command -v timeout > /dev/null 2>&1; then
        timeout -k 10 150 "$APP/Verdandi$EXE" --headless --exit-after=60 --home="$(native "$FAIL_HOME")"
    else
        "$APP/Verdandi$EXE" --headless --exit-after=60 --home="$(native "$FAIL_HOME")"
    fi
    echo "launcher exit code $?"
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$FAIL_HOME/logs" "$M0_OUT/m7-failing-logs" 2> /dev/null || true
    return 0
}
chk_failing() {
    local L="$FAIL_HOME/logs/launcher.log" bad=0
    grep -a -E "duplicate|SuperCollider did not start" "$L" | head -5
    grep -a "NOTHING was moved" "$L" | grep -a "duplicate classes (1: OwnClash)" | grep -a -q OwnA && grep -a "NOTHING was moved" "$L" | grep -a -q OwnB && echo "found: two folders of the owner's: nothing was moved, said in launcher.log with the class and both folders" || { echo "NOT FOUND: the 'NOTHING was moved' line with OwnClash, OwnA and OwnB"; bad=1; }
    [ -f "$FAIL_HOME/extensions/OwnA/A.sc" ] && [ -f "$FAIL_HOME/extensions/OwnB/B.sc" ] && echo "found: both folders are still where they were" || { echo "NOT FOUND: OwnA and OwnB untouched"; bad=1; }
    grep -a -q "duplicate Class found: 'OwnClash'" "$FAIL_HOME/logs/sclang.log" 2> /dev/null && echo "found: sclang really failed on it (the test is real)" || { echo "NOT FOUND: sclang did not report the duplicate"; bad=1; }
    grep -a -q "SuperCollider did not start: two files define the same class (1 class name(s): OwnClash)" "$L" && echo "found: the round end explains the failure in plain words" || { echo "NOT FOUND: 'SuperCollider did not start: two files define the same class' in launcher.log"; bad=1; }
    grep -a -q "in two folders of yours" "$FAIL_HOME/logs/norns.log" 2> /dev/null && echo "found: norns.log has the note for the norns screen" || { echo "NOT FOUND: the launch note in norns.log"; bad=1; }
    return "$bad"
}
# M18: the duplicate-class guard must not read "Routine {" inside an engine's methods as a class. three small engine files shaped like the engines of glut, mangl and orgn (a class line and Routine lines in their methods) are in dust/code as the owner has them:
# no finding, no note, nothing moved, and the real sclang starts without a duplicate. then the same engine class in a second script folder IS a duplicate: found, named with both folders, nothing moved, and sclang itself says so (windows/launcher/dup_heal.h)
write_engine_fixtures() { # home
    local H="$1"
    mkdir -p "$H/dust/code/glut" "$H/dust/code/mangl/lib" "$H/dust/code/orgn/lib"
    printf 'Engine_Glut : CroneEngine {\n\tvar seek_tasks;\n\talloc {\n\t\tseek_tasks = Array.fill(7, { arg i;\n\t\t\tRoutine {}\n\t\t});\n\t}\n\tfree { seek_tasks.do({ arg t; t.stop; }); }\n}\n' > "$H/dust/code/glut/Engine_Glut.sc"
    printf 'Engine_MGlut : CroneEngine {\n\tvar seek_tasks;\n\talloc {\n\t\tseek_tasks = Array.fill(7, { arg i;\n\t\t\tRoutine {}\n\t\t});\n\t}\n\tfree { }\n}\n' > "$H/dust/code/mangl/lib/Engine_MGlut.sc"
    printf 'Engine_Orgn : CroneEngine {\n    alloc {\n        this.addCommand(\\noteTrig, "iffff", { arg msg;\n            Routine {\n                0.01.yield;\n            }.play;\n        });\n        this.addCommand(\\noteOff, "i", { arg msg;\n            Routine {\n                msg[1].yield;\n            }.play;\n        });\n    }\n    free { }\n}\n' > "$H/dust/code/orgn/lib/Engine_Orgn.sc"
}
run_engine_guard() {
    local mode out H
    for mode in ok dup; do
        H="$WORK/user home engines $mode"; out="$M0_OUT/engine-guard-$mode"
        rm -rf "$H" "$out"; mkdir -p "$out"
        seed_home "$H"
        write_engine_fixtures "$H"
        if [ "$mode" = dup ]; then
            mkdir -p "$H/dust/code/orgn2/lib"
            cp "$H/dust/code/orgn/lib/Engine_Orgn.sc" "$H/dust/code/orgn2/lib/Engine_Orgn.sc"
        fi
        if command -v timeout > /dev/null 2>&1; then
            timeout -k 10 150 "$APP/Verdandi$EXE" --headless --null-audio --exit-after=60 --home="$(native "$H")"
        else
            "$APP/Verdandi$EXE" --headless --null-audio --exit-after=60 --home="$(native "$H")"
        fi
        if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
        cp -r "$H/logs" "$out/logs" 2> /dev/null || true
    done
    return 0
}
chk_engine_guard() {
    local bad=0 L="$M0_OUT/engine-guard-ok/logs" D="$M0_OUT/engine-guard-dup/logs"
    echo "--- glut, mangl and orgn engines as the owner has them:"
    grep -a -E "duplicate" "$L/launcher.log" 2> /dev/null | head -3
    if grep -a -q "duplicate" "$L/launcher.log" 2> /dev/null; then echo "NOT FOUND (must be absent): a duplicate finding for engines that only use Routine"; bad=1; else echo "found: no duplicate finding in launcher.log for the three engines"; fi
    if grep -a -q "in two folders of yours" "$L/norns.log" 2> /dev/null; then echo "NOT FOUND (must be absent): the note on the norns screen"; bad=1; else echo "found: no note for the norns screen"; fi
    if grep -a -q -E "duplicate Class found|Library has not been compiled" "$L/sclang.log" 2> /dev/null; then echo "NOT FOUND (must be absent): sclang reports a duplicate or a failed compile"; bad=1; else echo "found: the real sclang starts with the three engines, no duplicate"; fi
    echo "--- the same engine class in a second script folder:"
    grep -a "NOTHING was moved" "$D/launcher.log" 2> /dev/null | head -2
    grep -a "NOTHING was moved" "$D/launcher.log" 2> /dev/null | grep -a "(1: Engine_Orgn)" | grep -a "code/orgn/lib/Engine_Orgn.sc" | grep -a -q "code/orgn2/lib/Engine_Orgn.sc" && echo "found: the real duplicate is found and both files are named" || { echo "NOT FOUND: the 'NOTHING was moved' line for Engine_Orgn with both files"; bad=1; }
    grep -a -q "duplicate Class found: 'Engine_Orgn'" "$D/sclang.log" 2> /dev/null && echo "found: sclang itself reports that duplicate (the test is real)" || { echo "NOT FOUND: sclang did not report the duplicate"; bad=1; }
    grep -a "in two folders of yours" "$D/norns.log" 2> /dev/null | head -1
    grep -a "in two folders of yours (" "$D/norns.log" 2> /dev/null | grep -a "dust/code/orgn2" | grep -a -q "dust/code/orgn" && echo "found: the note on the norns screen names both folders" || { echo "NOT FOUND: the note with both script folders"; bad=1; }
    grep -a -c "Routine" "$D/launcher.log" 2> /dev/null | grep -q "^0$" && echo "found: no 'Routine' anywhere in the finding" || { echo "NOT FOUND (must be absent): Routine in the finding"; bad=1; }
    return "$bad"
}
# M7 round 5: the folder of screenshots and GIFs (the Pictures known folder, letters outside ASCII): the real Windows API on the runner (windows/ci/win_paths_probe.c)
run_win_paths() {
    local exe="$WORK/win_paths_probe.exe" gcc_bin
    gcc_bin=$(command -v gcc 2> /dev/null || command -v x86_64-w64-mingw32-gcc 2> /dev/null)
    [ -n "$gcc_bin" ] || { echo "NOT FOUND: a C compiler for the probe on the runner"; return 1; }
    "$gcc_bin" -std=gnu11 -Wall "$(native "$HERE/win_paths_probe.c")" -o "$(native "$exe")" -lole32 -lshell32 || { echo "the probe did not compile"; return 1; }
    "$exe" | tee "$M0_OUT/win-paths-probe.txt"
    ! grep -q "WINPATHS FAIL" "$M0_OUT/win-paths-probe.txt" && grep -q "WINPATHS all passed" "$M0_OUT/win-paths-probe.txt"
}
# M8: extra sample folders: the junction backend of platform/common/extfolders.c on the real Windows (windows/ci/extfolders_probe.c): a path with a blank and an accent, the refusals, a real folder is never touched,
# only a link is removed, the files survive, removal with a file open, a missing target, a long path, a script-like reader through the junction
run_extfolders() {
    local exe="$WORK/extfolders_probe.exe" gcc_bin
    gcc_bin=$(command -v gcc 2> /dev/null || command -v x86_64-w64-mingw32-gcc 2> /dev/null)
    [ -n "$gcc_bin" ] || { echo "NOT FOUND: a C compiler for the probe on the runner"; return 1; }
    "$gcc_bin" -std=gnu11 -Wall -Wno-format-truncation -I "$(native "$HERE/../../matron/src/platform/common")" "$(native "$HERE/extfolders_probe.c")" "$(native "$HERE/../../matron/src/platform/common/extfolders.c")" -o "$(native "$exe")" || { echo "the probe did not compile"; return 1; }
    "$exe" | tee "$M0_OUT/extfolders-probe.txt"
    ! grep -q "EXTFOLDERS FAIL" "$M0_OUT/extfolders-probe.txt" && grep -q "EXTFOLDERS all passed" "$M0_OUT/extfolders-probe.txt"
}
# M8 fix: the folder picker's real code on the runner: the Explorer-style folder window is opened by picker_open, the probe waits for the window, closes it as a Cancel and checks the answer (windows/ci/picker_probe.cc).
# proves COM, the dialog object, its options and Show work; a person choosing a folder is still the owner's check
run_picker() {
    local exe="$WORK/picker_probe.exe" gpp
    gpp=$(command -v g++ 2> /dev/null || command -v x86_64-w64-mingw32-g++ 2> /dev/null)
    [ -n "$gpp" ] || { echo "NOT FOUND: a C++ compiler for the probe on the runner"; return 1; }
    "$gpp" -std=c++17 -Wall -I "$(native "$HERE/../../matron/src")" "$(native "$HERE/picker_probe.cc")" "$(native "$HERE/../../matron/src/platform/windows/folder_picker_win.cc")" -o "$(native "$exe")" -lole32 -lshell32 || { echo "the probe did not compile"; return 1; }
    timeout 90 "$exe" 2>&1 | tee "$M0_OUT/picker-probe.txt"
    ! grep -q "PICKER FAIL" "$M0_OUT/picker-probe.txt" && grep -q "PICKER all passed" "$M0_OUT/picker-probe.txt"
}
# M9 (docs/port/phase-m9.md): the PortedPlugins pack, twins' installer against the real tools, the shims, the markers
chk_twins() {
    local l="$IN_HOME/logs/norns.log" U="$IN_HOME/.local/share/SuperCollider/Extensions/PortedPlugins" bad=0 n
    grep -a -E "VERDANDI_SMOKE_TWINS|\[installer\]" "$l" 2> /dev/null | head -40
    [ -f "$IN_HOME/dust/data/verdandi_smoke/installer.lua" ] || { echo "NOT FOUND: the twins installer was not fetched"; return 1; }
    for n in AnalogChew AnalogLoss AnalogDegrade; do
        for f in "$U/Classes/$n.sc" "$U/plugins/${n}_scsynth.scx" "$U/plugins/${n}_scsynth.so"; do
            [ -f "$f" ] && echo "found: ${f#"$IN_HOME"/}" || { echo "NOT FOUND: ${f#"$IN_HOME"/}"; bad=1; }
        done
        [ ! -s "$U/plugins/${n}_scsynth.so" ] && echo "found: the marker ${n}_scsynth.so is empty (not a program)" || { echo "NOT FOUND: ${n}_scsynth.so should be empty"; bad=1; }
    done
    for f in PACK-ID.txt PACK-TARGET.txt SOURCE-OFFER.txt LICENSE-GPL-3.0.txt MARKERS-README.txt; do
        [ -f "$U/$f" ] && echo "found: PortedPlugins/$f" || { echo "NOT FOUND: PortedPlugins/$f"; bad=1; }
    done
    if find "$IN_HOME/disabled" -name '*_scsynth.so' 2> /dev/null | grep -q .; then echo "NOT FOUND (must be absent): a marker was moved to disabled by a heal"; bad=1; else echo "found: no marker was moved to disabled"; fi
    if grep -a -i -E "_scsynth\.so" "$IN_HOME/logs/launcher.log" "$IN_HOME/logs/sclang.log" "$PLUGIN_LOG" 2> /dev/null | grep -a -i -E "error|could not|cannot|wrong|moved" | grep -q .; then echo "NOT FOUND (must be absent): a log complains about a marker"; bad=1; else echo "found: no log complains about the markers (scsynth does not open them)"; fi
    has "$l" "VERDANDI_SMOKE_TWINS library-check satisfied=true missing=\\[\\]" "twins' library check passes: no 'Missing SuperCollider Libraries' screen (find -printf, class file and plug-in file of the three UGens)" || bad=1
    has "$l" "\\[installer\\] all libraries installed" "the installer itself says all libraries are installed" || bad=1
    has "$l" "VERDANDI_SMOKE_TWINS find-printf \\[.*twins.lua!\\]" "find -printf '%p!' gives its list on the bundled busybox" || bad=1
    has "$l" "VERDANDI_SMOKE_TWINS nice \\[niced\\]" "nice -n 19 <command> runs the command (a busybox applet through the shim)" || bad=1
    has "$l" "VERDANDI_SMOKE_TWINS random-tapes-scan count=4 hidden=false txt=false finished=true" "the scan of twins' random tapes (nice -n 10 find ... > /tmp/...) lists the 4 sample files of a small library, not the hidden folder and not the text file (it used to be empty on Windows: nice started System32\\find.exe)" || bad=1
    has "$l" "VERDANDI_SMOKE_TWINS sudo \\[sudoed\\]" "sudo <command> runs the command" || bad=1
    has "$l" "VERDANDI_SMOKE_TWINS timeout-nice \\[git version" "timeout -k 5 20 nice -n 19 git runs (the update check's command)" || bad=1
    has "$l" "VERDANDI_SMOKE_TWINS clone-status \\[0\\]" "a fresh clone has no local changes (line endings of the bundled git)" || bad=1
    has "$l" "VERDANDI_SMOKE_TWINS check-uptodate state=nil behind=0" "no prompt when the clone is up to date" || bad=1
    has "$l" "VERDANDI_SMOKE_TWINS check-behind state=update behind=1" "the update prompt appears when the author pushed one commit" || bad=1
    has "$l" "VERDANDI_SMOKE_TWINS check-dirty state=nil" "a tracked file with a local change silences the prompt (and nothing else does)" || bad=1
    has "$l" "VERDANDI_SMOKE_TWINS clean-again \\[0\\]" "after undoing the change the tree is clean again" || bad=1
    has "$l" "VERDANDI_SMOKE_TWINS pull state=restart behind_now=0" "K3: git pull --ff-only brought the commit; a changed .sc asks for a restart" || bad=1
    has "$l" "VERDANDI_SMOKE_TWINS after-pull-status \\[0\\] file \\[engine \\{ var two; \\}\\]" "the pull left the tree clean and the new engine file is there" || bad=1
    has "$l" "VERDANDI_SMOKE_TWINS restart returned_in=[0-9.]+s request_file=true" "the installer's restart command returns at once and leaves the restart request (it does not hang on 'Restarting...')" || bad=1
    has "$l" "VERDANDI_SMOKE_TWINS done" "the whole twins flow finished" || bad=1
    has "$M0_OUT/m6-probe.txt" "PROBE repl-ported ok" "the real server started a synth with AnalogChew, AnalogLoss and AnalogDegrade" || bad=1
    has "$M0_OUT/m6-probe.txt" "PROBE repl-twinsfind ok" "twins' own find command, typed into the norns console, finds the class file and the marker" || bad=1
    return "$bad"
}
# M10 (docs/port/phase-m10.md): the script twins with its REAL engine file (lib/engine_twins.sc, cloned at a pinned commit) on the real server, as the owner ran it: the launcher starts everything, the script is resumed,
# a short wav made here is given to both voices through the script's own parameters (engine.read), and the server is asked every few seconds if it lives. a crash is "Server 'localhost' exited with exit code ..." in
# sclang.log; WER LocalDumps writes a minidump of scsynth.exe, which windows/ci/dump_report.py reads (the module and offset of the instruction, the plug-in files that were loaded, the stack words that point into modules).
# the first scenario ("all") is the program as shipped. only when it dies are the others run (each takes out one of the three PortedPlugins UGens of the engine, in a copy of the file) to find which one it is
TW_RESULTS="$M0_OUT/twins-engine-summary.txt"
twins_scenario() { # name [sed expression applied to the engine file of this scenario's copy] [server rate] [wav: channels,rate,bits,seconds] [ext = the sample is the file with the long name under an [ext] link]
    local name="$1" patch="${2:-}" rate="${3:-}" wavspec="${4:-2,48000,16,3}" probewav="${5:-}" H="$WORK/user home twins $1" out="$M0_OUT/twins-$1" dumps
    TWINS_REPO="${TWINS_REPO:-danielrigler/twins}"; TWINS_SHA="${TWINS_SHA:-5dc6206aaae83f3b2a167acdd185578f93079e9a}"
    rm -rf "$H" "$out"; mkdir -p "$out/dumps"
    seed_home "$H"
    mkdir -p "$H/dust/audio/ci"
    if ! git clone -q "https://github.com/$TWINS_REPO" "$H/dust/code/twins" || ! git -C "$H/dust/code/twins" checkout -q "$TWINS_SHA"; then echo "NOT FETCHED: twins at $TWINS_SHA"; echo "$name: not fetched" >> "$TW_RESULTS"; return 1; fi
    if [ -n "$patch" ]; then
        cp "$H/dust/code/twins/lib/engine_twins.sc" "$out/engine_twins.sc.orig"
        sed -i -E "$patch" "$H/dust/code/twins/lib/engine_twins.sc"
        cmp -s "$out/engine_twins.sc.orig" "$H/dust/code/twins/lib/engine_twins.sc" && { echo "the patch did not change the engine file: $patch"; echo "$name: patch had no effect" >> "$TW_RESULTS"; return 1; }
    fi
    # a wav (default 3 seconds, stereo, 48 kHz, 16 bit): two sines and a little noise
    "$PYTHON" -c "
import sys, wave, struct, math, random
ch, sr, bits, secs = [int(x) for x in sys.argv[2].split(',')]
w = wave.open(sys.argv[1], 'wb'); w.setnchannels(ch); w.setsampwidth(bits // 8); w.setframerate(sr)
random.seed(1)
top = 2 ** (bits - 1) - 1
def smp(i, f): return int(top * 0.28 * math.sin(2 * math.pi * f * i / sr) + random.randint(-top // 40, top // 40))
out = bytearray()
for i in range(sr * secs):
    for c in range(ch):
        v = smp(i, 220 if c == 0 else 331)
        out += v.to_bytes(bits // 8, 'little', signed=True)
w.writeframes(bytes(out)); w.close()" "$(native "$H/dust/audio/ci/test.wav")" "$wavspec"
    [ -n "$rate" ] && printf 'rate=%s\nblock=128\n' "$rate" > "$H/audio.conf"
    cat > "$H/dust/data/system.state" <<'ST'
-- norns system state (seeded by the smoke test)
norns.state.clean_shutdown = true
norns.state.script = '/home/we/dust/code/twins/twins.lua'
norns.state.name = 'twins'
norns.state.shortname = 'twins'
norns.state.path = '/home/we/dust/code/twins/'
norns.state.data = '/home/we/dust/data/twins/'
ST
    mkdir -p "$H/dust/data/twins"
    # WER writes a minidump (type 1: with the stacks) of a crashed scsynth.exe here
    dumps="$(cygpath -w "$out/dumps" 2> /dev/null || echo "$out/dumps")"
    for k in scsynth.exe; do
        MSYS_NO_PATHCONV=1 reg add "HKLM\\SOFTWARE\\Microsoft\\Windows\\Windows Error Reporting\\LocalDumps\\$k" /v DumpFolder /t REG_EXPAND_SZ /d "$dumps" /f > /dev/null 2>&1 || echo "NOTE: LocalDumps could not be set (not an administrator?)"
        MSYS_NO_PATHCONV=1 reg add "HKLM\\SOFTWARE\\Microsoft\\Windows\\Windows Error Reporting\\LocalDumps\\$k" /v DumpType /t REG_DWORD /d 1 /f > /dev/null 2>&1
        MSYS_NO_PATHCONV=1 reg add "HKLM\\SOFTWARE\\Microsoft\\Windows\\Windows Error Reporting\\LocalDumps\\$k" /v DumpCount /t REG_DWORD /d 5 /f > /dev/null 2>&1
    done
    VERDANDI_PROBE=twins VERDANDI_PROBE_WAV="$probewav" "$PYTHON" "$(native "$HERE/maiden_probe.py")" "$(native "$H")" "$(native "$out/probe.txt")" > "$out/probe.log" 2>&1 &
    local probe_pid=$!
    if command -v timeout > /dev/null 2>&1; then
        VERDANDI_NO_SERVER_RESTART=1 timeout -k 10 330 "$APP/Verdandi$EXE" --headless --exit-after=250 --home="$(native "$H")"
    else
        VERDANDI_NO_SERVER_RESTART=1 "$APP/Verdandi$EXE" --headless --exit-after=250 --home="$(native "$H")"
    fi
    echo "scenario $name: launcher exit code $?"
    wait "$probe_pid" 2> /dev/null
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$H/logs" "$out/logs" 2> /dev/null || true
    local crashed=0 line
    line="$(grep -a -h "exited with exit code" "$H/logs/sclang.log" 2> /dev/null | head -2 | tr '\n' ' ')"
    [ -n "$line" ] && crashed=1
    grep -q "FAIL" "$out/probe.txt" 2> /dev/null && crashed=1
    ls "$out/dumps"/*.dmp > /dev/null 2>&1 && "$PYTHON" "$(native "$HERE/dump_report.py")" "$out/dumps"/*.dmp > "$out/dump-report.txt" 2>&1
    echo "--- scenario $name: probe results"; cat "$out/probe.txt" 2> /dev/null
    echo "--- scenario $name: processes at the end of the probe:"; cat "$out/probe.log" 2> /dev/null | tail -n 12
    echo "--- scenario $name: the last 60 lines of norns.log"; tail -n 60 "$H/logs/norns.log" 2> /dev/null | cut -c1-220
    echo "--- scenario $name: the last 30 lines of sclang.log"; tail -n 30 "$H/logs/sclang.log" 2> /dev/null | cut -c1-220
    echo "--- scenario $name: crash reports"; ls -la "$H/logs/crash" 2> /dev/null | head
    echo "--- scenario $name: sclang.log lines about the server"; grep -a -n -i "exited with exit code\|ERROR: \|exception in\|not installed\|FAILURE\|Class not found" "$H/logs/sclang.log" 2> /dev/null | head -12
    if [ -f "$out/dump-report.txt" ]; then echo "--- scenario $name: the minidump of scsynth.exe"; cat "$out/dump-report.txt"; else echo "--- scenario $name: no minidump"; fi
    echo "$name: crashed=$crashed ${line:-no 'exited' line}" >> "$TW_RESULTS"
    return 0
}
run_twins_engine() {
    : > "$TW_RESULTS"
    twins_scenario all
    # what the owner's PC may have that the first run has not: other server rates and sample formats (44.1 and 96 kHz, 24 bit, a long sample), and the sample as a file with a long name under an [ext] link
    twins_scenario rate44 "" 44100 "2,44100,24,20"
    twins_scenario rate96 "" 96000 "1,96000,16,8"
    twins_scenario extlong "" "" "2,48000,16,3" ext
    if grep -q "^all: crashed=1" "$TW_RESULTS"; then
        # the server died: take out the three UGens one at a time (and all of them) to find the one
        twins_scenario nochew 's/AnalogChew\.ar\(orig, chew_depth, chew_freq, chew_variance\)/orig/'
        twins_scenario noloss 's/AnalogLoss\.ar\(sig, 0\.5, 1, 0\.5, 0\.5\)/sig/'
        twins_scenario nodegrade 's/AnalogDegrade\.ar\(loss, depth, amount, variance, envelope\)/loss/'
        twins_scenario noanalog 's/AnalogChew\.ar\(orig, chew_depth, chew_freq, chew_variance\)/orig/; s/AnalogLoss\.ar\(sig, 0\.5, 1, 0\.5, 0\.5\)/sig/; s/AnalogDegrade\.ar\(loss, depth, amount, variance, envelope\)/loss/'
    fi
    echo "=== summary"; cat "$TW_RESULTS"
    return 0
}
chk_twins_engine() {
    cat "$TW_RESULTS" 2> /dev/null
    local bad=0 sc
    for sc in all rate44 rate96 extlong; do
        if grep -q "^$sc: crashed=0" "$TW_RESULTS" 2> /dev/null; then echo "found: the real twins engine ran with a sample loaded, the server lived (scenario '$sc')"; else echo "NOT FOUND: the real twins engine ran with the real server without a crash (scenario '$sc')"; bad=1; fi
    done
    return "$bad"
}
# M10: scsynth.exe is ended from outside three times (windows/ci/maiden_probe.py, VERDANDI_PROBE=kill): the launcher says so in launcher.log, starts everything again twice, then says it stops trying and leaves norns running
KILL_HOME="$WORK/user home kill"
SKILL_HOME="$WORK/user home sclang kill"
run_server_kill() {
    local out="$M0_OUT/server-kill"
    rm -rf "$KILL_HOME" "$out"; mkdir -p "$out"
    seed_home "$KILL_HOME"
    VERDANDI_PROBE=kill "$PYTHON" "$(native "$HERE/maiden_probe.py")" "$(native "$KILL_HOME")" "$(native "$out/probe.txt")" > "$out/probe.log" 2>&1 &
    local probe_pid=$!
    if command -v timeout > /dev/null 2>&1; then
        env -u VERDANDI_NO_SERVER_RESTART -u VERDANDI_SERVER_WATCH_LOG_ONLY timeout -k 10 800 "$APP/Verdandi$EXE" --headless --exit-after=640 --home="$(native "$KILL_HOME")"
    else
        env -u VERDANDI_NO_SERVER_RESTART -u VERDANDI_SERVER_WATCH_LOG_ONLY "$APP/Verdandi$EXE" --headless --exit-after=640 --home="$(native "$KILL_HOME")"
    fi
    echo "launcher exit code $?"
    wait "$probe_pid" 2> /dev/null
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$KILL_HOME/logs" "$out/logs" 2> /dev/null || true
    return 0
}
chk_server_kill() {
    local out="$M0_OUT/server-kill" bad=0 want
    echo "--- the probe:"; cat "$out/probe.txt" 2> /dev/null
    echo "--- launcher.log (the lines about the server):"; grep -a -i "scsynth\|round\|restart" "$KILL_HOME/logs/launcher.log" 2> /dev/null | head -40
    for want in kill-1-up kill-1-done kill-1-restarted kill-1-logged kill-2-up kill-2-done kill-2-restarted kill-2-logged kill-3-up kill-3-done kill-3-gave-up kill-3-no-round-4 kill-3-norns-alive kill-3-message kill-notes kill-done; do
        has "$out/probe.txt" "PROBE $want ok" "$want" || bad=1
    done
    return "$bad"
}
run_sclang_kill() {
    local out="$M0_OUT/sclang-kill"
    rm -rf "$SKILL_HOME" "$out"; mkdir -p "$out"
    seed_home "$SKILL_HOME"
    VERDANDI_PROBE=kill VERDANDI_KILL_WHO=sclang "$PYTHON" "$(native "$HERE/maiden_probe.py")" "$(native "$SKILL_HOME")" "$(native "$out/probe.txt")" > "$out/probe.log" 2>&1 &
    local probe_pid=$!
    if command -v timeout > /dev/null 2>&1; then
        env -u VERDANDI_NO_SERVER_RESTART -u VERDANDI_SERVER_WATCH_LOG_ONLY timeout -k 10 800 "$APP/Verdandi$EXE" --headless --exit-after=640 --home="$(native "$SKILL_HOME")"
    else
        env -u VERDANDI_NO_SERVER_RESTART -u VERDANDI_SERVER_WATCH_LOG_ONLY "$APP/Verdandi$EXE" --headless --exit-after=640 --home="$(native "$SKILL_HOME")"
    fi
    echo "launcher exit code $?"
    wait "$probe_pid" 2> /dev/null
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$SKILL_HOME/logs" "$out/logs" 2> /dev/null || true
    return 0
}
chk_sclang_kill() {
    local out="$M0_OUT/sclang-kill" bad=0 want
    echo "--- the probe:"; cat "$out/probe.txt" 2> /dev/null
    echo "--- launcher.log (the lines about the server):"; grep -a -i "sclang\|round\|restart" "$SKILL_HOME/logs/launcher.log" 2> /dev/null | head -40
    for want in kill-1-up kill-1-done kill-1-restarted kill-1-logged kill-2-up kill-2-done kill-2-restarted kill-2-logged kill-3-up kill-3-done kill-3-gave-up kill-3-no-round-4 kill-3-norns-alive kill-3-message kill-notes kill-done; do
        has "$out/probe.txt" "PROBE $want ok" "$want" || bad=1
    done
    return "$bad"
}
# M21: a second copy of Verdandi must not touch the logs of the running one (it used to rotate launcher.log before it found out it was the second copy)
TWO_HOME="$WORK/user home two copies"
run_two_copies() {
    local out="$M0_OUT/two-copies"
    rm -rf "$TWO_HOME" "$out"; mkdir -p "$out" "$TWO_HOME/logs"
    seed_home "$TWO_HOME"
    printf 'OLD-LAUNCHER-LOG-1\n' > "$TWO_HOME/logs/launcher.log"
    printf 'OLD-LAUNCHER-LOG-2\n' > "$TWO_HOME/logs/launcher.1.log"
    printf 'OLD-NORNS-LOG-1\n' > "$TWO_HOME/logs/norns.log"
    ( if command -v timeout > /dev/null 2>&1; then timeout -k 10 200 "$APP/Verdandi$EXE" --headless --exit-after=90 --home="$(native "$TWO_HOME")"; else "$APP/Verdandi$EXE" --headless --exit-after=90 --home="$(native "$TWO_HOME")"; fi ) > "$out/first.out" 2>&1 &
    local first=$!
    local i
    for i in $(seq 1 60); do grep -a -q "norns.exe started" "$TWO_HOME/logs/launcher.log" 2> /dev/null && break; sleep 1; done
    sleep 8
    { ls -l --time-style=full-iso "$TWO_HOME/logs" 2> /dev/null | awk '{print $5, $9}'; } > "$out/before.txt"
    cp "$TWO_HOME/logs/launcher.1.log" "$out/launcher.1.before" 2> /dev/null
    "$APP/Verdandi$EXE" --headless --home="$(native "$TWO_HOME")" > "$out/second.out" 2>&1
    echo "second copy exit code $?" > "$out/second.code"
    { ls -l --time-style=full-iso "$TWO_HOME/logs" 2> /dev/null | awk '{print $5, $9}'; } > "$out/after.txt"
    wait "$first" 2> /dev/null
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$TWO_HOME/logs" "$out/logs" 2> /dev/null || true
    return 0
}
chk_two_copies() {
    local out="$M0_OUT/two-copies" L="$M0_OUT/two-copies/logs" bad=0
    cat "$out/second.code" 2> /dev/null
    echo "--- the logs, before and after the second copy:"; cat "$out/before.txt" "$out/after.txt" 2> /dev/null
    has "$out/second.code" "exit code 3" "the second copy ended at once (code 3)" || bad=1
    has "$L/launcher.1.log" "OLD-LAUNCHER-LOG-1" "launcher.1.log is still the log of the start before (it was not pushed out by the second copy)" || bad=1
    has "$L/launcher.2.log" "OLD-LAUNCHER-LOG-2" "launcher.2.log is the one before that" || bad=1
    has "$L/launcher.log" "a second copy of Verdandi was started" "the second copy wrote one line into the log of the running one" || bad=1
    has "$L/launcher.log" "norns.exe started" "and the log of the running copy is still there" || bad=1
    has "$L/norns.1.log" "OLD-NORNS-LOG-1" "norns.log was rotated once, by the first copy only" || bad=1
    [ ! -f "$L/norns.2.log" ] && echo "found: no second rotation of norns.log" || { echo "NOT FOUND: norns.2.log must not exist"; bad=1; }
    return "$bad"
}
# M21: a tape recording that runs when norns ends is closed first (a file cut off by the end of the process has the length zero). one run per way of ending
run_tape_case() { # mode
    local mode="$1" H="${TAPE_HOME_BASE:-$WORK/user home tape} $1" out="$M0_OUT/${TAPE_SUB:-tape}/$1" after=170
    rm -rf "$H" "$out"; mkdir -p "$out"
    seed_home "$H"
    mkdir -p "$H/dust/audio/tape"
    [ "$mode" = launcher ] && after=60
    VERDANDI_PROBE=tape VERDANDI_TAPE_END="$mode" "$PYTHON" "$(native "$HERE/maiden_probe.py")" "$(native "$H")" "$(native "$out/probe.txt")" > "$out/probe.log" 2>&1 &
    local probe_pid=$!
    if command -v timeout > /dev/null 2>&1; then
        env -u VERDANDI_NO_SERVER_RESTART timeout -k 10 $((after + 120)) "$APP/Verdandi$EXE" --headless --exit-after=$after --home="$(native "$H")"
    else
        env -u VERDANDI_NO_SERVER_RESTART "$APP/Verdandi$EXE" --headless --exit-after=$after --home="$(native "$H")"
    fi
    wait "$probe_pid" 2> /dev/null
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$H/logs" "$out/logs" 2> /dev/null || true
    cp "$H/dust/audio/tape/m21.wav" "$out/m21.wav" 2> /dev/null || true
}
run_tape() {
    local m
    for m in restart quit shutdown launcher; do run_tape_case "$m"; done
    return 0
}
chk_tape() { # mode
    local mode="$1" out="$M0_OUT/${TAPE_SUB:-tape}/$1" bad=0
    echo "=== tape, ended by: $mode"
    cat "$out/probe.txt" 2> /dev/null
    grep -a -E "^tape:|ends with exit code|Tape::writer" "$out/logs/norns.log" 2> /dev/null | head -6
    has "$out/probe.txt" "PROBE tape-recording ok" "the tape was recording when norns was ended" || bad=1
    "$PYTHON" "$(native "$HERE/wav_check.py")" "$(native "$out/m21.wav")" 192000 || bad=1
    return "$bad"
}
# M10: a long file name under an [ext] link (the probe of the scenario 'all' made it): matron's audio.file_info and crone's Tape Reader open it; the log has no 'cannot open sndfile'
chk_longpath() {
    local bad=0 t="$M0_OUT/twins-all"
    has "$t/probe.txt" "PROBE twins-ext-add ok" "a folder with a long name was linked as [ext]" || bad=1
    has "$t/probe.txt" "PROBE twins-longpath-info ok" "audio.file_info opens a file whose whole path is over 260 characters, under an [ext] link" || bad=1
    has "$t/probe.txt" "PROBE twins-longpath-tape ok" "the Tape Reader was asked to play it" || bad=1
    if grep -a -q "Tape Reader:: cannot open sndfile" "$t/logs/norns.log" 2> /dev/null; then echo "NOT FOUND (must be absent): 'Tape Reader:: cannot open sndfile' in norns.log"; grep -a "cannot open sndfile" "$t/logs/norns.log" | head -3; bad=1; else echo "found: the Tape Reader opened the long path (no 'cannot open sndfile' in norns.log)"; fi
    return "$bad"
}
# M11: every page of the menu in the real norns.exe (windows/ci/maiden_probe.py, probe repl-menu-pages): no error in init, redraw, enc, key, deinit
chk_menu_pages() {
    grep -a "repl-menu-pages\|VT_PAGE" "$M0_OUT/m6-probe.txt" 2> /dev/null | cut -c1-600
    has "$M0_OUT/m6-probe.txt" "PROBE repl-menu-pages ok" "every page of the menu ran its init, redraw, encoders, keys and deinit without an error in the real program"
}
# M11: a fast turning of the drawn encoder knobs, measured in the real window code (headless: SDL's dummy video driver, so a draw is cheaper than on a screen): the throttled way (the program as shipped) and the old
# way (VERDANDI_ENC_THROTTLE=0: one draw per turn). the line "enc display: ..." of norns.log says how long a turn waited in the queue and how long after the first turn the last draw was
run_enc_burst() {
    local mode H out
    for mode in throttled oldway; do
        H="$WORK/user home burst $mode"; out="$M0_OUT/enc-burst-$mode"
        rm -rf "$H" "$out"; mkdir -p "$out"
        seed_home "$H"
        VERDANDI_PROBE=burst "$PYTHON" "$(native "$HERE/maiden_probe.py")" "$(native "$H")" "$(native "$out/probe.txt")" > "$out/probe.log" 2>&1 &
        local probe_pid=$!
        if [ "$mode" = oldway ]; then export VERDANDI_ENC_THROTTLE=0; else unset VERDANDI_ENC_THROTTLE; fi
        # the old way draws once per turn and takes a good part of the time (the report line comes after the last of 4000 draws): it is given longer before the program is stopped, so that a slow runner does not cut it off (M13: it did, twice)
        local after=80; [ "$mode" = oldway ] && after=170
        if command -v timeout > /dev/null 2>&1; then
            timeout -k 10 $((after + 120)) "$APP/Verdandi$EXE" --headless --exit-after=$after --home="$(native "$H")"
        else
            "$APP/Verdandi$EXE" --headless --exit-after=$after --home="$(native "$H")"
        fi
        unset VERDANDI_ENC_THROTTLE
        wait "$probe_pid" 2> /dev/null
        if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
        cp -r "$H/logs" "$out/logs" 2> /dev/null || true
    done
    return 0
}
chk_enc_burst() {
    local bad=0 mode line
    for mode in throttled oldway; do
        echo "--- $mode: $(cat "$M0_OUT/enc-burst-$mode/probe.txt" 2> /dev/null | tr '\n' ' ')"
        line="$(grep -a -h "enc display:" "$M0_OUT/enc-burst-$mode/logs/norns.log" 2> /dev/null | tail -1)"
        echo "    $line"
        [ -n "$line" ] || { echo "NOT FOUND: the line 'enc display:' in the $mode run"; bad=1; }
    done
    line="$(grep -a -h "enc display:" "$M0_OUT/enc-burst-throttled/logs/norns.log" 2> /dev/null | tail -1)"
    # the throttled run: far fewer draws than turns, no turn waited long in the queue, the last draw within a second of the first turn
    if [ -n "$line" ]; then
        local turns draws wait last
        turns=$(echo "$line" | sed -E 's/.*: ([0-9]+) turns.*/\1/'); draws=$(echo "$line" | sed -E 's/.* ([0-9]+) draws.*/\1/')
        wait=$(echo "$line" | sed -E 's/.*a turn waited ([0-9]+) ms.*/\1/'); last=$(echo "$line" | sed -E 's/.*the last draw ([0-9]+) ms after.*/\1/')
        [ "$turns" -ge 3000 ] && echo "found: $turns turns reached the window" || { echo "NOT FOUND: 3000 or more turns in the throttled run ($turns)"; bad=1; }
        [ "$draws" -lt $((turns / 4)) ] && echo "found: $draws draws for $turns turns" || { echo "NOT FOUND: fewer than a quarter as many draws as turns ($draws of $turns)"; bad=1; }
        [ "$wait" -le 1000 ] && echo "found: a turn waited $wait ms in the queue at the most" || { echo "NOT FOUND: no turn waits more than a second ($wait ms)"; bad=1; }
        [ "$last" -le 3000 ] && echo "found: the last draw came $last ms after the first turn" || { echo "NOT FOUND: the last draw within 3 s of the first turn ($last ms)"; bad=1; }
    fi
    return "$bad"
}
# M12: the AUDIO page with a very long device name, drawn by the real program (windows/ci/maiden_probe.py, probe repl-audio-shot): the pictures are not blank and are copied to the output of the run, where they can be looked at
chk_audio_shot() {
    local d="$IN_HOME/dust/data/verdandi_smoke" bad=0 f
    has "$M0_OUT/m6-probe.txt" "PROBE repl-audio-shot ok" "the AUDIO page was drawn with a long device name" || bad=1
    mkdir -p "$M0_OUT/audio-page"
    for f in audio_page_long audio_page_short; do
        if [ -f "$d/$f.png" ]; then
            cp "$d/$f.png" "$M0_OUT/audio-page/$f.png"
            "$PYTHON" "$(native "$HERE/png_nonblank.py")" "$(native "$d/$f.png")" && echo "found: $f.png is not blank ($(wc -c < "$d/$f.png") bytes)" || { echo "NOT FOUND: $f.png has content"; bad=1; }
        else
            echo "NOT FOUND: $f.png in $d"; bad=1
        fi
    done
    return "$bad"
}
# M13: the virtual arc in the real program (windows/ci/maiden_probe.py, VERDANDI_PROBE=arc; the program runs with VERDANDI_TEST_HOOKS=1): the arc window opens like the ARC button opens it, a picture of it with the LEDs off, a small script
# (windows/ci/arcprobe.lua) draws on the rings and counts the deltas and keys, a wheel notch, a drag, a ring press and mapped turns are sent through the functions the mouse events call, a picture with the LEDs lit, the window is closed and opened again
run_arc_probe() {
    local H="$WORK/user home arc" out="$M0_OUT/arc"
    rm -rf "$H" "$out"; mkdir -p "$out"
    seed_home "$H"
    mkdir -p "$H/dust/code/arcprobe"
    cp "$HERE/arcprobe.lua" "$H/dust/code/arcprobe/arcprobe.lua"
    VERDANDI_PROBE=arc "$PYTHON" "$(native "$HERE/maiden_probe.py")" "$(native "$H")" "$(native "$out/probe.txt")" > "$out/probe.log" 2>&1 &
    local probe_pid=$!
    export VERDANDI_TEST_HOOKS=1
    if command -v timeout > /dev/null 2>&1; then
        timeout -k 10 840 "$APP/Verdandi$EXE" --headless --exit-after=700 --home="$(native "$H")"
    else
        "$APP/Verdandi$EXE" --headless --exit-after=700 --home="$(native "$H")"
    fi
    unset VERDANDI_TEST_HOOKS
    wait "$probe_pid" 2> /dev/null
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$H/logs" "$out/logs" 2> /dev/null || true
    cp "$H"/arc_window_*.png "$out/" 2> /dev/null || true
    return 0
}
chk_arc() {
    local bad=0 out="$M0_OUT/arc" f p
    cat "$out/probe.txt" 2> /dev/null
    for p in arc-up arc-open arc-device arc-shot-dark arc-script arc-input-sent arc-wheel arc-drag arc-press arc-mapped arc-ud-sent arc-ud-up arc-ud-down arc-ud-shift arc-ud-ctrl arc-trail-runs arc-trail-fades arc-trail-stops arc-trail-stop-left arc-trail-stop-right arc-trail-button-goes-on arc-trail-stop-close arc-trail-live-off arc-trail-live-on arc-push-trail-off arc-push-trail-runs arc-push-trail-fades arc-push-trail-stop-touch arc-push-trail-push-on arc-push-trail-other-touch arc-push-no-touch-notes arc-push-smooth-flick arc-push-smooth-final arc-push-log-lines arc-push-lag-100 arc-push-lag-160 arc-push-lag-350 arc-push-m65-same-length arc-push-m65-weak arc-push-held-still arc-push-slow-no-coast arc-push-grab arc-push-reverse arc-push-turn-before-touch arc-push-grab-by-turn arc-push-lag-64 arc-trail-num1 arc-trail-num64-runs arc-trail64-stop-left arc-trail64-stop-right arc-trail64-stop-touch arc-trail64-push-on arc-trail64-stop-by-turn arc-trail64-stop-close arc-trail64-stop-script arc-key-map-hold arc-key-map-note arc-key-map-latch arc-key-map-with-mouse arc-key-map-latch-with-mouse arc-key-map-trail arc-key-left arc-key-latch arc-rot-same-events arc-rot-turns arc-shot-lit arc-close arc-reopen; do
        has "$out/probe.txt" "PROBE $p ok" "the arc check '$p'" || bad=1
    done
    for f in arc_window_0 arc_window_1; do
        if [ -f "$out/$f.png" ]; then
            "$PYTHON" "$(native "$HERE/png_nonblank.py")" "$(native "$out/$f.png")" && echo "found: $f.png is not blank ($(wc -c < "$out/$f.png") bytes)" || { echo "NOT FOUND: $f.png has content"; bad=1; }
        else
            echo "NOT FOUND: $f.png in $out"; bad=1
        fi
    done
    # the picture with the script's LEDs must differ from the dark one: the LEDs the script drew are in the window
    if [ -f "$out/arc_window_0.png" ] && [ -f "$out/arc_window_1.png" ]; then
        if cmp -s "$out/arc_window_0.png" "$out/arc_window_1.png"; then echo "NOT FOUND: the lit picture differs from the dark one (the script's LEDs did not reach the window)"; bad=1; else echo "found: the picture with the script's LEDs differs from the dark one"; fi
    fi
    has "$out/logs/norns.log" "arc test: picture" "the window saved its picture" || bad=1
    # the five drags up and down: the drag was held with the mouse captured until the release, and both are off after it (the program logs one line for each)
    if [ "$(grep -a -c 'arc test: updown drag ring.*drag held and capture asked until the release: yes, after the release: capture off drag off' "$out/logs/norns.log" 2> /dev/null)" = 5 ]; then echo "found: five drags up and down held the capture until the release and let it go after it"; else echo "NOT FOUND: five 'updown drag ... capture off drag off' lines in norns.log"; grep -a 'arc test: updown drag' "$out/logs/norns.log" 2> /dev/null | cut -c1-260; bad=1; fi
    return "$bad"
}
# M57: SHARE GRID and SHARE ARC in the real program (windows/ci/maiden_probe.py, VERDANDI_PROBE=share; VERDANDI_TEST_HOOKS=1): an OSC client of the probe plays the other program (a Max for Live device): blocked by a held port, the list, the LEDs, the keys, the encoders, the hand-over back to norns
run_share_probe() {
    local H="$WORK/user home share" out="$M0_OUT/share"
    rm -rf "$H" "$out"; mkdir -p "$out"
    seed_home "$H"
    mkdir -p "$H/dust/code/arcprobe"
    cp "$HERE/arcprobe.lua" "$H/dust/code/arcprobe/arcprobe.lua" # M59: counts what norns gets when SHARE ARC goes off in the middle of a trail
    VERDANDI_PROBE=share "$PYTHON" "$(native "$HERE/maiden_probe.py")" "$(native "$H")" "$(native "$out/probe.txt")" > "$out/probe.log" 2>&1 &
    local probe_pid=$!
    export VERDANDI_TEST_HOOKS=1
    if command -v timeout > /dev/null 2>&1; then
        timeout -k 10 400 "$APP/Verdandi$EXE" --headless --exit-after=240 --home="$(native "$H")"
    else
        "$APP/Verdandi$EXE" --headless --exit-after=240 --home="$(native "$H")"
    fi
    unset VERDANDI_TEST_HOOKS
    wait "$probe_pid" 2> /dev/null
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$H/logs" "$out/logs" 2> /dev/null || true
    return 0
}
chk_share() {
    local bad=0 out="$M0_OUT/share" p
    cat "$out/probe.txt" 2> /dev/null
    for p in share-up share-off-at-start share-blocked m70-share-blocked-row share-on m70-share-on-row share-hidden share-list share-info share-leds share-key share-arc-on share-arc-hidden share-arc-list share-arc-delta share-arc-key share-arc-button share-arc-button-latch share-arc-rot share-arc-trail share-arc-trail-stop-press share-arc-trail-button share-arc-script share-arc-trail-stop-off share-arc-trail-stop-on share-remove share-back share-list-after share-close share-port-free; do
        has "$out/probe.txt" "PROBE $p ok" "the share check '$p'" || bad=1
    done
    return "$bad"
}
# M71: SHARE of real grids in the real program (windows/ci/maiden_probe.py, VERDANDI_PROBE=sharereal; VERDANDI_TEST_HOOKS=1): a fake 128 and a fake 256, an OSC client plays the other program: a blocked port names the program, both grids
# shared at once, LEDs and keys both ways, removed from scripts and given back, unplug and replug while shared, ten times on and off (the same steps as linux/tests/probe_share_real.lua)
run_sharereal_probe() {
    local H="$WORK/user home sharereal" out="$M0_OUT/sharereal"
    rm -rf "$H" "$out"; mkdir -p "$out"
    seed_home "$H"
    VERDANDI_PROBE=sharereal "$PYTHON" "$(native "$HERE/maiden_probe.py")" "$(native "$H")" "$(native "$out/probe.txt")" > "$out/probe.log" 2>&1 &
    local probe_pid=$!
    export VERDANDI_TEST_HOOKS=1
    if command -v timeout > /dev/null 2>&1; then
        timeout -k 10 400 "$APP/Verdandi$EXE" --headless --exit-after=300 --home="$(native "$H")"
    else
        "$APP/Verdandi$EXE" --headless --exit-after=300 --home="$(native "$H")"
    fi
    unset VERDANDI_TEST_HOOKS
    wait "$probe_pid" 2> /dev/null
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$H/logs" "$out/logs" 2> /dev/null || true
    return 0
}
chk_sharereal() {
    local bad=0 out="$M0_OUT/sharereal" p
    cat "$out/probe.txt" 2> /dev/null
    for p in m71-up m71-lib m71-two-real-grids m71-off-at-start m71-serials-differ m71-script-keys-before m71-blocked m71-blocked-row m71-blocked-still-script m71-two-shared m71-removed m71-slot-kept m71-on-row m71-list m71-leds m71-keys-to-other m71-keys-not-to-script m71-given-back m71-leds-cleared m71-keys-after-back m71-unplug m71-replug m71-led-after-replug m71-keys-after-replug m71-ten-times m71-after-ten m71-all-off m72-dark-at-once m72-other-lights m72-layout-back; do
        has "$out/probe.txt" "PROBE $p ok" "the real-grid share check '$p'" || bad=1
    done
    return "$bad"
}
# M50 stage 1: the virtual grid on Windows in the real program (windows/ci/maiden_probe.py, VERDANDI_PROBE=vgrid; the program runs with VERDANDI_TEST_HOOKS=1), together with two fake real grids (a 128 and a 256): the GRID action opens the window,
# the device is listed with serial m0000001, a small script (windows/ci/vgridprobe.lua) lights a diagonal and records keys, the window is clicked through the function the mouse events call (docs/port/phase-m50-1.md), pictures are saved
run_vgrid_probe() {
    local H="$WORK/user home vgrid" out="$M0_OUT/vgrid"
    rm -rf "$H" "$out"; mkdir -p "$out"
    seed_home "$H"
    mkdir -p "$H/dust/code/vgridprobe"
    cp "$HERE/vgridprobe.lua" "$H/dust/code/vgridprobe/vgridprobe.lua"
    mkdir -p "$H/dust/code/vgridswitch"
    cp "$HERE/vgridswitch.lua" "$H/dust/code/vgridswitch/vgridswitch.lua"
    VERDANDI_PROBE=vgrid "$PYTHON" "$(native "$HERE/maiden_probe.py")" "$(native "$H")" "$(native "$out/probe.txt")" > "$out/probe.log" 2>&1 &
    local probe_pid=$!
    export VERDANDI_TEST_HOOKS=1
    if command -v timeout > /dev/null 2>&1; then
        timeout -k 10 1000 "$APP/Verdandi$EXE" --headless --exit-after=840 --home="$(native "$H")"
    else
        "$APP/Verdandi$EXE" --headless --exit-after=840 --home="$(native "$H")"
    fi
    local rc=$?
    unset VERDANDI_TEST_HOOKS
    echo "$rc" > "$out/exit_code.txt"
    wait "$probe_pid" 2> /dev/null
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$H/logs" "$out/logs" 2> /dev/null || true
    cp "$H"/grid_window_*.png "$out/" 2> /dev/null || true
    cp "$H"/fakedev-grid-*.log "$out/" 2> /dev/null || true
    return 0
}
chk_vgrid() {
    local bad=0 out="$M0_OUT/vgrid" f p
    cat "$out/probe.txt" 2> /dev/null
    for p in vgrid-up vgrid-fakes vgrid-open vgrid-device vgrid-shot-dark vgrid-script vgrid-shot-lit vgrid-key vgrid-latch vgrid-size-256 vgrid-size-64 vgrid-size-128 vgrid-script-told vgrid-close vgrid-reopen vgrid-rounds vgrid-w2-rotate vgrid-w2-rotkeys vgrid-w2-rotsize vgrid-w2-shift vgrid-w2-esc vgrid-w2-chord vgrid-w2-focus vgrid-w3-base vgrid-w3-script vgrid-w3-slots vgrid-w3-keyup vgrid-w3-leds vgrid-w3-virtualkey vgrid-w3-saved vgrid-w3-back vgrid-w3-rounds vgrid-w3-replug vgrid-w4-param vgrid-w4-visible vgrid-w4-keptnow vgrid-w4-open vgrid-w4-visible-open vgrid-w4-nocopy vgrid-w4-keys vgrid-w4-saved vgrid-w4-live vgrid-w4-back vgrid-w4-restore; do
        has "$out/probe.txt" "PROBE $p ok" "the virtual grid check '$p'" || bad=1
    done
    for f in grid_window_0 grid_window_1; do
        if [ -f "$out/$f.png" ]; then
            "$PYTHON" "$(native "$HERE/png_nonblank.py")" "$(native "$out/$f.png")" && echo "found: $f.png is not blank ($(wc -c < "$out/$f.png") bytes)" || { echo "NOT FOUND: $f.png has content"; bad=1; }
        else
            echo "NOT FOUND: $f.png in $out"; bad=1
        fi
    done
    # the picture with the script's diagonal must differ from the dark one: the script's LEDs reached the window through the pipe and libmonome
    if [ -f "$out/grid_window_0.png" ] && [ -f "$out/grid_window_1.png" ]; then
        if cmp -s "$out/grid_window_0.png" "$out/grid_window_1.png"; then echo "NOT FOUND: the lit picture differs from the dark one (the script's LEDs did not reach the window)"; bad=1; else echo "found: the picture with the script's LEDs differs from the dark one"; fi
    fi
    has "$out/logs/norns.log" "grid test: picture" "the window saved its picture" || bad=1
    has "$out/logs/norns.log" "grid test: size button 3 clicked" "the size button was clicked through the window's own handler" || bad=1
    # the virtual grid's device recorded its LED traffic: the script's drawing arrived in the device (one 'leds' line at least) and libmonome opened the pipe ('connected')
    if ls "$out"/fakedev-grid-*.log > /dev/null 2>&1; then
        local n; n=$(cat "$out"/fakedev-grid-*.log | grep -a -c " leds lit=[1-9]")
        [ "$n" -ge 1 ] && echo "found: the devices recorded $n LED writes with lit keys" || { echo "NOT FOUND: no LED write with lit keys in the device logs"; bad=1; }
        grep -a -q " connected " "$out"/fakedev-grid-*.log && echo "found: libmonome opened the pipe of a grid" || { echo "NOT FOUND: no 'connected' line in the device logs"; bad=1; }
    else
        echo "NOT FOUND: no fakedev-grid-*.log (the devices record when the program runs with the test hooks)"; bad=1
    fi
    # the program ended by itself with the window open: normal exit
    has "$out/logs/norns.log" "norns.exe ends with exit code 0|ends with exit code 0" "norns.exe ended normally with the grid window open" || bad=1
    # no crash report: the program writes one to <home>/logs/crash/ when it dies (a text search for "crash" or "fault" in the logs finds harmless words such as "default")
    if ls "$out/logs/crash"/* > /dev/null 2>&1; then echo "NOT FOUND: a clean run (crash reports exist):"; ls -l "$out/logs/crash"; bad=1; else echo "found: no crash report"; fi
    return "$bad"
}
# M66 (windows/ci/maiden_probe.py, VERDANDI_PROBE=m66, docs/port/phase-m66.md): the four look colours of the grid and arc windows (rows, defaults, pictures, ui.conf, presets) and the places of the two windows (saved per window,
# put back, moved onto a screen, kept at a new size and at ROT, RESET WINDOWS). the program runs with VERDANDI_TEST_HOOKS=1 and a script that lights the grid's diagonal
run_m66_probe() {
    local H="$WORK/user home m66" out="$M0_OUT/m66"
    rm -rf "$H" "$out"; mkdir -p "$out"
    seed_home "$H"
    mkdir -p "$H/dust/code/vgridprobe"
    cp "$HERE/vgridprobe.lua" "$H/dust/code/vgridprobe/vgridprobe.lua"
    VERDANDI_PROBE=m66 "$PYTHON" "$(native "$HERE/maiden_probe.py")" "$(native "$H")" "$(native "$out/probe.txt")" > "$out/probe.log" 2>&1 &
    local probe_pid=$!
    export VERDANDI_TEST_HOOKS=1
    if command -v timeout > /dev/null 2>&1; then
        timeout -k 10 1080 "$APP/Verdandi$EXE" --headless --exit-after=900 --home="$(native "$H")"
    else
        "$APP/Verdandi$EXE" --headless --exit-after=900 --home="$(native "$H")"
    fi
    local rc=$?
    unset VERDANDI_TEST_HOOKS
    echo "$rc" > "$out/exit_code.txt"
    wait "$probe_pid" 2> /dev/null
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$H/logs" "$out/logs" 2> /dev/null || true
    cp "$H"/grid_window_*.png "$H"/arc_window_*.png "$H"/pane_report.log "$H"/ui.conf "$out/" 2> /dev/null || true
    return 0
}
chk_m66() {
    local bad=0 out="$M0_OUT/m66" p
    cat "$out/probe.txt" 2> /dev/null
    for p in m66-up m66-rows m66-defaults m66-screen-rows m66-script m66-auto m66-grid-default m66-arc-default m66-grid-live m66-arc-live m66-ui-conf m66-preset-file m66-preset-default-again m66-preset-load m66-old-preset m66-pos-saved m66-pos-restored m66-pos-size m66-pos-offscreen m66-reset m66-pos-rot m67-unlit-default m67-unlit-dark-plate m69-empty-notint m67-mid-levels m68-levels-grid m68-levels-arc m69-grid-contrast m69-grid-empty-neutral m69-grid-empty-flat m69-arc-empty-neutral m69-arc-contrast m70-dark-hue m70-not-connected m67-reset-size m67-reset-keys m68-size-saved m68-size-reopen m68-size-keys m68-size-rot m68-size-rot-back m68-reset-size; do
        has "$out/probe.txt" "PROBE $p ok" "the M66/M67/M68 check '$p'" || bad=1
    done
    if ls "$out/logs/crash"/* > /dev/null 2>&1; then echo "NOT FOUND: a clean run (crash reports exist):"; ls -l "$out/logs/crash"; bad=1; else echo "found: no crash report"; fi
    return "$bad"
}
# M15: cheat codes 2 on the owner's route (windows/ci/maiden_probe.py, VERDANDI_PROBE=cc2, docs/port/phase-m15.md): maiden installs cheat_codes_2 (with its git submodule lib/nb) and nb, util.file_exists is true for folders,
# the old check (io.open only) reproduces the owner's failure (the script's own fail_state-nb screen is loaded inside the load, then "MISSING INCLUDE: lib/cc_pattern_time"), the real one loads the script,
# and maiden.log says what the install did. needs the network (the catalog and GitHub): without it the check says SKIP
run_cc2_probe() {
    local H="$WORK/user home cc2" out="$M0_OUT/cc2"
    rm -rf "$H" "$out"; mkdir -p "$out"
    seed_home "$H"
    VERDANDI_PROBE=cc2 "$PYTHON" "$(native "$HERE/maiden_probe.py")" "$(native "$H")" "$(native "$out/probe.txt")" > "$out/probe.log" 2>&1 &
    local probe_pid=$!
    if command -v timeout > /dev/null 2>&1; then
        timeout -k 10 420 "$APP/Verdandi$EXE" --headless --exit-after=300 --home="$(native "$H")"
    else
        "$APP/Verdandi$EXE" --headless --exit-after=300 --home="$(native "$H")"
    fi
    wait "$probe_pid" 2> /dev/null
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe //IM maiden.exe > /dev/null 2>&1 || true; fi
    cp -r "$H/logs" "$out/logs" 2> /dev/null || true
    return 0
}
chk_cc2() {
    local bad=0 out="$M0_OUT/cc2" p L="$M0_OUT/cc2/logs/norns.log" M="$M0_OUT/cc2/logs/maiden.log"
    cat "$out/probe.txt" 2> /dev/null
    if grep -a -q "PROBE cc2-network SKIP" "$out/probe.txt" 2> /dev/null; then echo "SKIP: no network on the runner: the cheat codes 2 check was not made"; return 77; fi
    for p in cc2-up cc2-catalog cc2-install cc2-submodule cc2-nb-install cc2-file-exists cc2-old-way-ran cc2-load cc2-stays cc2-remove; do
        has "$out/probe.txt" "PROBE $p ok" "the cheat codes 2 check '$p'" || bad=1
    done
    # the reproduction: with the old check the script's own screen is loaded inside the load and the next include fails (the owner's log, in the owner's order: the load, the nested fail_state load, MISSING INCLUDE,
    # "load fail" with cheat_codes_2.lua:84); after it, with the real check, the includes run through to the script's own copy of nb
    grep -a -n -E "script load: .*cheat_codes_2.lua|script load: .*fail_state-nb.lua|MISSING INCLUDE: lib/cc_pattern_time|load fail" "$L" | head -6 | sed 's/^/    /'
    local missing_at nb_at
    missing_at="$(grep -a -n 'MISSING INCLUDE: lib/cc_pattern_time' "$L" | tail -1 | cut -d: -f1)"
    nb_at="$(grep -a -n 'including .*cheat_codes_2/lib/nb/lib/nb.lua' "$L" | head -1 | cut -d: -f1)"
    if [ -n "$missing_at" ] && grep -a -q 'script load: .*cheat_codes_2/lib/fail_state-nb.lua' "$L"; then echo "found: the old check reproduces the owner's failure (fail_state-nb.lua loaded inside the load, then MISSING INCLUDE: lib/cc_pattern_time)"; else echo "NOT FOUND: the reproduction with the old util.file_exists (fail_state-nb.lua, then MISSING INCLUDE: lib/cc_pattern_time)"; bad=1; fi
    if [ -n "$nb_at" ] && [ -n "$missing_at" ] && [ "$nb_at" -gt "$missing_at" ]; then echo "found: afterwards, with the real util.file_exists, the script went on to include its own lib/nb/lib/nb.lua (no MISSING INCLUDE after the old run)"; else echo "NOT FOUND: including .../cheat_codes_2/lib/nb/lib/nb.lua after the old run in norns.log (missing at line '$missing_at', nb at '$nb_at')"; bad=1; fi
    # maiden.log: what the install did, and what the removal did
    grep -a -E "install:|remove:" "$M" 2> /dev/null | head -8 | sed 's/^/    /'
    if grep -a -q 'install: cheat_codes_2 from https://github.com/dndrks/cheat_codes_2 into' "$M" && grep -a -q 'install: cheat_codes_2 done in .*submodule lib/nb: [1-9][0-9]* files' "$M"; then echo "found: maiden.log says the install started, finished, and that the submodule lib/nb came with it"; else echo "NOT FOUND: the install lines of cheat_codes_2 in maiden.log"; bad=1; fi
    grep -a -q 'install: nb done in' "$M" && echo "found: maiden.log has the install of nb" || { echo "NOT FOUND: 'install: nb done' in maiden.log"; bad=1; }
    grep -a -q 'remove: cheat_codes_2 removed' "$M" && echo "found: maiden.log has the removal" || { echo "NOT FOUND: 'remove: cheat_codes_2 removed' in maiden.log"; bad=1; }
    return "$bad"
}
# M16: the PIN button (always on top) in the real program with REAL windows (no --headless: the runner has a desktop), windows/ci/maiden_probe.py VERDANDI_PROBE=pin. the program runs with VERDANDI_TEST_HOOKS=1 and writes "pin report N: ..." lines to norns.log:
# for every window the flag SDL has and the topmost style Windows has. main, arc and detached screen window, on, off, a window closed and opened again, and the MIDI action learned from a note
run_pin_probe() {
    local H="$WORK/user home pin" out="$M0_OUT/pin"
    rm -rf "$H" "$out"; mkdir -p "$out"
    seed_home "$H"
    VERDANDI_PROBE=pin "$PYTHON" "$(native "$HERE/maiden_probe.py")" "$(native "$H")" "$(native "$out/probe.txt")" > "$out/probe.log" 2>&1 &
    local probe_pid=$!
    export VERDANDI_TEST_HOOKS=1
    if command -v timeout > /dev/null 2>&1; then
        timeout -k 10 260 "$APP/Verdandi$EXE" --null-audio --exit-after=180 --home="$(native "$H")"
    else
        "$APP/Verdandi$EXE" --null-audio --exit-after=180 --home="$(native "$H")"
    fi
    unset VERDANDI_TEST_HOOKS
    wait "$probe_pid" 2> /dev/null
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$H/logs" "$out/logs" 2> /dev/null || true
    cp "$H/pin_report.log" "$out/" 2> /dev/null || true
    return 0
}
chk_pin() {
    local bad=0 out="$M0_OUT/pin" p
    cat "$out/probe.txt" 2> /dev/null
    cat "$out/pin_report.log" 2> /dev/null | head -20
    echo "--- norns.log (first 40 lines, then lines about windows):"; head -n 40 "$out/logs/norns.log" 2> /dev/null; grep -a -i -E "sdl|window|video|display|modal" "$out/logs/norns.log" 2> /dev/null | head -20
    for p in pin-up pin-start-off pin-windows-open pin-on pin-arc-closed pin-arc-reopened pin-screen-reopened pin-off pin-midi-learn pin-midi-other-port pin-midi-on pin-midi-off pin-view-minimized pin-minimized-press pin-minimized-press-on pin-in-view-toggles pin-view-covered pin-covered-press pin-covered-gone-toggles; do
        has "$out/probe.txt" "PROBE $p ok" "the PIN check '$p'" || bad=1
    done
    return "$bad"
}
# M27 (docs/port/phase-m27.md): a folder dropped on the window is added as an ext folder, a dropped file is refused and nothing is imported or copied, removing takes away only the link (windows/ci/maiden_probe.py
# VERDANDI_PROBE=extdrop; the program runs headless with VERDANDI_TEST_HOOKS=1, _norns.test_drop posts the event the window system sends)
run_extdrop() {
    local H="$WORK/user home extdrop" out="$M0_OUT/extdrop"
    rm -rf "$H" "$out"; mkdir -p "$out"
    seed_home "$H"
    VERDANDI_PROBE=extdrop "$PYTHON" "$(native "$HERE/maiden_probe.py")" "$(native "$H")" "$(native "$out/probe.txt")" > "$out/probe.log" 2>&1 &
    local probe_pid=$!
    export VERDANDI_TEST_HOOKS=1
    if command -v timeout > /dev/null 2>&1; then
        timeout -k 10 200 "$APP/Verdandi$EXE" --headless --null-audio --exit-after=150 --home="$(native "$H")"
    else
        "$APP/Verdandi$EXE" --headless --null-audio --exit-after=150 --home="$(native "$H")"
    fi
    unset VERDANDI_TEST_HOOKS
    wait "$probe_pid" 2> /dev/null
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$H/logs" "$out/logs" 2> /dev/null || true
    return 0
}
chk_extdrop() {
    local bad=0 out="$M0_OUT/extdrop" p
    cat "$out/probe.txt" 2> /dev/null
    for p in extdrop-up extdrop-registered extdrop-folder-added extdrop-junction extdrop-file-refused extsort-grouped extdrop-removed; do
        has "$out/probe.txt" "PROBE $p ok" "the drop check '$p'" || bad=1
    done
    return "$bad"
}
# M17: grids and arcs off at every quit (windows/ci/maiden_probe.py VERDANDI_PROBE=quitgrid, windows/ci/grid_log_check.py): two fake grids (a 128 and a 256) and the virtual arc are lit by a script or by a metro with no script (a mod), norns is ended in one
# way per run: the SLEEP row, the Quit event (menu and window close), the launcher's own stop, a restart, and a busy port; the devices record every message they get. the last message of each must be an "all off", and the end must come in time.
# (the console close of the launcher and a kill from the Task Manager cannot be driven here: they are said in docs/port/phase-m17.md)
run_quit_grid() { # mode exit-after overall-timeout
    local mode="$1" after="$2" tmo="$3" H="$WORK/user home qg $1" out="$M0_OUT/quitgrid/$1"
    rm -rf "$H" "$out"; mkdir -p "$out"
    seed_home "$H"
    mkdir -p "$H/dust/code/gridprobe"
    cp "$HERE/gridprobe.lua" "$H/dust/code/gridprobe/gridprobe.lua"
    VERDANDI_PROBE=quitgrid VERDANDI_QUIT_MODE="$mode" "$PYTHON" "$(native "$HERE/maiden_probe.py")" "$(native "$H")" "$(native "$out/probe.txt")" > "$out/probe.log" 2>&1 &
    local probe_pid=$!
    export VERDANDI_TEST_HOOKS=1
    case "$mode" in *-old) export VERDANDI_TEST_NO_FREEZE=1 ;; esac
    local t0 t1
    t0=$(date +%s)
    if command -v timeout > /dev/null 2>&1; then
        timeout -k 10 "$tmo" "$APP/Verdandi$EXE" --headless --null-audio --exit-after="$after" --home="$(native "$H")"
    else
        "$APP/Verdandi$EXE" --headless --null-audio --exit-after="$after" --home="$(native "$H")"
    fi
    t1=$(date +%s)
    unset VERDANDI_TEST_HOOKS VERDANDI_TEST_NO_FREEZE
    echo "$t1" > "$out/launcher-ended.txt"
    echo "the launcher ran $((t1 - t0)) s"
    wait "$probe_pid" 2> /dev/null
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$H/logs" "$out/logs" 2> /dev/null || true
    cp "$H"/fakedev-*.log "$out/" 2> /dev/null || true
    cp "$out/probe.txt.request" "$out/request.txt" 2> /dev/null || true
    return 0
}
chk_quit_grid() { # mode
    local mode="$1" bad=0 out="$M0_OUT/quitgrid/$1" p f
    echo "=== quit path: $mode"
    if [ "$mode" = sleepmodfast-old ]; then
        # not a test of the program: the same run with the freeze left out (the program as it was). it shows what the freeze prevents; it never fails the job
        echo "INFO: the old way (VERDANDI_TEST_NO_FREEZE=1): is a grid lit again after the all-off?"
        for f in fakedev-grid-1 fakedev-grid-2 fakedev-arc-3; do
            "$PYTHON" "$(native "$HERE/grid_log_check.py")" "$(native "$out/$f.log")" || echo "INFO: the old way left $f lit (this is the failure the freeze prevents)"
        done
        return 0
    fi
    cat "$out/probe.txt" 2> /dev/null
    for p in qg-up qg-fake-grids qg-devices qg-request; do
        has "$out/probe.txt" "PROBE $p ok" "the quit probe '$p' ($mode)" || bad=1
    done
    case "$mode" in
        sleep | launcher | restart) has "$out/probe.txt" "PROBE qg-script ok" "the script was drawing ($mode)" || bad=1 ;;
        *) has "$out/probe.txt" "PROBE qg-mod ok" "a metro was drawing with no script ($mode)" || bad=1 ;;
    esac
    [ "$mode" = stall ] && { has "$out/probe.txt" "PROBE qg-stall ok" "the second grid was busy" || bad=1; }
    "$PYTHON" "$(native "$HERE/grid_log_check.py")" "$(native "$out/fakedev-grid-1.log")" || bad=1
    if [ "$mode" = stall ]; then
        "$PYTHON" "$(native "$HERE/grid_log_check.py")" "$(native "$out/fakedev-grid-2.log")" --dead || bad=1
    else
        "$PYTHON" "$(native "$HERE/grid_log_check.py")" "$(native "$out/fakedev-grid-2.log")" || bad=1
        "$PYTHON" "$(native "$HERE/grid_log_check.py")" "$(native "$out/fakedev-arc-3.log")" || bad=1
    fi
    # the end came in time after the request (the launcher's own stop has no request: the time is --exit-after)
    if [ "$mode" != launcher ] && [ -f "$out/request.txt" ]; then
        local req end
        req=$("$PYTHON" -c "import sys;print(int(float(open(sys.argv[1]).read().split()[0])))" "$(native "$out/request.txt")")
        end=$(cat "$out/launcher-ended.txt")
        if [ "$mode" = restart ]; then
            echo "note: after a restart the launcher starts again; the run was cut at its time limit"
        elif [ $((end - req)) -le 25 ]; then
            echo "found: the program ended $((end - req)) s after the request"
        else
            echo "NOT FOUND: the program ended within 25 s of the request ($((end - req)) s)"; bad=1
        fi
    fi
    for f in "$out"/logs/norns.log; do
        grep -a -E "grids: [0-9]+ of [0-9]+ did not answer|the launcher asks norns.exe to end|asking norns.exe to end|matron shutdown|system_action: shutdown" "$f" 2> /dev/null | head -8
    done
    return "$bad"
}
# M19: ASIO. a STUB ASIO driver (windows/ci/asio_stub.c, a real in-process COM driver written for the test) is registered the way a driver's installer does, and the real norns.exe is started with audio.conf asking for it:
#   ok       the driver loads, PortAudio lists it, the engine runs on its callbacks, the AUDIO page offers its buffer sizes and channels, the log says what the probe found
#   busy     the driver refuses to start ("in use by another program"): the log names it and its message, there is no ASIO host API, the AUDIO page says so, the program goes on
#   nostart  the driver opens but will not run (ASIOStart fails): closed again, said in one line, the program goes on
#   none     no driver registered at all: the log and the AUDIO page say so
# the normal build (no ASIO in its PortAudio) is run once as well: it says so and its AUDIO page does not mention ASIO. what only the owner's PC can show: the real RME driver
build_asio_stub() {
    local gcc_bin
    gcc_bin=$(command -v gcc 2> /dev/null || command -v x86_64-w64-mingw32-gcc 2> /dev/null)
    [ -n "$gcc_bin" ] || { echo "NOT FOUND: a C compiler for the stub ASIO driver"; return 1; }
    "$gcc_bin" -std=gnu11 -Wall -shared -o "$(native "$WORK/asio_stub.dll")" "$(native "$HERE/asio_stub.c")" -Wl,--kill-at -lole32 -luuid -lwinmm || { echo "the stub ASIO driver did not compile"; return 1; }
}
run_asio_case() { # mode
    local mode="$1" H="$WORK/user home asio $1" out="$M0_OUT/asio/$1" stubenv="" srate="" shold="" sreal="" exit_after=85
    rm -rf "$H" "$out"; mkdir -p "$out"
    seed_home "$H"
    case "$mode" in
        fromnull | hold) printf 'buffer=0\n' > "$H/audio.conf" ;; # (no ASIO at the start: the runner has no sound card, so it starts without sound and the probe chooses the ASIO driver while it runs)
        *) printf 'output=asio:Verdandi Test ASIO\nbuffer=0\n' > "$H/audio.conf" ;;
    esac
    # M20: the stub driver's own behaviour per case: which clock the card runs at, whether another program holds it, whether the driver tells the truth about it, and a log of what the driver was asked
    case "$mode" in
        busy | nostart) stubenv="$mode" ;;
        reopen | fromnull) stubenv=single ;; # a driver that lets one client in at a time: a driver that was not let go is "in use" at the next open
        rate44) srate=44100 ;;
        hold) srate=44100; shold=refuse ;;
        lie) srate=48000; sreal=44100 ;;
        vanish) exit_after=140; export VERDANDI_STUB_CTL="$(native "$out/stub.ctl")" ;; # (M31: the driver vanishes and comes back while the program runs: the control file is made and removed by the probe)
    esac
    # M49: the case "reopen" runs several driver closes and opens one after the other; on a slow runner (windows-m1 run 46320142087, 2026-11-30) the program ended by its --exit-after=85 before the probe's last step ("asio-reopen-again"), the probe was
    # refused and the check failed on a run that had nothing wrong. the program gets the time of the vanish case (the probe's checks are the same; a hang is still found by their own time limits and by the limit of 260 s)
    if [ "$mode" = reopen ]; then exit_after=220; fi
    VERDANDI_PROBE=asio VERDANDI_ASIO_MODE="$mode" "$PYTHON" "$(native "$HERE/maiden_probe.py")" "$(native "$H")" "$(native "$out/probe.txt")" > "$out/probe.log" 2>&1 &
    local probe_pid=$!
    export VERDANDI_STUB_ASIO="$stubenv" VERDANDI_STUB_RATE="$srate" VERDANDI_STUB_HOLD="$shold" VERDANDI_STUB_REAL="$sreal" VERDANDI_STUB_LOG="$(native "$out/stub.log")"
    if command -v timeout > /dev/null 2>&1; then
        timeout -k 10 260 "$APP/Verdandi$EXE" --headless --exit-after=$exit_after --home="$(native "$H")"
    else
        "$APP/Verdandi$EXE" --headless --exit-after=$exit_after --home="$(native "$H")"
    fi
    unset VERDANDI_STUB_ASIO VERDANDI_STUB_RATE VERDANDI_STUB_HOLD VERDANDI_STUB_REAL VERDANDI_STUB_LOG VERDANDI_STUB_CTL
    wait "$probe_pid" 2> /dev/null
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$H/logs" "$out/logs" 2> /dev/null || true
}
run_asio() {
    build_asio_stub || return 1
    run_asio_case none
    local dll
    dll="$(native "$WORK/asio_stub.dll")"
    if ! bash "$HERE/register_asio_stub.sh" install "$dll"; then echo "NOT FOUND: the stub driver could not be registered (administrator rights?)"; return 1; fi
    run_asio_case ok
    run_asio_case busy
    run_asio_case nostart
    run_asio_case reopen
    run_asio_case fromnull
    run_asio_case rate44
    run_asio_case hold
    run_asio_case lie
    run_asio_case vanish
    bash "$HERE/register_asio_stub.sh" remove
    return 0
}
nolog() { # file pattern what: the pattern must NOT be in the file
    if grep -a -q -E "$2" "$1" 2> /dev/null; then echo "FOUND (must not be): $3: $(grep -a -E "$2" "$1" | head -2 | cut -c1-200)"; return 1; fi
    echo "not found, as it should be: $3"
}
# M31: the one zip, run from the places the owner keeps it: a folder under Downloads whose name has spaces (what "Extract All" makes of a zip) and the layout of his current setup
# (Downloads\Verdandi-windows-asio-latest\Verdandi-asio, a folder name that differs from the one in the zip). the program starts, the script runs, and the PortAudio that RUNS is the ASIO build
run_download_paths() {
    local i=0 sub H D out
    for sub in "Verdandi windows latest/Verdandi" "Verdandi-windows-asio-latest/Verdandi-asio"; do
        i=$((i + 1))
        D="$WORK/Users/test user/Downloads/$sub"; H="$WORK/Users/test user/home $i"; out="$M0_OUT/downloads-$i"
        rm -rf "$WORK/Users" "$out" 2> /dev/null; mkdir -p "$(dirname "$D")" "$out"
        cp -r "$APP" "$D" || return 1
        seed_home "$H"
        if command -v timeout > /dev/null 2>&1; then
            timeout -k 10 200 "$D/Verdandi$EXE" --headless --exit-after=45 --home="$(native "$H")"
        else
            "$D/Verdandi$EXE" --headless --exit-after=45 --home="$(native "$H")"
        fi
        if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
        cp -r "$H/logs" "$out/logs" 2> /dev/null || true
        echo "$sub" > "$out/path.txt"
    done
    return 0
}
chk_download_paths() {
    local i bad=0 out
    for i in 1 2; do
        out="$M0_OUT/downloads-$i"
        [ -d "$out" ] || { echo "NOT FOUND: the run $i"; bad=1; continue; }
        echo "=== from: Downloads/$(cat "$out/path.txt")"
        has "$out/logs/norns.log" "VERDANDI_SMOKE_OK" "norns started and the script ran from this path" || bad=1
        has "$out/logs/norns.log" "the ASIO host API is built into this file" "the PortAudio that runs is the ASIO build" || bad=1
    done
    return "$bad"
}
chk_asio_case() { # mode: what the log and the probe found
    local mode="$1" bad=0 out="$M0_OUT/asio/$1" L p
    L="$out/logs/norns.log"
    if [ ! -d "$out" ]; then echo "skipped: the case '$mode' is not run in this job"; return 77; fi
    echo "=== ASIO case: $mode"
    cat "$out/probe.txt" 2> /dev/null
    grep -a -E "audio: PortAudio is|asio:|audio: ASIO|no ASIO host API|opened but would not start|audio: device '|UNDERRUN" "$L" 2> /dev/null | cut -c1-330 | head -14
    case "$mode" in
        none)
            has "$L" "ASIO host API is built into this file" "the ASIO build's PortAudio has the ASIO host API" || bad=1
            has "$L" "no ASIO driver is registered on this PC" "the log says no driver is registered" || bad=1
            has "$L" "no ASIO host API: no ASIO driver is installed" "the log says why there is no ASIO host API" || bad=1
            has "$out/probe.txt" "PROBE asio-none-said ok" "the program knows: no driver" || bad=1
            has "$out/probe.txt" "PROBE asio-none-page ok" "the AUDIO page says no driver is installed" || bad=1 ;;
        ok)
            has "$L" "driver 'Verdandi Test ASIO' \(64-bit registry.*loads and starts.*4 inputs, 4 outputs, buffer 64 to 2048 frames \(preferred 256, powers of two\)" "the log names the driver, its channels and buffer sizes" || bad=1
            has "$L" "audio: device 'Verdandi Test ASIO' \(ASIO" "the engine runs through the ASIO driver" || bad=1
            for p in asio-info asio-page asio-listed asio-running asio-devices asio-buffer-text asio-rate48-engine asio-rate48-measured; do has "$out/probe.txt" "PROBE $p ok" "the ASIO probe '$p'" || bad=1; done
            has "$L" "audio: rates: the engine, softcut and tape run at 48000 Hz; the card itself runs at 48000 Hz .*the same" "the log says which rate the engine and the card run at, and that it is the same" || bad=1
            nolog "$out/stub.log" "set_rate" "the driver was never asked to change the card's clock" || bad=1
            has "$out/stub.log" "^init" "the stub driver's own log is there (the driver was loaded)" || bad=1 ;;
        reopen)
            for p in asio-reopen-start asio-reopen-pair-buffer asio-reopen-back asio-reopen-refused-goes-back asio-reopen-again; do has "$out/probe.txt" "PROBE $p ok" "the ASIO probe '$p'" || bad=1; done
            nolog "$L" "busy or in use by another program" "the driver was never 'busy' because of Verdandi's own earlier open (the owner's failure)" || bad=1
            nolog "$L" "Failed to load ASIO driver" "no 'Failed to load ASIO driver' in the log" || bad=1
            nolog "$out/stub.log" "set_rate" "the driver was never asked to change the card's clock" || bad=1
            has "$L" "audio: device 'Verdandi Test ASIO' \(ASIO" "the engine ran through the ASIO driver" || bad=1 ;;
        fromnull)
            for p in asio-fromnull-start asio-fromnull-apply; do has "$out/probe.txt" "PROBE $p ok" "the ASIO probe '$p'" || bad=1; done
            nolog "$L" "Failed to load ASIO driver" "no 'Failed to load ASIO driver' in the log" || bad=1 ;;
        rate44)
            for p in asio-rate44-engine asio-rate44-measured; do has "$out/probe.txt" "PROBE $p ok" "the ASIO probe '$p'" || bad=1; done
            has "$L" "audio: rates: the engine, softcut and tape run at 44100 Hz; the card itself runs at 44100 Hz .*the same" "the log says engine and card both run at 44100 Hz" || bad=1
            nolog "$out/stub.log" "set_rate" "the driver was never asked to change the card's clock (it was at 44100, the engine asked 48000 and followed)" || bad=1 ;;
        hold)
            has "$out/probe.txt" "PROBE asio-hold-start ok" "it started at 48000 Hz without a card" || bad=1
            has "$out/probe.txt" "PROBE asio-hold-refused ok" "the card at 44100 Hz is not opened by an engine at 48000, and the page's message says so" || bad=1
            nolog "$out/stub.log" "set_rate" "the driver was NEVER asked to change the card's clock (another program has it)" || bad=1 ;;
        lie)
            has "$out/probe.txt" "PROBE asio-lie-detected ok" "a card that delivers 44100 Hz under an engine at 48000 Hz is detected" || bad=1
            has "$L" "audio: WARNING at [0-9:.]*: the card really delivers about 44[0-9][0-9][0-9] Hz of sound, but the engine, softcut and tape run at 48000 Hz" "the log has the warning with both rates" || bad=1 ;;
        vanish)
            for p in asio-vanish-start asio-vanish-alive asio-vanish-reason asio-vanish-window asio-vanish-back asio-vanish-note-gone; do has "$out/probe.txt" "PROBE $p ok" "the ASIO probe '$p'" || bad=1; done
            has "$L" "audio: the card has not called back for 2 seconds: reopening it" "the log says the card stopped calling back" || bad=1
            has "$L" "audio: no sound: audio device '[^']*Verdandi Test ASIO' .*null audio is used, the device is tried again every 3 s" "the log says there is no sound, which device, and that it is tried again" || bad=1
            has "$L" "audio: the sound card was reopened|audio: .*(answers again|reopened)" "the log says when the driver was back" || bad=1
            nolog "$L" "Assertion|Segmentation|crash" "no crash" || bad=1 ;;
        busy)
            has "$L" "NOT usable: the driver refused to start: \"Verdandi Test ASIO: the device is in use by another program\"" "the log names the driver and its own message" || bad=1
            has "$L" "no ASIO host API: 1 ASIO driver found but none starts" "the log says why there is no ASIO host API" || bad=1
            for p in asio-busy-said asio-busy-page; do has "$out/probe.txt" "PROBE $p ok" "the ASIO probe '$p'" || bad=1; done ;;
        nostart)
            has "$L" "ASIO driver '[^']*Verdandi Test ASIO' opened but would not start" "an ASIO driver that opens but will not start is closed again and said in one line" || bad=1
            has "$out/probe.txt" "PROBE asio-nostart ok" "the program went on (the engine runs on its own clock or WASAPI)" || bad=1 ;;
    esac
    return "$bad"
}
chk_heal() {
    local H="$IN_HOME"
    grep -a -E "plug-in heal|plug-in pack" "$H/logs/launcher.log" 2> /dev/null | head
    [ ! -f "$H/dust/code/plugin_test/Extensions/PiOnly.scx" ] && [ -f "$H/disabled/plugin_test/Extensions/PiOnly.scx" ] && echo "found: the Raspberry Pi plug-in was moved to disabled" || { echo "NOT FOUND: PiOnly.scx moved to disabled"; return 1; }
    [ ! -f "$H/dust/code/plugin_test/Extensions/MacOnly.scx" ] && [ -f "$H/disabled/plugin_test/Extensions/MacOnly.scx" ] && echo "found: the Mac plug-in was moved to disabled" || { echo "NOT FOUND: MacOnly.scx moved"; return 1; }
    [ -f "$H/dust/code/plugin_test/Extensions/WinX64.scx" ] && echo "found: the Windows x86-64 plug-in stayed" || { echo "NOT FOUND: WinX64.scx stayed"; return 1; }
    grep -a -q "plug-in heal" "$H/disabled/MANIFEST.txt" 2> /dev/null && echo "found: MANIFEST.txt says what was moved and why" || { echo "NOT FOUND: MANIFEST.txt"; return 1; }
    [ -f "$H/extensions/SmokePack/SmokePack.sc" ] && echo "found: the pack of extensions-seed was copied to <home>/extensions" || { echo "NOT FOUND: SmokePack in extensions"; return 1; }
}
# M4: the MIDI layer, OSC and Link on the runner (it has no MIDI device: the OSC input is the one device there is). the numbers of the OSC route (round trip, jitter) and of the clock go to the report
chk_midi() {
    local l="$IN_HOME/logs/norns.log"
    echo "--- midi and clock lines of norns.log:"
    grep -a -E "^midi: |^clock: |^grid: |VERDANDI_SMOKE_MIDI|VERDANDI_SMOKE_GRID" "$l" 2> /dev/null | head -40
    echo "---"
    has "$l" "^midi: WinMM \\(midiIn / midiOut\\)" "the MIDI layer started (WinMM)" \
        && has "$l" "OSC input on 127.0.0.1:" "the OSC input is bound to the loopback only" \
        && has "$l" "^midi: found osc " "the OSC input is a device in the list" \
        && has "$l" "VERDANDI_SMOKE_MIDI osc-route osc.*200 of 200|VERDANDI_SMOKE_MIDI osc-route OSC \\(127.0.0.1\\): .* 200 of 200" "the OSC route came back 200 of 200 times: round trip and jitter above" \
        && has "$l" "VERDANDI_SMOKE_MIDI link peers=[0-9]+ tempo=" "Ableton Link switched on and read" \
        && has "$l" "^grid: serial ports are looked at for monome grids" "the grid monitor started (serial ports, no grid on the runner is expected)" \
        && has "$l" "VERDANDI_SMOKE_GRID status \\[" "the grid page's table can be read" \
        && ! grep -a -q -E "^grid: found " "$l" \
        && has "$l" "VERDANDI_SMOKE_MIDI done" "and off again, the program runs on" \
        && has "$l" "^clock: the internal clock thread is registered with MMCSS" "the clock thread has MMCSS" \
        && ! grep -q "norns CRASHED" "$l"
}
# M2: ten starts and restarts in a row. norns.exe ends with exit code 42 when it asks for a restart (SYSTEM > RESTART, APPLY on the AUDIO page), the launcher starts everything again.
# the restarts are asked for by lua/core/test_cycles.lua, switched on by VERDANDI_TEST_CYCLES (the launcher numbers the starts in VERDANDI_ROUND): not by a script. (the first version seeded a script that
# asked for the restart: but a restart clears the script before it saves the state, as on a norns, so only the first start ran it and the run hung in the second: "NO SCRIPT", 27 minutes, then the time limit.)
CYCLES="${SMOKE_CYCLES:-10}"
CYCLE_HOME="$WORK/user home cycles"
leftovers() { # the programs of the zoo that are still alive
    if command -v tasklist > /dev/null 2>&1; then tasklist //FO CSV //NH 2> /dev/null | grep -i -E '"(norns|sclang|scsynth|Verdandi)\.exe"' || true; fi
}
run_cycles() {
    rm -rf "$CYCLE_HOME"
    mkdir -p "$CYCLE_HOME"
    # every start may take as long as the 150 s start-up wait of matron plus the restart itself; a hang is cut after cycles * 100 s + 2 minutes, never after half an hour
    local limit=$((CYCLES * 100 + 120)) rc
    if command -v timeout > /dev/null 2>&1; then
        VERDANDI_TEST_SCRIPT_COPY=1 VERDANDI_TEST_CYCLES="$CYCLES" timeout -k 10 "$limit" "$APP/Verdandi$EXE" --headless --home="$(native "$CYCLE_HOME")"
    else
        VERDANDI_TEST_SCRIPT_COPY=1 VERDANDI_TEST_CYCLES="$CYCLES" "$APP/Verdandi$EXE" --headless --home="$(native "$CYCLE_HOME")"
    fi
    rc=$?
    echo "launcher exit code $rc"
    echo "$rc" > "$CYCLE_HOME/launcher.rc"
    sleep 2
    leftovers > "$CYCLE_HOME/leftovers.txt"
    if [ -s "$CYCLE_HOME/leftovers.txt" ] && command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$CYCLE_HOME/logs" "$M0_OUT/m2-cycle-logs" 2> /dev/null || true
    return 0
}
# what went wrong, from the logs: the launcher log, and the log of the LAST round (norns.log and sclang.log are appended by every round: from the last start line on), without the lists of OSC commands
cycle_failure_report() {
    local L="$CYCLE_HOME/logs" first
    echo "=== the failing round: the logs of the last start ==="
    echo "--- launcher.log (all):"
    tr -d '\r' < "$L/launcher.log" 2> /dev/null
    first=$(grep -n '^Verdandi Windows build' "$L/norns.log" 2> /dev/null | tail -n 1 | cut -d: -f1)
    echo "--- norns.log of the last start (from line ${first:-1}, the lists of OSC commands left out, the last 150 lines):"
    tail -n +"${first:-1}" "$L/norns.log" 2> /dev/null | tr -d '\r' | grep -v -E '^/(set|softcut|poll|tape)/|^/(hello|goodbye|quit) ' | tail -n 150
    first=$(grep -n -i 'compiling class library' "$L/sclang.log" 2> /dev/null | tail -n 1 | cut -d: -f1)
    echo "--- sclang.log of the last start (from line ${first:-1}, the last 80 lines):"
    tail -n +"${first:-1}" "$L/sclang.log" 2> /dev/null | tr -d '\r' | tail -n 80
    echo "--- crash reports: $(find "$L/crash" -type f 2> /dev/null | tr '\n' ' ')"
    echo "--- programs still running: $(tr -d '\r' < "$CYCLE_HOME/leftovers.txt" 2> /dev/null | tr '\n' ' ')"
}
cnt() { local n; n=$(grep -c "$1" "$2" 2> /dev/null || true); echo "${n:-0}"; } # (grep -c prints 0 and fails when nothing matches)
chk_cycles() {
    local L="$CYCLE_HOME/logs" starts restarts ok=0
    starts=$(cnt "norns.exe started" "$L/launcher.log")
    restarts=$(cnt "asked for a restart" "$L/launcher.log")
    echo "norns.exe started $starts times, restarted $restarts times (wanted $CYCLES and $((CYCLES - 1)))"
    echo "stale programs stopped before a start: $(cnt "of an earlier start that is still there" "$L/launcher.log") (should be 0: every round ends clean)"
    echo "rounds that ended with the exit code 42: $(cnt "norns.exe ended with exit code 0x0000002a" "$L/launcher.log")"
    [ "$starts" -eq "$CYCLES" ] && [ "$restarts" -eq $((CYCLES - 1)) ] || ok=1
    grep -q "VERDANDI_CYCLE_DONE $CYCLES" "$L/norns.log" 2> /dev/null || { echo "NOT FOUND: the last round did not reach its end (VERDANDI_CYCLE_DONE $CYCLES)"; ok=1; }
    if grep -q -E "norns CRASHED|0xc0000005" "$L/norns.log" 2> /dev/null; then echo "a crash is in norns.log"; ok=1; fi
    # settings that must survive a restart: every round saved ui.conf, the next round read it back (the Windows rename bug lost every save but the first)
    echo "settings kept across restarts: $(cnt "VERDANDI_CYCLE_KEEP .* ok=true" "$L/norns.log") of $((CYCLES - 1)) rounds read back what the round before saved"
    if grep -q "VERDANDI_CYCLE_KEEP .* ok=false" "$L/norns.log" 2> /dev/null; then echo "A SAVED SETTING WAS LOST AT A RESTART:"; grep "VERDANDI_CYCLE_KEEP" "$L/norns.log"; ok=1; fi
    if ls "$L/crash"/* > /dev/null 2>&1; then echo "crash reports exist"; ok=1; fi
    # M7 round 4: before every restart a script copied the classes of mi-UGens into the per-user folder (VERDANDI_CYCLE_COPY); the failure showed on the NEXT start only. every copy was moved aside by the launcher, sclang never saw a duplicate
    echo "script copies made: $(cnt "VERDANDI_CYCLE_COPY .* ok=true" "$L/norns.log") of $((CYCLES - 1)); copies moved aside by the launcher: $(cnt "duplicate classes .* were defined in" "$L/launcher.log")"
    [ "$(cnt "VERDANDI_CYCLE_COPY .* ok=true" "$L/norns.log")" -ge $((CYCLES - 1)) ] || { echo "the simulated script copies did not all happen"; ok=1; }
    [ "$(cnt "duplicate classes .* were defined in" "$L/launcher.log")" -ge $((CYCLES - 1)) ] || { echo "the launcher did not move every copy aside"; ok=1; }
    if grep -a -q -E "duplicate Class found|Library has not been compiled" "$L/sclang.log" 2> /dev/null; then echo "sclang.log has a duplicate class or a failed compile:"; grep -a -n -E "duplicate Class found|Library has not been compiled" "$L/sclang.log" | head -5; ok=1; fi
    [ "$(cat "$CYCLE_HOME/launcher.rc" 2> /dev/null)" = "0" ] || { echo "the launcher did not end with 0 (it ended with $(cat "$CYCLE_HOME/launcher.rc" 2> /dev/null))"; ok=1; }
    [ ! -s "$CYCLE_HOME/leftovers.txt" ] || { echo "programs are left behind"; ok=1; }
    if [ "$ok" -ne 0 ]; then
        cycle_failure_report
        return 1
    fi
    echo "found: $CYCLES starts, $((CYCLES - 1)) restarts with exit code 42, no crash report, the launcher ended with 0 and no norns.exe, sclang.exe or scsynth.exe is left"
}
chk_sclang() {
    has "$LOGS/sclang.log" "Norns startup" "norns's Crone class started in sclang" \
        && has "$LOGS/sclang.log" "SC_BridgeAudioDriver: audio from norns.exe" "scsynth took its audio from norns.exe through the bridge (no sound device of its own)" \
        && ! grep -q -E "^ERROR: Class not defined|Device unavailable" "$LOGS/sclang.log"
}
chk_png() {
    local png="$HOMEDIR/dust/data/verdandi_smoke/verdandi_smoke.png"
    [ -f "$png" ] || { echo "no screenshot at $png"; return 1; }
    [ -n "$PYTHON" ] || { echo "no python: only the existence of the file is checked"; return 0; }
    "$PYTHON" "$(native "$HERE/png_nonblank.py")" "$(native "$png")"
}
# always last: what the program said, so that a failed start can be read from the report without the artifact. FAIL when the start did not reach the smoke script
chk_diagnostics() {
    echo "--- launcher.log:"; tail -n 20 "$LOGS/launcher.log" 2> /dev/null
    echo "--- norns.log (last 70 lines):"; tail -n 70 "$LOGS/norns.log" 2> /dev/null
    echo "--- sclang.log (last 30 lines):"; tail -n 30 "$LOGS/sclang.log" 2> /dev/null
    grep -q "VERDANDI_SMOKE_OK" "$LOGS/norns.log" 2> /dev/null
}
chk_crash() { if ls "$LOGS/crash"/* > /dev/null 2>&1; then echo "crash reports:"; ls -l "$LOGS/crash"; return 1; fi; echo "no crash reports"; }
collect() {
    mkdir -p "$M0_OUT/m1-run"
    cp -r "$LOGS" "$M0_OUT/m1-run/logs" 2> /dev/null || true
    cp "$HOMEDIR/dust/data/verdandi_smoke/verdandi_smoke.png" "$M0_OUT/m1-run/" 2> /dev/null || true
    cp "$HOMEDIR/.config/SuperCollider/sclang_conf.yaml" "$M0_OUT/m1-run/" 2> /dev/null || true
    echo "collected into $M0_OUT/m1-run"
}

export VERDANDI_SERVER_WATCH_LOG_ONLY=1 # the checks of the older milestones look at a start as it is (a stop of the server is only logged); only the server-kill run (M10) wants the automatic restart
m0_init
# M22 item 2: another program holds the console ports 5555 and 5556 (a stand-in listener, python). the real program must start and run to its planned end, its script must run (norns, SuperCollider and the audio chain
# work), the log must name the program that holds the ports, and norns's console must answer a websocket handshake on the port it got instead
PORT_HOME="$WORK/user home ports"
run_busy_ports() {
    rm -rf "$PORT_HOME"
    seed_home "$PORT_HOME"
    "$PYTHON" -c "
import socket, time, sys
ss = []
for p in (5555, 5556):
    s = socket.socket(); s.bind(('127.0.0.1', p)); s.listen(4); ss.append(s)
print('stand-in listener holds 5555 and 5556'); sys.stdout.flush()
time.sleep(170)" > "$WORK/busy-ports-listener.out" 2>&1 &
    local lp=$!
    sleep 3
    cat "$WORK/busy-ports-listener.out"
    (
        sleep 40
        for port in $(grep -a -o "uses port [0-9]* instead" "$PORT_HOME/logs/launcher.log" 2> /dev/null | grep -o "[0-9]*"); do
            "$PYTHON" -c "
import socket, sys
s = socket.create_connection(('127.0.0.1', $port), 5)
s.sendall(b'GET / HTTP/1.1\\r\\nHost: 127.0.0.1\\r\\nUpgrade: websocket\\r\\nConnection: Upgrade\\r\\nSec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\\r\\nSec-WebSocket-Version: 13\\r\\nSec-WebSocket-Protocol: bus.sp.nanomsg.org\\r\\n\\r\\n')
d = s.recv(200)
print('console on port $port answered:', d.split(b'\\r\\n')[0].decode())" >> "$WORK/busy-ports-handshake.out" 2>&1
        done
    ) &
    if command -v timeout > /dev/null 2>&1; then
        timeout -k 10 150 "$APP/Verdandi$EXE" --headless --exit-after=75 --home="$(native "$PORT_HOME")"
    else
        "$APP/Verdandi$EXE" --headless --exit-after=75 --home="$(native "$PORT_HOME")"
    fi
    echo "launcher exit code $?" > "$WORK/busy-ports-rc.out"
    cat "$WORK/busy-ports-rc.out"
    kill "$lp" 2> /dev/null
    if command -v taskkill > /dev/null 2>&1; then taskkill //F //IM norns.exe //IM sclang.exe //IM scsynth.exe > /dev/null 2>&1 || true; fi
    cp -r "$PORT_HOME/logs" "$M0_OUT/m22-busy-ports-logs" 2> /dev/null || true
    return 0
}
chk_busy_ports() {
    local L="$PORT_HOME/logs/launcher.log" bad=0
    grep -a "console:" "$L" | head -3
    grep -a -q "console: port 5555 is used by .*(process [0-9]*): the norns console in maiden uses port [0-9]* instead" "$L" && echo "found: the log names the program that holds 5555" || { echo "NOT FOUND: the line for 5555"; bad=1; }
    grep -a -q "console: port 5556 is used by .*(process [0-9]*): the sclang console in maiden uses port [0-9]* instead" "$L" && echo "found: the log names the program that holds 5556" || { echo "NOT FOUND: the line for 5556"; bad=1; }
    grep -a -q "norns.exe started" "$L" && grep -a -q "sclang.exe started" "$L" && echo "found: norns.exe and sclang.exe started" || { echo "NOT FOUND: started"; bad=1; }
    grep -a -q -- "--exit-after=75: stopping norns.exe" "$L" && echo "found: Verdandi ran to its planned end" || { echo "NOT FOUND: it ended early"; bad=1; }
    grep -a -q "norns.exe ended unexpectedly\|Verdandi ended with an error" "$L" && { echo "FOUND (must be absent): an early end"; bad=1; }
    grep -a -q "VERDANDI_SMOKE_OK" "$PORT_HOME/logs/norns.log" && echo "found: the script ran and drew (norns, SuperCollider, audio chain work)" || { echo "NOT FOUND: VERDANDI_SMOKE_OK"; bad=1; }
    cat "$WORK/busy-ports-handshake.out" 2> /dev/null
    [ "$(grep -c "answered: HTTP/1.1 101" "$WORK/busy-ports-handshake.out" 2> /dev/null)" -ge 2 ] && echo "found: both consoles answer a websocket handshake on their new ports" || { echo "NOT FOUND: two 101 answers"; bad=1; }
    return "$bad"
}
# M22 item 1: names with accents and letters outside the Windows code page (the runner uses code page 1252: the Ā and the Ж are outside it, the é is inside), for the USER folder and for the PROGRAM folder, and with blanks.
# the program folder is a copy of the unpacked one. what must work: the program starts, the script list and the script's own files, the screenshot, a sample's header, a preset, tape recording and its file, the logs
# (docs/port/phase-m22.md). the names are written as bytes (UTF-8) so that this file's own encoding does not matter
NA_NAME=$'Jos\xc3\xa9 \xc4\x80 \xd0\x96'
ORIG_APP=""
na_use() {
    [ -n "$ORIG_APP" ] || ORIG_APP="$APP"
    NA_PARENT="$WORK/Verdandi $NA_NAME folder"
    APP="$NA_PARENT/Verdandi"
    HOMEDIR="$WORK/user $NA_NAME home"
    LOGS="$HOMEDIR/logs"
}
run_nonascii() {
    ORIG_APP="$APP"
    na_use
    rm -rf "$NA_PARENT" "$HOMEDIR"
    mkdir -p "$NA_PARENT"
    cp -r "$ORIG_APP" "$APP" || return 1
    seed_home "$HOMEDIR"
    run_program
}
na_chk() { na_use; "$@"; } # the same check as for the ASCII folders, on the folders with the odd names
chk_nonascii_utf8() {
    local bad=0 w
    for w in data-file file-exists scandir-data script-list rename remove sample-info pset; do
        has "$LOGS/norns.log" "VERDANDI_SMOKE_UTF8 $w ok" "the script's own $w works in the folder with the odd name" || bad=1
    done
    # (norns shows scripts a virtual home, /home/we, so HOME in Lua says nothing: the launcher's own line names the real folder)
    has "$HOMEDIR/logs/launcher.log" "user folder .*Jos" "the launcher started with the user folder that has the odd name" || bad=1
    if [ -n "$(find "$HOMEDIR/dust" -name 'verdandi_smoke*.png' 2> /dev/null | head -n 1)" ]; then echo "found: the screenshot was written in the folder with the odd name"; else echo "NOT FOUND: the screenshot"; bad=1; fi
    [ -s "$HOMEDIR/logs/launcher.log" ] && [ -s "$HOMEDIR/logs/norns.log" ] && [ -s "$HOMEDIR/logs/sclang.log" ] && echo "found: launcher.log, norns.log and sclang.log are in the folder with the odd name" || { echo "NOT FOUND: logs"; bad=1; }
    grep -a -q "cannot open\|No such file\|not found" "$HOMEDIR/logs/sclang.log" && { echo "sclang.log has 'cannot open / No such file / not found':"; grep -a "cannot open\|No such file\|not found" "$HOMEDIR/logs/sclang.log" | head -3; }
    return "$bad"
}
run_nonascii_tape() {
    na_use
    TAPE_HOME_BASE="$WORK/user $NA_NAME tape" TAPE_SUB=tape-nonascii run_tape_case quit
}
chk_nonascii_tape() {
    TAPE_SUB=tape-nonascii chk_tape quit
}
chk_utf8_manifests() {
    local bad=0 e f
    for e in norns.exe ws-wrapper.exe Verdandi.exe nice.exe sudo.exe systemctl.exe sclang.exe scsynth.exe; do
        f="$(find "$APP" -name "$e" -type f | head -n 1)"
        if [ -z "$f" ]; then echo "NOT FOUND: $e in the program folder"; bad=1; continue; fi
        if grep -a -q activeCodePage "$f"; then echo "found: $e has the UTF-8 code page manifest"; else echo "NOT FOUND: the UTF-8 code page manifest in $e"; bad=1; fi
    done
    return "$bad"
}
# (M31: the two parts have their own step names, so that the report of one never hides a failure of the other)
if [ "${SMOKE_PART:-all}" = asio ]; then m0_run m31-unpack-asio unpack || exit 0; else m0_run m1-unpack unpack || exit 0; fi
# M22: the download and the folder inside it have fixed names (no version): the same Defender exclusion serves every build
chk_static_names() {
    local want_zip="Verdandi-windows-latest.zip" want_dir="Verdandi" # (M31: ONE zip, the ASIO build; no "asio" in its names)
    "$PYTHON" "$(native "$HERE/check-static-names.py")" "$(native "$ZIP")" "$want_zip" "$want_dir" || return 1
    has "$APP/VERSION.txt" "^Verdandi for Windows, version [0-9][0-9.]*, build [0-9a-f]*" "VERSION.txt names the version and the build" || return 1
    [ "$(basename "$APP")" = "$want_dir" ] && echo "found: the folder after unpacking is called $want_dir" || { echo "NOT FOUND: the unpacked folder is $(basename "$APP"), wanted $want_dir"; return 1; }
}
set_app
# M48: does norns.exe start at all? (a minute; when it does not, the job stops here and says what it can see, instead of running into the time limit of the checks that follow)
# shellcheck source=windows/ci/preflight.sh
. "$HERE/preflight.sh"
if [ "${SMOKE_PART:-all}" = asio ]; then PF=m31-preflight-asio; else PF=m1-preflight; fi
m0_run "$PF" preflight_norns || {
    echo "STOPPED: norns.exe does not start on this runner (step $PF). The checks that follow are not run: each would wait for its time limit and fail the same way."
    exit 1
}
if [ "${SMOKE_PART:-all}" != asio ]; then
    m0_run m22-static-names chk_static_names
    m0_run m22-utf8-manifests chk_utf8_manifests
fi
# M31: ONE zip, checked by two jobs at the same time on the same file (the checks are long): SMOKE_PART=main (everything but the ASIO cases) and SMOKE_PART=asio (the ASIO cases with the stub driver). no SMOKE_PART: all, one after the other
if [ "${SMOKE_PART:-all}" != asio ]; then
    m0_run m1-seed seed
    m0_run m1-run run_program
    collect > /dev/null 2>&1
    m0_run m1-check-launcher chk_launcher
    m0_run m1-check-lua chk_lua
    # M10 diagnostics: what sclang.log says around a stop of its server (and its first lines), printed whatever happens
    chk_sclang_context() {
        local l="$LOGS/sclang.log"
        echo "--- sclang.log: $(wc -l < "$l" 2> /dev/null) lines; the lines around 'exited with exit code':"
        grep -a -n -B14 -A4 "exited with exit code" "$l" 2> /dev/null | cut -c1-240 | head -50
        echo "--- the first 25 lines:"; head -n 25 "$l" 2> /dev/null | cut -c1-200
        echo "--- the last 12 lines:"; tail -n 12 "$l" 2> /dev/null | cut -c1-200
        return 0
    }
    m0_run m10-sclang-context chk_sclang_context
    m0_run m2-list-audio list_audio
    m0_run m2-check-audio chk_audio
    m0_run m2-audio-numbers chk_audio_numbers
    m0_run m2-run-fallback run_fallback
    m0_run m2-check-fallback chk_fallback
    m0_run m3-run-input run_input
    m0_run m3-check-input chk_input
    m0_run m4-check-midi chk_midi
    m0_run m6-check-maiden chk_maiden
    m0_run m6-check-repl chk_repl
    m0_run m6-check-tools chk_tools
    m0_run m6-check-heal chk_heal
    m0_run m7-check-packs chk_packs
    m0_run m9-check-twins chk_twins
    m0_run m11-check-menu-pages chk_menu_pages
    m0_run m12-check-audio-shot chk_audio_shot
    m0_run m13-run-arc-probe run_arc_probe
    m0_run m13-check-arc chk_arc
    m0_run m50-run-vgrid-probe run_vgrid_probe
    m0_run m50-check-vgrid chk_vgrid
    m0_run m66-run-look-probe run_m66_probe
    m0_run m66-check-look chk_m66
    m0_run m57-run-share-probe run_share_probe
    m0_run m57-check-share chk_share
    m0_run m71-run-sharereal-probe run_sharereal_probe
    m0_run m71-check-sharereal chk_sharereal
    m0_run m16-run-pin-probe run_pin_probe
    m0_run m16-check-pin chk_pin
    m0_run m27-run-extdrop run_extdrop
    m0_run m27-check-extdrop chk_extdrop
    m0_run m31-run-download-paths run_download_paths
    m0_run m31-check-download-paths chk_download_paths
fi
if [ "${SMOKE_PART:-all}" != main ]; then
    m0_run m19-run-asio run_asio
    m0_run m19-check-asio-none chk_asio_case none
    m0_run m19-check-asio-ok chk_asio_case ok
    m0_run m19-check-asio-busy chk_asio_case busy
    m0_run m19-check-asio-nostart chk_asio_case nostart
    m0_run m20-check-asio-reopen chk_asio_case reopen
    m0_run m20-check-asio-fromnull chk_asio_case fromnull
    m0_run m20-check-asio-rate44 chk_asio_case rate44
    m0_run m20-check-asio-hold chk_asio_case hold
    m0_run m20-check-asio-lie chk_asio_case lie
    m0_run m31-check-asio-vanish chk_asio_case vanish
fi
if [ "${SMOKE_PART:-all}" != asio ]; then
    m0_run m17-run-quit-sleep run_quit_grid sleep 400 300
    m0_run m17-check-quit-sleep chk_quit_grid sleep
    m0_run m17-run-quit-sleepmod run_quit_grid sleepmod 400 300
    m0_run m17-check-quit-sleepmod chk_quit_grid sleepmod
    m0_run m17-run-quit-fast run_quit_grid sleepmodfast 400 300
    m0_run m17-check-quit-fast chk_quit_grid sleepmodfast
    m0_run m17-run-quit-old run_quit_grid sleepmodfast-old 400 300
    m0_run m17-check-quit-old chk_quit_grid sleepmodfast-old
    m0_run m17-run-quit-event run_quit_grid event 400 300
    m0_run m17-check-quit-event chk_quit_grid event
    m0_run m17-run-quit-launcher run_quit_grid launcher 130 300
    m0_run m17-check-quit-launcher chk_quit_grid launcher
    m0_run m17-run-quit-restart run_quit_grid restart 110 200
    m0_run m17-check-quit-restart chk_quit_grid restart
    m0_run m17-run-quit-stall run_quit_grid stall 400 300
    m0_run m17-check-quit-stall chk_quit_grid stall
    m0_run m15-run-cc2-probe run_cc2_probe
    m0_run m15-check-cc2 chk_cc2
    m0_run m10-run-twins-engine run_twins_engine
    m0_run m10-check-twins-engine chk_twins_engine
    m0_run m10-check-longpath chk_longpath
    m0_run m11-run-enc-burst run_enc_burst
    m0_run m11-check-enc-burst chk_enc_burst
    m0_run m10-run-server-kill run_server_kill
    m0_run m10-check-server-kill chk_server_kill
    m0_run m21-run-sclang-kill run_sclang_kill
    m0_run m21-check-sclang-kill chk_sclang_kill
    m0_run m22-run-busy-ports run_busy_ports
    m0_run m22-check-busy-ports chk_busy_ports
    m0_run m21-run-two-copies run_two_copies
    m0_run m21-check-two-copies chk_two_copies
    m0_run m21-run-tape run_tape
    m0_run m21-check-tape-restart chk_tape restart
    m0_run m21-check-tape-quit chk_tape quit
    m0_run m21-check-tape-shutdown chk_tape shutdown
    m0_run m21-check-tape-launcher chk_tape launcher
    m0_run m22-run-nonascii run_nonascii
    m0_run m22-check-nonascii-launcher na_chk chk_launcher
    m0_run m22-check-nonascii-lua na_chk chk_lua
    m0_run m22-check-nonascii-script na_chk chk_script
    m0_run m22-check-nonascii-utf8 na_chk chk_nonascii_utf8
    m0_run m22-check-nonascii-sclang na_chk chk_sclang_context
    m0_run m22-check-nonascii-audio na_chk chk_audio
    m0_run m22-check-nonascii-noise na_chk chk_noise
    m0_run m22-run-nonascii-tape run_nonascii_tape
    m0_run m22-check-nonascii-tape chk_nonascii_tape
    m0_run m7-run-plugin-load run_plugin_load
    m0_run m7-check-plugin-load chk_plugin_load
    m0_run m7-check-plugins-server chk_plugins_server
    m0_run m7-check-maiden-stale chk_maiden_stale
    m0_run m7-check-win-paths run_win_paths
    m0_run m8-check-extfolders run_extfolders
    m0_run m8-check-picker run_picker
    m0_run m7-run-failing run_failing
    m0_run m7-check-failing chk_failing
    m0_run m18-run-engine-guard run_engine_guard
    m0_run m18-check-engine-guard chk_engine_guard
    m0_run m2-run-cycles run_cycles
    m0_run m2-check-cycles chk_cycles
    m0_run m1-check-keyboard chk_keyboard
    m0_run m1-check-noise chk_noise
    m0_run m1-check-sclang chk_sclang
    m0_run m1-check-script chk_script
    m0_run m1-check-screen chk_png
    m0_run m1-check-crash chk_crash
    m0_run m1-check-diagnostics chk_diagnostics
fi
exit 0
