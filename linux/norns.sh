#!/bin/bash
# norns on Linux (desktop): start jackd if none runs, norns (matron + crone + softcut) and sclang
# with HOME set to the norns home, like macos/norns.sh.
#
# layout (same as /home/we on the device):
#   <norns home>/norns          this repository
#   <norns home>/dust           scripts, audio, data
#   <norns home>/matronrc.lua   written on first start (desktop screen)
#
# installed (the .deb: a program tree with an INSTALLED marker file, /opt/verdandi): the norns home is NORNS_HOME, else the
# first line of ~/.config/verdandi/home, else ~/Verdandi. in every mode <norns home>/norns is a link to the program tree; it is
# created, and moved when it points at another tree (a developer checkout and the package can share one home: the tree
# started last owns the link). a real folder called norns in the home is never replaced.
#
# usage: linux/norns.sh [--terminal]
#   default: matron and sclang REPLs are websockets (127.0.0.1:5555/5556), the log is in
#            <norns home>/logs/norns.log (the last 5 runs are kept: norns.1.log ...); maiden (the web editor and script catalog) at
#            http://127.0.0.1:5000/maiden, its log in <norns home>/logs/maiden.log
#   --terminal: matron's lua REPL and log are this terminal
#
# environment (all optional):
#   NORNS_HOME          the norns home (default: checkout: the folder above this repository; installed: see above)
#   NORNS_INSTALLED     1 / 0: treat this program tree as installed / as a checkout (default: the INSTALLED marker file)
#   NORNS_JACK_DRIVER   jackd driver, default "alsa"; "dummy" for headless runs
#   NORNS_JACK_RATE / NORNS_JACK_PERIOD   default 48000 / 1024
#   NORNS_NO_SCLANG=1   do not start sclang
#   NORNS_AUDIO_SERVER  "auto" (default): use a JACK server that answers; else, if PipeWire runs, run
#                       this script again under pw-jack; else start jackd. "jackd": always start our own
#                       jackd. "pipewire": always use PipeWire's JACK through pw-jack.
#                       NORNS_JACK_DRIVER given (and no server answering) also means our own jackd.
#   NORNS_IN_PORTS / NORNS_OUT_PORTS   sound card to use, as the start of its JACK client name (the
#                       card's name in PipeWire). default: the session's default source / sink under
#                       PipeWire (wpctl), else the first card. audio.conf in the norns home may hold
#                       in_ports=... and out_ports=... (the environment wins)
#   NORNS_NO_SHIMS=1    do not put linux/shims (sudo, systemctl for norns-* units) first on the PATH of norns
#   NORNS_MAIDEN        where maiden is (default <norns home>/maiden, built by linux/maiden-build.sh); started if there
#   NORNS_MANUAL        the page the MANUAL button opens (default linux/manual/manual.html in this repository)
#   NORNS_MAIDEN_PORT   maiden's port (default 5000). maiden and the REPL websockets (5555, 5556) answer on 127.0.0.1 only,
#                       and the REPL websockets only to a browser page that maiden served (ws-wrapper's Origin check)
#   NORNS_DECIDE_ONLY=1 print the decision ("DECIDE action=... server=... in=... out=...") and exit

set -u

# `verdandi tidy ...`: the clean-up tool (linux/tidy.sh), nothing of the launcher runs
if [ "${1:-}" = tidy ]; then
    shift
    exec "$(cd "$(dirname "$0")" && pwd)/tidy.sh" "$@"
fi
# `verdandi scan-fkeys`: which of your scripts read F9, F11 or F12 (the keys of the screen window); reads only
if [ "${1:-}" = scan-fkeys ]; then shift; exec "$(cd "$(dirname "$0")" && pwd)/scan-fkeys.sh" "$@"; fi

TERMINAL=0
[ "${1:-}" = "--terminal" ] && TERMINAL=1

# this script's own absolute path: a re-run (pw-jack) may start in another working directory, so $0 is not enough
SELF="$(cd "$(dirname "$0")" && pwd)/$(basename "$0")"
REPO="$(cd "$(dirname "$0")/.." && pwd)"
JACK_DRIVER="${NORNS_JACK_DRIVER:-alsa}"

# the name a person sees (window title, dialogs): linux/brand.sh. internal names keep "Verdandi"
. "$REPO/linux/brand.sh"
export NORNS_DISPLAY_NAME="$VERDANDI_DISPLAY_NAME"
# the window class (the panel and the window list match the menu entry with it) and the window icon: the installed icon, else the repository's
export SDL_VIDEO_X11_WMCLASS="$VERDANDI_WM_CLASS"
if [ -z "${NORNS_ICON:-}" ]; then
    for i in /usr/share/icons/hicolor/256x256/apps/verdandi.png "$REPO/macos/norns-icon.png"; do
        [ -f "$i" ] && { export NORNS_ICON="$i"; break; }
    done
fi

# installed tree (the .deb) or checkout
if [ -n "${NORNS_INSTALLED:-}" ]; then
    INSTALLED="$NORNS_INSTALLED"
elif [ -f "$REPO/INSTALLED" ]; then
    INSTALLED=1
else
    INSTALLED=0
fi
if [ "$INSTALLED" = 1 ]; then MODE=installed; else MODE=dev; fi
# which build is this (the package has BUILD.txt, first line "<version> <hash>", the same as the Windows build): the version line on the home page of the norns window (VERDANDI_BUILD) and the first line
# of the log. a checkout has no BUILD.txt and shows nothing, as before (docs/port/phase-m36.md)
if [ -z "${VERDANDI_BUILD:-}" ] && [ -f "$REPO/BUILD.txt" ]; then
    VERDANDI_BUILD="$(head -n 1 "$REPO/BUILD.txt" | tr -d '\r')"
    export VERDANDI_BUILD VERDANDI_BUILD_SAY=1
fi

# the norns home and where it came from
if [ -n "${NORNS_HOME:-}" ]; then
    HOME_SOURCE=env
