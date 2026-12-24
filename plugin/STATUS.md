# Plug-in project status

Branch `plugin` (from the tag `safe-before-plugin`). Separate from the standalone.

## Stage P0: done, passed in Ableton Live 12.4.17
Install/scan, six mono and three stereo variants, tempo/transport, MIDI, state save/restore, two instances with separate ids, freeze (OFFLINE), uninstall.

## Stage P1: Verdandi runs inside the plug-in (stereo main out, MIDI in, host clock)
Code written and pushed (branch `plugin`); what the CI proves is listed below. NOT yet tried in Ableton.

Done in code:
- plug-in: starts `norns-companion.exe` when audio is activated (not at scan), stops it on deactivation, one per instance, restarts once after a crash, then shows FAILED with the reason and outputs silence (`plugin/src/link.*`, `launch.*`);
  shared memory protocol `plugin/ipc/companion_ipc.h` (descriptors, MIDI ring, audio FIFO, heartbeat, status); offline (Freeze, bounce): silence and the warning "real-time only ..."; latency reported; test tones a switch (off by default); state v2 (a placeholder chunk for Verdandi's own state).
- norns side (only with `VERDANDI_COMPANION`): pump backend in place of the sound card, host clock source (`clock_host.cc`), host MIDI device "Verdandi host", no grid / Push 2 / MIDI hardware / SHARE, own home and ports, sclang started by the companion.
- standalone code: shared files changed only so that nothing differs unless the companion's environment variables or flag are set (`clock.cc/.h`, `args.cc`, `osc.cc`, `OscInterface.cpp`, `Crone.sc`, `audio_win.c`, `midi_win.cc`, `stubs_win.cc`, `weaver.cc`, `main.cpp`, one CMake option that is OFF by default).

Checked here (Linux): plug-in against a stand-in companion (406 checks: audio path, start at activation, failures, crash and one restart, offline, tones, state v1 to v2, two instances, 0 allocations in process()); the pump backend and the clock source against the real code with fake input (pump_test, clock_host_test); Windows cross-compile check of every changed norns file with and without the flag.

Checked on the CI (run 49567674817, commit 74282ea, all jobs green, incl. the standalone workflow called on this branch): plug-in/companion/Linux builds, VST3 validator, install/uninstall test, and a full chain with the real `norns-companion.exe` (headless, 150 s): ready after 0.1 s of the plug-in's wait, RUNNING, no companion end or restart, standalone running at the same time, no program of the runtime left after stop. Release `plugin-test-latest` holds `Verdandi-Companion-Test-74282ea.zip` (also `-latest.zip`).
Bugs found by the CI on the way: the CRT keeps its own copy of the environment (ports not seen), matron's option parser saw `--companion`, missing `<home>\norns` junction, STARTING overwriting READY (race), the sound-card watchdog restarting the pump. All fixed.
Seen in the CI log, not yet explained: a warning that the "card" delivers about 43395 Hz instead of 48000 (the CI test host feeds blocks without real-time pacing; to check in Ableton).

Not testable here: everything in Ableton Live; a real norns-companion.exe on Windows beyond the CI smoke run (headless, 150 s, no sound content check).

## P1 fix round 1 (after the owner's first Ableton test of 8f9a05b: the sound engine did not start)
Diagnosis and reasons: `docs/phase-p1-fix1.md`. Built in: engine state in the shared memory and in the window ("norns up, sound engine starting / failed" with the reason), sclang's output captured through a pipe with stage lines, snapshots at 20/45/90 s
(`engine-diagnosis.txt`) and the reason in plain words (`engine-reason.txt`, shown on the norns screen), time stamps in `norns.log`, `<home>\logs` junction, the companion kept for 30 s over host activate/deactivate cycles, early stop while starting, junctions without cmd.exe,
no "card rate" warning for the pump, `README.txt` text about the Windows Firewall.
CI (run 49657592214, `assemble` green): the companion ran next to a standalone in its REAL home with populated folders; the engine came up after 3.0 s, scsynth.exe of the companion's folder ran, sclang.log had the "Norns startup" block, a test script (PolyPerc) received MIDI notes through the plug-in and the main output had sound, the junctions were made.
NOT found: the cause on the owner's computer. The CI engine starts fine even with a populated home, so the empty `sclang.log` there is still unexplained (a blocked or very slow sclang before its first line is the best fit, not proven). The next log from the owner will contain the snapshot that tells (CPU, disk, threads, ports, last lines).
Not testable here: Ableton, the firewall question of a first start, an antivirus scanning a fresh install.

## P1 fix round 2 (after the owner's test of 375f05a: "Class 'MiPlaits' not found", the engine never started)
Diagnosis: `docs/phase-p1-fix2.md`. The companion had NO seeding of the SuperCollider extensions (the standalone's launcher copies `extensions-seed` at every start); it only linked to the standalone's folders when they existed, and a stale empty real folder kept even that link from being made.
CI had hidden it: the standalone ran first in the real home and populated the folders the companion linked to. The unexplained empty `sclang.log` of round 1 is most probably the same failure (sclang stops at the class error and the output was not captured then).
Built in: the companion installs the packs itself into one shared folder per user (`Verdandi\companion\shared`), same rules as the launcher (`pack_refresh.h`, `plugin_heal.h`), before sclang starts; links repaired at every start; `dust-seed` for a PC without a standalone;
a missing class (or a class-init error) with no norns start-up 6 s later fails the engine in seconds, naming the class (window, norns screen, `engine-reason.txt`), and matron stops waiting; a companion-only check class prints "companion check: MiPlaits class found" in sclang.log.
CI: the full chain runs three times: FRESH profile (empty `VERDANDI_HOME`, no standalone anywhere, real home checked clean), MISSING (extensions not installed + a class that needs MiPlaits: must fail within 60 s and name MiPlaits), POPULATED (standalone running in the real home, the companion's home in the stale state).
The `companion` job also replays the owner's sclang log through the failure detection (`plugin/tests/sclang-missing-class.log`). Decisions: D-P1-13, D-P1-14; question Q7.
Not testable here: Ableton, a real PC without Verdandi (the CI fresh profile is the closest), the firewall, an antivirus.

## P1 fix round 3 (after the owner's test of 21d5402: sound, scripts, two instances work; the clock and host MIDI do not reach norns)
Diagnosis: `docs/phase-p1-fix3.md`. Clock: the HOST source was replaced by the params' source at script start and nothing made MIDI clock; now real MIDI clock (24 ppq, start/continue/stop/song position) from the host's transport goes to "Verdandi host", source "midi" by default (D-P1-15). Host MIDI: cause not proven (two real defects found and fixed, D-P1-16); every hop is counted and logged now, and a built-in test script "verdandi plug-in test" shows notes, pressure, controllers and the clock on the norns screen. Pressure streams are merged and kept out of the lists; keys above 127 are dropped, data bytes masked. Trouble (underruns, dropped blocks, restarts) is logged with the likely reason. Offline setups (freeze of another track, export) hold the companion instead of restarting it (D-P1-17). First-start message and a Defender tip.
Design notes (no code): `docs/design-next.md` (A norns screen in the editor, B grids/arcs per instance and Push 2 hub, C audio input, D mods and packs).
Tested here: clock generator (310k checks), pump (clock and MIDI hand-over), stand-in host incl. freeze/export/fast render. CI: real companion on the runner (see the run). NOT testable here: Ableton, a Push 2, a real freeze/export in Live, Windows Defender.

## P2a (after the owner's test of cdf9362: clock, MIDI, freeze/export and two instances work; the virtual grid could not be chosen)
Diagnosis and design: `docs/phase-p2a.md`. The virtual grid/arc of an instance are real devices now (the serial hook for the pipes was only set by the monitor the companion keeps off), kept in a per-instance table (`comp_devices.c`, the place real grids plug into in P2b, with a claim check hook), windows titled "Verdandi plug-in N · grid/arc/keys", device state in the plug-in window and log (CIPC version 4). The built-in test script has a GRID / ARC page. The OFFLINE text ends with the pass, "MIDI dropped" is split into two counters, MinGit is left out of the runtime (D-P2A-2). Decisions D-P2A-1..3, question Q9.
Tested here: devices table (21 checks), clock generator and pump, stand-in host (442 checks). CI: real companion in the new mode `grid` (self-test of the script: click to script, LED to window, slot choice, sizes, arc, pictures). NOT testable here: Ableton, a human click in the window, real grids and arcs (P2b), Defender timing.

## P2a fix round (after the owner's test of b9c6e13: grid and arc work; sidvagn is silent)
Diagnosis: `docs/phase-p2a-fix.md`. Cause (about 95 %): nb voices send OSC to sclang at port 57120, the companion's sclang listens at another port, so `/nb_plyprc/init` never arrived. Fixed in `osc.cc` (companion only, `VERDANDI_OSC_REMAP=0` switches it off), with logging of OSC to sclang, grid keys at their handler and nb voice notes (norns.log), the CLOCK page's "no clock coming in" fault (port without backend clock) and the scsynth.exe tip in README.txt.
Tests: tick age (7 checks), nb log wrapper (Lua), CI on the real companion: `mods-repro` (the failure on purpose, redirect off) and `mods` (sidvagn + nb_plyprc from GitHub at pinned commits, key 8,6 makes sound), fresh mode switches the clock source internal -> midi. NOT testable here: Ableton, a human clicking in Live, other mods.

## P2b (real monome grids and arcs per instance; the owner has a 128 on COM6 and a 256 on COM4)
Approach and hands-on checks: `docs/phase-p2b.md`. Decisions D-P2B-1..7, questions Q11-Q14. Push 2 design notes (no code): `docs/design-next.md` B3.
Built: an instance opens a real grid or arc only when one of its four grid or arc slots names it (SYSTEM > DEVICES, or the project's record); one device, one instance (a named Windows object per serial, freed with the process); a second instance, a program that holds the port, an unplugged device each give a plain message (norns.log, the DEVICES page mark, the plug-in window) and the instance keeps its virtual grid; release when the slot is cleared, when the companion stops (instance deleted, keep-alive of 30 s over, the program ends); the choice is kept in the project (state chunk, protocol 5), not in the home that is named by the order of the instances; window lines "Real grid: ..." / "Real arc: ...".
The standalone code path is unchanged (three accessors in `grid_win.cc` under `VERDANDI_COMPANION`; the companion uses the standalone's port list, probe, device list and libmonome).
Tested here: the manager against fake serial devices (51 checks: nothing opened without a slot, claim, conflict between two instances, a port held by another program, release, unplug and replug on another port, an arc, the thread), the Lua side (23 checks), the plug-in with the stand-in companion (453 checks: the record goes into the state and back to the companion). CI: the claim object on a real Windows (two processes), the real companion with a project record that names three devices (one held by another process), no stale claim after the end.
NOT testable here and not proved: a real grid or arc on a real COM port, the 128 and the 256 at the same time, Ableton, two Lives.

## P2c (after the owner's test of 110a136 in Ableton: the project did not come back, restart stopped at the second time, LEDs froze)
Approach and hands-on checks: `docs/phase-p2c.md`. Decisions D-P2C-1..7, questions Q11, Q13, Q14, Q15.
Built: the settings folder of an instance is `companion\id-<id>` (the id is in the project); a snapshot of the settings travels in the project and fills a missing folder (another computer); the script that was loaded is loaded again at start; exit code 42 restarts every time (a loop stops after ten in 30 s), a crash gets one retry, and a stopped companion is started by the device switch (setProcessing) and by deactivate / activate; the LEDs of a grid go off when its slot is cleared; a state that the host gives after the start restarts the companion with it; a duplicated track gets its own id.
Item 2 (grid slots "none" after reopen): not proved from the logs (they are not here). The path was never tested end to end before; P2c tests the whole path with the real companion (CI mode `persist`) and logs what the project hands over ("state RESTORED: record of real grids and arcs ...; companion already started: ...").
Tests here: snapshot (Lua 19, C++ 22), device manager (53), plug-in with stand-in companion (487: six restarts in a row, a loop, device switch, deactivate/activate, snapshot, duplicated id, late state). CI on the real companion: `persist` (save, reopen, move to a fresh folder) and `restarts` (five restarts, two crashes, two recoveries).
NOT testable here and not proved: Ableton, real grids and arcs, the owner's own mods, a project from 110a136.

## P2d (after the owner's test of c1cab8f in Ableton: settings folders, restart, slots, LEDs, duplicate all proved; params and the pset not applied after a reopen)
Built: the saved params of the running script travel in the snapshot and are applied after the script's start-up (D-P2D-1); one sample library for every instance, tape in each instance's own folder (D-P2D-2); the window PIN is kept in the project (D-P2D-3); the held-grid mark on the norns screen is "(in use by 1)" (D-P2D-4). Design notes only (no code): `docs/design-next.md` section E. Decisions recorded: Q11 per-project snapshot, Q13 = D-P2D-2, Q14 never clean up, Q15 held grids stay hidden.
Tests here: snapshot Lua 58 checks, C++ 27, device marks, standalone Lua suite 150. CI on the real companion: `p2d-chain.ps1` params (awake and mlre at pinned commits; control without the apply; reopen; move) and folders (two instances, standalone's audio folder, an old folder kept, PIN).
NOT testable here and not proved: Ableton, real grids, the owner's own scripts, mlre's session files on a fresh computer.

## P2e (after the owner's test of 2f4ae4d in Ableton: saved params, pin and colour came back; mlre's sample and grid buttons did not; id- folders pile up)
Built: reusable working folders (`companion\instances\norns NN`, an OS-held lock per folder, freed by any end of the program), shared `data` and `tape`, per-instance system files in `<home>\system`, migration of the old folders into `old` (script data copied into the shared data), pset reload (path reads noted, the pset of the project carried, a guess from the last pset when there is no record, a clear message when the pset file is missing), tape names claimed atomically, psets written under a temporary name and replaced, a warning when two instances run one script. Design notes (F in `docs/design-next.md`): Push 2, Maiden, Live macros, folder topics, missing-file messages. Decisions D-P2E-1..6 (questions Q16, Q17). Approach and test list: `docs/phase-p2e.md`.
Tests here: Lua suite 150, snapshot Lua 65, C++ restore 28, cross-compile of every changed C/C++ file. CI: `comp_share_test.exe`, `p2e-chain.ps1` pool and session, the P2d params chains (moved to the new layout), persist/restart chains.
NOT testable here and not proved: Ableton, real grids, the owner's scripts, two real norns at the very same moment, antivirus, a synchronised profile folder. The local docs commit of P2d goes out with this push.

## P2f (after the owner's test of ff466af in Ableton: layout, pool, tape, pset reload of a LOADED pset proved; a pset that was only SAVED, window size, no warning for the same script, the keys 1 2 3 / Q W A S Z X did not work)
Approach and diagnosis: `docs/phase-p2f.md`. Decisions D-P2F-1..5. Push 2 plan (design only): `docs/design-next.md` G.
Built: the project records the pset last USED, loaded or saved (`@pset_used`), a script's own start-up read does not count; the window files (norns, grid, arc: size and place) travel in the project; the warning "this script already runs in another instance" is drawn on the norns screen and logged, only for the main script, and the registry cannot stick (unload, failed load, dead or reused process number); `NORNS_HARDWARE_KEYS=1` for the companion (the standalone's own keys: the mapping was Lua code switched off in the plug-in).
Tests here: snapshot Lua 86 checks, C++ restore 30, Lua suite 150, cross-compile of every changed C/C++ file. CI on the real companion (new): `p2d-chain.ps1 -Mode psets` (awake and mlre, cases a, b, c), `p2f-chain.ps1 -Mode keys` (every key of the mapping, the window files into a fresh working folder), `p2f-chain.ps1 -Mode warn` (several real instances at the same moment: same script, another script, ended, crashed, saved project), `comp_share_test.exe` (registry: dead program, reused number, unload).
NOT testable here and not proved: Ableton, a real keyboard and window, a monitor that is gone, real grids, the owner's own scripts, Push 2.

## P2g (after the owner's test of 15c6e9b: pset, window size, same-script warning and the keys all proved; Ctrl+S, Push 2 preset, window notes)
Approach: `docs/phase-p2g.md`. Decisions D-P2G-1..4; the owner's P2f answers are recorded in `DECISIONS.md`.
Built: stage 0 of Push 2: the built-in "push 2" preset is the owner's akt01 mapping (Windows and Linux; Mac unchanged), a saved "push 2" wins over it, menu row SAVE AS PUSH 2, plug-in instances link their `midimap-presets` to the standalone's folder, a new instance starts with push 2 on the host feed. Not built: Ctrl+S (proposal B waits for the owner's yes), window changes (design in `design-next.md` H), Push stages 1 to 3. Flaky stand-in test: diagnostic print only, cause not found.
Tests here: Lua suite 150, new `midimap_push2_p2g_test.lua`, adapted midimap/arc tests. CI (new): `p2g-chain.ps1` on the real companion.
NOT testable here and not proved: Ableton, a real Push 2, real grids, the owner's scripts, the real menu on a real window, Ctrl+S forwarding.

Log cap (P2g, after the owner's yes): every plug-in and companion log moves to `.1` at 5 MB (26 files, about 130 MB at most). CI: `logcap-chain.ps1` (not run locally: no PowerShell/Windows here; cross-compile and `log.cpp` syntax check only).

### P2g result
Build 48f3d28 on `plugin-test-latest` (run 50527656421, green). See `plugin/docs/phase-p2g.md`. Waiting for the owner's hands-on test and answers (D-P2G-1 Ctrl+S, window question).

P2g standalone: the publish job adds `Verdandi-Standalone-P2g-<commit>.zip` to `plugin-test-latest` (D-P2G-7). Not yet run: it runs on the push that carries it.

## P2h (after the owner's test of 48f3d28: all of push 2 proved)
Approach: `docs/phase-p2h.md`. Decisions D-P2H-1..4. Built (local, not pushed until the standalone zip is published): the Ctrl+S box; the X hides the norns window (button "Show/hide norns" in the plug-in's window). Investigated: Push encoder feel (`design-next.md` K). Design only: the CONTROLS menu (J; the owner's text was cut off). NOT testable here: Ableton, a real X with a real mouse, the button, a real Push.

## Next
Stage P2 (stems on the six mono / three stereo buses) after the owner's results of P1.

### P2f result
Build 15c6e9b on `plugin-test-latest` (run 50451575021, all green after one re-run of a timing check). See `plugin/docs/phase-p2f.md`. Waiting for the owner's hands-on test and answers (`plugin/DECISIONS.md` D-P2F-1..5, `plugin/docs/design-next.md` section G).

- P2h (local): Push measurement built (log only, plug-in only, not yet in CI); CONTROLS menu design redone in design-next.md section J (design only). Push waits for the standalone zip on the release.


## P2i (local until the push)
- Task 1 built: host controllers paced by the host's block timeline (plug-in only); log lines `push-measure` + `push-pace`; CI: pace_test, midi_push_clockin_test, pump_test.
- Task 2 built: the Windows standalone's PUSH 2 picks the Push's (ALL PORTS) entry, or ANY.
- Task 3 (menu) and Task 4 (notes): design-next.md sections J and L, no build.
- Not proved by CI: the feel on a real Push in Ableton, host timestamps from Live, the real Windows port naming.


## P2j (local until the push)
- Task 1 built: push-trace, controller reset experiment, slow-turn tests. Cause inferred, not proved in a real host.
- Task 2 built: SYSTEM > CONTROLS, MIDI MAP folder, UI BUTTONS list, help lines, RESET PUSH 2 / DELETE PRESET, preset settings; status window scrolls.
- Task 3 built: LEARN cancel by Esc and a click on the norns screen.
- Task 4 built: two-row right-click menu (Windows and Linux), text scales with the window. Task 5 built: FULLSCREEN detaches and attaches again.
- Task 6: notes in `docs/phase-p2j.md`.
- Not proved by CI: a real Push in Live, real keyboard and mouse, the Windows UI. Details: `docs/phase-p2j.md`.


## P2k (local until the push)
- Task 1 built: the plug-in opens the real MIDI input ports a mapping names (DEVICE list shows closed ports, ANY OPEN); CC reset experiment off by default; tests for slow nudges.
- Task 2 built: F11 and FULLSCREEN work with the screen attached.
- Task 3 built: a companion restart restores look, MIDI MAP settings and screen window (restart-only snapshot entries; projects unchanged).
- Task 4: docs in `docs/phase-p2k.md`; the four probe scripts not adapted (cannot run here).
- Not proved by CI: a real Push in Live, port sharing with Live, real WinMM names, the Windows UI.

## P2l (local until the push)
- Task 1 built: DEVICE (and every saved port) is kept by the project; a missing port goes back to Verdandi host with a log line and a hint on the MIDI MAP page.
- Task 2 built: box.conf is kept by the project; the window is told the look again 5 s after the start (cause of the lost style after a restart not proved).
- Task 3 built: ANY (= every real port + Verdandi host) replaces ANY OPEN in the plug-in.
- Task 4: docs (`docs/phase-p2l.md`, `phase-p2k.md`, README-zip). Not proved by CI: Ableton, a real Push, real ports, a real restart.

## P2m (local until the push)
- Task 1 built: the plug-in tells the host that the project changed (setDirty and a hidden parameter edit) when a saved setting changed; not for window moves or a just-opened project. Not tried in Live.
- Task 2 built: note `PORT MISSING: USING HOST`, cleared when the port is back; the saved name is kept; short marks on the DEVICE row.
- Task 3 built: a new instance starts on the Push's user port (second port; checked by what opens).
- Task 4: `docs/phase-p2m.md`, README-zip. Not proved by CI: Live's cross, a real Push, real ports.

## P2n (local until the push)
- Task 1: PLAN only (`docs/plan-push-owner.md`): the hybrid works (claims by notes from Live's feed; the direct Push port only for the owner). Waiting for the owner's yes. Nothing built.
- Task 2 built: a new plug-in instance opens its norns window at the smallest size, 496 x 331 points; saved instances keep their size; the standalone is unchanged.
- Not proved by CI: the real window size on Windows, Live.

## P2r (local until the push)
Docs: `docs/phase-p2r.md`. **B1 of `docs/design-midi-devices.md` built** (B2 not built): MIDI devices on/off. SYSTEM > DEVICES > MIDI shows `on`/`off` per row, E3 switches (one switch per turn), a device that is off keeps its slot and opens no port, `midi_devices.conf` in `%USERPROFILE%\Verdandi` (shared by standalone and instances, atomic write, picked up at the next scan), `midi_ignore` taken over once (audio.conf untouched) and then not read on Windows, MIDI MAP DEVICE row shows `(OFF)`, ANY = every device that is on. Part A of P2q untouched.
- Checked here (Linux): the new tests (conf/migration, monitor with a fake device layer, DEVICES page with the real midi.lua) and the old MIDI and Push tests; syntax check of the Windows sources with stubs. NOT checked: Windows build of `weaver.cc` and `MoveFileExA` (CI), real Midronome/U-SYNC in Live, real WinMM ports.

## P2q (local until the push)
Docs: `docs/phase-p2q.md`, `docs/design-midi-devices.md`.
- **Part A built:** a higher instance cannot take the Push from a lower active one with a touch note while the lower one claimed in the last 150 ms; co-armed memory (2 s) makes the first touch of the higher one wait 60 ms; debug lines in the log with the claim times. Why instance 1's claim was missing in the owner's log is NOT established (not handed the note, or handed it more than 50 ms later): the debug lines will tell. One case still gives two handovers (lower active, higher's note first, lower's 20 to 30 ms later, first time): kept at 21 ms on purpose, documented.
- **Part B plan only** (nothing built): on/off per MIDI device (Midronome), "Verdandi host" as a MIDI output to Live. The Ableton article could not be read from here and the mock-up image did not reach me: both are said in the plan.

## P2p (local until the push)
Docs: `docs/phase-p2p.md`. After the owner's hand test of the P2o build 2704ecf (first touch, slow turns, switching by arming, none armed, "From Push" never claims, Monitor In claims, save and reopen, smooth handover: all passed).
- **Ping-pong fixed** (two armed instances, fast encoder turns, both took the Push from each other more than ten times in 50 ms): reproduced first by a test (180 handovers), then `push_active.h` `claim()` changed: a higher-numbered instance cannot take the Push by controller messages while the active one still receives claims (150 ms) or in the 300 ms hold-off after a handover; touch notes still take over after the 20 ms confirm; a lower-numbered instance may win any time; everybody who claims during a confirm time is decided together (lowest wins, one handover, one log line). Tests: 24 fast-turn combinations and 400 random fast turns (at most one handover each), plus single handover with a touch note (20 to 26 ms).
- **Stable instance numbers**: `instance_numbers.h`: lowest free number among the live instances, saved in the state (new chunk "VRDN", state 12 bytes larger), restored (a provisional holder is moved aside), a copy gets the lowest free number, an old project keeps its load-order number, a running companion is restarted once if the number changes. Tests: `instance_numbers_test.cc`, `test_host` (+8 checks).
- README-zip.txt: Monitor In on a disarmed track also takes the Push; numbering; the ping-pong rule. DECISIONS.md D-P2P-1..4. The three questions (UPDATE row, norns base version and upstream, update path) are answered in `docs/phase-p2p.md`, nothing built.
- Checked here (Linux): push_active_test, instance_numbers_test, midi_push_gate_test, test_host with the stand-in (505 checks). NOT proved: Live, a real Push, whether Live's order of making objects and giving states returns the saved numbers (the log line `instance number:` shows it), the feel of the switch.

## P2o (local until the push)
- Task 1 built (owner's yes to D-P2N-1): the **active instance** for the Push: only the Verdandi track that is armed / on Monitor In and that the owner touched the Push for reads the Push's direct port; gate in the companion's MIDI port, claims from the host feed (notes, controllers), confirm time 20 ms, held messages replayed for 80 ms. No new menu row or setting. Single instance or no claim: as in P2m.
- Task 2: P2n window size kept as it is (not yet hand-tested by the owner).
- Tests: `push_active_test.cc`, `midi_push_gate_test.cc`, two-instance part in `test_host.cpp`. Details: `docs/phase-p2o.md`, README-zip.
- Not proved by CI: Live, a real Push, real ports, the feel of the handover, the Windows UI.

