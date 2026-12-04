# Build and run the Linux version on your laptop

For a normal Ubuntu or Debian-based desktop with PipeWire. Read section 2 before you run anything: the
setup script installs a lot with `sudo`.

**What has been tested, honestly.** Everything in this branch was built and tested in one place: an Ubuntu 24.04
container (x86_64, run as root, no sound card, no desktop session, no window manager, bare Xvfb), with a dummy
JACK driver, plus fake sound cards (JACK clients with physical-flagged ports) and stub `wpctl`/`pw-cli`/`pw-jack`
for the PipeWire decisions. **Nothing has been run on a real desktop, with real audio, under real PipeWire, on
Debian or Mint.** (Linux Mint 22 is Ubuntu 24.04 underneath, so the package names should match; I have not seen
it run.) Sections 1, 3 and 4 are my best instructions, not a record of something that worked on a laptop.
Where I know of a risk I say so. What your laptop data changed is in `phase-3.md`.

## 1. Steps (Ubuntu 24.04 or a derivative, X11 or Wayland session)

```bash
# 1. get the code, on the branch, in a folder of its own
mkdir -p ~/verdandi-home
git clone -b linux-port <url of this repository> ~/verdandi-home/norns
cd ~/verdandi-home/norns

# 2. dependencies (section 2 says exactly what it does; read it first). needs sudo
linux/setup-deps.sh

# 3. build (a few minutes on 4 cores); result: build/norns/norns
linux/build.sh

# 4. check it works at all, with no sound and no window needed (a few minutes, needs the test tools of step 2)
linux/tests/run_all.sh
```

Why `~/verdandi-home/norns`: `linux/norns.sh` uses the folder **above** the repository as "the norns home"
(like `/home/we` on the device): `dust/` (scripts, samples), `matronrc.lua`, logs and settings go there, and
`HOME` is set to it while norns runs. If you clone into `~/verdandi`, your whole home folder becomes the
norns home. To use another folder: `NORNS_HOME=/some/folder linux/norns.sh` (it must contain `norns` -> the repo).

**Run, first without sound (recommended first run).** This starts its own silent JACK server, so nothing
depends on PipeWire; it checks the window, keys, grid, menu and dialogs:

```bash
cd ~/verdandi-home/norns
NORNS_JACK_DRIVER=dummy linux/norns.sh --terminal
```
`--terminal` keeps matron's Lua prompt and its log in this terminal (maiden, the web editor, starts in either mode, but its
norns console only works without `--terminal`: see "maiden" at the end). Close the window or press Ctrl+Q in it to quit.

**Run with sound under PipeWire (your Linux Mint 22.2 laptop).** Nothing to prefix any more: `linux/norns.sh`
looks for a JACK server; if none answers and PipeWire runs, it starts itself again under `pw-jack` (needs
`pipewire-jack`, which you have), and says so. Order of what you see in the terminal:

```bash
cd ~/verdandi-home/norns
linux/norns.sh --terminal
#   norns.sh: no JACK server, but PipeWire runs: starting again under pw-jack
#   norns.sh: audio server: pipewire, input 'Built-in Audio Analog Stereo', output 'Built-in Audio Analog Stereo'
#   crone: input connected to 'Built-in Audio Analog Stereo'
#   crone: output connected to 'Built-in Audio Analog Stereo'
```
(the names are your default source and default sink: `wpctl inspect @DEFAULT_AUDIO_SINK@ | grep node.description`).

- **Which card.** norns plays to the **default sink** and listens to the **default source** of the desktop
  (Cinnamon sound settings, or `wpctl set-default <id>`), read when norns starts. To pin a card, put one or both
  lines in `~/verdandi-home/audio.conf` (the start of the name that `pw-jack jack_lsp` shows before the colon):
  ```
  out_ports=AudioQuest
  in_ports=Built-in
  ```
  The environment wins over the file: `NORNS_OUT_PORTS=AudioQuest linux/norns.sh --terminal`.
- **If no card is found** (or the name matches nothing), norns still starts, unconnected: the device window shows
  "AUDIO: not connected, see SYSTEM > AUDIO", and SYSTEM > AUDIO has crone's message. A name that matches nothing
  falls back to the default card and says so.
- **SYSTEM > AUDIO** (HOME page > SYSTEM > AUDIO): INPUT, OUTPUT and RATE
  show what is connected and PipeWire's rate (48000) and cannot be changed; BUFFER is an experimental request
  for a quantum (APPLY restarts norns; the request is made through `PIPEWIRE_QUANTUM`, PipeWire may refuse it).
- **The input (MIC button, or right-click > Input):** MIC is the capture ports of the card norns chose (found by port flags,
  not by name), SYS is the sound of **every application except norns** (a browser, a player: each stream is a JACK client
  named after the application, `Vivaldi`, `Vivaldi-73`, ...), APP is one application of the list in the right-click menu,
  OFF disconnects everything. Streams that start later join SYS by themselves. norns' own output is never in SYS (no
  feedback). While SYS or APP is on, the applications keep playing directly and norns' input monitor is switched off.
  An optional "sink monitor" input (all that the sound card plays, norns included, so it can feed back) is off unless you put
  `sys_monitor=1` in `audio.conf` (or `NORNS_SYS_MONITOR=1`); the device then shows a warning while it is on.
  With MIC on, the input is the live microphone of the **default source**: with speakers and a script that plays its input,
  keep the volume low or use headphones (acoustic feedback).
