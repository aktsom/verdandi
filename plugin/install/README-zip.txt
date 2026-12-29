Verdandi Companion Test  (build @COMMIT@)
=========================================

A VST3 instrument for Ableton Live on Windows (64 bit) with VERDANDI inside (stage P1).
When Live turns the plug-in on, it starts a companion Verdandi: a norns window of its own opens (choose and play a script there; the
scripts and engines of your standalone Verdandi are shared), its sound comes out of the plug-in's MAIN stereo output, the track's MIDI
notes and controllers play it, and it follows Live's tempo and transport. The extra outputs (six mono / three stereo) exist but are SILENT until stage P2.
The first start takes up to a minute (SuperCollider boots). The plug-in window shows "starting ...", then "norns up, sound engine STARTING", and "RUNNING" only when the sound engine (SuperCollider) has
answered. If the engine fails, it says "norns up, SOUND ENGINE FAILED" with the reason, the norns screen shows the reason too, and the output is silent.
After the host turns the plug-in off, Verdandi is kept for 30 seconds in case the host turns it on again (Live does that while it loads a set); it is ended after that, and always when the plug-in is removed.
Freeze and bounce are real-time only (the plug-in says so and outputs silence): record its output to an audio track, then freeze that.
The test tones of stage P0 are a button in the plug-in window (off by default).
Your standalone Verdandi can run at the same time. The companion owns no sound card and no ASIO; it never opens a real grid, arc or MIDI hardware (the virtual grid and arc of its own window are described below).

Three plug-ins are in this zip (use whichever you want, all can be installed together):
  Verdandi Companion Test SINGLE     the one plug-in with every output: the stereo main output + THREE stereo extra outputs
                                     ("Voices 1+2 (stereo)", "Voices 3+4 (stereo)", "Voices 5+6 (stereo)") + SIX mono extra outputs
                                     ("Voice 1 (mono)" ... "Voice 6 (mono)"). All extra outputs are off until you choose them in another track's "Audio From".
  Verdandi Companion Test 6 mono     a stereo main output + SIX mono extra outputs
  Verdandi Companion Test 3 stereo   a stereo main output + THREE stereo extra outputs
In the SINGLE plug-in the extra outputs carry softcut's six voices (see below); in the two older plug-ins they are silent. With the test-tone button on, each extra output has its own pitch, and "Voice n (mono)" has the
same pitch as voice n in the stereo pairs. Level is low (-24 dB, the Gain knob changes it).
Voice outputs (SINGLE only): in norns, PARAMS > SOFTCUT > "voice outputs": main mix (as always), separate (a voice whose output a Live track has chosen leaves the main mix and goes only to that output), main + out (both).
In "main mix" the extra outputs are silent. The outputs carry each voice dry, with its own level (no pan, reverb or compressor: add effects on the track in Live). A voice whose output nobody has chosen stays in the main mix.
Limit: Live counts an output as chosen even when that track is on Monitor Off: in "separate" that voice is then silent. The status window and the AUDIO page say which voices are out of the main mix.
A project made with one of the three plug-ins cannot be opened with another (Live knows them as different plug-ins). Use only one kind of Verdandi plug-in in one Live set.

INSTALL (default, for all users)
  1. Unzip the whole zip to a folder (not inside the zip).
  2. Double-click install.cmd.
     It copies the two folders into  C:\Program Files\Common Files\VST3
     That folder is protected by Windows, so install.cmd asks for ADMINISTRATOR rights (Windows shows a question; say Yes).
  3. Start Ableton Live. If the plug-ins are not found: Preferences - Plug-ins - Rescan.

INSTALL IN A FOLDER OF YOUR OWN (no administrator rights)
  Open a command prompt in the unzipped folder and run:   install.cmd "D:\MyPlugins\VST3"
  In Ableton Live: Preferences - Plug-ins - switch on "Use VST3 Plug-In Custom Folder", choose that folder, Rescan.