elif [ "$INSTALLED" = 1 ]; then
    HOME_CONF="${XDG_CONFIG_HOME:-${HOME:-}/.config}/verdandi/home"
    NORNS_HOME="$(head -n 1 "$HOME_CONF" 2>/dev/null | tr -d '\r')"
    case "$NORNS_HOME" in
    "~/"*) NORNS_HOME="${HOME:-}/${NORNS_HOME#\~/}" ;;
    esac
    if [ -n "$NORNS_HOME" ]; then
        HOME_SOURCE=config
    else
        NORNS_HOME="${HOME:-}/Verdandi"
        HOME_SOURCE=default
    fi
else
    NORNS_HOME="$(dirname "$REPO")"
    HOME_SOURCE=repo
fi
case "$NORNS_HOME" in /*) ;; *) echo "norns.sh: the norns home '$NORNS_HOME' is not an absolute path"; exit 1 ;; esac
# exported now: HOME is set to the norns home below, and the run under pw-jack (a second run of this script) must find the same home, not work out
# "$HOME/Verdandi" again from the changed HOME (that was ~/Verdandi/Verdandi on PipeWire machines)
export NORNS_HOME

# <norns home>/norns must lead to this tree (matron reads $HOME/norns/lua and $HOME/norns/resources). ok, create, repoint
# (a link that points at another tree) or conflict (a real folder that is not this tree)
LINK="$NORNS_HOME/norns"
if [ -L "$LINK" ] || [ -e "$LINK" ]; then
    if [ "$(cd "$LINK" 2>/dev/null && pwd -P)" = "$(cd "$REPO" && pwd -P)" ]; then
        LINK_STATE=ok
    elif [ -L "$LINK" ]; then
        LINK_STATE=repoint
    else
        LINK_STATE=conflict
    fi
else
    LINK_STATE=create
fi

# started from the desktop there is no terminal: the problems are shown in a dialog and the output is kept in a file
[ -z "${NORNS_HAVE_TTY:-}" ] && { [ -t 1 ] || [ -t 2 ]; } && export NORNS_HAVE_TTY=1
fail() {
    echo "norns.sh: $*"
    if [ -z "${NORNS_HAVE_TTY:-}" ]; then
        if command -v zenity >/dev/null; then zenity --error --title="$VERDANDI_DISPLAY_NAME" --no-markup --text="$*" 2>/dev/null
        elif command -v kdialog >/dev/null; then kdialog --error "$*" 2>/dev/null
        elif command -v notify-send >/dev/null; then notify-send "$VERDANDI_DISPLAY_NAME" "$*" 2>/dev/null
        fi
    fi
    exit 1
}

jack_up() { jack_lsp >/dev/null 2>&1; }
pw_up() { pw-cli info 0 >/dev/null 2>&1; }
PW_JACK="${NORNS_PW_JACK:-$(command -v pw-jack || true)}"
# a key from audio.conf in the norns home (the last one wins)
conf_get() { sed -n "s/^$1=//p" "$NORNS_HOME/audio.conf" 2>/dev/null | tail -1; }
# the name of PipeWire's default sink / source: also the name of its JACK client
pw_default() { wpctl inspect "$1" 2>/dev/null | sed -n 's/.*node\.description = "\(.*\)".*/\1/p' | head -1; }

# which audio server: SERVER (jackd, pipewire, jack = something else answering), ACTION
decide_server() {
    local want="${NORNS_AUDIO_SERVER:-auto}"
    SERVER=jack
    if jack_up; then
        ACTION=use-running
        if [ "${NORNS_REEXEC:-0}" = 1 ] || { pw_up && jack_lsp 2>/dev/null | grep -q '^Midi-Bridge:'; }; then
            SERVER=pipewire
        fi
        return
    fi
    if [ "$want" = jackd ] || { [ "$want" = auto ] && { [ -n "${NORNS_JACK_DRIVER:-}" ] || ! pw_up; }; }; then
        ACTION=start-jackd
        SERVER=jackd
        return
    fi
    SERVER=pipewire
    if [ "${NORNS_REEXEC:-0}" = 1 ]; then
        ACTION=pipewire-no-jack
    elif pw_up && [ -x "$PW_JACK" ]; then
        ACTION=reexec-pw-jack
    else
        ACTION=need-pw-jack
    fi
}

# the card to use, as a prefix of its JACK client name ("" = the first one)
decide_devices() {
    IN_PORTS="${NORNS_IN_PORTS:-$(conf_get in_ports)}"
    OUT_PORTS="${NORNS_OUT_PORTS:-$(conf_get out_ports)}"
    if [ "$SERVER" = pipewire ]; then
        local d
        if [ -z "$IN_PORTS" ]; then
            d="$(pw_default @DEFAULT_AUDIO_SOURCE@)"
            case "$d" in "Monitor of "*) d="" ;; esac
            IN_PORTS="$d"
        fi
        [ -z "$OUT_PORTS" ] && OUT_PORTS="$(pw_default @DEFAULT_AUDIO_SINK@)"
    fi
}

# audio.conf (written by SYSTEM > AUDIO): input= output= (ALSA devices for our own jackd), rate=, period=;
# NORNS_JACK_RATE / NORNS_JACK_PERIOD in the environment win. without a file: 48000 Hz, period 1024
read_audio_conf() {
    local v
    JACK_IN="$(conf_get input)"
    JACK_OUT="$(conf_get output)"
    v="$(conf_get rate)"
    case "$v" in 44100 | 48000 | 88200 | 96000) ;; *) v=48000 ;; esac
    JACK_RATE="${NORNS_JACK_RATE:-$v}"
    v="$(conf_get period)"
    case "$v" in 64 | 128 | 256 | 512 | 1024) ;; *) v=1024 ;; esac
    JACK_PERIOD="${NORNS_JACK_PERIOD:-$v}"
}
jackd_args() {
    if [ "$JACK_DRIVER" = dummy ]; then
        # the dummy driver needs no realtime; jackd -r keeps it quiet in containers
        JACKD_ARGS=(-r -d dummy -r "$JACK_RATE" -p "$JACK_PERIOD")
    else
        JACKD_ARGS=(-d "$JACK_DRIVER" -r "$JACK_RATE" -p "$JACK_PERIOD")
        # one device chosen: the other side is the first card, named, so jackd opens both
        if [ "$JACK_DRIVER" = alsa ] && [ -n "$JACK_IN$JACK_OUT" ]; then
            JACKD_ARGS+=(-C "${JACK_IN:-hw:0}" -P "${JACK_OUT:-hw:0}")
        fi
    fi
}
# PipeWire's sample rate: the system's, not ours
pw_rate() { pw-metadata -n settings 0 clock.rate 2>/dev/null | sed -n "s/.*key:'clock\.rate' value:'\([0-9]*\)'.*/\1/p" | head -1; }

