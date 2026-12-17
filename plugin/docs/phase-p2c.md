# Phase P2c: saved projects keep their state, restart fixes, grid fixes

Approach note, written before the code (CLAUDE.md rule). Branch `plugin` only. The standalone and macOS are not touched: every change is behind the companion flags.

## 1. What the owner saw, and what the code says

| Seen in Ableton (build 110a136) | Cause found in the code |
|---|---|
| After reopen: "Instance 3/4", script gone, a colour setting changed | The norns data folder is `companion\instance-N`, N = the order the instances were made in this Live process. It moves from session to session, so an instance meets another instance's folder (or an empty one). The instance **id** is stable (it is in the project). |
| After reopen: no script loaded even in a folder that had one | norns resumes a script only after a clean shutdown (`clean_shutdown`, set by SLEEP/RESTART). Closing a project ends the companion without that, so the script is not loaded. The standalone behaves the same on a power cut, but a project must come back as it was. |
| Second SYSTEM > RESTART: "the companion program ended (exit code 42)... Output is silent" | `kMaxRestarts = 1` and `restarts_` is only reset when the host activates the plug-in. Exit code 42 (norns' own "restart me", the standalone launcher restarts on it every time) is counted like a crash. The first restart uses the one allowed restart, the second is refused. |
| Device off/on in Live did not recover | The plug-in thread had ended in the failed state. Only `setActive(true)` started a new one. Live's device switch calls `setProcessing`, not `setActive`, so nothing started it. |
| Grid slots "none" after reopen | Not proved by logs (they are not in CI). Candidates: (a) Live gives the project state **after** the companion was started, so the companion started with an empty record and the plug-in later kept "v1"; (b) the choice made in the menu never reached the project. CI had only tested a record that was set from outside. P2c tests the whole path with the real companion: choose in the DEVICES menu code, save, close, reopen. |

## 2. What is built

1. **Folder by id.** `companion\id-<8 hex>\{home,logs}`. `instance-N` folders stay where they are, are never read, moved or deleted. A project from 110a136 starts in a fresh id folder (its settings were in the number folder, which cannot be matched to an id).
2. **Snapshot in the project.** The companion makes a text snapshot of settings only: `dust/data/system.state`, `system.mods`, `system.display`, `system.favorites`, `system.kbd_layout`, `system.pset`, the loaded script's `*.pset` and `pset-last.txt`, and `audio.conf`, `ui.conf` of the instance home. Size limit 192 KB. The plug-in keeps the newest one in the state chunk (new tag, old builds skip it). The text is kept as it is (norns writes the virtual `/home/we`, the same on every computer). On start the plug-in hands the snapshot to the companion, which writes back every file that is **missing** locally (so a fresh folder is filled completely; a file that is there is never overwritten, because it is newer than the project).
3. **Script on start.** In the plug-in's norns the script that was loaded is loaded again at start (also after a close without SLEEP). A sequencer that was running does not resume unless the script saves that itself.
4. **Restart.** Exit code 42 restarts at once, every time, not counted as a crash (a guard stops a loop of more than 10 in 30 s). A crash keeps one automatic retry; the counter is cleared after a start that stayed up 60 s. A companion that ended, failed or stopped is started again by `setActive(true)` **and** `setProcessing(true)`.
5. **State after start.** If the host gives the state after the companion was started and it differs (id, device record, snapshot), the companion is restarted once with the right state. The log says so.
6. **LEDs off on release** of a real grid (slot cleared, instance deleted, companion ends). Not on unplug.
7. Instance id collision (a duplicated track copies the id): the second instance gets a new id and its folder is filled from the snapshot.

## 3. Not built (decisions in DECISIONS.md)
Held devices in the GRID list, one shared audio folder, auto-saving live parameter values, folder cleanup, Q11/Q13/Q14 answers.

## 4. Tests
Unit: snapshot restore (C++), snapshot collection (Lua), plug-in state round trip with stand-in companion (snapshot, id collision, 42-restart policy). Real companion on the Windows runner: mode `persist` (script, params, mods, system settings and grid slots survive save/close/reopen; fresh folder restored from the snapshot), mode `restarts` (6 restarts in a row, then deactivate/activate). Not covered by CI: real Ableton, real grids, the owner's mods.

## Hands-on checks for the owner
See the report ("FOR THE OWNER") and `plugin/install/README-zip.txt`.

## Result of the CI runs
Build c1cab8f, run 50125384362: all jobs green (plug-in unit tests, real-companion chain steps 1/3 to 2g and 3/3, all standalone jobs, publish).
- Step 2f PERSIST (real companion, three sessions): script, params and pset, mods, system settings (screen contrast, mix output) and the grid and arc slots were identical after the reopen (B) and after the move to a fresh folder restored from the snapshot (C: 5 files restored).
- Step 2g RESTARTS (real companion): five SYSTEM > RESTART in a row, two crashes, recovery by the device switch and by deactivate / activate.
- Two earlier runs failed only because of mistakes in the CI script (PowerShell output captured into a variable; -7 vs -7.0 in a printout). No product code was changed for them.
- Not covered by CI: real Ableton, real grids and arcs, the owner's mods, a project saved by 110a136.

