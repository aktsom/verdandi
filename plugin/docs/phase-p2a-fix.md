# P2a fix round: sidvagn is silent in the plug-in although the sound path works

Written before the code. Confidence is my estimate from reading the code and the owner's logs; "proven" means a CI run on the real companion shows it (see the end).

## What the owner saw
Virtual grid works (device on port 1 or 2, keys reach scripts, LEDs in the window). The awake script (engine PolyPerc) sounds. The sidvagn mod with the nb voice plyprc (mod `nb_plyprc`) is silent from the
virtual grid, with the clock source internal and with midi. The same setup works in the standalone. norns-out.log: "calling: nb_plyprc pre init", "calling: sidvagn post init", "grid added", no Lua error.
sclang.log: no "nb plyprc initialized" line, only the overwrite warnings, the pack check and `/n_free Node 1012 not found`.

## Diagnosis

### 1. The mods talk to sclang at port 57120; in the plug-in sclang listens elsewhere (about 95 %)
`nb_plyprc/lib/mod.lua` does everything through `osc.send({"localhost", 57120}, "/nb_plyprc/init" | "/trig" | "/set_param" | "/panic", ...)`, and its SuperCollider class (`nb_plyprc.sc`) answers with `OSCFunc`s on sclang's
own UDP port. `/nb_plyprc/init` makes the synth group; `/nb_plyprc/trig` plays a voice only `if (synthGroup.notNil)`. Every nb voice (mxsynths, emplaitress, ...) works this way. On a norns and in the standalone
sclang is at 57120. The plug-in companion lives beside a standalone and beside other instances and starts sclang with `-u <base+1>` (D-P1-5, `VERDANDI_PORT_SC`); the engine path (`engine.*`) goes through crone and uses
that port (`osc_send_crone` reads `VERDANDI_PORT_SC`), which is why awake/PolyPerc sounds. But `_norns.osc_send` (used by `osc.send`) sends to exactly the port the script names: 57120. In the plug-in that is nobody (or,
with a standalone running, the standalone's sclang!). The init never arrives, `synthGroup` stays nil, every note is silently ignored.
Evidence: (a) the absence of "nb plyprc initialized" (the class's `postln` after init) in the owner's sclang.log; (b) the code path above; (c) everything before the OSC works (hooks ran, grid keys counted, no error).
What would make me wrong: the owner's sclang.log is only partly pasted. The CI repro (mode `mods-repro`) shows the same failure on the real companion with the redirect off, and `mods` shows it mended with it on.

### 2. Things that differ between plug-in and standalone and are NOT the cause (compared in the code)
| What a mod touches | Standalone | Plug-in | Verdict |
|---|---|---|---|
| mod hook order (`hook.lua`, sorted by name: "nb_plyprc pre init" before "sidvagn post init") | shared Lua | the same file | same |
| mod scan and enabling (`core/mods.lua`, `dust/data/system.mods`) | `dust\data` of the standalone | `dust\data` of the instance (D-P1-6: its own) | **differs**: mods enabled in the standalone are not enabled in the plug-in, and a mod's saved state (`dust/data/sidvagn`, psets, `.pmap`) is per instance. The owner enabled the mods in the plug-in. Not a cause. |
| nb voice list (`note_players`, filled in `script_pre_init`) | | | same; the nb voice shows in sidvagn's list (CI checks) |
| grid key path (`grid.lua`, `vports[n].key`) | | | same code; sidvagn does `grid.connect(2)` and sets `gs.key`, so it only gets keys when the virtual grid is in slot 2 (the owner did that) |
| timing of "grid added" vs mod init | the virtual grid is opened by the owner's click after the script loaded in both | same | sidvagn counts grids at `script_post_init` (`gk.num_ports`), so with a grid that joins later its own "select" param says "no grid assigned"; DEVICES > GRID slot 2 works anyway. Same in both. |
| clocks (`clock.run/sync/sleep`) | default source internal | default source **midi** (follows the host); with the host stopped nothing arrives | **differs**: sidvagn's `clock.sync` coroutines (quantized events, patterns, sequencer) wait for a host that plays; a plain key press is immediate (`quant.active` false) so this does not silence a key. The owner's report says internal is silent too. |
| files (`dust/code` shared by a junction, `dust/audio`, `dust/data` own) | | | `.sc` of mods are compiled by sclang from `<home>/dust` (includePaths) in both |
| engine load ("loading engine: PolyPerc") | after a script's `engine.name` | same | nb_plyprc is not an engine: it is a class + SynthDef that sclang makes at start-up and the OSC "init" activates. It needs a *script* to be loaded (hooks run at `script_pre_init`/`post_init`) but no engine. With no script loaded, sidvagn does nothing in the standalone either (shared `script.lua`). |
| `weaver: _grid_set_led: this grid or arc is gone` | | | a script kept the device after its window was closed (sidvagn draws on `gs`); the message is the guard of the shared code, harmless, the same in the standalone |

### 3. The CLOCK page said "midi: no clock coming in" while ticks came (about 90 %, a display fault)
The text comes from `_norns.midi_status()` (`clock_in=<device>` only when `vmidi_port_tick_age_us()` < 1.5 s). The port of the plug-in's device "Verdandi host" is fed by the pump, it has no backend and so no clock to
measure the age with: the function answered "no tick" for such a port always. So in the plug-in the page said "midi: no clock coming in" whatever the host did (the owner's first test did not mention it).
The clock itself needs no re-arming: ticks go into `clock_midi` whatever the source is (`clock_enabled` of the device stays on; the source only decides which reference norns reads), so after internal -> midi the next
ticks are used. I did not find a code path that fails to re-arm; the CI scenario now switches the source to internal and back while the host plays and checks that norns follows the host tempo again.

## What changes

1. **OSC to sclang** (`matron/src/osc.cc`, companion only: it does something only when `VERDANDI_PORT_SC` is set, which only norns-companion.exe sets): a message from `osc.send` to port 57120 on this computer
   (localhost, 127.0.0.1, ::1) goes to this instance's sclang. `VERDANDI_OSC_REMAP=0` switches it off (the CI repro uses that). It alters behaviour only inside the plug-in, where it restores what a script expects of a
   norns; the standalone, macOS and the device never set the variable.
   Options considered (the change is made by default because without it no nb voice can work in the plug-in; it can be switched off by the variable): (A) redirect 57120 to the instance's port (chosen: scripts and mods
   unchanged, several instances do not collide); (B) give instance 1 port 57120 and the others other ports (breaks with a standalone running, and mods in instance 2 still fail); (C) patch each mod: not possible.
   Not covered: a mod that sends OSC to another port of sclang or to matron's port 10111 (none known); sclang replying to a hard-coded 10111 (the classes of norns itself read the environment).
2. **Logging that shows the failure without a reproduction** (norns.log): `osc: a script sent <path> (<first values>) to localhost:57120 ... sent to this instance's sclang` (first five of every path, then every 200th, and
   one line at start saying whether the redirect is on); `grid: key x,y down|up on '<device>' #n: handler <file>:<line>` or "NOT ASSIGNED to a port" / "port n has no key handler" (first twelve keys, then every
   hundredth); `nb: voice '<name>' note on <note> vel <v> (#n)` (`lua/core/companion_log.lua`, first eight notes, then every 200th; the voice's own `note_on` runs unchanged). All three exist only in the
   companion (`_norns.companion_note` is registered only there).
3. **CLOCK page**: the tick age of a port without a backend is measured on the monotonic clock (`midi_port.cc`).
4. **README.txt**: the scsynth.exe process-exclusion tip next to the existing Defender tip (nothing is changed in the system).

## Tests
- `plugin/tests/midi_push_clockin_test.cc` (7 checks), `plugin/tests/companion_log_test.lua` (the nb wrapper), both in the workflow's Linux step.
- Real companion on the Windows runner, two new modes of `plugin/ci/full-chain.ps1`: `mods-repro` (the OSC to 57120 not redirected: the key reaches sidvagn's handler, the nb voice gets the note, the OSC leaves for 57120, sclang
  never prints "nb plyprc initialized", the main bus stays silent: the owner's failure) and `mods` (redirect on: sclang prints it, the main bus has sound). The mods are cloned from their public repositories
  (sidvagn d896b47, nb_plyprc eb9ea92) and enabled in `dust/data/system.mods` before norns starts, as SYSTEM > MODS does; a probe script (`plugin/ci/sidvagn-probe`) opens the virtual grid, gives it to slot 2, picks the voice and
  presses key 8,6 through the window's test hook.
- The fresh-mode scenario now also switches the clock source to internal and back to midi (3 s) while the host plays, and checks the CLOCK page's question and the tempo after.
## Not covered
Ableton, a human clicking, other nb voices' own classes, a firewall prompt.

## Result of the CI runs (real companion, Windows runner)
- `mods-repro` (redirect off): reproduces the owner's failure: the mods load (hooks run, voice list has plyprc), the grid key reaches sidvagn's handler (`handler .../sidvagn/lib/mod.lua:1254`), the nb voice gets the note, `/nb_plyprc/init` and `/trig` leave for port 57120, and this instance's sclang (spy running) never receives them.
- `mods` (redirect on): the same chain and sclang prints "nb plyprc initialized".
- Note on the host's peak meter: the test host's main-bus peak is NOT a usable "sound or silence" check for this probe: the meter already reads 0.07 to 0.26 before the first MIDI note of every run (start-up noise of the engine while it boots), so the sound checks of the earlier modes only prove "not exactly silent". The mods modes therefore judge the hops (grid key, nb voice, OSC at the instance's sclang through a spy class that prints what arrives) and not the peak.