# the rate shown on SYSTEM > AUDIO, and under PipeWire the buffer request (experimental): audio.conf period
# becomes PIPEWIRE_QUANTUM for everything we start. an own PIPEWIRE_QUANTUM in the environment stays
decide_rate() {
    QUANTUM=""
    case "$SERVER" in
    jackd) AUDIO_RATE="$JACK_RATE" ;;
    pipewire)
        AUDIO_RATE="$(pw_rate)"
        AUDIO_RATE="${AUDIO_RATE:-48000}"
        local p
        p="$(conf_get period)"
        case "$p" in 64 | 128 | 256 | 512 | 1024 | 2048) QUANTUM="$p/$AUDIO_RATE" ;; esac
        if [ -n "$QUANTUM" ] && [ -z "${PIPEWIRE_QUANTUM:-}" ]; then export PIPEWIRE_QUANTUM="$QUANTUM"; fi
        ;;
    *) AUDIO_RATE="$(jack_samplerate 2>/dev/null)" ;;
    esac
}

JACK_DRIVER="${NORNS_JACK_DRIVER:-alsa}"
decide_server
decide_devices
read_audio_conf
decide_rate
# a second start does not start a second copy: it asks the running Verdandi to bring its window (and its screen window, if the screen is detached) to the front.
# the request is a small control file in the norns home (.norns-raise); the running matron answers in .norns-raise.done ("ok" or "no-window", matron/src/platform/
# macos/sdl_bridge.cc, raise_poll). nothing else is written here: no log is rotated, no setting touched, nothing of the running instance changes. an old build, another
# norns home or a norns that is still starting does not answer: then the one plain sentence below is the dialog of before. no window manager, xdotool or wmctrl is needed.
# NORNS_RAISE_WAIT: seconds to wait for the answer (default 4). NORNS_CHECK_RUNNING_ONLY=1 (tests): stop after this check when nothing runs
if pgrep -x norns > /dev/null; then
    REQ="$NORNS_HOME/.norns-raise"
    ANS="$NORNS_HOME/.norns-raise.done"
    rm -f "$ANS" 2> /dev/null
    if [ -d "$NORNS_HOME" ] && : > "$REQ" 2> /dev/null; then
        answer=""
        n=0
        while [ $n -lt $(( ${NORNS_RAISE_WAIT:-4} * 10 )) ]; do
            if [ -f "$ANS" ]; then answer="$(head -n 1 "$ANS" 2> /dev/null)"; break; fi
            sleep 0.1
            n=$((n + 1))
        done
        rm -f "$REQ" "$ANS" 2> /dev/null
        case "$answer" in
        ok)
            echo "norns.sh: Verdandi is already running: its window was brought to the front"
            exit 0
            ;;
        no-window) fail "Verdandi is already running but has no window to bring to the front." ;;
        esac
        fail "Verdandi is already running, but it did not answer the request to show its window (it may be starting up, or using another norns home)."
    fi
    fail "Verdandi is already running, and its norns home cannot be written to ask it to show its window."
fi
if [ "${NORNS_CHECK_RUNNING_ONLY:-0}" = 1 ]; then echo "norns.sh: no Verdandi is running"; exit 0; fi

# the user's own HOME and XDG folders, for the programs the window starts for the user (xdg-open: the default browser is in the
# user's ~/.config/mimeapps.list, not in the norns home). matron gives them back to xdg-open only (matron/src/platform/macos/open_url.c).
# recorded ONCE, by the first run: the second run (under pw-jack) sees the norns home as HOME and the norns cache as XDG_CACHE_HOME, and would
# record those as the user's (a browser then keeps its cache in the norns home)
if [ -z "${NORNS_USER_HOME:-}" ]; then
    export NORNS_USER_HOME="${HOME:-}"
    for v in XDG_CONFIG_HOME XDG_DATA_HOME XDG_CACHE_HOME XDG_STATE_HOME; do
        [ -n "${!v:-}" ] && export "NORNS_USER_$v=${!v}"
    done
fi
# NORNS_DECIDE_ONLY=reexec: as 1, but a decision to re-run under pw-jack is carried out (tests the re-run)
if [ "${NORNS_DECIDE_ONLY:-0}" = 1 ] || { [ "${NORNS_DECIDE_ONLY:-0}" = reexec ] && [ "$ACTION" != reexec-pw-jack ]; }; then
    echo "DECIDE action=$ACTION server=$SERVER in=$IN_PORTS out=$OUT_PORTS"
    echo "DECIDE-HOME mode=$MODE home=$NORNS_HOME source=$HOME_SOURCE link=$LINK_STATE"
    if [ "$ACTION" = start-jackd ]; then
        jackd_args
        echo "DECIDE-JACKD ${JACKD_ARGS[*]}"
    fi
    echo "DECIDE-USERENV home=${NORNS_USER_HOME:-} cache=${NORNS_USER_XDG_CACHE_HOME-unset} config=${NORNS_USER_XDG_CONFIG_HOME-unset}"
    echo "DECIDE-RATE ${AUDIO_RATE:-}"
    echo "DECIDE-BUILD ${VERDANDI_BUILD:-}"
    echo "DECIDE-QUANTUM ${QUANTUM}"
    exit 0
fi

