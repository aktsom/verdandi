# Phase P2k: the Push read directly, F11 attached, a restart keeps the look

## Task 1: the plug-in reads real MIDI input ports
**Evidence (from the owner):** five slow Push nudges 2 s apart gave one message at the companion. Live passes on only changed values; a relative encoder repeats the value 1, so the repeats are lost before the plug-in. The P2j "CC reset" experiment had no effect: it is **off by default now** (`VERDANDI_CC_RESET=1` switches it on, for tests only). `VERDANDI_PUSH_TRACE=1` stays.

**Built:**
- The companion now uses the same WinMM backend as the standalone, but opens only the ports a mapping **names** (the DEVICE field of the global mapping, a control or an action). Nothing else is opened, so Live's own ports are not grabbed. `midi_monitor` has an allow list (`vmidi_monitor_set_allow`); the Lua side (`midimap_settings.lua` `host_ports_sync`) sends the names whenever the mapping is saved or loaded. The standalone's path (allow list NULL) is untouched.
- "Verdandi host" stays the default for new instances and keeps working; the PUSH 2 preset keeps choosing "Verdandi host" in the plug-in.
- The DEVICE list shows the real system ports that are not open yet as `NAME (CLOSED)`; choosing one opens it. In the plug-in ANY is shown as **ANY OPEN** (it means: every port that is open, not every port on the system).
- The log lists the system's input ports once per change: `midi: the system's input ports (WinMM index, name as Windows gives it): in0='…'` and `MIDI ports the plug-in opens: …`, so the real names and numbers with Live open and closed can be read from the log.

**Port naming (Windows):** with Ableton open "ABLETON PUSH 2 1" is Live's port and "ABLETON PUSH 2 2" the user port; with Ableton closed it is the other way round (the owner's finding). The WinMM names are "Ableton Push 2" and "MIDIIN2 (Ableton Push 2)", and the index order flips, so a stable user-port-vs-Live-port label cannot be derived from names alone. No guessed entry was added. The practical rule: the port that opens (not "busy") next to Live is the user port. The log lines above are for finding out more.

**Sharing with Live (the owner tested it by hand, P2l):** with "Track" ON in Live for "Ableton Push 2 (Port 2)" the plug-in opened ABLETON PUSH 2 2 with no "held by another program" message and the Push moved rows normally, in both orders (the plug-in opened it while Live already had it, and Live restarted first and then the plug-in opened it). So this Push's driver shares the port; some drivers allow only one program per port, and for those the port would report as held. Nothing has to be switched off in Live (the earlier "Track off" advice is withdrawn). The Push user port with Live open is "ABLETON PUSH 2 2"; with Live closed the numbering can be the other way round, so the log lines with the system's input ports are the way to check.
**Direct port result (the owner):** DEVICE = ABLETON PUSH 2 2 makes slow nudges work in the plug-in ("feels like the standalone"). F11 attached, a restart keeping window, mods and screen colour: verified by the owner.

**Tests:** `linux/tests/midi_allow_test.cpp` (allow list), `plugin/tests/midi_direct_port_test.cc` (5 single messages 200 ms apart arrive as 5, within 20 ms each; bursts of 40 in order), `linux/tests/midimap_page_test.lua` (device list, ANY OPEN, sync).
**Limit:** `midimap.conf` is restart-only in the snapshot (task 3); after a project reopen the DEVICE falls back to "Verdandi host", so the Push port must be chosen again.

## Task 2: F11 with the screen attached
**Cause:** `screen_window_event` handled F11 only when the screen window was open and the key belonged to it, and it swallowed the key in the attached case. **Fix:** F11 now gives the action SW_FULLSCREEN, which runs the same `fullscreen_control()` as the FULLSCREEN control: attached goes detached+fullscreen, the second press goes back to attached; from a detached window it enters and leaves fullscreen as before. Shift+F11 (border) unchanged. Test: `linux/tests/f11_attached_test.cc` (CI linux job). macOS is not changed.

## Task 3: a companion restart keeps the current settings
**Cause:** the companion's home is a borrowed pool folder; at each start the files of a previous tenant are moved aside and the settings rewritten from the snapshot. The snapshot lacked `box.conf` (look/colours), `midimap.conf` and `screen-window.conf`, so they were lost.
**Fix:** the snapshot has three restart-only entries (`restart/…`). The plug-in keeps them while it runs and gives them to a restarted companion, but **removes them when it saves a project** (`snap_text.h`), so what a project restores is unchanged.
**Restored on restart now:** system settings (mods, grid claims), audio, UI, colours/look, MIDI MAP settings, screen/main/grid/arc window size and position, the pin, the parameters, the last-used pset. The snapshot is made about every 3 s, so a change in the last seconds before a restart can still be missed.

## Task 4
- The four probe scripts (`probe_menu`, `probe_ui_look`, `probe_file_dialog`, `probe_detach`) click pixel positions of the old right-click menu. **Not adapted:** they run only in the `linux-tests` workflow (linux-port/windows-port branches, not `plugin`) and cannot be run here (no Xvfb/jackd), so a change would be unchecked.
- Later list (nothing built): one Windows installer for standalone and plug-in; Live macro parameters; a show/hide norns button in Live's header; shared mods list (design H); softcut stems.

## Why "Publish the zip" shows as skipped
That job (`standalone / Publish the zip to GitHub Releases`) comes from the called workflow `windows-m1.yml` and runs only on `linux-port`. On `plugin` the zips are published by plugin-p1.yml's own `publish` job (`plugin/ci/publish-release.sh`, `publish-standalone.sh`) to `plugin-test-latest`. The skip is expected and harmless.

## Not tested here
Ableton, a real Push or grids, real WinMM ports (no Windows), real keyboard/mouse, the Windows UI.