MIDI, CLOCK AND THE TEST SCRIPT
  The track's MIDI notes, controllers and pressure go to the norns device "Verdandi host". Live's tempo and transport go there too as real MIDI clock (24 per quarter note, start, continue, stop,
  song position) and norns' clock source is "midi" at every start, so a script that follows the clock follows Live with no setting, as on a hardware norns. Clock comes while Live plays.
  The clock lines up with Live's beat: the first clock tick of every Play is counted (before, norns' beat was one tick behind Live: 36 ms at 70 BPM, 21 ms at 120, 18 ms at 140), and the tempo is right from the second tick.
  A script that waits for the next beat (clock.sync) now wakes at Live's beat. The sound engine still adds about 5 to 11 ms (shown on SYSTEM > AUDIO as DELAY).
  A small script "verdandi plug-in test" is in SELECT: it shows incoming notes (note, channel, velocity), pressure, controllers and the clock state (running, ticks, measured tempo) on the norns screen and plays
  a tone on every note. It needs no grid, no mods and no other script. Use it first when a script does not react.
  Freeze or export in Live: the plug-in is real-time only and gives silence plus a warning; the running Verdandi is kept as it is during the render and plays again afterwards.

MIDI OUT: A SCRIPT PLAYS A LIVE TRACK (build of P2v)
  What a script or mod sends to the norns device "Verdandi host" leaves the plug-in as MIDI. ONE output per plug-in instance, so each instance feeds its own track. Only note on / off, polyphonic pressure, controllers,
  program change, channel pressure and pitch bend go out, on the channel the script used. NO MIDI clock, start, stop or other real-time message, and no system exclusive, goes out.
  SET UP (Live 12):
    1. In Verdandi, SYSTEM > DEVICES > MIDI: put "Verdandi host" in a slot (it is in the list as soon as the plug-in runs); the word on the right says on or off (E3 switches it).
       The script or mod then chooses that slot as its MIDI device (a script's own device list; sidvagn and the nb voices list it by name).
    2. Add a second MIDI track in Live with an instrument. Set its "MIDI From" to the Verdandi track (the track with this plug-in) and the second box to the plug-in itself (not Pre FX / Post FX).
       Set "Monitor" to In (or arm the track).
    3. Play the script: the instrument on the second track plays. Two instances = two tracks, each takes its own.
  The plug-in window has a line "MIDI out: notes, bend, CC, other, dropped": the counts of what went out. If "dropped" counts up, the host or the queue refused events.
  Hanging notes: when a script stops, when "Verdandi host" is switched off, and when the plug-in is switched off in Live (Device On/Off) or removed, the notes that are on are ended with note offs and the sustain pedal is released.
  Live can only be sent these at the next block: if a note still hangs after the plug-in is removed, play the track's instrument once or press Stop. Switching "Verdandi host" off only stops what the scripts send OUT; what Live sends IN keeps working.
  Debug log (off by default): set the Windows user environment variable VERDANDI_MIDI_LOG to 1 and start Live again: every event the plug-in writes to Live is logged in logs\companion-test.log with its channel index, data and sample offset ("MIDI event written: ..."). Use it to compare with a MIDI monitor, then remove the variable.
  WHAT TO EXPECT (from the owner's tests with Live 12.4.17 on Windows 11; Live decides some of this, not the plug-in):
    - One MIDI output per plug-in instance, one stream. Two scripts on one instance share it. Separate sources need separate instances (or, later, real MIDI ports).
    - Notes arrive and play. Pitch bend arrives. [tested]
    - Channels are NOT kept by Live. The plug-in writes exactly the channel the script uses (its log shows it with VERDANDI_MIDI_LOG=1), but Live's MIDI Monitor showed the same notes on other channels, and the numbers changed from note to note. Controllers, pitch bend, channel pressure and program change were all shown on channel 1. So do not rely on the channel: use one instance per instrument. [tested; the exact rule Live follows is not known]
    - Controllers arrive when they are sent one at a time. When several events of the SAME controller come in the same short block, only the last one arrived. [tested for controller 1; "Live keeps one value per controller per block" is an assumption; whether different controller numbers in one block all arrive is not known; controllers 7, 64 and 74 were not read] [From the MIDI Monitor device: WRONG for what Live records. The recorded clip held every value that was sent (owner, P2z part D): see plugin/docs/phase-p2z.md Part D. Not proof of what an instrument downstream receives.]
    - The yellow MIDI light of Live does not show for this MIDI, with or without the "live" flag. Probably a Live limitation (the light belongs to MIDI ports). [assumption]
    - Not sent at all: clock, start, stop, system exclusive.

WHAT CHANGED IN THE MENUS AND THE WINDOW (P2y; plug-in only, the standalone is unchanged)
  - HOME shows SELECT and SYSTEM. SLEEP is gone (it is for a device; the plug-in ends with the Live project). RESTART is still under SYSTEM.
  - SYSTEM > AUDIO is an information page (rate, block, hand-over chunk and delay, sidechain). It changes nothing.
  - The MIC/SYS/OFF button is gone from the plug-in window. The input is automatic: audio goes into norns' audio input when a track is chosen in Live's Sidechain chooser, and silence when it says "No Input". 
  - Live now shows a "Sidechain" chooser on the device (it says "No Input" by default). The track chosen there is norns' audio input (left to left, right to right; a mono track on both sides). Turn the monitor up on the MIX page (or PARAMS > LEVELS > monitor) to hear it in Verdandi: in the plug-in the monitor starts at minus infinity, so you do not hear the track twice; a level you set is kept with the project. Output, MIDI in and MIDI out are as before.

VIRTUAL GRID AND ARC OF EACH INSTANCE
  In an instance's norns window the GRID and ARC buttons open that instance's own virtual grid (64, 128 or 256 keys, rotation, brightness as in the standalone) and arc. Their windows are titled with the instance
  ("Verdandi plug-in 2 - grid") and open where you left them (per instance). They are real devices for that instance's norns: they show up in SYSTEM > DEVICES > GRID / ARC, the grid takes port 1 by itself (choose
  "virtual grid" for another slot in the same menu), scripts get the key presses of the window and draw their LEDs in it. Two instances have a grid each, nothing is shared. Real grids and arcs are not opened by
  the plug-in yet. The script "verdandi plug-in test" has a GRID / ARC page (K3) that shows ports, keys and arc turns and lights what you press.

FIRST START AND WINDOWS DEFENDER (optional tip)
  The first start copies and starts many new files; Windows Defender may scan each of them, which can take a minute or more (the plug-in window says "First start: Windows may scan new files, please wait").
  Later starts take a few seconds (this build leaves the Git tools of the standalone out of the runtime: 375 files fewer to scan). If you want, add the runtime folder (%ProgramData%\Verdandi Companion Test\runtime) and %USERPROFILE%\Verdandi\companion to Windows Security > Virus & threat protection > Exclusions.
  SuperCollider's own log says the same thing about its sound server: Windows Defender can delay the start of scsynth.exe by about a minute. If the engine start is slow on every start, not only the first, you can add a
  PROCESS exclusion for scsynth.exe (Windows Security > Virus & threat protection > Manage settings > Exclusions > Add an exclusion > Process).
  This is only a tip: nothing in the plug-in changes your security settings.

MODS AND OSC (sidvagn, nb voices)
  Mods that talk to SuperCollider directly (the nb voices such as nb_plyprc send OSC to port 57120) work in the plug-in: its SuperCollider listens on another port per instance, so the plug-in sends what a
  script or mod sends to port 57120 on this computer to the instance's own SuperCollider. norns.log lists the first messages of every path ("osc: a script sent /nb_plyprc/trig ..."), the first grid keys and what
  handler gets them ("grid: key 8,6 down ... handler ...mod.lua"), and every nb voice's notes ("nb: voice 'plyprc' note on ..."). Mods and their settings are per instance (dust\data of the instance), the code is shared.

REAL GRIDS AND ARCS (monome)
  Each plug-in instance can use one real grid and an arc. Nothing is opened until you choose it: in the instance's norns, SYSTEM > DEVICES > GRID (or ARC), the grids that are plugged in and free are listed as
  "monome <serial>"; choose one for a slot and the instance opens it (its name then reads like "monome 128 m1000123"). Choose "none" for the slot and the instance lets it go again.
  One grid belongs to one instance: another instance that wants it shows "(in use by instance 2)" in the slot and in the plug-in window and keeps using its virtual grid. A grid that the standalone Verdandi (or serialosc, or
  a serial program) has open reads "(held by another program)": close it there, and the instance takes it within a few seconds. A grid that is unplugged reads "(not plugged in)" and comes back by itself.
  Which grid an instance uses is saved in the project (not in the instance's home): open the project and the same instance takes the same grid again when it is free. The plug-in window shows "Real grid: ..." and
  "Real arc: ..." (name, port, size) or "none". Rotation (ROT) and the size (64/128/256) are norns'. The virtual grid and arc stay available on every instance.
  A grid is let go when its slot is cleared, when the plug-in is deleted, when the host has deactivated it for more than 30 seconds, or when the program ends. norns.log has the "devices: ..." lines of every step.

UNINSTALL
  Double-click uninstall.cmd. It removes exactly what install.cmd copied (the list is in
  %ProgramData%\Verdandi Companion Test\installed.txt) and that list. Nothing else is touched.
  Close Ableton first.

NEEDS: Windows 10 or 11, 64 bit, about 400 MB free. No extra runtime and no Visual C++ package are needed.
The plug-ins start exactly one program, norns-companion.exe from  %ProgramData%\Verdandi Companion Test\runtime  (install.cmd copies it there; uninstall.cmd removes it).

WINDOWS FIREWALL
  The first time Verdandi runs, Windows may ask whether to allow  sclang.exe, scsynth.exe  and  norns-companion.exe  (SuperCollider and norns). They talk to each other on THIS computer only
  (UDP ports on 127.0.0.1, ports 20000 and up, one block of 16 per plug-in instance); nothing is sent to the network. The programs open their ports the usual way, so Windows asks once per program, and
  the companion cannot stop that. Allowing (private networks) is harmless. If you choose "Cancel / do not allow" it should still work, because traffic to 127.0.0.1 is not filtered by the Windows
  firewall; this was NOT tested here. Please tell me what you chose and whether Verdandi worked.

SUPERCOLLIDER EXTENSIONS (mi-UGens such as MiPlaits, sc3-plugins, NamAmp)
  The plug-in installs them itself at the first start, from the runtime's extensions-seed folder: ONE copy for all instances in  %USERPROFILE%\Verdandi\companion\shared  (extensions, user-extensions). You do not need the
  standalone Verdandi for this. The first start takes a little longer while they are copied (norns.log says how long). Packs that a script installs into the STANDALONE's folders are not visible to the plug-in.
  If a SuperCollider class is missing the window says so within seconds ("SuperCollider class 'X' not found ...") instead of waiting two minutes; the same text is in engine-reason.txt.
  sclang.log has a line "companion check: MiPlaits class found" when everything compiled.

THE LOG
  The plug-in writes what the host does to   %USERPROFILE%\Verdandi\logs\companion-test.log
  Every time Live (the host program) is started again, the log of the session before is kept: companion-test.log is this session's, companion-test.log.previous the session before,
  .previous2 and .previous3 the ones before that (nothing older is kept). A file is cut at 2 MB (the older part of the session is then companion-test.log.1). At most five files,
  about 10 MB in all, normally far less. The "heartbeat" line (what the transport does) is written when play/stop, the tempo or the block size changes, and once in five minutes otherwise.
  If something went wrong, do not reinstall first: the lines that tell what happened are in these files. Paste the relevant lines back when asked.
  The companion's own logs: %USERPROFILE%\Verdandi\companion\instances\norns NN\logs\   (NN: the working folder this instance has borrowed; the newest log is the one of the instance you just used. Builds before P2e used id-<id>\logs)
    norns.log (every line starts with the seconds since the start), sclang.log (SuperCollider's own output), norns-out.log,
    engine-diagnosis.txt (only when the engine was slow or failed: what sclang was doing), engine-reason.txt (why, in plain words, only when it failed).
  The log of the start before the last one is kept as norns.1.log, sclang.1.log.

SAVED PROJECTS, RESTART (build of P2c)
  Each plug-in instance keeps its norns settings in  %USERPROFILE%\Verdandi\companion\id-<id>\  (the id is saved in the project, so a reopened project finds the same folder). Folders named instance-<n> from
  earlier builds are left alone: nothing is read from them, moved or deleted. You may delete them by hand when you are sure.
  The project also carries a small snapshot of the settings (loaded script, saved parameter sets, enabled mods, screen and system settings, grid and arc slots, audio settings; no audio, tape or sample files and not
  the scripts or mods themselves). If the folder is missing (another computer, a restore from a backup) it is filled from the snapshot at the start; a file that is there is never overwritten.
  The script that was loaded is loaded again when the project opens. A sequencer that was running does not resume unless the script saves that itself.
  SYSTEM > RESTART restarts norns inside the plug-in every time (a short silence). If Verdandi has stopped, turn the device off and on, or deactivate and activate the plug-in: it starts again.

PARAMETERS AFTER A REOPEN, SAMPLES AND TAPE, PIN (build of P2d)
  Parameters: the project also keeps the values of the running script's parameters, which pset was loaded, and the last pset. When the project opens and the script has finished its own start-up, they are applied the
  way a pset load applies them (the script's own pset code runs, then every value that differs is set, so parameter actions run). Edits you made after loading a pset come back too.
  How the plug-in decides the start-up is done: the script's init has returned, at least 2 seconds have passed and the values stopped changing (one check per second); at the latest 10 seconds after init.
  A script that sets its own defaults later than that would overwrite them. Files that a script's pset code needs besides the .pset (for example mlre's sessions\NN\*.wav) are not in the project: they stay in the
  instance's folder, and on another computer the script says they are missing. After SYSTEM > RESTART norns starts with no script and nothing is applied.
  Samples: every instance sees ONE sample library: your standalone's dust\audio if it exists, otherwise %USERPROFILE%\Verdandi\companion\shared\audio. Put samples there once and every instance has them.
  Tape: each instance records into its own folder, id-<id>\home\dust\tape, so two instances never record into one folder; the TAPE page of an instance lists its own recordings.
  Nothing of yours is moved or deleted: a link that an earlier build made keeps leading where it led (earlier tape recordings are in that folder's tape folder), and an instance folder that has its own real
  audio folder with files keeps it (the log says so). The program never cleans up folders.
  PIN (always on top) of the norns window is saved in the project and set again when the project opens.
  On the norns screen a grid that another instance holds is marked "(in use by 1)".

WORKING FOLDERS, SHARED DATA AND TAPE (build of P2e)
  Everything is under  %USERPROFILE%\Verdandi\companion\
    instances\norns 01, norns 02, ...   working folders. A running instance BORROWS one and gives it back when it ends (track deleted, project closed, Live closed or crashed). A new folder is made only
                                        when all are in use, so the number of folders is the most instances you ever ran at the same moment. They hold logs and settings the project can always fill again.
    data\      script data and psets of ALL plug-in instances (mlre sessions, awake psets, ...). Your standalone's data is never used or changed.
    tape\      recordings of ALL plug-in instances. A recording name that another instance used gets the date, the time and a counter; an instance may record over its own file, as on norns.
    shared\    SuperCollider packs; the samples when there is no standalone (shared\audio) and the scripts when there is no standalone (shared\code)
    old\       the id-... and instance-N folders of earlier builds, moved here the first time (nothing is deleted). Their script data was COPIED into data\ where the name was free.
                Tape recordings of earlier builds stay in old\id-...\home\dust\tape: copy them to tape\ by hand if you want them in the TAPE page.
  Scripts and samples stay linked to your standalone's Verdandi\dust when it has them.
  Two instances that run the same script share its data (the later save wins); the plug-in window says so when you load a script that another instance already runs.
  If a project's pset is not on this computer, norns.log says "is not on this computer"; the saved parameter values are still applied.

KEYS, WINDOW SIZE, PSETS, THE SAME SCRIPT TWICE (build of P2f)
  The computer keyboard works in the norns window as in the standalone: 1 2 3 = K1 K2 K3, Enter and Space = K3, Esc and Backspace = K2, Q W / A S / Z X = E1 E2 E3, and in a script the arrows are E2 and E3 (Shift = 5 steps).
  The size and place of the norns window (and the grid and arc windows) are kept in the project. A place that no screen shows any more is not used: the window opens on a visible screen.
  The pset you used last (loaded OR saved) comes back after a reopen, before the saved parameter values are applied.
  A script that another instance already runs still loads and runs. The norns screen shows a box for 12 seconds: the instances share the script's data, the later save of a file with the same name wins.

PUSH 2 AND THE MIDI MAP PRESET "push 2" (build of P2g)
  The preset "push 2" of SYSTEM > MIDI MAP is your own mapping (akt01), the same in the standalone and in every plug-in instance. A new plug-in instance starts with it, on the host MIDI feed ("Verdandi host"), channel 1,
  with the settings of your file (arc trail 42, arc keys on, actions on). In Live: switch "Track" on for "Ableton Push 2 (Port 2)" in the MIDI settings and choose that port in the track's "MIDI From".
  To change it: change the mapping in the MIDI MAP menu, then choose the row SAVE AS PUSH 2 (K3). That writes your mapping over "push 2" (a file in  %USERPROFILE%\Verdandi\midimap-presets\push-2.midimap ), and a
  push 2 saved like this wins over the one that comes with the program, so a new build never overwrites it. DELETE brings the program's push 2 back. The standalone and every instance read that one folder: a new
  instance sees the change at its start; an open one when you choose PUSH 2 in its MIDI MAP menu again.
  Ctrl+S (and other Live shortcuts) in the norns window do not reach Live: click on Live first. The norns window is a program of its own.

LOG SIZE
  The logs of the program next to the plug-in never grow without limit: at 5 MB a log moves to name.1.log (the older one is replaced). At most 26 of them, about 120 MB in all. The plug-in's own log (companion-test.log and its four siblings) is at most about 10 MB. You do not have to delete anything.

THE STANDALONE WITH PUSH 2 (Verdandi-Standalone-P2g-<commit>.zip, same release)
  The Windows standalone built from the same commit. Unpack it into a NEW empty folder (it holds a folder called Verdandi: never unpack over your 0.10.22 folder). Do not use update-and-run.cmd of this build (it fetches the older windows-latest).
  Your files in %USERPROFILE%\Verdandi are not replaced. To go back: close Verdandi and start Verdandi.exe from the old folder.

CTRL+S AND THE X OF THE NORNS WINDOW (build of P2h)
  Ctrl+S in the norns window does not reach Live: a box says "NOT SAVED. CLICK IN LIVE, THEN PRESS CTRL+S" for 5 seconds. While Ctrl is held the letter knob keys (Q W A S Z X) do nothing.
  The X of the norns window only HIDES it: Verdandi keeps running (audio, MIDI, grids). To bring the window back, open the small plug-in window (the device's own window in Live) and press "Show/hide norns". The same button hides it again.

SLOW PUSH TURNS AND THE TRACE (build of P2j)
  To see what reaches Verdandi from Live when you turn a Push encoder slowly, start Live with the environment variable VERDANDI_PUSH_TRACE=1 (set it in Windows, then start Live). The log gets lines "push-trace" for every controller message. Send them to the one who builds Verdandi. VERDANDI_CC_RESET=0 switches the experiment off that puts the hidden parameter back to 0 after each message. VERDANDI_HOST_CC_PACE_US=0 switches the pacing off.

SYSTEM > CONTROLS, THE RIGHT-CLICK MENU, FULLSCREEN (build of P2j)
  SYSTEM > CONTROLS replaces SYSTEM > MIDI MAP (the MIDI MAP folder is inside). The right-click menu of the norns window has Show dust folder and Show tape folder (and Show the page buttons). The FULLSCREEN button detaches the screen and goes fullscreen; press again to come back.

PUSH USER PORT IN THE PLUG-IN (build of P2k, notes of P2l)
  In SYSTEM > CONTROLS > MIDI MAP set DEVICE to the Push's user port (the list shows ports that are not open yet as NAME (CLOSED)). With Live open the user port is "ABLETON PUSH 2 2"; with Live closed the numbers can be the other way round, so look at the log line that lists the system's input ports. Some drivers allow only one program per port; the owner's Push allowed both Live and Verdandi at once ("Track" stayed ON in Live for "Ableton Push 2 (Port 2)"), so nothing has to be switched off. If a port says it is held by another program, that driver does not share it.
  ANY (DEVICE) listens to every real MIDI input port and "Verdandi host", as in the standalone. Devices you do not want (loopMIDI, a MIDI clock box, a Midronome) can be switched off on SYSTEM > DEVICES > MIDI (see MIDI DEVICES ON AND OFF below), or choose single ports instead.
  The DEVICE you choose, and the look of the box (style and colours), are saved with the project and come back after a companion restart and after reopening the project. If a saved port is not there when the project is opened, the DEVICE goes back to "Verdandi host" and the MIDI MAP page says so.
  F11 now also works with the screen attached.

THE PROJECT'S CROSS, THE DEVICE ROW AND THE PUSH (build of P2m)
  When you change a saved setting in the norns window (DEVICE, the look, mods, the pset, the pin, audio settings, grid claims) the plug-in tells Live that the project changed, so Live shows its unsaved-changes cross. Moving a window or opening a project does not. (VERDANDI_DIRTY=set or =param switches one of the two ways off.)
  The DEVICE row shows a mark before the name: - closed port, ? saved port that is missing, + all ports, = this port only. A port that is open has the plain name. A saved port that is missing: the note PORT MISSING: USING HOST shows and the saved name is kept; the port works again when it is plugged in.
  A new instance starts on the Push's user port (ABLETON PUSH 2 2 with Live open) when it is there, else on Verdandi host.
  With DEVICE = ANY a MIDI clock from a real port (a Midronome, loopMIDI) can reach norns too, because norns's midi clock in is set to all devices. Choose a single port as DEVICE, or PARAMS > CLOCK > midi clock in = Verdandi host, to avoid it.

SEVERAL INSTANCES AND THE PUSH: THE ACTIVE INSTANCE (build of P2o)
  With several Verdandi tracks, the Push controls ONE of them: the "active instance". The rule in one line: the Push controls the Verdandi track that is armed (or on Monitor In) and that you touched the Push for.
  What you set up, once per Verdandi track:
    1. DEVICE (SYSTEM > CONTROLS > MIDI MAP) stays on the Push's user port, ABLETON PUSH 2 2 (the default of a new instance). That is where the smooth turning comes from.
    2. In Live, the track's "MIDI From" must be "Ableton Push 2 (Port 2)" (the Push's user port), NOT "From Push". With "From Push" nothing reaches the plug-in while the Push is in user mode (tested: the plug-in's counters "note on" and "controllers" stay at 0), so the plug-in never learns that this track is meant.
    3. In Live's MIDI settings, "Track" must be ON for "Ableton Push 2 (Port 2)".
    4. Arm the track (Monitor Auto) or set Monitor to In, and touch the Push once (touch an encoder, or press a pad). From then on this instance has the Push; the others stop reacting to it. The window's status text says "Push: THIS is the active instance", the log says "Push active instance: 2 (touch note 3)".
  Good to know:
    - Until the first touch nobody is active and every instance with DEVICE on the Push port reads the Push, as before. A single instance always works, also if the track's MIDI From is not the Push port (no touch ever arrives, so nothing is held back).
    - An instance with DEVICE on "Verdandi host" or on another port is never held back and never counts.
    - Two armed Verdandi tracks: the one with the lowest instance number gets the Push and keeps it, also while you turn encoders fast (build of P2p: a higher-numbered track cannot take the Push away with encoder turns while the active one still receives the same messages, and for 300 ms after a switch; a touch note or a pad of a newly armed track does take it over). No Verdandi track armed: the last active instance keeps the Push.
    - A higher-numbered track does not take the Push from a lower-numbered one that still gets the same touches, also not with a touch note (build of P2q). If both were armed a moment ago, the first touch on the higher one takes about 60 ms instead of 20 ms. The log has "debug:" lines after a switch that say when each instance's touch arrived.
    - Monitor In on a disarmed track also takes the Push: a track that is set to Monitor In (not armed) gets the Push's messages like an armed one, so touching the Push makes it the active instance. It is a second way to choose an instance.
    - Your other tracks can keep "From Push": they are not Verdandi and are not touched by this.
    - The Push's first message after a switch (a pad or an encoder touch) is held for a moment and given to the new instance, so it is not lost. A Push message in the few milliseconds before the switch can still reach the old instance once.
    - If the Push does not move a Verdandi track you expect it to: look at the status window of that instance (is "note on" or "controllers" counting when you touch the Push?). If not, the track's MIDI From or "Track" is not on the Push's user port.

INSTANCE NUMBERS (build of P2p)
  Every Verdandi plug-in has a number: in the title of its windows ("Verdandi plug-in 2"), in the status window ("Instance 2") and in the log ([#2]). It is the number the Push rule uses (the lowest number wins).
    - A new plug-in takes the lowest free number. A fresh project numbers 1, 2, 3. If you delete a plug-in, its number is used again by the next one you add.
    - The number is saved in the project and comes back unchanged when you open it again. (Before this build the number kept counting up and changed at every opening.)
    - A duplicated or pasted plug-in has the number of its original at first and gets the lowest free number instead; the original keeps its own.
    - A project saved with an older build has no saved number: its plug-ins are numbered in the order Live loads them, and the next save keeps those numbers.
    - If a plug-in's number changes while it runs (Live gives it its saved state after it started), its norns restarts once with the new number. The log line "instance number: ..." says what happened.
    - The instance's id and its settings are not touched by this.


MIDI DEVICES ON AND OFF (build of P2r; the standalone has it too)
  SYSTEM > DEVICES > MIDI: every row that has a device now has the word "on" or "off" at the right. Nothing else was added to the page.
  Turn E3 on a row to switch that device off (or on again). It acts at once, no restart. K3 still chooses the device of a slot, as before.
  A device that is off keeps its slot, so a script that uses it keeps its vport number. Verdandi opens none of its ports (no input, nothing is sent), so another program, for example the U-SYNC plug-in with a Midronome in Live, can have it alone. Switching it off closes its ports; notes still sounding on it are ended by Windows when the port closes.
  (P2s) Every row is its own switch. A device with several ports (the Midronome shows three: Midronome, MIDIIN2 (Midronome), MIDIIN3 (Midronome); the Push has a Live port and a User port) has one switch per port: E3 on a row switches that port and no other. The file keeps the exact port name Windows gives (for example MIDIIN2 (Midronome)). Two ports with exactly the same name (two identical devices; Windows can swap their numbers after a replug) cannot be told apart, so they share one switch.
  A new device takes the next free slot, as before, and starts "on". No message pops up.
  The switch is kept for you, not for the project: the file %USERPROFILE%\Verdandi\midi_devices.conf. The standalone and every plug-in instance use the same file; a switch made in one is picked up by the others within about two seconds. A device that is off and unplugged leaves the list and is still off when you plug it in again.
  In the plug-in, SYSTEM > CONTROLS > MIDI MAP > DEVICE: a device that is off keeps its row and its text and shows "(OFF)" after the name. Nothing is opened for it, so a mapping that names it hears nothing until you switch the device on. DEVICE = ANY means every device that is on.
  A file from the P2r build keeps working: a device that was off as a whole stays off on every port (all three Midronome ports) until you switch one port on; then only that port changes, and the other ports of that device are written as off one by one. (A port of that device that is unplugged at that moment is not remembered.)
  If you switch a port in another program (the standalone, another plug-in instance), an open SYSTEM > DEVICES > MIDI page and an open MIDI MAP DEVICE row now show it by themselves within about two seconds.
  midi_ignore in audio.conf: the first time this build starts, the names in midi_ignore (for example midi_ignore=Midronome) are taken over into midi_devices.conf, so the Midronome shows "off". audio.conf is not changed or deleted. After that midi_ignore is not read any more on Windows: switch devices on the page instead.