export HOME="$NORNS_HOME"
# the caches of libraries (the graphics shader cache) go to <norns home>/cache and are capped, not into a hidden folder of the home
export XDG_CACHE_HOME="$NORNS_HOME/cache" MESA_SHADER_CACHE_MAX_SIZE=64M
export JACK_NO_START_SERVER=1
# no norns hardware: the keyboard drives K1-3 / E1-3 when nothing else wants the keys
# (lua/core/keyboard.lua)
export NORNS_HARDWARE_KEYS=1
export NORNS_PLATFORM=linux
# SDL would catch SIGTERM and turn it into a quit event nothing reads yet (no window event pump
# on linux until phase 2): let the signal end norns
export SDL_NO_SIGNAL_HANDLERS=1
mkdir -p "$NORNS_HOME" || fail "cannot create the norns home $NORNS_HOME"
cd "$NORNS_HOME" || exit 1
# logs/, logs/crash/ and cache/ (docs/port/clean-layout.md): the clean-up tool keeps the last 5 runs of every log, caps launcher.log (1 MB) and keeps the last
# 5 crash reports; the PATH of the tool is also what the CLEAN UP page runs
export NORNS_TIDY="$REPO/linux/tidy.sh"
"$NORNS_TIDY" rotate || echo "norns.sh: could not prepare logs/ and cache/ in $NORNS_HOME"
NORNS_LOGS="$NORNS_HOME/logs"
# from the desktop: what this script says goes to a file
if [ -z "${NORNS_HAVE_TTY:-}" ] && [ "$INSTALLED" = 1 ] && [ $TERMINAL -eq 0 ] && [ "${NORNS_LAUNCHER_LOG:-1}" != 0 ]; then
    exec >> "$NORNS_LOGS/launcher.log" 2>&1
fi
# the first line of the log names the build (set above; only the first run of this script says it, the re-run under pw-jack has VERDANDI_BUILD already)
[ -n "${VERDANDI_BUILD_SAY:-}" ] && echo "norns.sh: build $VERDANDI_BUILD" && unset VERDANDI_BUILD_SAY
case "$LINK_STATE" in
conflict) fail "$LINK is a folder that is not this program ($REPO). Move it away, or choose another norns home (NORNS_HOME, or ~/.config/verdandi/home)." ;;
repoint) echo "norns.sh: $LINK pointed at $(readlink "$LINK"), now at $REPO" ; ln -sfn "$REPO" "$LINK" ;;
create) ln -s "$REPO" "$LINK" || fail "cannot create $LINK" ;;
esac

# the parts of an installed tree that are not in a system folder
if [ -d "$REPO/supercollider/bin" ]; then export PATH="$REPO/supercollider/bin:$PATH"; fi
if [ -d "$REPO/lib" ]; then export LD_LIBRARY_PATH="$REPO/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"; fi

mkdir -p dust/code dust/audio dust/data
if [ -f "$REPO/update/version.txt" ] && ! cmp -s "$REPO/update/version.txt" version.txt; then
    cp "$REPO/update/version.txt" version.txt
fi
if [ ! -f matronrc.lua ]; then
    cat > matronrc.lua <<'RC'
-- Linux desktop: the norns window (screen:sdl). keys and encoders: see readme-macos.md
_boot.add_io('screen:sdl', {})
RC
fi

# sclang: the include paths norns-config.sc sets up on the device, and two Linux-only class folders, loaded here and nowhere else (the device and macOS never see them):
#   sc/linux          class extensions that make SuperCollider's own file operations (PathName, File, SoundFile, String.pathMatch, shell commands, the paths sent to scsynth for
#                     Buffer.read and the like) understand the virtual /home/we that scripts and engines write into their code (docs/port/KNOWN-ISSUES.md item 20;
#                     sc/linux/NornsVirtualHome.sc). NORNS_SC_VIRTUAL_HOME=0 leaves it out (for tests)
#   sc/linux-compat   lets the few SynthDefs of mods that SuperCollider 3.14 would refuse build (item 21; sc/linux-compat/NornsSynthDefCompat.sc). NORNS_SC_COMPAT=0 leaves it out
SC_CONF="$NORNS_HOME/.config/SuperCollider"
mkdir -p "$SC_CONF"
SC_EXTRA_DIRS=""
[ "${NORNS_SC_VIRTUAL_HOME:-1}" != 0 ] && SC_EXTRA_DIRS="$SC_EXTRA_DIRS linux"
[ "${NORNS_SC_COMPAT:-1}" != 0 ] && SC_EXTRA_DIRS="$SC_EXTRA_DIRS linux-compat"
# written again when the program moved (checkout vs package) or when the list of folders is not the one this start wants: the old one is kept as .old
sc_conf_current() {
    local d
    grep -qF "\"$REPO/sc/core\"" "$SC_CONF/sclang_conf.yaml" || return 1
    for d in linux linux-compat; do
        case " $SC_EXTRA_DIRS " in
            *" $d "*) grep -qF "\"$REPO/sc/$d\"" "$SC_CONF/sclang_conf.yaml" || return 1 ;;
            *) ! grep -qF "/sc/$d\"" "$SC_CONF/sclang_conf.yaml" || return 1 ;;
        esac
    done
}
if [ -f "$SC_CONF/sclang_conf.yaml" ] && ! sc_conf_current; then
    echo "norns.sh: sclang_conf.yaml did not match this program folder or its SuperCollider extensions: written again (the old one is sclang_conf.yaml.old)"
    mv -f "$SC_CONF/sclang_conf.yaml" "$SC_CONF/sclang_conf.yaml.old"
fi
if [ ! -f "$SC_CONF/sclang_conf.yaml" ]; then
    {
        echo "includePaths:"
        echo "    - \"$REPO/sc/core\""
        echo "    - \"$REPO/sc/engines\""
        for d in $SC_EXTRA_DIRS; do echo "    - \"$REPO/sc/$d\""; done
        echo "    - \"$NORNS_HOME/dust\""
        echo "excludePaths:"
        echo "    []"
        echo "postInlineWarnings: false"
    } > "$SC_CONF/sclang_conf.yaml"
fi

if pgrep -x norns >/dev/null; then
    fail "norns is already running"
fi

