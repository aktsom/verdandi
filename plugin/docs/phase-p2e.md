# Phase P2e: reusable working folders, shared plug-in data and tape, pset reload, design notes

Approach note. The standalone and macOS behaviour do not change: everything new is inert unless norns runs as the plug-in's companion (`VERDANDI_COMPANION_ACTIVE`, the companion's own C functions `_norns.companion_*`, or code under `VERDANDI_COMPANION`). Stability first: the simplest design that cannot lose or corrupt the owner's data. Nothing is deleted anywhere.

## 1. The layout (all under `%USERPROFILE%\Verdandi\companion`)

| folder | what | shared? |
|---|---|---|
| `instances\norns 01`, `norns 02`, ... | the working folders: a running instance borrows one (`home\`, `logs\`, `previous-state\`, `last-used.txt`, `.lock`) | one instance at a time |
| `data\` | script data and psets (`dust\data` of every instance leads here) | all plug-in instances |
| `tape\` | recordings (`dust\tape` leads here) | all plug-in instances |
| `shared\` | extensions, user-extensions, `audio` (when no standalone), `code` (when no standalone) | all |
| `old\` | the folders of the earlier layout, moved here at the first start | nobody |
| `running\` | one small file per instance and script (gone when the program ends): the "same script is running elsewhere" warning | |

Scripts (`dust\code`) and samples (`dust\audio`) stay linked to the standalone's `Verdandi\dust` when it has them, as before. Without a standalone they lead to `shared\code` and `shared\audio`.

## 2. The pool (item 1 a, d)

`pool_borrow()` (`companion_engine_win.c`) goes through `norns 01`, `norns 02`, ... and takes the first one whose `.lock` file it can open with NO sharing (`CreateFileW`, share mode 0). It keeps the handle until the program ends. The operating system closes the handle when the program ends in ANY way (closed, crashed, killed), so a folder is never "in use for ever" and no file has to be cleaned up or checked for a stale process id. A new folder is made only when every existing one is locked, so the number of folders is the most instances that ever ran at once. Two programs that start at the same moment: the lock decides, the second one takes the next folder.

A borrowed folder holds no data of the owner: the project holds the instance's state. What the previous tenant left of its own state (the FILES in `home\` and in `home\system\`: `audio.conf`, `ui.conf`, window files, `project-*.txt`, `system.*`) is MOVED into `previous-state\` of that folder (one generation, a file of the same name there is replaced). No folder is entered, no link can lead the move anywhere, nothing is deleted. Then the project's snapshot is written into the (now empty) folder by the same code as before (`csn_restore`).

The links in `home\dust` (`code`, `audio`, `data`, `tape`) and in `home` (`logs`, `norns`, `extensions`, ...) are made again at every start (`link_to`: only the link is removed, never what it leads to), so a folder that moved or a standalone that appeared later is followed.

## 2b. A home without a blank

The folder name "norns 01" has a blank. Scripts run shell commands on `/home/we/...` (`mkdir -p`, `cp`, `rm`); in CI mlre's session folder (made by `os.execute("mkdir -p ...")`) was not made inside a path with a blank, and a script's data folder was not either. Norns therefore gets HOME through a junction without a blank, `companion\h\n01`, that leads to `<working folder>\home` (the files are in the working folder; the link is only a name). The script data folder is also made with the system call (`_norns.companion_mkdir`), not only with the shell.

## 3. System files per instance, shared data (item 1 c)

Options considered: (1) keep `dust\data` per instance and send only `norns.state.data` to a shared folder: scripts and mods that use `_path.data` directly would write per instance; (2) `dust\data` is the shared folder and the system's own files move. Chosen: (2). `_path.data` is the shared folder, so everything a script or mod saves in `_path.data` or `norns.state.data` is shared; the files that belong to ONE instance (`system.state`, `system.mods`, `system.display`, `system.favorites`, `system.kbd_layout`, `system.pset`) are at `<home>\system\`. In Lua: new `_path.system` (`lua/core/config.lua`; in the standalone it is `_path.data`, so nothing changes there); `state.lua` and `menu/reset.lua` use it. The snapshot keeps the names `dust/data/system.*` (projects saved by earlier builds read the same way) and the restore (`comp_snap.cc`) writes them to `<home>\system\`. A file named `system.something` in the shared data is never written by norns.

## 4. Pset reload (item 2)

Cause of "pset read: none" in the owner's log (diagnosis, with the confidence in the report): the project records `@pset_read` only when `ParamSet.read` ran with a number in the CURRENT run of the script. A pset loaded in an earlier run (or by a script that reads a path) is not recorded, and a project that is reopened and saved again forgot it (the script did not load the pset itself: mlre's `pset_load` default is off). Built: (a) a pset read by a path of the script's own data folder (`<data>/<name>-NN.pset`) counts; (b) the number the project had is carried until the script reads one itself, so reopen-save-reopen keeps it; (c) when the project has NO record of a load (saved by an earlier build) but the script has a last pset (`pset-last.txt`), that pset is read through the normal `params:read(n)` (the script's own callback runs: mlre loads its session), then the saved values are applied on top; (d) a pset that is not on this computer is reported in `norns.log` ("is not on this computer") and the values are still applied. The data folder is shared now, so a pset written by one instance is found by the next one.

## 5. Shared tape and data without clashes (item 3)

`comp_share.c` (Windows only): `cshare_claim` creates the recording's file with "must not exist" in one step; when the name is taken the claimed name gets date, time and a counter (`0007-20260601-142233-1.wav`). Lua: `audio.tape_record_open` claims the name first (plug-in only; `cshare_claim_tape`): a file written by the SAME instance keeps its name (as on norns), a file of another instance or of an unknown writer gets the dated name; the writer is recorded per name in `companion\tape-owners`. `cshare_replace`: a pset (and `pset-last.txt`) is written under a unique temporary name and replaces the real file with `MoveFileEx` in one step (waits up to 2 s if the file is open; as a last resort copies over it): a half-written file is never seen. Two instances that run the same script share its data: the later save wins as on any norns, and when a script is loaded that another instance already runs the status window says so (`cshare_running`: a file per script and program, gone when the program ends).

## 6. Migration (item 1 e)

At the first start: every `companion\id-*` and `companion\instance-*` folder is renamed into `companion\old\` (nothing is deleted, a name that is in `old` gets `-2`). A folder that a program of the earlier build still uses cannot be moved and is tried again next time. From each moved folder (newest first) the SCRIPT DATA (`home\dust\data\...`, except the root files `system.*`) is COPIED into `companion\data` where the file name is free; a file that is in `data` is never overwritten, a file over 256 MB stays in old (the log counts both). What stays in `old` only: tape recordings, the system files, old logs, the files of the home. Psets, tape and mlre session files: the psets and sessions are in the shared data after the first start (copies); the originals stay in `old`. Projects saved by earlier builds open as before: the snapshot restores them into the borrowed folder.

## 7. Tests

Local: Lua suite (150), snapshot Lua test (65 checks), C++ restore test (28), cross-compile check of all changed C/C++ for Windows. CI on Windows (real programs): `comp_share_test.exe` (two processes claim 600 names, replace one file 600 times while it is read, register one script, a kill); `p2e-chain.ps1 -Mode pool` (50 in a row: one folder; 12 at once: 12; five at once: the lowest five, still 12; a kill frees the folder; a standalone's files unchanged; migration with files); `-Mode session` (a real norns, two instances in turn: shared data, a pset through the real `ParamSet:write`, tape claims, system files in the working folder); the P2d params chains for awake and mlre (control, reopen, move) and the persist/restart chains were moved to the new layout.

Not covered by CI and not proved: Ableton, real grids and arcs, the owner's scripts, two real norns running at the same moment (the writes are tested with two processes, the pool with the real companion's start code), an antivirus program or Windows Defender holding a file, a network or synchronised profile folder.

## 8. CI results
Run 50238694811 (commit ff466af), all jobs green. The standalone headless job failed once at the very start (scsynth stopped by itself, a standalone-only start-up problem, not touched by P2e) and passed on the one allowed re-run. Companion checks passed: pool (50 in a row use one folder, 12 at once use 12, reuse, kill frees the folder), shared data and tape claims, migration, standalone files untouched, full chains, state and p2d chains, mlre params. After two sessions one after the other only `norns 01` exists. Zip sha256 181e95b12cfd172a57acac27a3164485d3869fb028392afa0ed5bc1380cc2c20.
