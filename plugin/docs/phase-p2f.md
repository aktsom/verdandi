# Phase P2f: last used pset, window size, same script in two instances, the standalone's keys, Push 2 plan

Approach note. The standalone and macOS do not change: everything new is inert unless norns runs as the plug-in's companion (`VERDANDI_COMPANION_ACTIVE`, the companion's own `_norns.companion_*` functions, or code under `VERDANDI_COMPANION`). Nothing of the working-folder pool, the shared data and tape folders or the migration is touched (the owner proved them with ff466af).

## 1. The last used pset (item 1)

Diagnosis (certain, from the owner's log): the project recorded `@pset_read 1` and `@pset_last 2`. The pset the script read at start-up (mlre reads its default, pset 1) was recorded as "loaded"; norns' own "last used" (2, the pset that was only SAVED) was ignored, so after the reopen pset 1 was read and mlre's sample and grid state of pset 2 did not come back.

Change (`lua/core/companion_snapshot.lua`): the project records a third line `@pset_used N`, the pset last USED in this script, loaded or saved. It is noted by wrapping `ParamSet.read` and `ParamSet.write` (as the P2e wrapper already did for read): only a number that is read or written AFTER the script's start-up is done counts (`M.inited`, set when `Script.init` returns, cleared when a script is loaded: `norns.companion_script_loading`, one inert line in `core/script.lua`). The script's own start-up read of its default is therefore never a use and cannot win. After a reopen, the project's value is carried until the owner uses another pset, so a project that is reopened and saved again keeps it.

Apply order after the script's start-up: the pset to read is `@pset_used`; a project of an earlier build (no such line) uses norns' own last used (`pset-last.txt`) when that file exists and differs from the one the project had read (the owner's case), else the pset the project had read, else the P2e fallback (D-P2E-4). If the script has already read that very pset itself nothing is read twice. If the file is missing, the message "is not on this computer" is logged and the saved values are still applied. Then the saved values are applied, as before.

## 2. Window size and place (item 2)

The standalone already keeps the size and place of the norns window in `<home>\main-window.conf` (and the grid and arc windows in `grid-window.conf`, `arc-window.conf`) and puts them back at the next start, with the rule that a place no screen shows any more is not used (`ws_place`: the window then opens where the system puts it, on a visible screen; the size is limited to the largest screen). In the plug-in these files lived in the borrowed working folder, which is emptied (moved aside) when the next instance borrows it, so they never came back. Change: the three files are part of the project's snapshot as project entries (always written back at start, like `project-params.txt`; only these three names, only at the top of the home): `comp_snap.cc` and `M.files()`. The window code is the standalone's own, unchanged.

## 3. Same script in two instances (item 3)

Why the P2e warning did not show (found in the code): it went to the plug-in's status text and norns.log only, which the owner does not look at while using the norns window, and the status text is overwritten by the engine's later status. The registry itself (`companion\running`) works.

Change: (a) the warning is also drawn on the norns screen: three lines in a white box at the bottom, after the script's start-up is done (or 6 s after the load if it never finishes), for 12 s, then the script's own picture is drawn again (`norns.companion_warn`, `M.banner`, the Lua wrapper of `_norns.screen_update`); (b) it is logged ("WARNING: ... is already running in N other instance(s)"); (c) only for the main script (the code is in `Script.load`, mods and nb voices do not go through it), only in the plug-in, the script still loads and runs; (d) the registry cannot stick: unloading or a failed load removes the instance's entry (`companion_running("")`), a file whose program is gone, or whose number was used again by another program (told by the time), is ignored and deleted (`cshare_running`), and the entry is a delete-on-close file that the system removes however the program ends. Reloading the same script in the same instance never counts itself. Options for later (named data set per instance, capped backup of overwritten files) are in `DECISIONS.md` D-P2F-3.

## 4. The standalone's keys (item 4)

Diagnosis (certain): the mapping (1 2 3 = K1-K3, enter and space = K3, esc and backspace = K2, Q/W A/S Z/X = E1-E3, the arrows = E2/E3 in a script, Shift = 5 steps; and 5/6 T/Y G/H B/N for the virtual arc when its window is open) is Lua code in `lua/core/keyboard.lua`, the SAME file in both programs, but it only acts when `NORNS_HARDWARE_KEYS=1`. The standalone's launcher (`windows/launcher/verdandi.c`) sets it; the companion did not (P1 fix round 2 listed it as "compared, not added"). That is why typing, the arrows and F keys worked (they do not need it) and 1 2 3, Q W A S Z X did not. Change: `companion_engine_win.c` sets `NORNS_HARDWARE_KEYS=1` for norns, the same value and the same code path as the standalone; nothing else.

Keys the host could keep from a plug-in window: the norns window is the companion's own window (a separate program, not Live's plug-in window), so it receives the keys directly when it has the focus. Live's own shortcuts apply only when a Live window has the focus. The one thing Live can do is the "Computer MIDI Keyboard" which only plays notes when Live has the focus. Nothing was found that Live keeps from the norns window.

## 5. Push 2 plan (item 5): design only, `plugin/docs/design-next.md` section G.

## 6. Tests (CI, the real companion)

| What | How |
|---|---|
| pset last used a, b, c | Lua unit test of the snapshot module (all paths, plus the start-up read that must not win); real awake and mlre in `p2d-chain.ps1 -Mode psets`: the probe mod does what the menu does, the project is saved and reopened, the last `pset >> read:` line and `pset_last` must be the last used one |
| window files | C test of the restore (`comp_snap_test.cc`), Lua test of the snapshot; real norns: files written, project saved, working folders removed (another computer), project reopened: the files are back in the new working folder (`p2f-chain.ps1 -Mode keys`) |
| warning | C test of the registry (stale file, reused number, unload, same instance); `p2f-chain.ps1 -Mode warn`: two real instances at the same moment, same script (warning in the log, banner on the screen, both run), another script (none), first instance ended (none), killed instances (registry free), a saved project with the same script in two instances |
| keys | real norns: every key of the mapping goes through `keyboard.process`; `hardware_keys=true`, 1 2 3, enter, space, esc, backspace, Q W A S Z X, arrows, Shift |

Not proved by CI: Ableton, a real keyboard and window (the key events are sent to norns' key function, not typed), a monitor that is gone (the standalone's `ws_place` is the code used; it has its own unit tests), real grids, the owner's own scripts.

## CI results so far (run for 3e44287d)

- Pset chains (awake, mlre; cases a/b/c): passed. Warning chain with several real concurrent companions: passed (each host with its own plug-in number).
- Window files: the script of a fresh working folder reads all lines of main-window.conf (x=40, y=50, w=700, h=420) and grid-window.conf; one chain check was stale (old print format) and was removed.
- Keys: `hardware_keys=true` reaches norns; the first probe read the key events too early (norns delivers them from its main loop a moment later). The probe now waits one tick per key.
- Keys, second attempt (run 50388775321): the per-key probe printed nothing at all in the real companion although it passed in a stand-in. The probe now runs as one steady metro (no metro created inside a metro callback), reports errors, and the chain dumps the host output when the probe does not finish.
- The same run: `windows` (one timing check of the stand-in test host) and `companion` (submodule fetch timed out) failed once and passed on the single re-run.
- Keys, third attempt (run 50427606937): the diagnosis showed the script re-starting about every 3 s: the probe pressed K1 first, and on norns a short K1 opens the menu; the following K2/K3 then act in the menu and (as on hardware) start a script. So the key test is now ordered like a person would use it: all keys that reach the script first, K1 last (checks that the menu opens, then closes). This also tells the owner something real: in the plug-in, as in the standalone, key 1 is the menu key, not a script key.
- Keys, fourth attempt (run 50439845228): K2, K3, Enter, Keypad Enter, Space, Esc, Backspace and the K1 menu toggle all passed in the real companion; the window files came back in a fresh working folder (x=40 y=50 w=700 h=420; grid x=7 y=9); the warning chain passed. The knob keys gave no event on one press: norns' own encoder sensitivity in a script is 2 (the first step only counts, the second is delivered; Shift gave 2 for 5, the same rule), exactly as in the standalone, since the code is the same. The probe now presses a knob key twice and checks direction (and at least 5 steps with Shift).

## Final CI result: build 15c6e9b

Run 50451575021 (attempt 2): all jobs green. Attempt 1 failed once in the stand-in plug-in host test (`test_host.cpp:520`, "the kept companion was used again twice", a timing check; it also failed once on windows in the run before and passed on the single re-run each time) and the job passed on the re-run. Released on `plugin-test-latest` as `Verdandi-Companion-Test-15c6e9b.zip` (sha256 beda7bcd5cc73327d65ddfa67ac402c03ae821e1491c8f2c179862ac0793e501), with BUILD.txt. The 2f4ae4d and ff466af zips are still on the release; the c1cab8f zip is no longer there (the workflow does not delete anything; it was not on the release when this run published).
Proved in CI: pset last used (awake, mlre; cases a/b/c), window files back in a fresh working folder, warning with several real concurrent companions (five cases), 21 keys of the standalone mapping in a real norns of the plug-in. Not proved: real Ableton, real keyboard and window, a missing monitor, real grids, Push 2, the owner's scripts.