# the MANUAL button of the window opens this (the window says so if the file is not there)
export NORNS_MANUAL="${NORNS_MANUAL:-$REPO/linux/manual/manual.html}"
if [ -x "$REPO/maiden/maiden" ]; then MAIDEN_DEFAULT="$REPO/maiden"; else MAIDEN_DEFAULT="$NORNS_HOME/maiden"; fi
MAIDEN="${NORNS_MAIDEN:-$MAIDEN_DEFAULT}"
MAIDEN_PORT="${NORNS_MAIDEN_PORT:-5000}"
case "$MAIDEN_PORT" in '' | *[!0-9]*) echo "norns.sh: NORNS_MAIDEN_PORT='$MAIDEN_PORT' is not a port number"; exit 1 ;; esac
export NORNS_MAIDEN_PORT="$MAIDEN_PORT" # the MAIDEN button of the window opens this port
# the pages maiden serves: the only origins a browser may open the REPL websockets from (ws-wrapper)
WS_ORIGINS="http://127.0.0.1:$MAIDEN_PORT,http://localhost:$MAIDEN_PORT"

PIDS=""
JACK_PID=""
# a process and everything below it, children first
tree() {
    local c
    for c in $(pgrep -P "$1" 2>/dev/null); do tree "$c"; done
    kill "$1" 2>/dev/null
}
cleanup() {
    trap - EXIT INT TERM
    local p
    # reverse start order: jackd goes last, after everything that plays through it
    for p in $(echo $PIDS | tr ' ' '\n' | tac); do tree "$p"; done
    wait 2>/dev/null
}
trap cleanup EXIT
trap 'exit 130' INT TERM

case "$ACTION" in
reexec-pw-jack)
    echo "norns.sh: no JACK server, but PipeWire runs: starting again under pw-jack"
    export NORNS_REEXEC=1
    exec "$PW_JACK" /bin/bash "$SELF" "$@"
    ;;
need-pw-jack)
    echo "norns.sh: PipeWire is the sound server here but pw-jack is not available (or PipeWire is not running)."
    echo "          install it (Debian/Ubuntu: sudo apt install pipewire-jack), or use our own JACK:"
    echo "          NORNS_AUDIO_SERVER=jackd NORNS_JACK_DRIVER=dummy linux/norns.sh   (silent)"
    exit 1
    ;;
pipewire-no-jack)
    fail "no JACK server answers even under pw-jack. Is pipewire-jack installed and PipeWire running?"
    ;;
esac
echo "norns.sh: audio server: $SERVER${IN_PORTS:+, input '$IN_PORTS'}${OUT_PORTS:+, output '$OUT_PORTS'}"
export NORNS_AUDIO_SERVER_MODE="$SERVER"
# the optional sink monitor input (hears norns too); off unless asked: environment or audio.conf sys_monitor=1
NORNS_SYS_MONITOR="${NORNS_SYS_MONITOR:-$(conf_get sys_monitor)}"
export NORNS_SYS_MONITOR
# the optional MIDI auto-connect: JACK MIDI output port name prefixes (";" between) to link to Verdandi:midi_in (midi_in_from), and JACK MIDI input port prefixes Verdandi:midi_out is linked to (midi_out_to). both off by default
# M39: the default of midi_in_from is another program's virtual MIDI output (Reaper's "virtual": the port "Virtual RawMIDI"), linked to Verdandi:midi_in by itself, one source at a time (docs/port/phase-m39.md).
# a line midi_in_from=<list> in audio.conf replaces it, an empty line "midi_in_from=" turns it off, NORNS_MIDI_IN_FROM in the environment beats the file (as before)
unset NORNS_MIDI_IN_FROM_DEFAULT
if [ -z "${NORNS_MIDI_IN_FROM:-}" ]; then
    if grep -q '^midi_in_from=' "$NORNS_HOME/audio.conf" 2> /dev/null; then
        NORNS_MIDI_IN_FROM="$(conf_get midi_in_from)"
    else
        NORNS_MIDI_IN_FROM="Midi-Bridge:Client-*Virtual RawMIDI"
        NORNS_MIDI_IN_FROM_DEFAULT=1
        export NORNS_MIDI_IN_FROM_DEFAULT
    fi
fi
export NORNS_MIDI_IN_FROM
NORNS_MIDI_OUT_TO="${NORNS_MIDI_OUT_TO:-$(conf_get midi_out_to)}"
export NORNS_MIDI_OUT_TO
# sound cards the device monitor must not open as MIDI controllers: the kernel's virtual MIDI card (snd-virmidi) is the bridge a DAW reads, and a raw port has one reader.
# audio.conf midi_ignore=<names separated by ;> (default "VirMIDI;Virtual Raw MIDI"; "midi_ignore=" alone ignores no name; the alsa_midi_out_to target is always ignored)
if [ -z "${NORNS_MIDI_IGNORE+x}" ] && grep -q '^midi_ignore=' "$NORNS_HOME/audio.conf" 2> /dev/null; then
    NORNS_MIDI_IGNORE="$(conf_get midi_ignore)"
    export NORNS_MIDI_IGNORE
fi
# the virtual MIDI device as an ALSA sequencer port ("Verdandi out"): on unless NORNS_ALSA_MIDI=0 or alsa_midi=0 in audio.conf
NORNS_ALSA_MIDI="${NORNS_ALSA_MIDI:-$(conf_get alsa_midi)}"
export NORNS_ALSA_MIDI
# an ALSA sequencer client or port whose name starts with this gets "Verdandi out" subscribed to it (Reaper reads raw MIDI only: the snd-virmidi card is the bridge, "VirMIDI"). off unless given
NORNS_ALSA_MIDI_OUT_TO="${NORNS_ALSA_MIDI_OUT_TO:-$(conf_get alsa_midi_out_to)}"
export NORNS_ALSA_MIDI_OUT_TO
# serialosc (serialosc-device) on the grid's serial port is reported; NORNS_SERIALOSC_CHECK=0 or serialosc_check=0 in audio.conf turns that off
NORNS_SERIALOSC_CHECK="${NORNS_SERIALOSC_CHECK:-$(conf_get serialosc_check)}"
export NORNS_SERIALOSC_CHECK
# SuperCollider plug-ins built for another machine (a script's installer fetched a Raspberry Pi bundle): reported before sclang starts, never moved.
# NORNS_PLUGIN_CHECK=0 or plugin_check=0 in audio.conf turns the check off
NORNS_PLUGIN_CHECK="${NORNS_PLUGIN_CHECK:-$(conf_get plugin_check)}"
export NORNS_PLUGIN_CHECK
# the mi-UGens pack Verdandi ships (x86_64): copied into the user's SuperCollider extension folder before sclang starts, so that Emplaitress, Terrarium
# and the other scripts that want it find it and never download the Raspberry Pi build. NORNS_MI_UGENS=0 or mi_ugens=0 in audio.conf turns that off
NORNS_MI_UGENS="${NORNS_MI_UGENS:-$(conf_get mi_ugens)}"
export NORNS_MI_UGENS
# (the .deb has it in $REPO/mi-ugens; a checkout has the one that linux/build.sh built, build/linux/mi-ugens: docs/port/phase-m35.md)
if [ -z "${NORNS_MI_PACK:-}" ]; then
    if [ -d "$REPO/mi-ugens/mi-UGens" ]; then
        NORNS_MI_PACK="$REPO/mi-ugens/mi-UGens"
    else
        NORNS_MI_PACK="$REPO/build/linux/mi-ugens/mi-ugens-pack/mi-UGens"
    fi