- **The internal clock under SYS (fixed):** your bisect found that with SYS or APP on, the internal clock froze or crawled under PipeWire with WirePlumber
  (the clock reads JACK's frame time, whose base jumps when applications are linked into crone). It is fixed in this build (`KNOWN-ISSUES.md` item 6). **To check
  your own machine with `NORNS_CLOCK_DEBUG`:** start norns with the variable set, `NORNS_CLOCK_DEBUG=1 linux/norns.sh --terminal`, choose SYS (MIC button or the right-click
  menu), and watch the terminal for lines like `clock: jack frame time jumped by 560.691 s (forward, accepted)` or `... by -503.146 s (backward, new base followed)`.
  One forward line at start is normal. A line appears only for jumps of more than a second; none during normal running. If a backward line appears and the tempo is still
  right (`clock.get_tempo()`, and in a script `clock.get_beats()` growing by 2 per second at 120 BPM), the fix is working; if the clock is slow again, send the lines.
  A forward jump after the start is still accepted and can make a coroutine waiting on `clock.sync` fire in a burst once (measured, see `KNOWN-ISSUES.md`: handling proposed, not applied).
- **MIDI from a DAW (Reaper):** norns' JACK MIDI input is the port `Verdandi:midi_in` (the norns device "virtual", vport 1; it was called "Verdandi JACK in", and an old `midimap.conf` that names it still works).
  Connect Reaper's MIDI output (under PipeWire a `Midi-Bridge` port such as `Client-<n> Virtual RawMIDI`) to it with
  `pw-jack jack_connect "<Reaper's port>" Verdandi:midi_in` or qpwgraph; `pw-jack jack_lsp -t | grep -i midi` lists them. Set
  `clock_source` to midi in PARAMS > CLOCK. To have it made (and made again when it is dropped) put
  `midi_in_from=Midi-Bridge:Client-* Virtual RawMIDI` in `~/verdandi-home/audio.conf` (the start of the port's whole name as `jack_lsp` shows it, a `*` for the client number that changes between runs; norns' own MIDI ports and `Midi Through` are never linked;
  several prefixes separated by `;`; `NORNS_MIDI_IN_FROM=...` in the environment wins). It is off without that line. norns checks every
  2 seconds, logs `midi: connected/reconnected ...`, and SYSTEM > DEVICES > MIDI shows "AUTO-LINK: n linked". The test script `window_probe.lua` now listens on every "Verdandi" MIDI device (the JACK input and
  the keys window).
- **MIDI to a DAW or a synth (Reaper):** what a script sends to the "virtual" device (`midi.connect()` on its vport, `m:note_on`, `m:cc`, `m:send`, clock, start, stop) comes out of the JACK port `Verdandi:midi_out`. Connect it to a Reaper track's MIDI input (a `Midi-Bridge` port under PipeWire, or the track through a JACK MIDI connection) with `pw-jack jack_connect Verdandi:midi_out "<port>"` or qpwgraph. The port exists from the start and sends nothing until a script sends something; with nothing connected the sends are simply dropped. To have it linked (and linked again when it is dropped) put `midi_out_to=` in `audio.conf` with the start of the INPUT port's name as `jack_lsp` shows it (the same rules as `midi_in_from`: `;` between prefixes, `*` for a changing number, `NORNS_MIDI_OUT_TO` in the environment wins, off without the line); norns' own ports and `Midi Through` are never linked.
- **MIDI to a DAW that reads ALSA MIDI only (Reaper on Linux): the ALSA sequencer port "Verdandi out".** The same sends as `Verdandi:midi_out` also come out of a native ALSA sequencer client "Verdandi", port "Verdandi out" (readable, subscribable): `aconnect -l` (or `aseqdump -l`) lists `Verdandi` with `Verdandi out`; `aseqdump -p "Verdandi out"` prints what a script sends (it needs no JACK bridge, so it also works where `a2jmidid` or PipeWire's Midi-Bridge shows nothing for the JACK port). Reaper: Preferences > Audio > MIDI Inputs lists `Verdandi out`: tick "Enable input" there, set a track to it (input: MIDI > Verdandi out) and arm it. On by default; `alsa_midi=0` in `audio.conf` (or `NORNS_ALSA_MIDI=0`) turns it off; with no ALSA sequencer (a container, a kernel without it) norns logs `aseq_out: no ALSA sequencer here` and goes on. There is no input port: a DAW's clock and notes to norns still use `Verdandi:midi_in`. A bridge that shows this port as a JACK port is never linked back into `Verdandi:midi_in` by `midi_in_from` (norns' own ALSA client is skipped, so there is no loop).
- **Reaper (ALSA raw MIDI) made automatic: `alsa_midi_out_to=VirMIDI`.** Reaper lists raw `hw:` MIDI devices only, no sequencer ports, so the route is the kernel's virtual MIDI card: `sudo modprobe snd-virmidi midi_devs=1` makes the sequencer client `VirMIDI 3-0` (the numbers follow the card and device), and `aconnect 128:0 28:0` (what the owner did by hand) subscribed Verdandi out to it. Now norns does the connecting: put `alsa_midi_out_to=VirMIDI` (the start of the client or port name `aconnect -l` shows; `;` between several, `*` for any text; case does not matter) into `audio.conf` or set `NORNS_ALSA_MIDI_OUT_TO`, restart norns. It subscribes Verdandi out to the matching ports that can be written to when it starts, when one appears later and after the subscription was cut (it looks every 3 seconds; the log says `aseq_out: connected Verdandi out to VirMIDI 3-0 (28:0)` and `reconnected` after a cut); it never connects to norns' own clients, the keys window, controllers or Midi Through unless the text names them; off without the line.
  **Without a terminal:** if the module is not loaded and the setting is on, the window says `ALSA MIDI: snd-virmidi is not loaded. SYSTEM > DEVICES > VIRMIDI`; that page (an entry that is only there while the setting is on) explains it, K3 asks once ("LOAD SND-VIRMIDI? IT NEEDS ADMIN RIGHTS: A PASSWORD DIALOG MAY OPEN"), then runs `pkexec modprobe snd-virmidi midi_devs=1` in the background (polkit: the desktop's own password dialog; never sudo; `modprobe` directly when norns runs as root) and shows WAITING, LOADED or, when it cannot be done (no polkit agent, cancelled), `FAILED. TYPE IN A TERMINAL: sudo modprobe snd-virmidi midi_devs=1`. After the connection the page and, for 20 seconds, the note on the window say which Reaper entry to enable (`REAPER: ENABLE VirMIDI 3-0`, and its `hw:VirMIDI,<device>` form).
  **Reaper:** Preferences > Audio > MIDI Devices > **Reset all MIDI devices**; tick **Enable input** for the `hw:VirMIDI` entry named on the norns screen; a track's input: MIDI > that device > All channels; arm it; play from a script.
  **After a reboot** the module is gone unless kept: as admin copy `/usr/share/doc/verdandi/examples/verdandi-virmidi.modules-load.conf` to `/etc/modules-load.d/verdandi-virmidi.conf` (`snd-virmidi` at boot) and, optionally, `verdandi-virmidi.modprobe.conf` to `/etc/modprobe.d/verdandi-virmidi.conf` (`options snd-virmidi midi_devs=1`: one port in Reaper's list instead of four). The `.deb` ships those two files as **examples only**: it must not load kernel modules or add MIDI ports to every DAW on its own, and it writes nothing into `/etc`; K3 on a loaded VIRMIDI page shows the two lines.
- **Fixed:** `error code: 22 (Invalid argument) in "pthread_create"` on key presses was the metro thread of the screensaver timer
  failing to start (a 16 KiB stack and a desktop's large thread-local storage; `KNOWN-ISSUES.md` item 4). Metros now get a
  256 KiB stack. If a metro still cannot start, norns says "metro N did not start" once; tell me if you ever see it.
- **Setup fixes from your reports** (all three are in `linux/`, nothing for you to change): the libmonome step runs its waf with
  `python3`; waf is installed in `~/.local/share/waf`; the re-run under `pw-jack` uses the script's absolute path (run it
  as plain `linux/norns.sh --terminal`; `pw-jack linux/norns.sh` also works).
- Other overrides: `NORNS_AUDIO_SERVER=jackd` (own jackd, needs a card PipeWire does not hold; or
  `NORNS_JACK_DRIVER=dummy` for silence), `NORNS_AUDIO_SERVER=pipewire` (always `pw-jack`).
- To look at it: `pw-jack jack_lsp -c` shows norns' connections (`crone:input_1` from `...:capture_FL`,
  `crone:output_1` to `...:playback_FL`); `pw-top` shows the norns clients and their quantum.

**Plain JACK instead of PipeWire.** If you use `jackd` or qjackctl yourself, start it first; then
`linux/norns.sh` finds it. If nothing runs and PipeWire holds the sound card, `NORNS_JACK_DRIVER=alsa` (the
default) fails because the card is busy: use the `dummy` driver or `pw-jack`.

**Put a script on it.** With maiden: click MAIDEN in the window (see "maiden" at the end), or open
`http://127.0.0.1:5000/maiden`, and use the library icon to install from the catalog. Without maiden: copy a script folder into `~/verdandi-home/dust/code/<name>/<name>.lua`
(Ext folders, below, are for samples), then in the norns window use HOME > SELECT. A tiny
test script that reports every key, encoder, grid, arc and MIDI event on the terminal:
```bash
mkdir -p ~/verdandi-home/dust/code/probe
cp linux/tests/scripts/window_probe.lua ~/verdandi-home/dust/code/probe/
```

### Debian and other derivatives
Package names in section 2 are the Ubuntu 24.04 ones. Debian 12/13, Mint, Pop!_OS and others are untested; I did
not check which package names or versions exist there (for example the nng, SuperCollider and sc3-plugins
packages). libmonome and waf are built by the script on every system.

## 2. What `linux/setup-deps.sh` does (review it: it is about 50 lines)

It runs `sudo` for these (apt, libmonome in `/usr/local`), and nothing else; waf goes into your home without it:

1. `apt-get update`, then `apt-get install -y --no-install-recommends` of:
   - **to build:** build-essential, ca-certificates, curl, git, pkg-config, python3, libasound2-dev,
     libavahi-client-dev, libavahi-compat-libdnssd-dev, libboost-dev, libcairo2-dev, libevdev-dev,
     libfftw3-dev, libglib2.0-dev, libgpiod-dev, libjack-jackd2-dev, liblo-dev, liblua5.3-dev, libncurses-dev,
     libnng-dev, libreadline-dev, libsamplerate0-dev, libsdl2-dev, libsndfile1-dev, libudev-dev, golang-go
   - **to run:** jackd2, lua5.3, supercollider-server, supercollider-language, sc3-plugins-server,
     sc3-plugins-language (SuperCollider brings Qt WebEngine: several hundred MB with its dependencies)
   - **for the tests only:** xvfb, xauth, x11-apps, xdotool, imagemagick, dbus, python3-gi,
     gir1.2-glib-2.0, zenity (zenity is also the file-dialog fallback at runtime)
2. Builds **libmonome 1.4.9** (git tag from github.com/monome/libmonome; its bundled waf is run as `python3 ./waf`,
   because a stock Ubuntu/Mint has no `python` command: an earlier version of the script failed there with
   "/usr/bin/env: 'python': No such file or directory") with this repository's patch
   (`linux/patches/libmonome-pty-serial.patch`) and installs it into **`/usr/local`** (libmonome in
   `/usr/local/lib`, header in `/usr/local/include`, a marker file `/usr/local/share/verdandi/libmonome-pty-serial`),
   then runs `ldconfig`. Skipped if the marker exists.
3. Builds **waf 2.1.9** from the GitLab tag (the waf in the repository needs a python module that Python 3.12
   removed) and installs it as **`~/.local/share/waf/waf`**, owned by you (waf unpacks its library next to itself,
   so an earlier version of the script that installed it as root into `/opt/waf` made `linux/build.sh` fail for a
   normal user with "Cannot unpack waf lib into /opt/waf/..."). No `sudo` is used for this step. If you ran the old
   script, run `linux/setup-deps.sh` again (libmonome is skipped, waf is installed in your home); `linux/build.sh`
   and `run_all.sh` look in `~/.local/share/waf`, then the old `/opt/waf`, then the PATH, or use `WAF=/path/to/waf`.

Effects to know about: `jackd2` and `libjack-jackd2-dev` come in next to PipeWire (on Ubuntu both can be
installed; `pw-jack` selects PipeWire's JACK library for one program, nothing system-wide changes); jackd2's
installer may ask about real-time privileges (the script sets non-interactive, which answers no).
Not touched: your PipeWire setup, your home folder (except `~/.local/share/waf` and what the build writes inside the repository
folder: `build/`, `.waf3-*` and the submodules under `third-party/` and `crone/softcut/`).

If you do not want the test tools, delete `xvfb xauth x11-apps xdotool imagemagick dbus python3-gi
gir1.2-glib-2.0` from the install line (then `linux/tests/run_all.sh` skips what needs them). A
`--no-test-deps` switch would be better; say if you want it.
4. Builds **maiden** (`linux/maiden-build.sh`, as you, no `sudo`): the pinned commit of monome/maiden with two patches, node 16.20.2 in a temporary folder, into `~/verdandi-home/maiden` (see "maiden" at the end of this file).
   `NORNS_NO_MAIDEN=1 linux/setup-deps.sh` skips it. A failure only prints a warning.

## 3. In a container instead (nothing installed on the laptop)

**Tested:** an Ubuntu 24.04 container, headless (this is how everything here was tested): all of
`linux/tests/run_all.sh` passes there. Roughly:
```bash
docker run --rm -it -v "$PWD":/work/norns ubuntu:24.04 bash      # PWD = the repo on the laptop
  apt-get update && apt-get install -y sudo git ca-certificates curl
  cd /work/norns && linux/setup-deps.sh && linux/build.sh && linux/tests/run_all.sh
```
(`run_all.sh` starts its own Xvfb, JACK dummy and everything; run as root as I did, norns sets the two
`QTWEBENGINE_*` variables that SuperCollider's Qt needs as root.)

**Not tested: the window on your screen from a container.** The idea, with X11 (on Wayland this goes through
XWayland):
```bash
xhost +local:                                   # allows local containers to use your X server; undo: xhost -local:
docker run --rm -it -e DISPLAY="$DISPLAY" -v /tmp/.X11-unix:/tmp/.X11-unix \
    -v "$PWD":/work/home/norns ubuntu:24.04 bash
  # inside, after setup-deps.sh and build.sh as above:
  cd /work/home/norns && NORNS_HOME=/work/home NORNS_JACK_DRIVER=dummy linux/norns.sh --terminal
```
That gives the window and input with silent audio. Sound from a container needs PipeWire's socket inside it
(`-v "$XDG_RUNTIME_DIR/pipewire-0:/tmp/pw/pipewire-0" -e XDG_RUNTIME_DIR=/tmp/pw`, `apt install pipewire-jack`; norns.sh then
finds PipeWire itself) and meets the same questions as on the laptop; I did not try it. `/dev/snd` pass-through
(`--device /dev/snd`) only works if nothing else on the laptop holds the card, which PipeWire does.
Files from the container's file manager and portals do not exist in a container (no desktop session):
"Ext folders" (the folder window) needs `zenity` (installed) and your X server, which works, or a portal, which does not.

## 4. Checklist: what to try

Run with `--terminal` so that you can see messages. Tick or note what happened; whatever fails, copy the
terminal output and `~/verdandi-home/logs/jackd.log` and `logs/sclang.log` if present.

**Window**
- [ ] The device window opens (aluminium box, black screen, buttons MIX TAPE HOME PARAMS MIC GRID ARC KEYS
      MAIDEN MANUAL MUTE across the top, the screen at its lower left, K1 E1 above it, E2 E3 K2 K3 to its right; no OUT slider and no K/E text); the black frame around the screen has the Mac's proportions; it resizes without breaking (the screen scales with the window: crisp at 75/100/125/150 percent, very slightly soft in between; smallest size is half); closing it ends norns.
- [ ] With the script above loaded, or from HOME > SELECT, the screen shows the script's picture.
- [ ] It looks right on your screen scale (HiDPI) and in X11 *and* Wayland if you can try both.
- [ ] **SYSTEM > SCREEN** (HOME > SYSTEM > SCREEN, was UI): PRESET (WHITE, YELLOW, PINK, your own saved colours), COLOUR (the colour picker), BRIGHTNESS, CONTRAST, SAVE and DELETE, laid out like THEME (0 = the old linear look, higher = lighter dim greys). The detailed list is in `HARDWARE-CHECKLIST.md`, "SYSTEM > SCREEN". In short: the Cheat Codes 2 loops page at CONTRAST 0, 0.3 and 0.5 (which is closest to your norns?), one preset change (brightness and contrast keep their values), one colour from the picker saved under a name and loaded again, a low brightness.

**Keys and knobs**
- [ ] Click K1-K3 (they light and norns reacts); drag a knob; scroll over E1-E3.
- [ ] Keyboard (window focused): `1 2 3` = K1 K2 K3; `q w`, `a s`, `z x` turn E1, E2, E3; Shift = bigger steps.
- [ ] The PIN button (the slot that was KEYS; or F7, since 0.10.14 / M25): the virtual keyboard is gone; the button keeps every Verdandi window on top of other windows (X11; on Wayland it says it cannot) until pressed again. Details: `HARDWARE-CHECKLIST.md`, "Linux and Windows 0.10.14".

**Grid and arc**
- [ ] GRID (or F6): the grid window opens; a script with `grid.connect()` sees "virtual grid"; clicking a key
      reaches the script; the script's LEDs show in the window; 64/128/256 buttons below the grid.
- [ ] ARC (or F8): four knobs; scrolling turns, right-click pushes; LEDs from the script show.

**Menu and files**
- [ ] Right-click on the device or F10 opens the menu; mouse and arrow keys + Enter work; Escape closes it.
- [ ] The menu has "Ext folders" and no import items (M27). "Ext folders" opens SYSTEM > FILES at its EXT FOLDERS section (M53 C3): ADD FOLDER opens **your desktop's folder dialog**; choose a folder with samples: it shows in the file browser as `[ext] <name>`. Dropping a folder on the window adds it too; dropping a file says it is not imported.
- [ ] A script's own file chooser (for example buffer 1 sample in PARAMS of a script that has it): by default **only norns's own browser** comes up on the screen (drive it with the keys); no window opens over it.
      Right-click menu > **Open the file dialog when a script loads a file**: tick it, open the chooser again: your desktop's dialog comes up next to the browser; choose a `.wav`: the script gets it as before. Cancel the dialog: the browser is still there and works. Untick it: the next chooser has no dialog. Quit and start Verdandi again: the tick is still there (menu) and the setting is in `~/Verdandi/ui.conf` as `file_dialog=1`.
- [ ] "Show dust folder" and "Show tape folder" open your file manager.

**Screenshot and GIF**
- [ ] Menu > Screenshot (or Ctrl+Shift+S): a PNG appears in `~/Pictures` (or the folder from
      `xdg-user-dirs`), four times the OLED size, crisp pixels.
- [ ] Menu > Record GIF, wait a few seconds with something moving on the screen, menu > Stop GIF recording:
      an animated GIF appears in the same folder and plays.

**Audio** (`linux/norns.sh --terminal` finds PipeWire itself; see "Run with sound under PipeWire")
- [ ] The terminal shows the re-run under pw-jack and "audio server: pipewire, input '...', output '...'" with your
      default source and sink; norns starts without "no ADC ports found".
- [ ] A script with an engine makes sound on the default sink; the output level on the MIX page (E2, or drag the OUT column on the screen) changes the volume and MUTE (top right) silences it and gives it back; changing the
      default sink in the desktop's sound settings and restarting norns moves the sound.
- [ ] `pw-jack jack_lsp -c`: crone's ports are connected to your card's `capture_*` / `playback_*` only (no MIDI port).
- [ ] SYSTEM > AUDIO shows the cards and 48000, read-only; unplug the USB DAC while it is the chosen one (or give a wrong
      `out_ports=` in `audio.conf`): norns starts, with the warning in the window.
- [ ] SYSTEM > RESTART restarts norns (this used to fail on desktop Linux).

Please also note: your distribution and version, X11 or Wayland, the desktop (GNOME, KDE, ...), whether you
use PipeWire (`pactl info | grep "Server Name"`), and the output of `pw-jack jack_lsp -p` if the audio line fails.

## A real grid and serialosc (read this before plugging in a grid)
If serialosc is installed as a system service (`serialosc.service`, started at boot), its `serialosc-device` process opens the grid's serial port
(`/dev/ttyACM0`, the number changes between plug-ins; also reachable as `/dev/serial/by-id/usb-monome_grid_m...-if00`) **at the same time as norns**. Two
programs reading one serial stream steal each other's bytes: grid events lag, arrive out of order, or invalid (a row 33 on an 8-row grid). norns now
**checks** for this when it opens a grid or arc (at start and at every plug-in) and every 3 seconds afterwards, and only **tells you**; it stops nothing:
- **a line in the log** (once per plug-in), in plain words, with the commands: `sudo systemctl stop serialosc.service` to stop serialosc for this session and
  `sudo systemctl start serialosc.service` to start it again later. **Replug the grid after stopping it.**
- **a standing note on the device window:** `GRID: serialosc has this grid, see log`. It goes away by itself when the conflict is gone (a few seconds after
  serialosc stops or the grid is unplugged). If the audio is not connected as well, the grid note is shown first.
- How it looks: it scans `/proc/*/cmdline` for a `serialosc-device` process whose last argument is the same device as norns opened (by-id symlinks and the
  changing ttyACM number are resolved) and the open files of serialosc processes where readable; `serialoscd` and `serialosc-detector` alone are not a conflict.
  It needs no root; processes it cannot read are skipped.
- **Turn the check off:** `NORNS_SERIALOSC_CHECK=0` in the environment, or `serialosc_check=0` in `~/verdandi-home/audio.conf` (the environment wins).
  Norns never uses serialosc's OSC route here (that is a later item).

## Scripts that install SuperCollider libraries, and scripts that restart norns
- **A script's own installer (K3 "Install") may download Raspberry Pi files** (for example `PortedPlugins-RaspberryPi.zip`). Those 32-bit ARM `.so` files cannot load on your
  machine, and SuperCollider then does not start at all ("SUPERCOLLIDER FAIL", no engines, `wrong ELF class: ELFCLASS32` in `logs/sclang.log`). norns now **checks for this before SuperCollider starts**:
  it reads the header of every plug-in in `~/verdandi-home/.local/share/SuperCollider/Extensions`, `/usr/local/share/SuperCollider/Extensions`, `/usr/share/SuperCollider/Extensions`
  (and `*_scsynth.so` in `dust/code`) and compares it with this machine. For each **folder** with wrong files it prints **one line** in the terminal with the folder, each bad file in it and what it is ("A_scsynth.so (32-bit ARM); this machine is x86_64"), why SuperCollider will fail,
  and the exact command (`verdandi tidy disable '<folder>' '<why>'`) to move it (or its folder) into `~/verdandi-home/disabled/` with a line in `disabled/MANIFEST.tsv`, restorable (it **never** moves or deletes anything itself; SYSTEM > CLEAN UP does the same after a confirmation), and the device window shows
  `PLUGINS: wrong-architecture plug-in, see SYSTEM > FILES (CLEAN UP section)` until no wrong file is left. SuperCollider stops at the first bad file, so `sclang.log` shows only one of them: the list from norns can be longer. After moving the files, restart norns.
  Turn the check off with `NORNS_PLUGIN_CHECK=0` or `plugin_check=0` in `~/verdandi-home/audio.conf`.
- **"sudo systemctl restart norns-..." from a script** (a script's installer asks for a restart this way, for the Raspberry Pi's services): on this build norns now answers it itself. The command returns at
  once with exit 0, prints one line (`norns: there is no systemd for norns on this build ... norns restarts itself instead`), and norns restarts within a few seconds (through its own restart, `linux/norns.sh` starts it again). Other
  `sudo` commands from scripts run with `sudo -n`: if a password would be needed they fail at once instead of waiting and freezing norns. `NORNS_NO_SHIMS=1` switches this off. A script that calls `/usr/bin/sudo` by its full path is not covered.

## maiden: the web editor, the consoles and the script catalog
`linux/setup-deps.sh` and `linux/build.sh` build maiden (`linux/maiden-build.sh`, as you, not as root) into `~/verdandi-home/maiden`: it needs the network (Go modules, npm packages, node 16.20.2 from nodejs.org with a checked
SHA-256), a few minutes, and about 1.6 GB of temporary space in `~/verdandi-home/.maiden-build`, which is deleted afterwards (`MAIDEN_KEEP_BUILD=1` keeps it). `NORNS_NO_MAIDEN=1` skips it (norns works without; the launcher says
"maiden is not built"). If the build fails (no network) the scripts print a warning and go on; run `linux/maiden-build.sh` again later. The node used for the web app is only in the temporary folder; nothing is installed system-wide besides `golang-go`.

`linux/norns.sh` starts it next to norns (also with `--terminal`) and prints `maiden at http://127.0.0.1:5000/maiden` (log: `~/verdandi-home/maiden.log`). The **MAIDEN button** in the window opens that page;
if nothing answers on the port (not built, port taken, crashed) it opens nothing and the window shows "maiden is not running, see log" for a few seconds.
- **The norns console in the maiden page needs a start without `--terminal`.** matron has one text stream for its Lua prompt: with `--terminal` that is this terminal (stdin and stdout), without it `ws-wrapper` takes the stream and offers it on
  `ws://127.0.0.1:5555` (the maiden page, `maiden-repl`). A stream cannot be both, so with `--terminal` nothing listens on 5555 and the page says "not connected to norns" (the SuperCollider console on 5556 is separate and unaffected).
  The launcher prints a line about this in `--terminal` mode, and the MAIDEN button shows "maiden: no norns console with --terminal" when it opens the page. To have a terminal prompt **and** the page: start `linux/norns.sh` without `--terminal`
  and, in a second terminal, run `build/maiden-repl/maiden-repl` (it connects to 5555 and 5556 as the page does; the matron log is then in `~/verdandi-home/norns.log`).
- **Port:** 5000, or `NORNS_MAIDEN_PORT=5001 linux/norns.sh` if something else has 5000 (the launcher says so and does not start maiden then). The consoles (matron 5555, sclang 5556) are fixed ports.
- **Where things go:** scripts you install go to `~/verdandi-home/dust/code/<name>/`, catalogs to `dust/data/catalogs`, sources to `dust/data/sources` (filled on the first start). The editor can read and write everything under `~/verdandi-home/dust`, and nothing outside it.
- **Safety:** maiden and the consoles answer on `127.0.0.1` only. In addition a web page from **another site** open in your browser cannot use them: the consoles only keep a browser connection whose page came from maiden's own address
  (127.0.0.1 or localhost with maiden's port), and maiden refuses requests with another `Host` or `Origin`. `maiden-repl` and scripts on your machine are not affected. This is explained in `docs/port/maiden-exposure-evidence.md`.
  The same exposure exists on the Mac app; nothing was changed there (`KNOWN-ISSUES.md`, item 10).
- **What installing a script does:** maiden only downloads it (git clone, or unzip) into `dust/code`. It runs nothing. What a script does after (its own K3 "Install" dependency step) is as described above under "Scripts that install SuperCollider libraries":
  Raspberry Pi plug-ins are reported and do not load on this machine; `sudo systemctl restart norns-*` becomes a norns restart. maiden's own console commands `;restart` and the like (they talk to systemd) answer
  "not available in Verdandi" here: restart norns from its window.

## The screen in its own window (docs/port/detach-plan.md)
- [ ] Which of your scripts read the keys Verdandi now takes (F9 detach, F11 fullscreen; F12 is reserved and not used yet): run `verdandi scan-fkeys` (it only reads `~/Verdandi/dust/code`) and read the RESULT line. Send me the output if a script is named.
- [ ] Press **F9** (or right-click menu > Screen in its own window; there is no button on the box): a window "Verdandi screen" opens with only the picture; the main window shows the dark panel with the sentence "The screen is in its own window. Click here or press F9 to bring it back." and every control still works.
- [ ] With the screen window focused, use the **keyboard only**: 1 2 3, Q W A S Z X, arrows, F1-F5, F6 (grid window), Ctrl+Shift+S (a screenshot appears), Ctrl+O. They do what they do in the main window. Clicking and scrolling over the picture does nothing.
- [ ] Resize the screen window by dragging its edge: the picture has a black margin round it like the box's bezel, at every size and in fullscreen (the text never touches the window edge). At exactly 556 x 294, 695 x 367, 834 x 440, 1112 x 587 (4x, 5x, 6x, 8x) the pixels are flat squares; in between they stay sharp (look closely at a letter), with black bars when the window is not that shape. Full screen 1920 x 1080 is in between (13.8x).
- [ ] F11 in the screen window: fullscreen on your display, the cursor hides after 2 seconds, F11 or a double click returns to the same size and place. Shift+F11: the title bar goes away (drag the picture to move it, drag an edge to resize); Shift+F11 brings it back.
- [ ] SYSTEM > SCREEN: change brightness, colour, contrast: both windows change together. Record a GIF and take a screenshot from each mode: the same.
- [ ] F10 in the screen window: the main window comes forward with its menu. Close the **screen window** with its close button: the screen is back in the main window and norns keeps running. Detach again, close the **main window**: norns quits.
- [ ] Detach, move and resize the screen window, quit with Ctrl+Q, start again: it comes back detached at the same place and size. `cat ~/Verdandi/screen-window.conf` shows what is kept.
- [ ] Open the virtual grid, arc and keyboard windows with the screen detached, press cells, play a note, use your real grid or MIDI keyboard: nothing changes. Minimise the screen window and the main window in turn: the other still works.

## Files, logs and cleaning up (docs/port/clean-layout.md)
- [ ] Everything Verdandi makes is in `~/Verdandi`: `logs/`, `logs/crash/`, `disabled/` (when you moved something), `backups/` (only before a migration), `cache/`; no `norns.log`, `sclang.log` etc. loose in the home, no hidden `.cache`. `ls -A ~/Verdandi` shows it.
- [ ] Start and stop norns three times: `ls ~/Verdandi/logs` shows `sclang.log`, `sclang.1.log`, `sclang.2.log` (and the same for norns, jackd, maiden); the log of the run before the last is still there.
- [ ] HOME > SYSTEM > FILES, CLEAN UP section: each group is one line with a size; compare with `du -sh ~/Verdandi/logs ~/Verdandi/cache ~/Verdandi/disabled`. K3 on a line opens it; nothing changes until a second K3; K2 says no.
- [ ] **If you have the nested folder `~/Verdandi/Verdandi`:** run `verdandi tidy flatten` again (it only reads, norns may be running): it now also names the broken link and the links that point elsewhere. If it says `RESULT ready`: **close Verdandi completely** (window, maiden tab is fine), then run `verdandi tidy flatten --apply`. It prints what it will do and asks you to type one line; type it exactly. It makes a backup of `dust/` first (hard links: instant, no space), moves by renaming, checks the number of files and the size of `dust/` and the list of every path, and prints a summary that ends with how to undo. **Send me the whole output.** Then start Verdandi and look at your scripts and samples. `verdandi tidy flatten --undo` puts everything back; the backup folder `~/Verdandi/backups/flatten-<time>/` stays until you delete it yourself.
- [ ] Open a link from the window (MANUAL, MAIDEN): the browser opens as before, and **no new folder** appears in `~/Verdandi` (`ls -a ~/Verdandi` shows no `.mozilla`, `.config/mozilla` or `cache/mozilla`). If a Firefox profile is already in `~/Verdandi/.config/mozilla` or `~/Verdandi/.mozilla` from before, it is a leftover: check its date with `stat ~/Verdandi/.config/mozilla`; when it is older than the fix, move it away (`verdandi tidy disable ~/Verdandi/.config/mozilla 'browser profile made by an older launcher'`) and it can be restored from CLEAN UP.
- [ ] A plug-in for another machine (a file `X_scsynth.so` that is 32-bit ARM, in `dust/code/<script>/`): the line "ARM PLUG-INS" appears on CLEAN UP; K3 K3 moves it to `disabled/`; DISABLED lists it with its reason; K3 on it, K3 restores it. Your scripts and samples are untouched either way.

## Starting it a second time (docs/port/second-start.md)
- [ ] With Verdandi running, click its application-menu entry again (or run `verdandi`): the running window comes to the front, **no dialog**, and `pgrep -xc norns` still says 1. Cover it with another window first, then minimise it, then put it on another workspace: each time it comes forward (on Wayland the desktop may only highlight it).
- [ ] With the screen detached, start it again: both windows come to the front.
- [ ] Quit Verdandi with `kill -9 $(pgrep -x norns)` and start it again: it starts normally.
- [ ] Look in `~/Verdandi/logs`: a second start must not have made a new `norns.1.log` (it used to rotate the running instance's logs).

## The pixel looks: PIXEL, RETRO, 8-BIT, 16-BIT (docs/port/retro-look-plan.md)
- [ ] SYSTEM > THEME > STYLE pixel, then the row **PIXEL LOOK**: E3 (or the arrow keys) selects PIXEL, RETRO, 8-BIT, 16-BIT and the window previews it (value shown with a ?); K3 keeps it ("kept: look ..."), and only then it is saved and remembered after a restart; K2 or E2 to another row gives the kept look back. The five hex colours never change. With STYLE aluminium the row is dim and says it needs STYLE PIXEL.
- [ ] PIXEL must look exactly as before (compare with an earlier screenshot).
- [ ] Look at each variant with each of the four looks (PRESET DARK, LIGHT, COLOUR, MAC) and with the colour picker (change a colour live in each variant).
- [ ] Judge on your display, over a longer sitting: eye strain (the dither band and speckle of RETRO, the dither shading of 16-BIT), the button text next to the chunky blocks (it stays small), whether the buttons' narrower gaps (RETRO/8-BIT: 4 units, 16-BIT: 3) look cramped, crispness when you drag the window (the quick drawing while dragging, the crisp picture a moment after).

## The colour picker (docs/port/colour-picker-plan.md)
- [ ] THEME > a colour row (or SCREEN > COLOUR), K3: the norns screen shows HUE, SATURATION, BRIGHTNESS and HEX; the box (keys, encoders, buttons, font; or the screen) changes live as you move a row; K3 keeps and saves, K2 gives the old colour back (try it, and check the box goes back).
- [ ] Keyboard: UP/DOWN choose the row, LEFT/RIGHT and the keys right of 0 change it (hold: it repeats; let go: it stops), Shift is bigger, Ctrl is finer, C centres, H types a code, R resets, F1 cancels.
- [ ] Ctrl+C on a colour row or in the picker copies `#RRGGBB`; paste it into another program. Copy a code in another program (`#3B6EA8`, `3b6`, `336699`) and press Ctrl+V in the picker or on a colour row: the colour is applied. Copy something else (a sentence, a very long text, an image): a short message and no change. Tell me if it fails on your session (X11 or Wayland).
- [ ] Ctrl+O, Ctrl+Q, Ctrl+M and Ctrl+Shift+S still do what they did.
- [ ] Messages: K3 in the picker: the THEME (or SCREEN) page says `saved #RRGGBB`; K2 or Esc: `restored`; F1 or another page key with a change not yet kept: the box shows `restored, not saved`. On the picker's HEX row Left/Right and `-`/`=` make the code lighter or darker. SYSTEM now lists MODS directly below AUDIO.

## The look of the box (docs/port/box-style-plan.md)
- **SYSTEM > THEME** (HOME > SYSTEM, below SCREEN; was BOX): STYLE (aluminium is the default; pixel is the new one; it changes only the style), PRESET (DARK, LIGHT, COLOUR, MAC, then your own marked with `*`; a look is the five colours and never changes the style), the five colours BOX, KEYS, ENCODERS, BUTTONS, FONT (each opens the colour picker, see below), SAVE and, for one of your own looks, DELETE. The colours work for **both** styles: in aluminium they tint the brushed metal.
- **Show the page buttons** in the right-click menu hides the row above the device (both styles); F1-F4, F5, F6-F8 keep working; "Open maiden" and "Open the manual" are menu items now; **Ctrl+M** mutes (a small MUTE button stays while muted).
- Your own looks are files: `~/Verdandi/box-presets/<name>.box` (copy one to another computer and it appears in the list). The settings are `~/Verdandi/box.conf`. `verdandi scan-fkeys` also reports scripts that test `keyboard.ctrl()` and name the letter M (what Ctrl+M would take from them).


## MIDI MAP: MIDI controls for the keys and encoders (docs/port/midi-map-plan.md)

SYSTEM > MIDI MAP (below THEME) lets a MIDI controller turn E1-E3 and press K1-K3 of the norns screen. The manual has the full description (the MIDI section, "SYSTEM > MIDI MAP"); the short version for your set-up (a Windows computer with an Ableton Push 2, sending through the USB MIDI interface "mio"):

1. Plug the mio in. Start norns and look at SYSTEM > DEVICES > MIDI, or at `norns.log` for `adding midi device mio`.
2. SYSTEM > MIDI MAP. Either apply PRESET > PUSH 2 (**unverified**: the numbers are from memory and were not tried on a Push 2), or learn each control: choose LEARN, press K3, **click** E1, E2, E3, K1, K2 or K3 in the window (it only chooses; nothing is turned or pressed), then move the knob or press the button on the Push. For a knob turn it both ways so that norns can suggest the format (the Push's endless encoders are expected to be REL 2S; check the MODE row).
3. To bind a control to the mio only (so that a second controller or the iii grid never interferes), open the control (K3 on its row), choose DEVICE and pick `mio` (it means every port of the interface). The name stays valid across restarts and re-plugging.
4. Scripts are not changed: they still receive every MIDI message. If a script's own params MAP uses the same CC, the params MAP gets it and the page says so (`!`).
5. The files are `~/verdandi-home/midimap.conf` and `midimap-presets/`; clean up never touches them.
6. **Naming a recording with the controller.** While a text entry is open (the tape recording's name after K3 on the TAPE page, a preset name, a number), your mapped **E2** moves through the characters, **E3** switches between the characters and DEL / OK, **K3** adds / deletes / accepts (on the press) and **K2** cancels, as the keyboard and the hardware do. K1, E1, A1-A4 and the MIDI actions are ignored while the entry is open. There is no setting for this; a small `MIDI` in the corner of the entry tells you the mapped controls are live.

Network (RTP-MIDI) controllers arrive through JACK MIDI (`Verdandi:midi_in`, the device "virtual", all sources one device): use ANY. What to check on your hardware is in `HARDWARE-CHECKLIST.md`, section "MIDI MAP".

## The virtual arc from MIDI and the keyboard (docs/port/arc-plan.md)

SYSTEM > MIDI MAP now has **A1 to A4** (the four encoders of the *virtual* arc, F8), a **WATCH** row and **ARC KEYS**. With your Beatstep Pro through the mio:
1. **Find out what the Pro sends.** SYSTEM > MIDI MAP > WATCH: turn one encoder one click right, one click left, a few times. The screen shows the device (`MIO`), the channel, the CC, the last six values and a verdict (`65 63 65 63` is REL OFS, `1 127 1 127` is REL 2S, `1 65 1 65` is REL SIGN). Write down the CC numbers of the encoders you want.
2. **Split the unit.** Your E1-E3 encoders keep their CCs. Open the virtual arc (F8). In MIDI MAP choose LEARN (K3), **click ring 1 in the arc window**, turn another encoder of the Pro (the one for A1), turn it both ways so that norns can suggest the format. Repeat for A2 to A4 with other encoders. If you turn one that E1-E3 already use, the page asks "CC 71 IS E2. MOVE IT TO A1?": K3 moves it, K2 leaves everything as it was.
3. **Feel.** A1's view has GAIN (default 8 ticks a unit), ACCEL (off) and **ONE TURN**: K3, turn the encoder once round, K3: GAIN is set so that one turn of the encoder is one turn of the ring. Then try a script that uses the arc.
4. **Keyboard.** With the arc window in front, or with the norns window in front while a script runs: `5` `6` = ring 1 left/right, `T` `Y` = 2, `G` `H` = 3, `B` `N` = 4 (one press = one LED, Shift = a quarter, holding repeats). Run `~/Verdandi/norns/linux/scan-fkeys.sh` (or `verdandi scan-fkeys`) first to see which of your scripts read those keys; ARC KEYS (OFF) gives them back in the norns window.
5. The window sizes: F6, F7 and F8 no longer move or resize the norns window (they go beside or below it), and F7 closes the keys window again.

## The buttons of the window from the Beatstep Pro: MIDI actions (docs/port/midi-actions-plan.md)

SYSTEM > MIDI MAP has an **ACTIONS** row (after A4): the pads (or any button) of the Pro can press MIX, TAPE, HOME, PARAMS, INPUT, GRID, ARC, KEYS, MAIDEN, MANUAL, MUTE, DETACH, FULLSCREEN and SCREENSHOT. Quit and the menu keys cannot be mapped. The manual has the full text (the section "MIDI actions").
1. **Pads.** ACTIONS, K3 on ASSIGN ALL: the screen asks for MIX first (`ASSIGN 1/14`): hit a pad, and it goes on to TAPE. K3 skips one (it keeps what it had), K2 stops. A suggested arrangement for the 16 pads is in the plan (section 6): the box's top row on the upper pad row, MUTE in a far corner, DETACH on a pad you do not play. Or K3 on one action and hit its pad. If your pads send on a channel a script uses for notes, open the action (E3 right) and set CHANNEL.
2. **Check.** Hit the MUTE pad: the output goes off and back (the MUTE button lights, if the row is shown). A hard double hit does not toggle twice (0.25 s guard). TAPE, MIX, HOME, PARAMS open those pages (the same pad again goes back to the script, as the button does). FULLSCREEN needs the screen detached (DETACH, or F9) and says so when it is docked.
3. **An encoder as a button.** K3 on an action, then turn an encoder one click: it becomes an "encoder step" in the direction you turned (one trigger per turn, not per click). Use WATCH first if you do not know the format (REL OFS is the default).
4. **The master switch** (starts ON). Off = no action fires, your E1-E3, K1-K3 and A1-A4 mappings keep working: the MIDI ACTIONS row in MIDI MAP, the ticked item **MIDI actions enabled** in the right-click menu (F10), or **Ctrl+Shift+M** (in the norns window and in the screen window; the box says "MIDI actions on/off"). Run `verdandi scan-fkeys` to see whether any of your scripts reads Ctrl+Shift+M.
5. What the tests cannot know is in `HARDWARE-CHECKLIST.md`, section "MIDI actions".

## twins (docs/port/phase-m29.md)
- `linux/build.sh` builds the PortedPlugins pack (AnalogChew, AnalogLoss, AnalogDegrade and the rest) into `build/linux/portedplugins`; when norns starts, `linux/portedplugins-seed.sh` copies it to `~/Verdandi/.local/share/SuperCollider/Extensions/PortedPlugins` (same rules as mi-UGens: a copy you changed or one you added yourself is never touched), and `linux/twins-grain.sh` copies twins' own TwinGrain. Do not press K3 in twins: it is not needed. `ported=0` / `twins_grain=0` in `audio.conf` turn it off.

## mi-UGens (Emplaitress, Terrarium, oomph, fx_miUGens ...) (docs/port/mi-ugens.md, KNOWN-ISSUES 37)
- The package ships an x86_64 mi-UGens pack. When norns starts, `linux/mi-ugens-seed.sh` copies it to `~/Verdandi/.local/share/SuperCollider/Extensions/mi-UGens` if that folder is not there and no other `Mi*.sc` exists (a stamp file marks it as Verdandi's; a copy you changed or a pack you added yourself is never touched). Install the script or mod, enable the mod, restart once. Do not press K3 "download + install" in Terrarium: it is not needed, and it would fetch a Raspberry Pi pack. A checkout without the package has no pack (`build/package/cache/mi-ugens-pack` after `linux/package.sh mi`, then `NORNS_MI_PACK=<that>/mi-UGens linux/norns.sh`).
- `logs/launcher.log` has one `norns.sh: mi-UGens: ...` line when it copied, updated or left something alone. `mi_ugens=0` in `audio.conf` turns it off. SYSTEM > CLEAN UP shows `MI-UGENS <commit> Verdandi <version>`.
- A class that SuperCollider could not find, or found twice (another copy of the pack), makes a line in `norns.log` and the window note `SUPERCOLLIDER: class problem`; CLEAN UP > CLASSES moves the extra copy to `disabled/`.
- **A script downloads the Raspberry Pi mi-UGens anyway:** at the next start, with Verdandi's own pack intact, `linux/mi-ugens-seed.sh heal` moves those files into `~/Verdandi/disabled/` (manifest line, `verdandi tidy restore <id>`, one line in `logs/launcher.log`, a window note once); with the own pack missing or changed nothing moves (the PLUGINS note and CLEAN UP do it after one confirmation). While norns runs, a download shows a note and a CLEAN UP line. `mi_ugens_heal=0` in `audio.conf` (or `NORNS_MI_UGENS_HEAL=0`) turns it off. Needs `build/linux/mi_heal` (made by `linux/build.sh`).
- **The virtual MIDI card is never opened by norns** (KNOWN-ISSUES 40): the device monitor skips cards named in `midi_ignore=` of `audio.conf` (default `VirMIDI;Virtual Raw MIDI`; the `alsa_midi_out_to` target is added), because a raw MIDI port has one reader and that has to be Reaper. A card norns holds is let go of at the next 3-second check. SYSTEM > DEVICES > VIRMIDI follows the load by itself and shows `hw:VirMIDI,<device>`.
- **princeton and NAM amps (NamAmp) and wrong-architecture plug-ins** (KNOWN-ISSUES 41): Verdandi ships an x86-64 `NamAmp` (`linux/package.sh namamp`; the package has it in `/opt/verdandi/namamp/NamAmp`) and seeds it to `~/Verdandi/.local/share/SuperCollider/Extensions/princeton/NamAmp.so` before SuperCollider starts when the princeton script is installed; the `cmp` / `cp` shims make the script's own install step a no-op for exactly that file. Put captures in `dust/data/princeton/nam/`. `namamp_gain=<dB>` in `audio.conf` (default 0) is added to the gain argument of `namLoad`: restart norns after changing it. At every start `linux/plugin-heal.sh` moves any wrong-architecture plug-in of the user's extension folder and `dust/code` aside into `disabled/` (manifest, `verdandi tidy restore <id>`, a window note once); while norns runs a new one gets a note and a CLEAN UP line (moved after one confirmation). Off: `namamp=0`, `plugin_heal=0`. A checkout without the package has no pack: `linux/package.sh namamp` makes `build/package/cache/namamp-pack/NamAmp`, and `NORNS_NAMAMP_PACK=<that> linux/norns.sh` uses it; `build/linux/plugin_arch_check` (made by `linux/build.sh`) is what the heal reads.
