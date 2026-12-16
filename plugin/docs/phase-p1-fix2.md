# Plugin P1, fix round 2: the companion never gets the SuperCollider extensions (MiPlaits)

Written before the code. "Sure" = read in the code or in the owner's logs. "Likely" = fits all evidence, not proven.

## What the owner saw (build 375f05a, Ableton Live 12.4.17, Windows 11)

- The round-1 visibility worked: the plug-in window and `engine-reason.txt` say why.
- norns up after 11.8 s, "sound engine still starting", failure after about 2 minutes. No firewall prompt. norns-companion and sclang in Task Manager, no scsynth.
- `engine-reason.txt`: "sclang compiled its classes but did not reach norns' start-up code: Execution warning: Class 'MiPlaits' not found".
- `sclang.log`: "Class 'MiPlaits' not found", then "ERROR: Message 'ar' not understood" in "FunctionDef in Method Meta_Emplaitress:initClass".
- The compiled folders were `<runtime>\supercollider\SCClassLibrary`, the two system Extensions folders, `<companion home>/.local/share/SuperCollider/Extensions` and `<companion home>/extensions`. None of them held mi-UGens.
- A file search finds MiPlaits in `<runtime>\extensions-seed\mi-UGens`, in the standalone's own `extensions-seed` and in the standalone's home `...\Verdandi\.local\share\SuperCollider\Extensions\mi-UGens`. NOT under `companion\instance-1\home`.

## Diagnosis

### 1. The companion has no seeding step at all (sure, about 95%)

What the standalone's launcher (`windows/launcher/verdandi.c`) does at EVERY start, before sclang:

| Step | Standalone launcher | Companion (`companion_engine_win.c`, round 1) |
|---|---|---|
| Copy `extensions-seed\<pack>` into `<home>\extensions` or, when `PACK-TARGET.txt` says "user" (mi-UGens), into `<home>\.local\share\SuperCollider\Extensions`. Replace by `PACK-ID.txt`, old folder moved to `disabled\`. | `seed_extensions()` | **none** |
| Plug-ins of the wrong kind (Linux, Mac, ARM `.scx`) moved to `disabled\` | `heal_plugins()` | none |
| Same class in two files, same plug-in in two folders | `run_dup_heal()` | none |
| First start: copy `dust-seed\code` into an empty `dust\code` | `seed_scripts()` | none (links the standalone's `dust\code` if it exists, else an empty folder) |
| `version.txt` into the home | yes | yes |
| `cache` folder | yes | no |
| sclang config with the include paths | `write_sclang_conf` | same text (the two copies are equal) |
| `SC_PLUGIN_PATH` | extensions, user folder | same |
| `HOME`, `NORNS_HOME`, `NORNS_PLATFORM`, `SDL_NO_SIGNAL_HANDLERS`, `VERDANDI_NULL_AUDIO`, `PATH` | yes | yes |
| `NORNS_HARDWARE_KEYS=1` | yes | no (see "compared, not added" below) |
| `VERDANDI_ROUND`, quit event, maiden vars | yes | no (standalone-only: restart rounds, the maiden web editor) |

What the companion did instead: it made a junction from its own `extensions` and `.local\share\SuperCollider\Extensions` to the STANDALONE'S folders, "when the standalone's folder exists and the companion's does not". So the companion only ever had extensions when the standalone had been started on that PC first.

### 2. A second trap in the same code (likely, about 50%)

`link_folder()` returned at once when the companion's folder already existed (`if (exists(mine)) return;`). A companion home that was made by an earlier build (P0, early P1) holds an EMPTY real folder `.local\share\SuperCollider\Extensions`; from then on the junction was never made, even with a populated standalone home. That matches "the standalone has mi-UGens, the companion's home has none" and a PC where the standalone was used first. I cannot prove which of the two (1 or 2) hit the owner's PC, and it does not matter: the fix covers both.

### 2b. The unexplained empty sclang.log of round 1 is most probably the same failure (likely, about 80%)
In round 1 the owner saw "SUPERCOLLIDER FAIL", an empty `sclang.log` and no scsynth. sclang stops at a class error and prints it, but the output then went to a file nobody flushed or read, and norns' own explanation could not find the log
(the `<home>\logs` junction was missing). Round 1 made the output visible; this round's log is the first that shows the real message. I said in round 1 that the cause was not proven; this is the best explanation and it fits every observation.

### 3. Why CI passed (sure)

The full chain of round 1 started a standalone in the real home first (`%USERPROFILE%\Verdandi`). The standalone's launcher seeded all packs there, and the companion's home (removed before the run) then got junctions to those populated folders. The check "does a fresh PC work" was never made: the companion's own seeding was never exercised, because it did not exist. I stated in round 1 that the standalone's home had to be populated for the junctions to point anywhere, and made CI populate it, which hid exactly this dependency.

### 4. Why the failure took 2 minutes (sure)

`Class 'MiPlaits' not found` is printed within seconds of starting sclang. Nothing looked at it: the companion waited for norns' start-up line and norns' own wait (150 s). Round 1 only made the reason visible at the end.

## What changes

1. **Seeding in the companion**, the same rules as the standalone's launcher (the same `pack_refresh.h`, `plugin_heal.h`), done in `vcomp_engine_prepare()` before sclang. The packs go to a **shared per-user folder** `%USERPROFILE%\Verdandi\companion\shared\` (`extensions\`, `user-extensions\`). Every instance's home gets junctions to it. Choice and reasons are in `DECISIONS.md` (D-P1-13). It does not depend on the standalone being installed or ever started.
2. **The links repair themselves**: a missing link is made; a link that leads elsewhere (the old links to the standalone's folders) is replaced; an empty real folder is replaced by the link; a non-empty real folder is moved to `companion\old\` (never deleted).
3. **Fail fast**: the sclang output reader sees "Class 'X' not found" and "ERROR ... initClass" lines. When the norns start-up is not reached 6 s after the class library is compiled, the engine is marked failed with a reason that names the missing class and the folders sclang compiled, and norns' wait ends at once (not after 150 s). The reason is shown in the plug-in window and on the norns screen.
4. **CI**: the full chain runs twice: a FRESH profile (`VERDANDI_HOME` = an empty folder, no standalone anywhere) and the populated one (standalone running in the real home, and the companion home in the stale state of 2: empty real folders). Both must prove a MiPlaits class check line, scsynth started, engine answering and non-silent audio from a MIDI note.

## Compared, not added

- `NORNS_HARDWARE_KEYS=1`: the standalone sets it so the keyboard keys act as the norns keys. In the plug-in the norns window is the companion's own window; leaving the key mapping as it is was decided in P1 and is not part of this failure.
- maiden, `WS_WRAPPER_ALLOWED_ORIGINS`, `VERDANDI_ROUND`, the quit event: standalone-only (web editor, restart rounds).
- The standalone's `dust\code` and `dust\audio` stay linked when the standalone's folders exist (the scripts the owner already has). On a PC without a standalone the companion gets `dust-seed\code` copied into its own `dust\code` (the standalone's first-start behaviour), so SELECT has something to show.

## What cannot be tested here

Ableton itself, a real PC without any Verdandi (CI's fresh profile is the closest: a new empty home, but a runner that has other software installed and an antivirus that may differ), the owner's disk speed.

## Found by the first CI run of this round
- Fresh profile and populated-with-stale-home: both passed (MiPlaits compiled, scsynth started, engine answered, MIDI note made sound). The replay of a failing sclang log passed too.
- The "missing extensions" scenario first used a class that fails in `initClass`: `VerdandiSafeInit.sc` catches that ("start-up goes on"), so sclang reached norns' start-up and the engine came up; the scenario was wrong, not the detection.
  The owner's trace says "FunctionDef in Method Meta_Emplaitress:initClass": an error inside a `StartUp.add { }` function, which is NOT caught and stops the other start-up functions, norns' own among them. The probe now does that. If a runner still lets sclang through, the script says so
  plainly (a NOTE, no false green claim) and the fast failure rests on the replay test.
- Second CI run: sclang printed the error of the probe's StartUp function (`Function:doOnStartUp`) but AFTER norns' own start-up function had run, so the engine came up and the script printed its NOTE (the step itself also exited 1 because the test host's exit code was
  passed through: fixed with an explicit `exit 0` after the checks). The probe now puts its function at the FRONT of `StartUp.objects`, so norns' start-up is skipped, as in the owner's trace.