fi
# a script's download of the Raspberry Pi mi-UGens next to Verdandi's own (intact) pack is moved aside into disabled/ before sclang starts, with a manifest
# line and one window note; with the own pack missing or changed nothing is moved. NORNS_MI_UGENS_HEAL=0 or mi_ugens_heal=0 in audio.conf turns it off,
# also for the check while norns runs (it then only shows a note, the move is always a confirmation in SYSTEM > CLEAN UP)
NORNS_MI_UGENS_HEAL="${NORNS_MI_UGENS_HEAL:-$(conf_get mi_ugens_heal)}"
export NORNS_MI_UGENS_HEAL
# the NamAmp plug-in (princeton's NAM amp) ships x86_64 too: seeded to Extensions/princeton/NamAmp.so before sclang starts when the script is installed. NORNS_NAMAMP=0 or
# namamp=0 in audio.conf turns that (and the cmp/cp shims' special case) off. namamp_gain=<dB> (NORNS_NAMAMP_GAIN, default 0) is added to the gain argument that the
# script sends with namLoad; the plug-in reads it at every load (restart norns or load the model again)
NORNS_NAMAMP="${NORNS_NAMAMP:-$(conf_get namamp)}"
export NORNS_NAMAMP
NORNS_NAMAMP_GAIN="${NORNS_NAMAMP_GAIN:-$(conf_get namamp_gain)}"
export NORNS_NAMAMP_GAIN
NORNS_NAMAMP_PACK="${NORNS_NAMAMP_PACK:-$REPO/namamp/NamAmp}"
export NORNS_NAMAMP_PACK
# the PortedPlugins pack (x86_64: AnalogChew, AnalogLoss and AnalogDegrade, which the script twins asks for, and the rest of the collection): copied into the user's SuperCollider
# extension folder before sclang starts, so that twins' installer finds its libraries and never downloads the Raspberry Pi build. the .deb has the pack in <program>/portedplugins; a
# checkout gets it from linux/build.sh (linux/portedplugins-build.sh, build/linux/portedplugins). NORNS_PORTED=0 or ported=0 in audio.conf turns that off; NORNS_PORTED_HEAL=0 or
# ported_heal=0 turns off the moving aside of twins' own Raspberry Pi download (only when our copy is intact). NORNS_TWINS_ENGINE=0 or twins_engine=0 turns off the copy of the
# engine that the script twins carries (linux/twins-engine.sh: what its installer's K3 does, done before sclang starts; the older name twins_grain=0 still works). docs/port/phase-twins-engine.md
NORNS_PORTED="${NORNS_PORTED:-$(conf_get ported)}"
export NORNS_PORTED
NORNS_PORTED_HEAL="${NORNS_PORTED_HEAL:-$(conf_get ported_heal)}"
export NORNS_PORTED_HEAL
NORNS_TWINS_GRAIN="${NORNS_TWINS_GRAIN:-$(conf_get twins_grain)}"
export NORNS_TWINS_GRAIN
NORNS_TWINS_ENGINE="${NORNS_TWINS_ENGINE:-$(conf_get twins_engine)}"
export NORNS_TWINS_ENGINE
if [ -z "${NORNS_PORTED_PACK:-}" ]; then
    if [ -d "$REPO/portedplugins/PortedPlugins" ]; then
        NORNS_PORTED_PACK="$REPO/portedplugins/PortedPlugins"
    else
        NORNS_PORTED_PACK="$REPO/build/linux/portedplugins/PortedPlugins"
    fi
fi
export NORNS_PORTED_PACK
# any wrong-architecture SuperCollider plug-in that would stop sclang is moved aside into disabled/ at the start (linux/plugin-heal.sh); NORNS_PLUGIN_HEAL=0 or plugin_heal=0
# in audio.conf turns that off, and then the plug-in check below only reports
NORNS_PLUGIN_HEAL="${NORNS_PLUGIN_HEAL:-$(conf_get plugin_heal)}"
export NORNS_PLUGIN_HEAL

AUDIO_TOOL="$REPO/build/linux/audio_devices"
export NORNS_AUDIO_TOOL="$AUDIO_TOOL"
export NORNS_AUDIO_RATE="${AUDIO_RATE:-}"
AUDIO_CONF="$NORNS_HOME/audio.conf"

# our own jackd with the settings of audio.conf; 1 if it does not come up
run_jackd() {
    jackd_args
    echo "norns.sh: starting jackd (${JACK_DRIVER}, ${JACK_RATE} Hz, period ${JACK_PERIOD}${JACK_IN:+, input $JACK_IN}${JACK_OUT:+, output $JACK_OUT})"
    "$NORNS_TIDY" rotate jackd
    jackd "${JACKD_ARGS[@]}" < /dev/null >> "$NORNS_LOGS/jackd.log" 2>&1 &
    JACK_PID=$!
    PIDS="$PIDS $JACK_PID"
    local n=0
    until jack_up; do
        n=$((n + 1))
        if [ $n -gt 50 ] || ! kill -0 "$JACK_PID" 2>/dev/null; then
            return 1
        fi
        sleep 0.2
    done
}
start_jackd() {
    read_audio_conf
    run_jackd && return 0
    # the chosen setting does not start (device gone, rate not supported): the defaults, and
    # audio.conf.failed tells SYSTEM > AUDIO
    if [ -f "$AUDIO_CONF" ]; then
        echo "norns.sh: audio settings did not start, using the defaults"
        tree "$JACK_PID"
        mv -f "$AUDIO_CONF" "$AUDIO_CONF.failed"
        read_audio_conf
        run_jackd && return 0
    fi
    echo "norns.sh: jackd did not start, see $NORNS_LOGS/jackd.log"
    [ -z "${NORNS_HAVE_TTY:-}" ] && fail "jackd did not start (no sound server). See $NORNS_LOGS/jackd.log"
    return 1
}
if [ "$ACTION" = start-jackd ]; then
    start_jackd || exit 1
    export NORNS_AUDIO_RATE="$JACK_RATE"
