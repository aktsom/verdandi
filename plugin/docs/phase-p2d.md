# Phase P2d: saved params applied after reopen, shared samples with per-instance tape, small fixes, design notes

Approach note, written before the code. The standalone and macOS behaviour do not change: every change is inert unless norns runs as the plug-in's companion (`VERDANDI_COMPANION_ACTIVE`, `_norns.companion_snapshot_put`, `#ifdef VERDANDI_COMPANION`).

## 1. Apply the saved params after a reopen

What the owner saw: after save, close and reopen, mlre was loaded again (P2c) but its params and the loaded pset were not applied. Cause: P2c keeps the *pset files* and `pset-last.txt` in the snapshot, but norns itself reads a pset only when a script asks for it (`params:default()`) or the menu does. mlre does not ask. Edits made after loading a pset were never kept anywhere.

What is built:
- The snapshot gets one more entry, made live from the running script: `project-params.txt`. It lists the saved value of every param that a pset would write (the same rule as `ParamSet:write`: has an id, `save` is set, not a trigger, not a separator), the script it belongs to, and which pset number the script has read in this run (norns' `ParamSet.read` is wrapped, only in the plug-in, to note the number; the menu and `params:default()` both go through it).
- On the next start the companion writes that entry into the instance home (always, it is the project's own state; nothing else is overwritten). `state.resume` reads it when it resumes the script and deletes the file at once, so a later restart (SYSTEM > RESTART, which clears the script) never applies it.
- The apply waits for the script's start-up. The script's own `init` has returned when `Script.init` ends (norns calls a small hook there). Scripts also set defaults late (`clock.run`, metros, `params:bang()` after a delay). Rule: apply when `init` is done AND at least 2 s have passed AND the param values did not change between two checks one second apart; at the latest 10 s after `init`. If another script is loaded, nothing is applied (logged). There is no time limit for the `init` itself: while a script has not finished its start-up (for example an engine that does not load) the snapshot keeps the saved values as they were, so a project saved in that state does not lose them.
- Apply, in this order, exactly as norns does a pset load: (1) if the project had a pset read and the script has not read that number itself during start-up, `params:read(n)` (runs the script's `action_read`, e.g. mlre loads its session), and `pset-last` is set to n as the menu does; (2) every saved value that differs from the current one is set with `param:set(value)` (not silent: the actions run as they do for a pset), in param order. Edits made after the pset load come back through (2).
- Not kept: files that a script's own pset callback needs besides the `.pset` (mlre's `sessions/NN/*.wav`, `*_session.data`). They stay in the instance's folder; on a fresh computer they are missing and the script says so itself. This is in the docs.
- The tick that makes the snapshot is now every 1 s (was 3 s); the snapshot is still collected every 3rd tick.

## 2. Shared samples, tape per instance (Q13)
- `dust\audio` of every instance leads to ONE sample library: the standalone's `dust\audio` when it exists (as before), else the shared plug-in folder `companion\shared\audio` (new, next to `shared\extensions`).
- Tape: `_path.tape` is `<instance home>\dust\tape` in the plug-in (the instance's own real folder, inside its id folder), so two instances never write into the same folder. The TAPE page lists the instance's own recordings only.
- Nothing is moved or deleted. An instance folder from an earlier build keeps what it has: a `dust\audio` that is a link keeps leading where it led (the standalone's library, so earlier tape recordings stay in `audio\tape` there); a real, non-empty `dust\audio` of an older instance is left as it is (it is that instance's own library; the log says so). An empty real one is replaced by the link.

## 3. Small fixes
- a) PIN is carried in the snapshot as a second live entry (`project-window.txt`, `pin=1`); the companion restores it before its window opens. The standalone's "starts off, never saved" rule is untouched (the code only runs in the companion).
- b) The mark of a held device on the norns screen is "(in use by 1)".

## 4. Design notes only: `plugin/docs/design-next.md`.

## Tests
- Lua (lua5.3): snapshot entries, apply order and rules, hold, wrong script, pset wrapper, tick, pin entry.
- C++: path whitelist and always-overwrite of the two project entries.
- Real companion in CI: mlre and awake at pinned commits (public repositories), a probe mod does the "owner's hands" (set params, save a pset, load it, edit more) and reads everything back after a reopen and in a fresh folder; a folders mode with two ids (and a standalone's audio folder case) checks the layout and that tape files land in separate folders.
- Host test with the stand-in companion: nothing new needed on the plug-in side (the snapshot already travels).

## Result of the CI runs
Build 2f4ae4d, run 50179218852: all jobs green (plug-in unit tests, real-companion chain steps 1/3 to 2j and 3/3, all standalone jobs, publish). Release published 02:34 Oslo time, c1cab8f and 110a136 zips still on it.
- 2h PARAMS awake (pinned 19c68fe): control without the apply shows the problem (probability 77 and scale_mode 5 instead of the saved 33 and 4); with the apply, the reopen and the move to a fresh folder give the saved values.
- 2i PARAMS mlre (pinned ba88531, 521 params): control shows defaults; reopen and move give the saved values. In the fresh folder mlre's own pset callback fails (its session files are not in the project); the values are applied all the same.
- 2j FOLDERS: shared library for two instances, tape files in separate folders, standalone's audio folder used when it exists, an old real audio folder kept with its files, PIN restored and carried into the project state.
- Not covered by CI: real Ableton, real grids, the owner's own scripts.
