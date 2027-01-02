# Decisions of the plug-in project

## D-P0-1 Static C runtime (decided here, reversible)
`/MT` so the owner's PC needs nothing installed. Cost: a larger DLL (a few hundred KB) and a runtime of its own inside each plug-in
(no sharing of heap between plug-ins: not needed, nothing crosses the DLL boundary).

## D-P0-2 One release `plugin-test-latest`, tag on the starting commit
GitHub does not let the workflow token create a tag at a commit that changes a workflow file. The release is created with its tag on
the commit the project started from (`safe-before-plugin`); the build commit is in the file names. The tag is moved to the build commit
when GitHub allows it.

## D-P0-3 Aux buses inactive by default
Recommended by Steinberg and what most multi-out instruments do. If Live does not show the outputs, the owner reports it and the
default is changed (`COMPANION_AUX_DEFAULT_ACTIVE`, one line).

## Open for the next stage (owner to decide after the Ableton tests)
- How the plug-in will find and start Verdandi in companion mode (installed path, one instance at a time).
- How audio crosses between the two programs (shared memory ring versus UDP/loopback, latency and what Live's Freeze does with it).

# Stage P1

## D-P1-1 The runtime lives in a folder of its own, found through runtime.txt
`install.cmd` copies the runtime (norns-companion.exe, SuperCollider, lua, sc, DLLs: a COPY of the standalone's files without launcher, maiden and norns.exe) to
`%ProgramData%\Verdandi Companion Test\runtime` and writes `runtime.txt` next to it. The plug-in reads that file (or the environment variable `VERDANDI_COMPANION_DIR`).
Reason: the standalone's launcher ends stale `norns.exe`, `sclang.exe` and `scsynth.exe` of its OWN program folder only (read in `windows/launcher/verdandi.c`, `kill_stale_programs`), so a runtime
in another folder is never touched by it, and the standalone may run at the same time. Cost: about 100 MB more on disk and in the zip. Reversible: one path.

## D-P1-2 Latency: the plug-in primes its audio FIFO and reports it
The FIFO between Verdandi and the plug-in starts with P = clamp(2 x the host's largest block, 512, 2048) frames of silence; `getLatencySamples()` says P. Ableton then compensates, so the sound
lines up with other tracks (the host-block-to-engine delay of Verdandi itself, one or two engine blocks of 256 frames, is shown in the window and NOT added: open question Q2 below).
A shorter prime means fewer samples of delay and more risk of dropouts on a busy PC; the number is one constant (`kPrimeMin/kPrimeMax` in `link.cpp`).

## D-P1-3 Test tones are OFF by default
The P0 tones are a switch in the window and a parameter ("Test tones"), off by default, so that a loaded plug-in is silent unless Verdandi sounds. State version 2 stores it; version 1 states load with tones off.

## D-P1-4 MIDI that comes while Verdandi starts is dropped and counted
Starting takes up to a minute (SuperCollider boots). Notes during that time are not queued (a flood of old notes would play when it is ready); the window shows the count.

## D-P1-5 Ports per instance
`VERDANDI_PORT_BASE = 20000 + 16 x instance`: matron B, sclang B+1, crone B+2, user OSC B+3, scsynth B+4, MIDI B+5. The standalone's fixed ports (10111, 9999, 57120, 57110, 8888) are
the defaults and do not change when the environment variables `VERDANDI_PORT_*` are not set (they are set only by norns-companion.exe).

## D-P1-6 The companion has no launcher
A new start-up in `matron/src/platform/windows/companion/companion_engine_win.c` does what the launcher does for the standalone (home, sclang configuration, environment, sclang in a job object).
The launcher has a one-per-session mutex and a "bring the running copy forward" routine that would end a companion start; it is not changed. Not done in P1: the plug-in-pack healing, the
extension seeding, maiden, ws-wrapper. The companion's home is `%USERPROFILE%\Verdandi\companion\instance-N\home`; `dust\code`, `dust\audio` and `extensions` are junctions to the standalone's (so scripts and engines are shared), `dust\data` is its own.

## D-P1-7 norns-companion.exe still links WinMM
The MIDI layer of the shared sources uses WinMM. The companion never opens a MIDI port (the monitor is given an empty backend and one device, "Verdandi host"), grids and the SHARE service are not started
(guarded with `VERDANDI_COMPANION`). PortAudio, ASIO and the WASAPI loopback are not linked at all (the build script checks the imports and the strings).

## D-P1-8 "Running" means norns AND its sound engine (fix round 1)
The plug-in used to say RUNNING when the audio pump was ready, long before SuperCollider. The shared memory (protocol version 2) now carries an engine state (starting / up / failed) and its words. The window shows
"norns up, sound engine STARTING" and "norns up, SOUND ENGINE FAILED: <reason>"; RUNNING only when the engine answered. The audio keeps flowing in the first two states (the engine needs the blocks to start).

## D-P1-9 The companion is kept for 30 s after the host deactivates the plug-in
Ableton activates, deactivates and activates again while loading a set; the plug-in started and stopped the whole of Verdandi each time (three starts in 7 s, two ended by force). Now deactivation only silences the
output; the same companion is used again when the host activates with the same rate and block size within `kKeepSeconds` (`companion_config.h`), otherwise it is ended. Removing the plug-in ends it at once.
Trade-off: after "device off" in the host, Verdandi stays up for 30 s. Reversible: set `kKeepSeconds` to 0.

## D-P1-10 Junctions without cmd.exe; sclang through a pipe
The companion made six junctions with `cmd /c mklink /J` (six process starts on the first start of an instance). They are made with the Windows API now (`cmd.exe` stays as a fallback). sclang's output goes through a pipe
the companion reads (it is written to sclang.log at once and searched for the stages), instead of a file handle nobody looked at.

## D-P1-11 The plug-in's CI no longer waits for the standalone's start-up check
The full chain runs when the standalone's zip exists (job `wait-zip`), about an hour after the push instead of two and a half. The release is still published only when the standalone workflow is green (`publish` needs it).

## D-P1-12 Firewall
sclang, scsynth and norns open UDP ports on all addresses (SuperCollider and liblo offer no loopback-only option through the program that starts them), so Windows asks once per program. All traffic is on 127.0.0.1. Stated in README.txt;
"do not allow" is expected to work but was not tested.

## D-P1-13 The companion installs the SuperCollider extensions itself, into ONE shared folder per user (fix round 2)
Problem: the standalone's launcher copies `extensions-seed\<pack>` (mi-UGens, sc3-plugins, NamAmp) into its home at every start; the companion had no such step and only linked to the standalone's folders when they existed.
Options: (a) copy the packs into every instance's home; (b) add the runtime's `extensions-seed` as an extra read-only sclang include path; (c) copy ONCE into `%USERPROFILE%\Verdandi\companion\shared\{extensions,user-extensions}` and link every instance's home to it.
Chosen: (c). Why: (a) doubles the disk for every instance (the packs are tens of MB) and repeats the first-start copy per instance; (b) cannot work for the "user" packs: a norns script or mod (the emplaitress mod) looks for
`MiPlaits.sc` in `<home>\.local\share\SuperCollider\Extensions`, the folder where `PACK-TARGET.txt` puts mi-UGens, and downloads a Linux copy when it is not there (two copies of every class: sclang stops); a read-only include path
would also hide a pack update (`PACK-ID.txt`: the launcher's own rule replaces an old pack, moving the old folder aside, never deleting it). (c) keeps the launcher's rules (the same `pack_refresh.h` and `plugin_heal.h`, not a copy),
costs one copy, and does not depend on the standalone being installed or ever started. A mutex makes two instances that start together copy one at a time.
Links: a missing link is made, a link that leads elsewhere (the old links to the standalone's folders) is replaced, an empty real folder is replaced, a real folder with files in it is moved to `companion\old\` (never deleted).
Without junctions (a drive that does not allow them) the instance gets its own copy. Consequence: a pack that a script installs into the STANDALONE's extensions is not visible to the plug-in (and the other way round); the plug-in has its own.
Reversible: yes (the shared folders can be deleted: they are made again from `extensions-seed`).
Not done on purpose: the launcher's duplicate-class guard (`dup_heal.h`): it matters when a mod unpacks a second copy of a pack, which cannot happen now that the pack is where the mod looks. The wrong-kind plug-in heal IS done.
`dust-seed\code` goes into an empty companion `dust\code` (a PC without a standalone); with a standalone the scripts of its `dust\code` are shown as before.

## D-P1-14 A missing class fails the engine in seconds
sclang prints "Class 'X' not found" and the error of the class that needed it within seconds; nothing looked at it and the wait ran for 150 s. The companion's reader of sclang's output now notes them. When norns' start-up is not reached 6 s
after the first such line, the engine is FAILED at once with a reason that names the class, the folders sclang compiled and the first error (plug-in window, norns screen, `engine-reason.txt`), and matron stops waiting. If sclang gets
there late after all, the late answer still turns the state to UP. A missing class that does NOT stop the start-up (norns' start-up is reached) is not an error of the engine and is left alone.
What stops it (found with the CI): `sc/desktop-safe/VerdandiSafeInit.sc` already catches an error in a class's `initClass` ("start-up goes on"). An error inside a `StartUp.add { ... }` function that a class registers in `initClass` is not caught and ends `StartUp.run`, so norns' own start-up function never runs: that is the shape of the owner's trace ("FunctionDef in Method Meta_Emplaitress:initClass").

## D-P1-15 The host clock reaches norns as real MIDI clock on "Verdandi host" (fix round 3)
Problem: the companion's own clock source (HOST) was replaced by the PARAMS > CLOCK source at script start (the list has no entry for it), and a norns on source "midi" got no clock because the device only carried notes.
Options: (a) add "host" as a fifth entry of the shared clock source list in Lua; (b) keep HOST and force it back after the params are made; (c) make real MIDI clock (24 ppq, start, continue, stop, song position) from the host's transport on the device "Verdandi host" and make "midi" the companion's default source.
Chosen: (c). Why: it is what a hardware norns does with a DAW, scripts and mods that look at `clock.transport` / MIDI start-stop-continue work unchanged, "midi clock in" per device keeps working, and no shared Lua list changes. (a) changes a list that other code indexes by number; (b) fights the params at every script load.
Details: derived from the host's beat position of every block (no summing, no drift), ticks only while the host plays (like a DAW), SPP rounded up to the next sixteenth, a count-in sends nothing until position 0. The source is forced to "midi" at every start of the companion (`lua/core/state.lua`, only with `VERDANDI_COMPANION_ACTIVE`); another source can be picked in PARAMS for that session. `clock_host.cc` stays (`VERDANDI_COMPANION_CLOCK=host`, comparison only), not selectable.
Costs: 48 Lua events a second at 120 bpm (as with a hardware clock); tempo while stopped is not known to norns (Q8). Reversible: yes.

## D-P1-16 A host MIDI callback is only cleared by its owner; events with no taker are counted (fix round 3)
The pump had one global callback slot that any device close emptied, and counted events as delivered before they had a taker. Both fixed (`vcomp_clear_midi_callback(user)`, counters `delivered` / `no device` in the window and in both logs, every 10 s). A better design (a queue in the companion that holds events until a device opens) was not built: the window before the device is open is under a few seconds, the events are counted instead.

## D-P1-17 Offline setups hold the companion, they never restart it (fix round 3)
A freeze of another track or an export sets every instance up OFFLINE (other rate, other block size). The companion is held as it is for as long as the offline setup lasts (3 hours at most), none is started for an instance that only renders, offline blocks give silence plus the warning, and the real-time setup finds the same companion again whatever rate the offline setup had. A host that renders in the real-time setup at more than 2.5x real time for a second is treated as offline. Reversible: yes.

## D-P2A-1 The instance's virtual grid and arc are devices of that instance, kept in one table (P2a)
Cause of "cannot be chosen": libmonome could not get a serial for the pipe of the virtual grid because the hook that answers it was installed only by the grid monitor, which the companion keeps off (phase-p2a.md, ~85%). Fix: the hook is installed on its own (`vgrid_win_install_serial_hook`), the monitor stays off.
Options for "real devices per instance": (a) nothing new, the standalone's code path as it is; (b) a small table of the instance's devices with a claim check hook (`comp_devices.c`), the virtual ones go through it now and real ones later; (c) a shared registry now. Chosen (b): the table costs 150 lines and gives the window and the log the numbers; the claim check is where P2b's registry plugs in; (c) is P2b's job and needs the real-device scan that must not run yet.
Windows are titled with the instance number (no track name: the VST3 API does not give one). Positions and sizes are remembered per instance (they were already: files in the instance's home). Reversible: yes.

## D-P2A-2 The plug-in's runtime has no MinGit (P2a)
`tools\mingit` was 375 files, 94 MB, 187 of the 235 DLLs and EXEs of the package, and nothing in norns calls git. Left out of the plug-in's runtime to make the first start (a scan of new files) lighter. A script that runs git through `os.execute` will not find it in the plug-in. Reversible: delete one line in `make-runtime.sh`. See Q9.

## D-P2A-3 The OFFLINE text ends with the pass; "MIDI dropped" is two numbers (P2a)
The window's "OFFLINE ... real-time only" text is cleared when the host sets the instance up in real-time again (the old code cleared it only inside a block of the same activation) and the end of the pass is logged. The counter "MIDI dropped at start" is split into "while starting" and "during offline passes" (the 8 events around the freeze were most probably the second kind). Reversible: yes.

## D-P2AF-1 OSC from scripts to port 57120 goes to the instance's sclang (P2a fix round)
Cause of "sidvagn is silent": mods (nb voices) send OSC straight to sclang at port 57120 (`osc.send({"localhost", 57120}, "/nb_plyprc/init", ...)`); the companion's sclang listens at `VERDANDI_PORT_SC` (D-P1-5), so the init never arrived and the voice stayed silent.
Options: (A) redirect in `osc_send`: a message to 57120 on this computer goes to this instance's sclang (chosen: scripts and mods unchanged, several instances do not collide, nothing else changes); (B) give instance 1 the port 57120 (collides with a running standalone, other instances still broken); (C) patch mods (no).
Made default because without it no nb voice works in the plug-in. Only the companion does it (it needs `VERDANDI_PORT_SC`); `VERDANDI_OSC_REMAP=0` switches it off. Reversible: delete the `osc_remap_on` branch in `matron/src/osc.cc`.

## D-P2AF-2 The companion logs what a mod does with a grid key, an nb voice and OSC (P2a fix round)
`osc: a script sent ...` (matron), `grid: key ... handler ...` (core/grid.lua) and `nb: voice ... note on ...` (core/companion_log.lua) in norns.log, thinned out (first few, then every 100th or 200th). Only in the companion (`_norns.companion_note`). Nothing is changed for the script.

## D-P2AF-3 The CLOCK page asks the monotonic clock for a port without a backend (P2a fix round)
`vmidi_port_tick_age_us` answered "no tick" for the port of "Verdandi host" (fed by the pump, no backend clock), so the page always said "midi: no clock coming in" in the plug-in. Now a port without a backend uses the monotonic clock. No change for real devices.

## D-P2B-1 A real grid or arc is opened only when a slot of the instance names it (P2b) - differs from the standalone, asked for by the owner
The standalone opens every grid it finds and puts it in the first free slot. The owner's rule for the plug-in: nothing is opened at scan or start without a selection, and one device belongs to one instance. Built: an instance opens exactly the devices whose serial is the last word of one of its four grid slots or four arc slots (chosen in SYSTEM > DEVICES, or restored from the project).
Options: (A) built: the slots decide; (B) like the standalone, every free device is taken by the first instance that starts (two grids, three instances: a race the owner cannot steer; against the owner's rule 1); (C) A plus a per-instance switch "take any free grid" (more to maintain; asked for by nobody). Reversible: the rule is in `comp_real.cc` (`wanted`) and `lua/core/companion_devices.lua`.

## D-P2B-2 A device is released when its slot is cleared or changed (P2b) - differs from the standalone
In the standalone a grid stays open whatever the slots say. In the plug-in the owner wants a device to be free for another instance (or the standalone) when the instance no longer uses it, so a slot set to `none` or to another device closes the device and gives up its claim at once.
Options: (A) built; (B) like the standalone: the device stays open until the instance ends (then a second instance cannot take it before the first one is deleted or the project closed: needs a restart to move a grid between tracks). Reversible: `creal_scan` ("no slot names it any more").

## D-P2B-3 Where the choice is kept (P2b)
Norns keeps the four slot names in `dust\data\system.state` of its home. The home of an instance is `instance-N` where N is the order the instances were made in Live's process, which moves when tracks are added or deleted: a `system.state` there would give a track the grid of another track. Built: the choice is a small text record in the project (the plug-in's state, the Verdandi chunk: `v1`, `grid1=<name>`, `arc2=<name>`), applied to the slots at start before norns reads them; `system.state` is still written as in the standalone. A project from before P2b has no record: the instance starts with no real device, never with another track's.
Options: (A) built; (B) only `system.state` as norns does (unstable, as said); (C) the instance's home named by its saved instance id instead of N (a bigger change: the home, mods enabled, data would then follow the project too, which is probably what the owner wants for mods as well: see Q12). Reversible: A can be switched off by ignoring the record in `apply_project`.

## D-P2B-4 What the DEVICES list shows for a device that is not open yet (P2b)
A free device is listed as `monome <serial>` (from the port list: nothing is opened to learn more), and it becomes `monome 128 <serial>` (its real name) once opened; the slot takes the real name. A device that is chosen in the GRID list but is an arc is moved to the ARC list's slot by itself (the kind is only known after opening). A slot whose device cannot be used reads `(in use by instance 2)`, `(held by another program)`, `(not plugged in)` or `(does not answer)` in place of `(not connected)`.
Options: (A) built; (B) probe each port briefly to show the real name and size in the list (opens every port: against rule 1). Reversible.

## D-P2B-5 The claim is a named Windows object; the standalone does not know it (P2b)
`Local\VerdandiDevice-<serial>`: atomic, freed with the process (crash, kill), no file. The standalone is unchanged, so it ignores claims: it and an instance are kept apart by the COM port itself (exclusive open) and each says so ("another program has this port open" in the plug-in; the standalone's own message in the standalone). If the plug-in runs first, the standalone's monitor finds the port busy and says so; if the standalone runs first, the instance says so and tries again every 3 s.
Options: (A) built; (B) the standalone also takes the claim object (a change to the standalone's grid monitor: needs the owner's approval; gives "held by the Verdandi plug-in, instance 2" in the standalone's words); (C) a file registry (stale files after a crash). Reversible: yes.

## D-P2B-6 The grid rules (monome_serial, monome_ignore) are read from the instance's own audio.conf (P2b)
As in the standalone (`HOME/audio.conf`), but the plug-in's HOME is the instance's home, so entries in the standalone's `audio.conf` do not reach it. Grids with the current id (CAFE:1110) and FTDI grids with a monome serial (m...) need nothing. See Q11.

## D-P2B-7 One real device per kind of claim, no SHARE, no serialosc (P2b)
Only libmonome's serial path of the standalone is used (the owner's rule). A grid that serialosc holds is "held by another program". Unchanged.

## Open questions (P2b)
- Q11: Do your two grids appear in the plug-in's DEVICES list with their serials (the 256 on COM4, the 128 on COM6)? If one is a older grid with a serial that does not look like a monome's, tell me the serial from the Device Manager (USB serial number) so that it is added to the rules.
- Q12: Should an instance's home (mods enabled, data, system.state) follow the project through the instance id instead of the order number (D-P2B-3 option C)? Today a mod enabled in instance 1 is enabled in "whatever instance is made first", not in the track where you enabled it.
- Q13: Should the standalone also take the claim (D-P2B-5 option B), so that the standalone says "held by the Verdandi plug-in, instance 2"?
- Q14: Release on clearing a slot (D-P2B-2): acceptable, or do you want the device kept until the instance ends?

## D-P2C-1 The settings folder of an instance is named by its id (P2c) - approved by the owner (Q12)
`%USERPROFILE%\Verdandi\companion\id-<8 hex>\{home,logs}` instead of `instance-N`. The id is saved in the project, so a reopened project finds its folder again. The `instance-N` folders of earlier builds are NOT read, moved or deleted: they stay where they are (the owner may delete them by hand when sure). A project saved by 110a136 or earlier starts in a new id folder (the old folder cannot be matched to an id) and fills it from its snapshot when it has one (it has not: the snapshot is new in this build). A duplicated track copies the id: the copy gets an id of its own and a folder filled from the copied snapshot. Each start writes `last-used.txt` in the folder (for the clean-up rule below). Reversible: the plug-in's state keeps working with either name.

## D-P2C-2 A snapshot of the settings travels in the project (P2c) - approved by the owner
Settings only, as text, at most 180 KB: `system.state` (script, mixer, clock, device names), `system.mods`, `system.display`, `system.favorites`, `system.kbd_layout`, `system.pset`, the loaded script's `*.pset` and `pset-last.txt`, `audio.conf`, `ui.conf`. No audio, tape or sample files, no scripts, no mods themselves (they must exist on the other computer). The companion makes it every 3 s when something changed, the plug-in keeps the newest one in the state.
Rule when it is applied (at the start of the companion): a file that is MISSING in the instance's folder is written from the snapshot; a file that is there is never overwritten (it is newer than the project: a pset saved after the project was saved is not lost). So: a fresh folder (another computer, a restore from a backup) is filled completely; the same computer keeps what it has.
Options: (A) built; (B) the snapshot always wins (the project comes back exactly as saved, also on the same computer, and a pset made after the last save is lost); (C) ask. Recommendation A.

## D-P2C-3 The script that was loaded is loaded again when the plug-in's norns starts (P2c) - differs from the standalone, approved by the owner
The standalone loads the last script only after a clean shutdown (SLEEP, RESTART). Closing a project or a DAW ending is no clean shutdown, so a script was never loaded again. In the plug-in's norns (`VERDANDI_COMPANION_ACTIVE`) it is now loaded whenever `system.state` names one that exists. A sequencer that was running does not resume unless the script saves that itself. Risk: a script that crashes norns on load would crash again at every start: the plug-in then stops after one retry (see D-P2C-4) and the owner can take the script away with SYSTEM > SELECT... but norns is not running then; the way out is to delete `dust\data\system.state` of that folder (or load another script from a second instance). Options: (A) built; (B) only when the project was saved with the script running: same thing as A for the owner's use; (C) a crash guard that skips the resume after two crashes at the start (not built; ask if wanted).

## D-P2C-4 Restart (exit code 42) restarts every time; recover (P2c)
Exit code 42 is norns' own "restart me" (SYSTEM > RESTART): the standalone's launcher starts it again every time, and so does the plug-in now, with a short silence. It is not counted as a crash. A loop (more than 10 in 30 s) is stopped with a message. A real crash still gets one automatic retry; a run that stayed up for a minute clears the count. A companion that stopped is started again by the device switch (Live: off, on) and by deactivate / activate.
Cause of the owner's failure (from the code, 95 %): `kMaxRestarts = 1` counted the first restart as the retry; the second one was refused; only `setActive(true)` started a new companion, and Live's device switch calls `setProcessing`.

## D-P2C-5 What the GRID list shows when another instance holds a device (P2c) - asked by the owner
Built (A): the list shows what norns can use now: the open devices, the free ones, and the ones the instance's own slots name. A device that another instance holds is NOT listed in the other instance (the standalone does not list a grid that another program has open either). The message "(in use by instance N)" is shown where a slot names such a device (after a project is reopened, or a name that was chosen before another instance took the grid) and in the status window and norns.log. Why: the list is how norns looks and feels; a list entry that cannot be chosen would be new. Options: (B) list the held device with the mark "(in use by instance N)" and refuse the choice with that message (changes how the DEVICES list looks; the message is seen before a choice is lost); (C) leave the list and add one line under the GRID page "held: monome 256 m... by instance 1" (a new line on a norns page). Not built: B and C change what norns shows. Recommendation: A, or B if the owner wants to see why a grid is not offered.

## D-P2C-6 Samples and tape (P2c) - answered in P2d (D-P2D-2)
Today: `dust\audio` of an instance (and `dust\audio\tape` inside it) is a junction to the standalone's `%USERPROFILE%\Verdandi\dust\audio` when that folder existed at the instance's first start; otherwise it is an empty folder of its own in the instance's folder. `dust\code` is the same. `dust\data` is always the instance's own. So: with a standalone that has been used, all instances see the standalone's samples and share its tape folder; on a computer without a standalone each instance has its own empty audio folder and the instances do not see each other's samples (or recordings).
Options: (A) one shared `%USERPROFILE%\Verdandi\dust\audio` for the standalone and every instance (a junction made at every start, the folder made when it is missing): like the standalone's single dust folder. Samples dropped once are in every instance. Tape files of two instances go to one folder: the file numbers could collide if two instances record in the same second (low risk). (B) as it is today. (C) A for samples, and `tape` per instance (a real folder inside the shared audio folder, named by the id). Recommendation: A, with the tape question answered by C if the owner records on two tracks at once.

## D-P2C-7 Clean-up of folders left by deleted plug-ins (P2c) - WITHDRAWN in P2d: the owner chose never to clean up (nothing is moved or deleted, nothing acts on last-used.txt)
The program deletes nothing of the owner's. Proposal: (1) every start writes `last-used.txt` in the instance's folder (built). (2) A folder is "probably unused" when its last use is older than 90 days. (3) The owner (or a clean-up script we add later, with a list and a yes for each folder) MOVES such folders to `companion\old\`, deletes them only after another 90 days and only on a yes. The project's snapshot restores the settings of any project that comes back, so a moved folder costs only logs and script data. The old `instance-N` folders are in the same list. Not built before the owner's yes.

## D-P2D-1 The saved params of the running script are applied after a reopen (P2d) - approved by the owner
What: the snapshot carries the values of every param a pset would write, the script they belong to, the pset number the script has read in this run and norns' last pset. After a reopen, when the script has finished its own start-up, they are applied the way a pset load applies them (the pset the project had read is read with `params:read(n)`, which runs the script's own pset callback; then every value that is not as saved is set with `param:set`, which runs the param's action). Edits made after the pset load come back. After SYSTEM > RESTART nothing is applied (norns starts with no script, as the owner confirmed): the saved file is read once at the resume and deleted at once.
How "start-up is done" is decided (it cannot be known for every script): (1) the script's `init` has returned (a hook at the end of `Script.init`); (2) at least 2 s have passed since; (3) the param values did not change between two checks one second apart; at the latest 10 s after `init` it is applied anyway. A script that sets its defaults later than that, with a clock or metro that waits longer, would overwrite the saved values: it is not covered, and there is no switch to make it so. While the saved values wait, the snapshot keeps them (a project saved in that time does not lose them). If another script is loaded meanwhile, they are dropped.
Not kept: what a script's pset callback needs beside the `.pset` file (for example mlre's `sessions\NN\*.wav` and `*_session.data`). Those stay in the instance's data folder; on another computer a script that needs them says so itself.
Control in CI: a session in which the apply is switched off (a test switch) must show different values; without that the check could pass for another reason.

## D-P2D-2 One sample library, tape per instance (P2d) - Q13, chosen by the owner
`dust\audio` of every instance leads to ONE library: the standalone's `dust\audio` when it exists (as before), else `%USERPROFILE%\Verdandi\companion\shared\audio` (new, next to `shared\extensions`). Tape: `_path.tape` is `<instance>\home\dust\tape` (the instance's own folder), so two instances never record into one folder; the TAPE page lists the instance's own recordings. This differs from norns (`dust/audio/tape`) only in the plug-in (`lua/core/config.lua`, set only when `VERDANDI_COMPANION_ACTIVE` is set). A script that writes to `_path.audio .. "tape/"` by hand writes into the library. Nothing is moved or deleted: an instance folder from an earlier build that has a link keeps it (earlier tape recordings stay in the folder the link leads to, usually the standalone's `audio\tape`); an instance folder with a real, non-empty `dust\audio` keeps it as its own library and the log says so; an empty real one is replaced by the link. An instance made before the standalone existed keeps its link to the shared plug-in folder.

## D-P2D-3 The PIN of the window is kept in the project (P2d)
The state of the window's PIN (always on top) is a second live entry of the snapshot (`project-window.txt`, `pin=1`); the companion's start writes it into the home and the window reads it when it opens. The standalone's rule (starts off, never saved) is untouched: the code only runs in the companion.

## D-P2D-4 The refusal on the norns screen is short (P2d)
"(in use by 1)" instead of "(in use by instance 1 (process 4711))", which the screen cut off. The long text stays in norns.log and in the status window.

## D-P2E-1 Reusable working folders (P2e) - built as the owner decided
`companion\instances\norns 01, 02, ...` borrowed one at a time; a lock the operating system holds for the program (a file opened with no sharing) says "in use" and goes away when the program ends in any way. The number of folders is the most instances that ever ran at once. State comes from the project; the previous tenant's state files are moved to `previous-state\` (one generation), nothing is deleted. Why this and not a registry file with process ids: a stale entry after a crash needs a check that can be wrong (process ids are reused); the lock cannot be.

## D-P2E-2 Shared script data, per-instance system files (P2e)
`dust\data` is ONE folder for every instance; `system.state`, `system.mods`, `system.display`, ... are in `<home>\system\` of the working folder (`_path.system`). Other ways: only `norns.state.data` shared (scripts using `_path.data` directly would write per instance), or a copy-in/copy-out of the system files (can lose the last write on a crash). Not shared and not written by two programs: the system files.

## D-P2E-3 A recording of another instance is never overwritten (P2e) - Q16 answered by the owner, with a refinement
In the plug-in, `audio.tape_record_open(path)` claims the name first. A file that THIS instance wrote keeps its name (a script that records over its own file works as on norns). When the file was written by another instance, or there is no record of its writer (a file put there by hand, or from before this build), the recording gets `<name>-<date>-<time>-<counter>.wav` and the log says so. Who wrote a name is recorded in one small file per tape name in `companion\tape-owners` (the instance id; the instance id is saved in the project, so it is the same instance after a reopen). Limit: a name claimed at the very same moment by two instances is decided by the file system (one wins, the other gets a dated name); a recording whose record file was deleted by hand counts as unknown and gets a dated name. If the owner later wants "unknown writer" files to be reusable, that is a one-line change.

## D-P2E-4 A pset is loaded after a reopen when the project has no record (P2e) - Q17 answered: keep it
If the project has no record of a loaded pset (saved by a build before this one) but the script has a last pset, that pset is loaded first (the script's callback runs, e.g. mlre's session), then the saved values are applied over it. Risk: the last pset may be one that was only SAVED, not loaded. Option: do not guess (only projects saved by this build or later load a pset). Recommendation: as built, since the saved values win in any case.

## D-P2E-5 Old script data is copied, old tape is not (P2e)
At migration the script data of the old folders is copied into the shared data where the file name is free (newest folder first, never over an existing file). Tape recordings stay in `old` (they could clash by name and can be large); copy them to `companion\tape` by hand. Nothing in `old` is ever changed or deleted by the program.

## D-P2E-6 Two instances on one script (P2e)
They share the script's data; the later save wins. The status window shows a warning when a script is loaded that another instance runs. No locking of script data (a norns script has none either).

## D-P2F-1 The pset to bring back is the one last USED, loaded or saved (P2f)
The project records the pset last used after the script's start-up (`@pset_used`); a script's own default read at start-up is not a use. Projects of earlier builds: norns' own last used (pset-last.txt) when its file exists and differs from the pset the project had read, else the pset it had read. Alternative (not built): always the highest number, or always what norns has in pset-last.txt without the project's own record. Recommendation: as built, because it is what the owner does by hand (save 2, reopen, 2 is back) and it cannot be fooled by a script's default read.

## D-P2F-2 Window size and place travel with the project (P2f)
The standalone's three window files are kept in the project. A window position that no screen shows now is not used and the window opens on the system's choice (a visible screen), the size is kept (standalone code, unchanged). Not built: a fixed default size for a new instance (a new instance keeps today's default).

## D-P2F-3 The same script in two instances stays allowed, with a visible warning (the owner's decision)
Built: a box on the norns screen for 12 s once the script is up, a log line, the script loads and runs. Two instances share the script's data folder; the later save of a file with the same name wins (as on any norns). Options for LATER, only if the owner needs them (nothing is built):
- A. A named data set per instance (for example "mlre/instance 2"): a script's data folder is chosen by the owner per instance, so two instances never share saves. Needs a folder choice in the instance window and a rule for a project that moves to another computer. Would change where a script finds its psets, so it is the owner's call.
- B. A capped backup of overwritten files: before a file in the shared data is replaced by another instance's write, the old one is copied to `companion\data-backup` (for example 5 versions per file, 200 MB in all, oldest removed first). Safety net without changing how scripts see their data; costs disk and a copy for every save.
- C. A warning only (as built). Recommendation: C now; B if the owner loses a save once; A only if the owner wants two instances of one script with different data on purpose.

## D-P2F-4 The standalone's keys in the plug-in (P2f)
`NORNS_HARDWARE_KEYS=1` for the companion, the standalone's own value. The whole mapping of `lua/core/keyboard.lua` is then active in the norns window: 1 2 3 = K1 K2 K3, enter, keypad enter and space = K3, esc and backspace = K2, Q W / A S / Z X = E1 E2 E3 down and up, in a script the arrows are E2 (up and down) and E3 (left and right), Shift = 5 steps, and 5 6 / T Y / G H / B N turn the four rings of the virtual arc while its window is open and ARC KEYS is on. These keys are not passed on to scripts that read the keyboard themselves (a script that defines keyboard.code or keyboard.char gets the keys as on the standalone) and not while a text entry is open. Alternative: none needed. Question for the owner in the report: does any key now clash with what the owner types into a norns text entry or a script?

## D-P2F-5 Push 2 in the plug-in is designed, not built (P2f)
Staged plan in `design-next.md` section G. Nothing is built; the smallest first step needs an answer from the owner (whether Live passes the Push's MIDI OUT back, and the display question).

## Answers of the owner to the questions of the P2f report (recorded in P2g)
Build 15c6e9b was proved in Ableton: the last used pset (a pset only SAVED, slot 3) came back and the saved values were applied on top; window size and place came back, one saved mostly off-screen came back fully visible; the warning box shows for about 12 s on the second instance, both run, no box after the other instance is closed and the script reloaded; the keys 1 2 3, Q/W, A/S, Z/X, arrows, Enter, Space, Esc, Backspace work, the arc keys work with the virtual arc in mlre, nothing clashes with Live; instances has only norns 01 to norns 04 after many instances.
- **D-P2F-1** (pset rule, the last USED pset wins, old projects fall back to the last pset norns used): accepted.
- **D-P2F-2** (the same script in two instances stays allowed, warning only, option C): accepted. Options A (a named data set per instance) and B (a capped backup of overwritten files) are NOT built and stay as options.
- **D-P2F-3** (the keys follow the standalone exactly): accepted.
- **D-P2F-4** (the standalone's Push 2 mode is only the MIDI MAP preset): confirmed by the owner: there is no pad grid, light or screen code in the standalone.
- **D-P2F-5** (keep the Push notes, nothing built): accepted. Stages 1 to 3 are not started, no MIDI output is declared, no spike is run.

## D-P2G-1 Ctrl+S (and other Live shortcuts) from the norns window: NOT built, a different small solution is proposed (P2g, task 1)
**What was found.** The owner pressed Ctrl+S with the norns window focused: nothing was saved (no "state SAVED by the host" line) and the project reopened with the old state. The norns window is a window of the companion program (`norns-companion.exe`), not a window inside Live (P1 decision R5). The keyboard goes to that program; Live never sees the key. In norns the key S (with Ctrl held too: the keyboard code does not look at Ctrl) is E2 up, so a Ctrl+S in that window also turns E2 by one step. VST3 has no call that lets a plug-in tell the host "save the project" (a plug-in can only mark the project as changed). So the only way is to send the key to Live's own window.
**Options.**
- **A. Forward the key.** The norns window sees Ctrl+S (and Ctrl+Z, Ctrl+Y, ...), finds the host's top-level window (the plug-in passes the process id of the host), brings it to the front (`SetForegroundWindow`) and sends the key with `SendInput`. Problems: it takes the focus from the norns window (the owner has to click it again); Windows only allows a program to take the foreground in some situations (it usually works right after the owner's own key press in a window of ours, not always); if Live shows a dialog or is busy the key goes wrong; keys typed while it runs go to the wrong window; a program that sends keys on its own can upset an antivirus. I cannot test any of it here (no Windows, no Live), so it would be built blind and tried by the owner. Not reliable enough to promise.
- **B. A short hint on the norns screen (recommended).** In the plug-in only, a Ctrl+letter that norns does not use (Ctrl+S, Ctrl+Z, Ctrl+Y, Ctrl+N, Ctrl+O, ...) shows a two-second line on the norns screen: "CTRL+S IS FOR LIVE: CLICK LIVE FIRST". And, if the owner agrees, a Ctrl+letter would no longer turn the knobs (so Ctrl+S does not also move E2). That second part changes a key: only with the owner's yes. No code path to Live, nothing that can go wrong in Live.
- **C. Nothing in code.** One line in the install notes (done in README-zip.txt: "click on Live first").
**Recommendation:** B, with the Ctrl rule as a separate yes/no. **Question for the owner:** B (with or without the Ctrl rule), or A as a trial build that is easy to take out again, or C only?

## D-P2G-2 The preset "push 2": the owner's akt01 mapping, one place for the standalone and every instance (P2g, task 2)
**Built.**
1. The built-in preset PUSH 2 on Windows and Linux is exactly the owner's akt01 mapping (E1 CC15, E2 CC71, E3 CC72 relative, sens 2; K1 CC9, K2 CC102, K3 CC103; the arc encoders CC75-78 relative, gain 14, accel low; ARC KEY CC105 hold; the actions mix 20, tape 21, home 22, params 23, grid 106, arc 24, pin 25, mute 27, detach 26; input, maiden, manual, fullscreen, screenshot none). The macOS preset is the old one, unchanged (the code chooses by `NORNS_PLATFORM`).
2. **One place:** a preset the owner saves from the menu is a file in the standalone's own folder `<home>\midimap-presets\push-2.midimap` (`%USERPROFILE%\Verdandi\midimap-presets`), where the standalone always keeps its presets. Every plug-in instance's home gets a **link** (a junction, like data and tape) named `midimap-presets` that leads to that folder. So the standalone and every instance read and write the same file: nothing is copied, nothing can differ, and nothing in the standalone moved (no change of where or how it stores a mapping). The preset is written through a temporary file and a rename, as every preset.
3. **"push 2" saved by the owner wins over the shipped one** (the shipped one is hidden while his file is there; DELETE brings it back). The shipped preset is only code in the program: a later build never writes to his file.
4. **The menu row SAVE AS PUSH 2** (Windows and Linux): K3 writes the current mapping lines (controls, arc encoders, ARC KEY, actions; no device and no channel lines) over "push 2". An existing one is asked about first (OVERWRITE push 2?), like SAVE AS.
5. **Devices:** choosing "push 2" (shipped or his) sets the top DEVICE row, the ARC KEY device and the grid action's device to the Push: in the plug-in the host feed `Verdandi host`; in the Windows standalone `Ableton Push 2 2` (the name the standalone sees); on Linux and the Mac nothing is set (ANY, as before). Everything else is ANY.
6. **A new plug-in instance starts with it:** an instance with no `midimap.conf` of its own (every new one: the working folder is borrowed and its files are moved aside) selects PUSH 2 and takes the settings of the owner's file (on clash params, arc keys on without ramp, arc drag up/down, arc trail 42, MIDI actions on, global channel 1). A plug-in instance whose label is still push 2 (not changed to CUSTOM) takes the mapping lines of the current preset again when norns restarts, so a restart sees a new "push 2"; its settings and devices stay its own.
**Not built / limits.** An instance that is already open does not notice that the standalone saved a new "push 2": it takes it when the owner chooses PUSH 2 in its menu again, or at the next start. The instance's own `midimap.conf` is not part of the project (it was not before): a mapping changed by hand in one instance is gone at its next start (it is saved from the menu as a preset if it should stay). **Alternatives that were rejected:** (a) a separate shared folder under `companion\shared` read by the plug-in only: the standalone would not see "push 2" saved there unless the standalone changed where it stores presets (the owner asked to stop and describe that before building it); (b) copying the file at each start: two copies can differ.
**Standalone changes (everything, for Windows and Linux; the Mac is unchanged):** `lua/core/midimap_settings.lua`: the content of the built-in PUSH 2 (above); the name "push 2" may be saved and wins over the shipped one; choosing PUSH 2 sets the device rows (Windows only: `Ableton Push 2 2`); the ARC KEY of a built-in preset is read (only the new PUSH 2 has one). `lua/core/menu/midimap.lua`: the row SAVE AS PUSH 2. Nothing else: no file layout, no setting names, no other preset.

## D-P2G-3 Window notes (design only, P2g task 3)
Why the norns window reopened once after X and stayed closed the second time: X ends norns, the plug-in treats that as a crash and restarts once (`kMaxRestarts = 1`), the second X within a minute is not restarted. Details and the wish (the device header's show/hide button shows and hides the norns window, the status window secondary, X = hide) are in `design-next.md` H. Nothing is built; the status window is not touched. **Question:** is "X hides the window, the program goes on" what the owner wants (H2)?

## D-P2G-4 The flaky stand-in test "the kept companion was used again twice" (P2g, task 4)
It failed once on windows and once on linux (in the 3-stereo run) and passed on the single re-run each time. The check counts a log line twice, one per host cycle; the cause is not a plain timing margin that I can see in the code (the cycles are back to back, the keep time is 3 s, the count is of lines since the test began), so I did **not** loosen it. Instead the test now prints the whole log of the test and the count when it fails, so the next failure shows what happened. It is a stand-in test of the plug-in with a fake companion: it says nothing about the real companion or about Live.

## D-P2G-5 Shared and per-instance settings: agreed in principle by the owner (P2g task 5, design only)
Full text in `docs/design-next.md` section I. Summary: shared by all instances and stored once on the computer (MIDI map, enabled mods, clock settings, shared look; real-time, a new companion starts with them); per instance in the project (script, params, pset, claimed grids, audio levels, pin, window size and place, an own look). Look menu top row "SHARED: on / off", on by default; each instance remembers its own colour; a shared change never overwrites an instance with SHARED off. MIDI is per instance already (the track's MIDI From). Old projects use the current shared settings (accepted). No "save as default for new" button for now (an option later: audio levels only, never grids, script or pset). Installing mods in the plug-in (Maiden) stays on the later list. **Nothing is built.**

## D-P2G-6 Project rule: disk and maintenance
The program never builds up large files by itself. Folders it creates automatically stay small and fixed in number (like the pool norns 01 to 04). Only what the owner creates grows (tape, samples, psets), in clearly named folders. No background copies are kept; if backups are ever added they are capped. The owner does not want to monitor or delete old files to keep it working.
**Log check (read-only, from the code; no real session was measured here, so no sizes after a long session):**
- Plug-in log (`%USERPROFILE%\Verdandi\logs\companion-test.log`): capped. Past 2 MB it becomes `.1` (the older `.1` is removed), so at most about 4 MB. One file shared by all instances.
- Companion logs per instance (`norns.log`, `norns-out.log`, `sclang.log`, in the borrowed folder's logs): at each start the previous one becomes `.1` (one generation), so the count is fixed (pool of 4). **Not capped inside one run:** a very long session, or a script that prints a lot, grows that run's file without limit. The standalone launcher keeps `.1 .2 .3` per start, also not capped inside one run.
- `previous-state` is one generation per folder (fixed).
**Built after the owner's yes (P2g):**  every log of the plug-in and the companion moves to `.1` at 5 MB and the older `.1` is replaced. The plug-in log is checked at each write (was 2 MB). `norns.log`, `norns-out.log` (checked every 5 s) and `sclang.log` (checked at each write) in the companion. Files: per instance 3 logs + 3 `.1` = 6, the plug-in log + its `.1` = 2 (shared); with the pool of 4: 26 files. Largest total: 6 x 5 MB = 30 MB per instance, 120 MB for 4, plus 10 MB for the plug-in log: about 130 MB (a little more for what is written between two checks). The two small files `engine-reason.txt` and `engine-diagnosis.txt` are overwritten, never grow. Not covered: the standalone launcher's logs (the standalone, not the plug-in or companion) and everything the owner creates. Test: `plugin/ci/logcap-chain.ps1` (small cap, a script floods stdout and stderr). Override for tests: `VERDANDI_LOG_CAP_BYTES`.

## D-P2G-7 A Windows standalone build with the P2g changes (the owner asked before testing)
**Facts.** The plug-in zip (`Verdandi-Companion-Test-<commit>.zip`) does NOT contain the standalone. The standalone with the P2g changes is built by the same CI run (the workflow windows-m1, called by plugin-p1.yml, artifact `m1-zip`), but that workflow only publishes on `linux-port`, which this project never writes to. So until now it was only a CI artifact (needs a GitHub login, expires).
**Built.** The publish job of the plug-in branch also adds the standalone zip to the release `plugin-test-latest` as `Verdandi-Standalone-P2g-<commit>.zip` (+ `.sha256`; the newest 2 are kept), after checking that the zip holds this branch's `midimap_settings.lua` (the text `push2_own_allowed`) and a `BUILD.txt`. `windows-latest`, the `windows-*` releases, the Linux package and every tag are not touched (`plugin/ci/publish-standalone.sh`). Nothing was pushed to `main` or `linux-port`.
**What the zip is.** 0.10.22 as of `linux-port` 8238eaf, plus everything the `plugin` branch changed in shared source (plug-in code, all of it switched on only inside the plug-in: the environment variable `VERDANDI_COMPANION_ACTIVE` or `_norns.companion_*` functions, `NORNS_PLATFORM` for the Mac), plus the five P2g standalone changes. CI ran the standalone's own 138 checks on it (headless start, ASIO cases, keyboard, MIDI, quit, ...); that is not a proof that nothing differs, only that those checks pass.
**Install.** Unpack into a NEW empty folder (the zip has one folder named `Verdandi`; unpacked over the 0.10.22 folder of the same name it would merge with it). Do NOT run `update-and-run.cmd` of this build: it fetches `windows-latest` (0.10.22, 8238eaf), which is the older build. The owner's files stay in `%USERPROFILE%\Verdandi` (dust, logs, settings, `midimap.conf`, `midimap-presets`), which no build replaces. Back to 0.10.22: close Verdandi, start `Verdandi.exe` of the old folder (keep it; rename it first if the new zip would unpack beside it). The new build writes to the shared home only when the owner acts: choosing PUSH 2 in MIDI MAP changes `midimap.conf` (top DEVICE row, ARC KEY device, grid-action device = Ableton Push 2 2) and SAVE AS PUSH 2 writes `midimap-presets\push-2.midimap`. The old build reads `midimap.conf` as before (those lines are ordinary settings) and ignores a preset file named push 2. Nothing is rewritten when the new build only starts.

## Answers of the owner to the P2g report (recorded in P2h)
Build 48f3d28 proved by the owner in Ableton: a new instance starts with PRESET "push 2", DEVICE "Verdandi host", CHANNEL 1; every mapping (encoders, buttons, F/UI buttons) is right; SAVE AS PUSH 2 writes `push-2.midimap` without `.dev=`/`.ch=` lines and with the saved change (e1.sens=5); a new instance shows sens 5; DELETE removes the file; the presets folder in the instance is a junction to the standalone's folder.
- **D-P2G-1: Ctrl+S, option B decided.** The box "NOT SAVED. CLICK IN LIVE, THEN PRESS CTRL+S" for about 5 seconds, and no knob turns from a letter key while Ctrl is held. Built in P2h (D-P2H-1).
- **The X of the norns window must hide it and not end the program:** a bug, fixed in P2h (D-P2H-2). Window question (D-P2G-3 H2): answered yes by this.
- The standalone comparison waits for a Windows standalone build with the P2g changes (D-P2G-7, publishing in the run of 872ba687).

## D-P2H-1 Ctrl+S in the norns window (built)
In the plug-in's norns only (`VERDANDI_COMPANION_ACTIVE`): Ctrl+S shows a box for 5 seconds (the same box as the same-script warning; the text on three lines of the 128-pixel screen); while Ctrl is held the letter keys Q W A S Z X do not turn the knobs, so the S of Ctrl+S no longer turns E2. Everything else is as before: Ctrl+digit, Ctrl+arrows, the arc letter keys (they already ignored Ctrl). The standalone's keys are not changed (a test proves that Ctrl+S still turns E2 there). Only Ctrl+S shows the box; Ctrl+Z, Ctrl+Y and the others do nothing new. Test: `linux/tests/ctrl_s_test.lua` (plug-in and standalone variants), `plugin/tests/companion_snapshot_test.lua` (the box).

## D-P2H-2 The X of the norns window hides it; the program goes on (built)
**What the log showed:** the X ended the companion (exit code 0); the plug-in started it once more; the second X ended it again and the plug-in does not start it a third time ("Output is silent"). **Cause:** the window's close ended norns (`EVENT_QUIT`), and the plug-in cannot tell that from a crash. **Fix (companion only, `VERDANDI_COMPANION`; the standalone and the Mac are not changed):** the X, SDL's quit that follows the last window's close, and Ctrl+Q / F10 only HIDE the norns window. The program, the audio, MIDI and grids are untouched (the screen is still drawn). **How the window comes back:** the plug-in's own window (the small status window of the plug-in, the one the DAW shows for the device) has a button "Show/hide norns"; the button counts in the shared memory (`plug_show_seq`, protocol version 7) and the companion flips the window at every count; the status window also says "norns window: HIDDEN / shown". The device-header show/hide button of Live is the later wish (`design-next.md` H2): not built, the status window stays secondary as the owner said. The companion's end is only by the plug-in (closing the instance or the project). Test: `plugin/ci/p2h-chain.ps1` (a real companion: two X, the program lives, the window is reported hidden, the plug-in path shows and hides it). **Not proved:** the real X with a real mouse; the button itself and the shared-memory counter (the test uses the same function from a test hook).
**One effect to know:** Ctrl+Q and F10 in the plug-in's norns no longer end it either (they hide the window). **Question:** a taskbar button remains for a hidden window? No: a hidden window has none; the button in the plug-in's window is the way back.

## D-P2H-3 Push encoder feel: investigated, nothing built
See `design-next.md` K. Likely cause: Live gives the MIDI of a block together, the pump ignores the event offsets, so norns' time-based encoder acceleration sees a turn as simultaneous (x6). Proposal: step 1 a measurement in the log, step 2 (after the owner's yes and the numbers) give events their time. The standalone is not changed.

## D-P2H-4 The CONTROLS menu: design only (`design-next.md` J)
The owner's task text was cut off; the proposal is based on today's rows. Nothing built.

## Answers of the owner to the questions of the P2c report (recorded in P2d)
The numbers are those of the P2c report to the owner.
- Q11 (settings kept per project): per-project snapshot, as built. Approved.
- Q13 (one shared audio folder): shared samples, tape per instance. Built in P2d: D-P2D-2.
- Q14 (clean-up of folders): never clean up. The program does not move or delete any folder. The last-used marker (`last-used.txt`) may stay, but nothing acts on it. D-P2C-7 is withdrawn as a proposal: no clean-up is built, none is planned.
- Q15 (held grids in the other instance's list): keep them hidden, no change. D-P2C-5 option A stays.

## Older questions with their earlier wording (P2b / P2c), still open
The P2c wording of these used the same numbers for other questions; to keep them apart they are listed here without a number.
- Real grids in SYSTEM > DEVICES > GRID with their serial numbers: the 256 on COM4 and the 128 on COM6 were seen working in Ableton (the owner's report of c1cab8f). Another grid whose serial does not look like a monome's would need a one-line change: tell me its serial.
- Should the standalone also learn about the claims of plug-in instances? Today only Windows keeps them apart (the first to open the COM port wins). (A) leave it, (B) the standalone also takes the claim and can say "held by the Verdandi plug-in, instance 2" (a change in the standalone's grid code: needs the owner's yes). Recommendation: A.
- Clearing a grid slot releases the grid and darkens its lights at once (built P2c, proved by the owner in Ableton). Option B (keep it until the instance ends) was not chosen.
- Parameter values changed but not saved as a pset: in P2c they were NOT in the project. Built in P2d (D-P2D-1), approved by the owner.

## Open question Q10 (P2a fix round)
- Q10: Do mods you use send OSC to anything else than port 57120 of sclang (for example to matron's 10111 or another sclang port)? The redirect covers 57120 only.

## Open question Q9 (P2a)
- Q9: Does any script of yours run `git` itself inside the plug-in (not through maiden or the standalone's installer)? If yes, the runtime gets MinGit back (+94 MB, +375 files, a longer first scan).

## Open question Q8 (fix round 3)
- Q8: With a stopped host no MIDI clock comes, so norns shows its last tempo (120 after a first start) until the host plays; this is what a hardware norns does with a DAW. Should the plug-in also send clock ticks while stopped (so that scripts keep running at the host's tempo and norns shows the host tempo), or is following the transport as it is right?

## Open questions for the owner (P1)
- Q1: Is the delay of one prime (about 40 ms at 48 kHz for a 512 block) acceptable, or should the plug-in prefer a smaller prime and risk dropouts on this PC?
- Q2: Should the engine's own delay (Verdandi's blocks, shown in the window) be added to the reported latency so that playing a note and hearing it line up exactly in a recording?
- Q3: Should notes during the start-up minute be played when ready instead of dropped?
- Q4: The companion shows its own norns window (as the standalone does). Is a separate window per instance what you want, or should it be hidden until the plug-in's "Show" button?
- Q5: One shared dust (junctions) or a separate dust per instance?
- Q6 (fix round 1): The companion is kept 30 s after the host deactivates the plug-in (D-P1-9). Shorter, longer, or never kept?
- Q7 (fix round 2): Packs a script installs into the standalone's extensions are not visible to the plug-in (D-P1-13). Is that acceptable, or should the plug-in also read the standalone's extensions when they exist (risk: the same class twice, sclang stops)?


## D-P2H-5 (owner's P2h answers, measurement built)
- The owner accepted that Ctrl+Q and F10 only hide the window in the plug-in's norns.
- The owner approved the Push measurement (Task 3, step 1): built, log only, plug-in only (`audio_backend_pump.c`, companion-only file; the standalone is untouched). Every 5 s with controller messages it writes one "push-measure" line to norns.log: messages, host blocks, blocks that held two or more, most in one block, block size range, widest spread inside one block. **Step 2 (the fix) is NOT built; it waits until the owner has seen the numbers.**
- Task 4 redone as a full design in design-next.md section J (screens, table, answers). Nothing built; the owner decides row by row. Open for the owner: WATCH drop?, MIDI ACTIONS drop?, name UI BUTTONS?, presets holding the settings (J6) yes/no, DELETE loads shipped (J5), add ARC KEYS ACCEL row, help line style (J9).


## D-P2I (phase P2i)
- **D-P2I-1 Push encoder timing (built, plug-in only).** The owner's measurement (60 controller messages in 57 blocks, at most 2 in a block, widest spread 80 frames = 1.7 ms, 128-frame blocks) and the standalone comparison (the same mapping is smooth with "(ALL PORTS)") put the jumpiness in the plug-in's delivery. Built (owner said yes to step 2): every controller (0xB0) of the host feed gets its time in the host's block timeline (frames of all blocks so far + its sample offset, anchored to the clock by the latest block, a small fixed delay of 3 ms) and the port releases it then (`vmidi_port_push_in`). Notes, program change, pitch bend: unchanged, at once. `VERDANDI_HOST_CC_PACE_US=0` switches it off (the P2h behaviour). The standalone is untouched (companion-only files). The log has `push-measure` (as before) and a new `push-pace` line with before/after gaps. Options considered: (a) timestamps all the way into Lua (the same, a bigger change in shared code: no), (b) switch the acceleration off for the host device (changes the feel the owner asked to match: no), (c) as built. Recommendation: (c), judged by the owner side by side with the standalone.
- **D-P2I-2 PUSH 2 device in the Windows standalone (built).** The preset no longer stores "Ableton Push 2 2" (Windows numbers the ports differently depending on what runs). It stores the Push's "(ALL PORTS)" entry ("Ableton Push 2") if a Push 2 is among the devices when the preset is chosen, else ANY, for the DEVICE row, the ARC KEY and the grid action. Linux, the Mac and the plug-in unchanged. Known limit: the choice is made when the preset is chosen; a Push plugged in later needs PUSH 2 chosen again (or the device row set by hand).
- **D-P2I-3 CONTROLS menu (design only).** Decided by the owner: the window-button group is named UI BUTTONS; DELETE says what it does and loads the shipped mapping at once. Everything else stays open until the owner has seen mock-up images made from section J (WATCH, MIDI ACTIONS, presets holding the settings rows, ARC KEYS ACCEL, help-line style). Nothing built.
- **D-P2I-4 Notes** (installer idea, shared mods list as the first real case, status window not scrollable, softcut stems later): design-next.md section L.


## D-P2J (phase P2j)
- **D-P2J-1 Slow Push turns.** Trace added (`VERDANDI_PUSH_TRACE=1`). Cause inferred: the host sends a parameter change only when a value changes, and a relative encoder repeats the value 1. Experiment built, on by default: the plug-in sets the hidden parameter back to 0 after reading it (`VERDANDI_CC_RESET=0` off). Recommendation if Live ignores it: use the Push's real port as DEVICE, or map the encoder as a different CC pattern (relative sign-magnitude with alternating values) in the Push preset. Not proved in a real host.
- **D-P2J-2 CONTROLS menu built as decided by the owner** (design-next.md section J). An old `actions=0` is ignored on Windows and Linux (the UI buttons are always active). The Mac keeps the old page.
- **D-P2J-3 Right-click menu.** Two rows plus the rows with no other way in (Show the page buttons; Linux: file dialog tick, sink monitor and single-application inputs). Ext folders is reachable by SYSTEM > FILES, so it is removed. Ctrl+Shift+G (GIF) stays as a key.
- **D-P2J-4 FULLSCREEN** detaches by itself and attaches again on the second press.


## D-P2K (phase P2k)
- **D-P2K-1 Direct MIDI ports in the plug-in (built).** Options: (a) only the host feed (what failed), (b) open every system port (grabs Live's ports), (c) open only ports a mapping names. Chose (c). "Verdandi host" stays the default. Recommendation: the owner turns Track off in Live for the Push user port and picks it as DEVICE.
- **D-P2K-2 CC reset experiment off by default** (`VERDANDI_CC_RESET=1` on). It had no effect.
- **D-P2K-3 F11 attached** goes through the FULLSCREEN control's code.
- **D-P2K-4 Restart restores the look** with restart-only snapshot entries that are never written into a project.
- **D-P2K-5 Probe scripts not adapted** (cannot run here; not on the plugin branch's CI).


## D-P2L (phase P2l)
- **D-P2L-1 midimap.conf and box.conf belong to the project.** Options: (a) restart-only (P2k; lost on a reopen), (b) normal snapshot entries (chosen), (c) a default look/device for all new instances (design H, later). The screen window's place stays restart-only. A saved port that is missing at load goes back to "Verdandi host", logged and shown on the MIDI MAP page; not written to the file by the check.
- **D-P2L-2 ANY opens every port in the plug-in** (as the standalone); ANY OPEN removed. Recommendation: use single ports for the Push; use midi_ignore for ports that are not wanted; with ANY a real MIDI clock also reaches norns (midi clock in = all).
- **D-P2L-3 The box look is told to the window again 5 s after the start** (the reason for the lost style after a restart is not proved; the log line shows what the file said).


## D-P2M (phase P2m)
- **D-P2M-1 Telling the host the project changed.** Options: (a) IComponentHandler2::setDirty only (clean, but a host may ignore it), (b) a hidden parameter edit (works in most hosts, may add an undo step), (c) both (chosen, VERDANDI_DIRTY=set|param|both). Recommendation: keep (c) until the owner has seen what Live does; then drop the one that is not needed.
- **D-P2M-2 A saved port that is missing keeps its name** (as seen in P2l) and the mapping listens to Verdandi host meanwhile; the P2l rewrite to "Verdandi host" is withdrawn.
- **D-P2M-3 A new instance starts on the Push's second port** (open port first, else the highest number, checked after 8 s); no Push: Verdandi host and the note.


## D-P2N (phase P2n)
- **D-P2N-1 One instance owns the Push (PLAN, waiting for the owner's yes).** Options: (a) the hybrid: Live's host feed decides the owner by claims (notes), the direct port gives the smooth values to the owner only (recommended; `docs/plan-push-owner.md`), (b) a manual hand-over (a button): rejected for now, on the later list, (c) host feed only: loses slow turns. Not built.
- **D-P2N-2 New plug-in windows open at the smallest window size (496 x 331 points)**, plug-in only; saved instances keep their size.


## D-P2O (phase P2o)
- **D-P2N-1 answered: YES, with changes** (name "active instance", no new rows or settings, the claim comes from the Push port's route; "From Push" tracks never claim). Built.
- **D-P2O-1 What claims.** Any note on/off or controller (0..127) that Live hands to an instance whose companion reads a Push port. Options: (a) only messages the MIDI MAP maps (needs the map in C++; a MIDI effect in front could break it), (b) any note or controller (chosen: simpler, same effect for the Push; a keyboard on the same track would claim too). Recommendation: (b).
- **D-P2O-2 Gating rule.** Nobody is gated until the first confirmed claim; a single instance is never held; gating ends when the active instance goes away or stops reading a Push port. No setting.
- **D-P2O-3 Confirm 20 ms (twice the host block if longer, max 120 ms), hold 80 ms.** Options: no confirm (a flapping Push with two armed tracks), or a longer confirm (slower handover). The confirm lets tracks that are armed together claim the same message first.
- **D-P2O-4 Not built:** a shared-memory fallback for hosts that run plug-ins in separate programs (Live does not), any setting (hold time, off switch), a hand-over button (later list).


## D-P2P (phase P2p)
- **D-P2P-1 The ping-pong rule.** Options: (a) a longer confirm time only (does not help: the claims of the two instances come in the same cycle with different values); (b) per-message grouping by the message's value (breaks with changing values, the cause of the fault); (c) time-based: "still receiving claims" 150 ms, hold-off 300 ms, group by time, lowest number wins. Chosen (c). Controller messages of a higher instance never take the Push from an instance that still receives claims; touch notes remain the way to take it over; a lower number may win at any time (decided: the lowest-number rule is stronger than the hold-off). Cost: a controller-only claim within 300 ms after a handover waits for the hold-off. Values are constants in `push_active.h`, no setting.
- **D-P2P-2 Instance numbers.** Options: keep the process counter (the owner finds it confusing); number per project saved in the state; per host. Chosen: lowest free number among the live instances of the process, saved in the state (chunk VRDN). A copy gets the lowest free number; an old project numbers by load order; a number change after the companion started restarts the companion once (ports and window names carry the number). Instance id and state folders unchanged.
- **D-P2P-3 Not built (asked, answered in `docs/phase-p2p.md`):** an UPDATE row, any update path, merging a newer norns. Recommendation: a release-notice row (small) first, a norns upgrade only as a planned project with its own gate.
- **D-P2P-4 No new settings or menu rows.** Ideas that would need one (not added): a switch for the hold-off, a switch that turns the active-instance rule off.

## D-P2Q (phase P2q)
- **D-P2Q-1 Touch notes of a higher instance.** Same busy rule as controllers (150 ms), plus a co-armed memory (2 s, 60 ms wait). Options: a longer wait for every higher-over-lower takeover (35 ms: one handover in every case, a slower switch for everybody); not chosen, the owner asked that switching stays at about 21 ms. The one remaining double handover is documented in `phase-p2q.md`.
- **D-P2Q-2 Plans (for decision):** B1 on/off per MIDI device: one row per device, off wins over a DEVICE row, per-user file `midi_devices.conf`, one-time migration of `midi_ignore`, ANY stays. B2 MIDI output: a VST3 event output bus plus a companion-to-plug-in MIDI ring; first a half-day spike in Live. Details and open questions in `docs/design-midi-devices.md`.
- **D-P2Q-3 (owner decision):** Part A keeps the 21 ms wait; no change to 35 ms. Part B plan checked against the owner's mock-up: see "Comparison with the mock-up" in `docs/design-midi-devices.md`.

## D-P2R (phase P2r)
- **D-P2R-1 One switch per device, rows stay per port.** The existing page lists one row per port of a device; changing that would move scripts' vports. The switch is per device (all ports together; base name without number, so two devices of one name share it).
- **D-P2R-2 E3 switches once per turn** (ticks within 0.35 s of the last tick are ignored), not per tick: a turn of the knob is several ticks and each switch closes or opens ports.
- **D-P2R-3 Migration keeps the old rule for what it took over** (`off*=` = "name contains", as midi_ignore); the page writes exact `off=` lines. Switching a device on removes the line that caught it and writes exact lines for the other devices it caught.
- **D-P2R-4 The user folder is `VERDANDI_HOME`, else `%USERPROFILE%\Verdandi`** (an instance's HOME is its own working folder).
- **D-P2R-5 `(OFF)` in upper case** on the MIDI MAP row (that page's tags are upper case). `windows/README.md` and old phase notes still mention `midi_ignore` (history); the MIDI ROUTES page help now points to the DEVICES page.

## D-LOG-1 The plug-in's log keeps earlier sessions and writes fewer heartbeats (owner's request after the voice-outputs test, build after 09da59b)
- **Why:** the owner saw Restarts 1 / Underruns 1 / Dropped blocks 700 once in a session; by the time the log was looked at, the lines of that moment were gone. The cause is therefore not known and nothing was built for the counters themselves.
- **Built:** (1) at the first line of every host session the old `companion-test.log` becomes `.previous` (the ones before: `.previous2`, `.previous3`, nothing older). (2) A file is cut at 2 MB (was 5 MB); with the main file and its `.1` that makes at most five files, about 10 MB. (3) The "heartbeat" line, which was written every 2 s (about 4,500 lines a day), is written when play/stop, the tempo or the range of block sizes changes, and once in five minutes otherwise (so the log still shows how long a session lived).
- **What it does not touch:** the log file is the only place these lines go (the log thread writes the file; nothing is sent to norns, Maiden or the companion: the shared memory has no text field from the plug-in to the companion). The counters, the window and every number the heartbeat code keeps (min/max block seen) are updated as before: only the push of the line into the log ring is conditional.
- **Not changed:** the companion's own `norns.log` of an instance is still replaced at each start of that instance (one generation, `norns.1.log`); it is the file where the engine's own last words are. The owner decides whether it too should keep more generations (it grows the number of files).
- Test: `plugin/tests/log_policy_test.cc` (gate, three generations), `test_host.cpp` (an old log is found as `.previous`, the heartbeat lines are a small part of the log).

## D-LMAP-1 LIVE MAP, first build (owner's request; docs: plugin/docs/phase-livemap.md)
- **SINGLE plug-in only.** `kLiveMap = COMPANION_SINGLE != 0`; the two older plug-ins keep their parameter list. The Lua side exists only when `_norns.companion_lmap_cap()` is true.
- **A removed param retires its slot; nothing is reused silently.** The slot stays empty ("Slot nnn") until the owner frees it. Reason: automation in Live is bound to the slot, not to the param; reusing a slot would make old automation drive another param. Cost: 128 slots can be used up; "free retired" gives them back.
- **Missing params are kept, not deleted** (a map saved with a script's params, opened without the script).
- **Touches are manual** (SEND TOUCHES) and **refused while the host reports recording**: a touch is an edit and would be written into the automation. The recording flag is the transport's (`ProcessContext::kRecording`); whether Live sets it for automation arming is not verified.
- **norns wins on load.** The project's saved slot values are only the starting values of the controller; norns' values are pushed to Live at start and twice after.
- **norns -> Live values use the processor's output parameter changes** (audio thread, no allocation). Not verified in Live. Fallback if it does not work: the controller calls performEdit from its timer on the main thread (needs a new build).
- **Map in the plug-in state (chunk "VLMP"), not in psets.** A pset keeps storing param values only.
- **The map's `on` switch is part of the map** (saved per project). Off: nothing is followed in either direction; adding is blocked.
- **Known, not fixed:** the instance number is not unique across different Verdandi plug-in kinds in one set; do not mix plug-in kinds in one set.

## D-LMAP-2 LIVE MAP, script params (owner's request after d37e7cc)
- **Scope string, not a new format.** A slot line keeps `s n M scope id name t`; scope is `sys` for norns' own params (the ones in the fixed list) and `norns.state.shortname` for a script's. Two scripts with the same short name in different folders would share slots; accepted (norns itself keys data folders by the name).
- **Tree = the script's own params after norns' own.** The end of norns' own params is `params.count` right after `audio.add_params()` / `clock.add_params()` in `Script.clear` (gated). Mods that add params later are treated as script params.
- **Unsupported types are shown, dimmed, with the reason in the guide line,** not hidden: a script author's option or trigger is then visible as "not offered yet" (options and triggers wait for a separate probe).
- **Names are never recomputed** after the first naming; a renamed slot keeps its name when the script comes back or the slot is remapped. A removed param's slot is retired as before (the name is gone with it).
- **Missing slots can be removed by hand** (SLOTS view, K3) but never automatically.
- **Ready mark follows the script.** The plug-in is told "norns has loaded" 5 s after the script's start-up is done (10 s after norns' start when no script finishes), so the host's own restored values are held back until the script's params exist.
- **Binary toggle in Live is a continuous slider** with norns values 0/1 (>= 0.5 is on). A per-slot step count would need Live to re-read parameter info; not verified.
- **Test parameters hidden, not removed.** kIsHidden without kCanAutomate in the SINGLE plug-in only. They stay in the host's list (hidden), because the window's test buttons and the saved state use host parameters; Live is not known to list hidden parameters (it did not list the MIDI controllers or the state revision). If Live still lists them, the next step is to move the test buttons to a controller-to-processor message and drop the parameters.
- **Map text limit:** a slot that would make the text longer than 15,000 bytes (the plug-in keeps 16,383) is not added ("map text is full").

## D-MIDIPROBE-1: MIDI output per channel (owner's decisions after the discussion; probe first)
- Run the probe first (three plug-ins, `plugin/probe/midi/NOTES.md`): yes.
- If Live lists several outputs: 16 outputs, one per MIDI channel, named "MIDI ch 1".."MIDI ch 16" if Live shows names. "All MIDI on one output" stays the default; "split by channel" is a per-project setting saved in the plug-in state, shown as a row next to the "Verdandi host" row in norns.
- If the probe fails: real loopMIDI ports (Windows first), see `plugin/docs/design-midi-ports.md` ("Splitting by channel with ports"). The Max for Live channel filter is not wanted for now.
- Nothing of the real feature is built.

## D-MIDIPORTS-1: MIDI ports, step 1 (owner's decisions; built)
- One port first; a channel -> port page is not wanted now. Max for Live check skipped. The script writes through its own device slot (DEVICES > MIDI). "Verdandi host" and "all MIDI on one output" stay as they are.
- All Windows output ports are listed, off until switched on; the choice is per project (instance file in the snapshot), not global. Design changes: `phase-midi-ports.md`.

## D-MIDIPANIC-1: the MIDI panic button in Live (owner asked to be told whether it costs a LIVE MAP slot)
Chosen: a separate fixed host parameter "MIDI panic" (id 104, after the 128 slots; not in the map, not saved). All 128 slots stay free. Alternative (one of the slots) rejected. Protocol 14 to 15 for the counter. Row in DEVICES > MIDI for the keys.

## D-MIDIPANIC-2: where the panic lives, how the host parameter is made visible (owner's decisions, round 3)
Panic is a system param MIDI PANIC (PARAMS, under CLOCK), not a row of DEVICES > MIDI. The host parameter stays separate from the 128 slots; it is made visible by a touch (begin, 1, 0, end) when norns fires the panic and in every LIVE MAP touch pass. Cost: none of the 128 slots; one open question: with all 128 slots mapped, Live's cap of 128 configured sliders could leave one out (not seen). Protocol 15 to 16 for the counter `comp_panic_seq`.
## D-PUSHROWS-1 (open, asked in the report): output rows for the Push's own ports
Option A (recommended): do not list output rows for ports whose name contains "Push" (Live needs them; the Push connects through Live's route). Option B: keep them with the WARNING in the log. Option C: keep them, off, with a word in the row. Not built; waiting for the owner.

## D-PUSHPAGE-1 (DECIDED by the owner, built in fix round 5): the Push on SYSTEM > DEVICES > MIDI
- Option 1 chosen. A port a MIDI MAP mapping names (by name, not ANY) shows `map` in the on/off spot; E3 on it does nothing but show "NAMED BY MIDI MAP (DEVICE)" for 3 s. In the plug-in a stray `off=` line for such a port in midi_devices.conf is ignored, with a log line; the standalone is unchanged (it still obeys the file). The port can still be chosen in any slot and scripts use it like any other port. Output rows keep their own per-instance switch. Reason (owner): the Push cannot be switched off by accident; it is turned off by changing the DEVICE row in MIDI MAP.
- The built-in PUSH 2 preset chosen by hand: in the plug-in it goes to the Push's direct user port when the system has one, else to Verdandi host.
- Held by the owner: the analysis of why the Live (Verdandi host) route feels less smooth than the direct port.

## D-TWINS-1 (DECIDED by the owner): the Windows engine of twins is built on the owner's PC (option C)
- The script twins has no licence (no LICENSE file in its repository; the README credits parts of others' code under GPL-3.0 and MIT, which does not license the rest). Without a licence nothing compiled from it may be redistributed. So: **no compiled twins engine in any zip, release, CI artifact, public cache or this repository.**
- The engine (`Twins.scx`) is built on the user's PC from the script's own source (`lib/plugin`), with a compiler fetched once (MSYS2 UCRT64 g++, pinned by version and sha256, downloaded to a temp folder that is deleted after the build). The build is triggered by a change of the engine source (manifest hash), runs in a low-priority background process, and is locked to one build per machine.
- CI builds and tests the same recipe (`plugin-twins-recipe`), then throws the result away (the workflow uploads nothing).
- The same pack path (`extensions\TwinsEngine`, manifest, PACK-ID) can later be filled from a shipped build if the author grants a licence. The author has not been contacted.
- Proven in CI on a clean Windows machine: build about 35 s, real scsynth runs the UGens, 181 `/twst` replies, `twpeaks`, no crash.

## D-TWINS-2 (DECIDED by the owner): the installer of twins runs unchanged inside a wrapper (option E)
- `lib/installer.lua` of twins is loaded unchanged; Verdandi answers only three Windows-specific command patterns (the `od` architecture probe, the `cmp` installed-check, the install block). twins' screens and update flow stay real. An installer that is not recognised gives a clear on-screen message and a log line, never a vague failure. twins' files are never edited (CI checks `git status` of the twins folder).

## D-TWINS-4: the OSC reply port of the plug-in
- `CroneEngine` replaces the hard-coded `127.0.0.1:10111` reply address of an engine by that instance's matron port, only when `VERDANDI_PORT_REMOTE` is set and not 10111. The standalone and Linux are unchanged.

## D-TWINS-5: the twins build worker survives the twins screen's Install (owner's find on build 8566757)
- Cause (found in code): every shell command of norns runs in a job object that kills everything in it when the command ends (`sidecar_shell_win.cpp`). The twins screen starts the tool through such a command. The tool starts the build worker with `CREATE_BREAKAWAY_FROM_JOB`, but the job did not allow breakaway, so the start fell back to running inside the job, and the worker was killed with it before its first log line. The normal load path (launcher/companion) has no such job, so it always worked.
- Fix: the sidecar's job allows breakaway (`sidecar_job.h`, one place for the flags). Only a program that asks for it can leave; nothing else asks. The tool logs a line when breakaway is refused. The twins screen says "Engine Build Did Not Start" after 20 s without a report (it waited up to 15 minutes before).
- Shared by the standalone (same sidecar): only the build start changes; macOS and Linux have other files.
- CI: `windows/twins/ci/jobrun.c` runs the tool inside a job with the sidecar's flags and closes the job when the command ends; the worker must still run. A control with the old flags shows the old failure (reported, not required).

## D-TWINS-6: "Try again" after a failed copy retries the copy
- `lua/core/twins_shim.lua`: after a failure of kind `copy` the install block runs `sync` (put the files in), not `start` (a new build). Every other failure still runs `start`. Test: `linux/tests/twins_shim_test.lua`.

## D-TWINS-7: a file in use at the copy is "built, restart needed", not a failure
- A running scsynth has the old `Twins.scx` loaded and Windows does not let it be replaced or deleted. The engine is built and saved; only the placing is pending. `sync` now answers exit 12 with status `built-restart` ("the engine is built; restart"), the class file is NOT put in next to the old engine file (no mismatching pair), and the next start (before sclang) puts both in. A real failure (read-only folder and the like) stays `failed (copy)`.
- `tw_pair_remove` no longer logs "was taken away" when a file could not be removed; it says what is left and why the old engine is not used (the class file is gone).
- Tests: `linux/tests/twins_engine_test.sh` (a test hook makes the file "in use" on Linux; never in the Windows program) and the recipe workflow (a real loaded DLL on a clean Windows machine).
- Diagnosis only: when the plug-in ends a companion by force it now logs the companion's and the host's process ids (`plugin/src/link.cpp`, Windows only, nothing else changed). The leftover helper programs are not changed.