fi

WS="$REPO/build/ws-wrapper/ws-wrapper"
NORNS_BIN="$REPO/build/norns/norns"
[ -x "$NORNS_BIN" ] || fail "$NORNS_BIN not built, run linux/build.sh"
RESTART_MARK="$NORNS_HOME/.norns-restart"
AUDIO_MARK="$NORNS_HOME/.norns-restart-audio"
rm -f "$RESTART_MARK" "$AUDIO_MARK"

# the console websockets of maiden (norns 5555, sclang 5556): when another program holds one of these ports, a free one is used instead and maiden's page is told (M25, the same rules as the Windows launcher,
# docs/port/phase-m22.md); with no free port that console is off. a busy port never stops norns, SuperCollider or the audio. the ports are chosen once: a restart of norns keeps them
CONSOLE_PORTS="$REPO/linux/console-ports.sh"
NORNS_WS_PORT=5555
SCLANG_WS_PORT=5556
CONSOLE_NOTE=""
if [ -x "$CONSOLE_PORTS" ]; then
    NORNS_WS_PORT="$("$CONSOLE_PORTS" choose 5555 0)"
    SCLANG_WS_PORT="$("$CONSOLE_PORTS" choose 5556 "$NORNS_WS_PORT")"
    for cw in "norns 5555 $NORNS_WS_PORT" "sclang 5556 $SCLANG_WS_PORT"; do
        set -- $cw
        if [ "$2" != "$3" ]; then
            line="$("$CONSOLE_PORTS" why "$1" "$2" "$3")"
            echo "norns.sh: console: $line"
            CONSOLE_NOTE="${CONSOLE_NOTE:+$CONSOLE_NOTE }$line"
        fi
    done
    # the plain line on the norns screen: the note file that lua/core/menu.lua shows (the Windows launcher's mechanism)
    [ -n "$CONSOLE_NOTE" ] && printf '%s\n' "$CONSOLE_NOTE" > "$NORNS_HOME/.verdandi-note"
fi
ws_url() { # port: the websocket address for ws-wrapper, "none" when that console is off
    if [ "$1" -gt 0 ] 2> /dev/null; then echo "ws://127.0.0.1:$1"; else echo none; fi
}

start_norns() {
    export NORNS_IN_PORTS="$IN_PORTS" NORNS_OUT_PORTS="$OUT_PORTS"
    # wrong-architecture plug-ins a script installed (it did that while norns ran, or an earlier version did): moved aside into disabled/ with a manifest line, before
    # anything is seeded and before sclang starts. the plug-ins Verdandi ships (NamAmp, mi-UGens) are then seeded in their place below
    [ -x "$REPO/linux/plugin-heal.sh" ] && PLUGIN_ARCH_CHECK_TOOL="$REPO/build/linux/plugin_arch_check" NORNS_TIDY="$NORNS_TIDY" "$REPO/linux/plugin-heal.sh" heal "$NORNS_HOME" | sed 's/^/norns.sh: /'
    # the shipped mi-UGens pack first (a copy of the Raspberry Pi build in the same place is then reported by the check below)
    [ -x "$REPO/linux/mi-ugens-seed.sh" ] && "$REPO/linux/mi-ugens-seed.sh" seed "$NORNS_MI_PACK" "$NORNS_HOME" | sed 's/^/norns.sh: /'
    [ -x "$REPO/linux/mi-ugens-seed.sh" ] && MI_HEAL_TOOL="$REPO/build/linux/mi_heal" NORNS_TIDY="$NORNS_TIDY" "$REPO/linux/mi-ugens-seed.sh" heal "$NORNS_MI_PACK" "$NORNS_HOME" | sed 's/^/norns.sh: /'
    [ -x "$REPO/linux/namamp-seed.sh" ] && "$REPO/linux/namamp-seed.sh" seed "$NORNS_NAMAMP_PACK" "$NORNS_HOME" | sed 's/^/norns.sh: /'
    # the libraries the script twins asks for (PortedPlugins), then twins' Raspberry Pi leftovers moved aside, then the engine (Twins) that the script carries (docs/port/phase-twins-engine.md)
    [ -x "$REPO/linux/portedplugins-seed.sh" ] && "$REPO/linux/portedplugins-seed.sh" seed "$NORNS_PORTED_PACK" "$NORNS_HOME" | sed 's/^/norns.sh: /'
    [ -x "$REPO/linux/portedplugins-seed.sh" ] && NORNS_TIDY="$NORNS_TIDY" "$REPO/linux/portedplugins-seed.sh" heal "$NORNS_PORTED_PACK" "$NORNS_HOME" | sed 's/^/norns.sh: /'
    [ -x "$REPO/linux/twins-engine.sh" ] && "$REPO/linux/twins-engine.sh" sync "$NORNS_HOME" | sed 's/^/norns.sh: /'
    # before norns and sclang start: SuperCollider stops at the first plug-in it cannot load. what is still wrong here (a system folder, or the heal is off) is reported only (one line per file)
    [ -x "$REPO/build/linux/plugin_arch_check" ] && "$REPO/build/linux/plugin_arch_check" "$NORNS_HOME" | sed 's/^/norns.sh: /'
    # norns and the commands its scripts run (os.execute, norns.system_cmd) get linux/shims first on the PATH: "sudo systemctl restart norns-*" (a script's
    # installer) becomes a restart request, and sudo never waits for a password (linux/shims/norns-shim-lib.sh). NORNS_NO_SHIMS=1: not
    local shimpath="$PATH"
    [ "${NORNS_NO_SHIMS:-0}" = 1 ] || shimpath="$REPO/linux/shims:$PATH"
    # every start of norns and sclang is a new run: the logs of the earlier ones stay (logs/norns.1.log ...), the files are opened for appending so that
    # the cap of a running log (verdandi tidy cap) works
    "$NORNS_TIDY" rotate norns sclang
    if [ $TERMINAL -eq 1 ]; then
        # explicit <&0: a non-interactive shell gives background jobs /dev/null as stdin
        PATH="$shimpath" "$NORNS_BIN" <&0 &
    else
        WS_WRAPPER_ALLOWED_ORIGINS="$WS_ORIGINS" PATH="$shimpath" "$WS" "$(ws_url "$NORNS_WS_PORT")" "$NORNS_BIN" < /dev/null >> "$NORNS_LOGS/norns.log" 2>&1 &
    fi
    NORNS_PID=$!
    PIDS="$PIDS $NORNS_PID"
    [ "${NORNS_NO_SCLANG:-0}" = "1" ] && return
    # sclang wires scsynth into crone's jack ports, so wait for crone
    local n=0
    until jack_lsp 2>/dev/null | grep -q '^crone:input_5$'; do
        n=$((n + 1))
        if [ $n -gt 100 ] || ! kill -0 "$NORNS_PID" 2>/dev/null; then
            echo "norns.sh: crone did not come up, sclang not started"
            return
        fi
        sleep 0.2
    done
    # sclang's Qt WebEngine refuses to start as root (containers) without this
    [ "$(id -u)" -eq 0 ] && export QTWEBENGINE_DISABLE_SANDBOX=1 QTWEBENGINE_CHROMIUM_FLAGS=--no-sandbox
    WS_WRAPPER_ALLOWED_ORIGINS="$WS_ORIGINS" QT_QPA_PLATFORM=offscreen "$WS" "$(ws_url "$SCLANG_WS_PORT")" sclang -i maiden \
        < /dev/null >> "$NORNS_LOGS/sclang.log" 2>&1 &
    SCLANG_PID=$!
    PIDS="$PIDS $SCLANG_PID"
}

start_norns
# a log that grows over 10 MB while running is cut to its last megabyte (checked once a minute; the helper ends with the launcher)
( while :; do sleep 60; "$NORNS_TIDY" cap; done ) &
PIDS="$PIDS $!"

# maiden: the web editor, the REPL consoles and the script catalog, as on the Mac: on 127.0.0.1 only (--host, a patch of
# macos/patches), and its guard (linux/patches) also refuses requests that a web page on another site makes. the same
# origins are the only ones the REPL websockets accept from a browser
if [ -x "$MAIDEN/maiden" ]; then
    # first start: the catalog sources maiden installs scripts from (tool/project-setup.sh of maiden)
    if [ ! -d dust/data/sources ]; then
        mkdir -p dust/data/sources dust/data/catalogs
        cp "$MAIDEN"/dist/sources/*.json dust/data/sources/ 2>/dev/null
    fi
    if (exec 3<>"/dev/tcp/127.0.0.1/$MAIDEN_PORT") 2>/dev/null; then
        echo "norns.sh: port $MAIDEN_PORT is in use: maiden is not started (another port: NORNS_MAIDEN_PORT=5001 linux/norns.sh)"
    else
        "$NORNS_TIDY" rotate maiden
        # a console port had to move: maiden's page reads its console ports from repl-endpoints.json, so it is served from a copy (<home>/.maiden-app) with the ports in use
        MAIDEN_APP=./app/build
        if [ -n "$CONSOLE_NOTE" ] && "$CONSOLE_PORTS" app-copy "$MAIDEN/app/build" "$NORNS_HOME/.maiden-app" "$NORNS_WS_PORT" "$SCLANG_WS_PORT"; then
            MAIDEN_APP="$NORNS_HOME/.maiden-app"
            echo "norns.sh: maiden: the console ports are norns $NORNS_WS_PORT, sclang $SCLANG_WS_PORT (page served from $MAIDEN_APP)"
        fi
        (cd "$MAIDEN" && exec ./maiden server --host 127.0.0.1 --port "$MAIDEN_PORT" --app "$MAIDEN_APP" \
            --data "$NORNS_HOME/dust" --doc "$NORNS_HOME/norns/doc" < /dev/null >> "$NORNS_LOGS/maiden.log" 2>&1) &
        PIDS="$PIDS $!"
        echo "norns.sh: maiden at http://127.0.0.1:$MAIDEN_PORT/maiden (log: $NORNS_LOGS/maiden.log)"
    fi
else
    echo "norns.sh: maiden is not built (linux/maiden-build.sh): no web editor"
fi
[ $TERMINAL -eq 0 ] && echo "norns.sh: matron log in $NORNS_LOGS/norns.log"
[ $TERMINAL -eq 1 ] && echo "norns.sh: --terminal: matron's Lua prompt is this terminal, so maiden's norns console (port 5555) is not available; start without --terminal for it (and run build/maiden-repl/maiden-repl for a terminal prompt next to it)"

while :; do
    wait "$NORNS_PID"
    [ -f "$RESTART_MARK" ] || break
    rm -f "$RESTART_MARK"
    echo "norns.sh: restarting norns and sclang"
    [ -n "${SCLANG_PID:-}" ] && tree "$SCLANG_PID"
    n=0
    while jack_lsp 2>/dev/null | grep -q '^crone:' && [ $n -lt 25 ]; do
        sleep 0.2
        n=$((n + 1))
    done
    # new audio settings from SYSTEM > AUDIO: our own jackd restarts with them; for the other servers
    # the devices and the buffer request are read again
    if [ -f "$AUDIO_MARK" ]; then
        rm -f "$AUDIO_MARK"
        if [ -n "$JACK_PID" ]; then
            echo "norns.sh: restarting audio"
            tree "$JACK_PID"
            wait "$JACK_PID" 2>/dev/null
            start_jackd || break
            export NORNS_AUDIO_RATE="$JACK_RATE"
        fi
    fi
    decide_devices
    decide_rate
    start_norns
done
