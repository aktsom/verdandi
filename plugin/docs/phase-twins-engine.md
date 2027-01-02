# Phase twins-engine: the engine of the script twins on Windows (and Linux), approach note

Decided by the owner (this task): **option C** for the engine, **option E** for the installer, the Linux copy fix, a per-instance OSC reply port. Written before the code.

## The problem
The script twins (`dust/code/twins`, by its author) carries its own SuperCollider engine in `lib/plugin`: C++ source (`Twins.cpp` + headers), the class file `Twins.sc.in` and prebuilt `.so` files for Linux. On Windows there is no prebuilt file, and twins has **no licence** (no LICENSE file in the repository or its history; the README only credits GPL-3.0 / MIT parts of *other* people's code). Nobody but the author may redistribute it, and a compiled engine is a copy of it.

## Option C: build it on the owner's own PC
* **Nothing compiled from twins is ever in a zip, a CI artifact, a public cache or the repository.** CI runs the recipe on a pinned copy of twins as a test and throws the result away (`.github/workflows/plugin-twins-recipe.yml`, no upload step).
* `windows/twins/twins-engine.exe` (portable C, `twins_engine.h`, tested on Linux in `linux/tests/twins_engine_test.sh`) is called before sclang starts, in the launcher (standalone) and the companion (every plug-in instance). It hashes what the engine is compiled from (`Twins.cpp`, `Twins.sc.in`, `build.sh`, the headers except the generated `keys.h`, and the `vk`/`gk`/`VOX`/`MEM` part of `lib/engine_twins.sc`, plus a recipe version). Match: the compiled `Twins.scx` and the script's own `Twins.sc.in` (as `Twins.sc`) are put in the home as a **pair**. Mismatch: both are removed (only ours, marked by `PACK-ID.txt`) so a class file that does not match the compiled engine is never loaded, and the build is started.
* `windows/twins/twins-build.ps1` is the worker: one per PC (exclusive `build.lock`), low priority, no window, separate process. It downloads the pinned MSYS2 compiler packages (set `twins` of `windows/ci/msys2-packages.lock`, sha256 checked) into a temp folder, unpacks them with the shipped `zstd.exe` and Windows' `tar.exe`, compiles with the flags of twins' own `build.sh` (x86_64, plus a static link for Windows; the Linux-only `.symver` line of `dsp.h` is removed in a *copy*), and keeps only `Twins.scx` (about 300 KB) and a manifest in `%USERPROFILE%\Verdandi\twins-engine\TwinsEngine` (the same layout a shipped pack would have: switching to a shipped build later, if the author grants a licence, only means putting a pack there). The temp folder is always deleted; no half-built files; a failure writes `status.txt` with a plain reason (`nonet`, `download`, `compile`, `tools`, ...).
* The SuperCollider plug-in headers (GPL-3.0, pinned tag/commit) ship in the zip (`twins\sc-headers`); the compiler does not.

## Option E: the wrapper
`lua/core/twins_shim.lua` loads twins' real `lib/installer.lua` unchanged and answers only the three Windows-specific command patterns (the `od` architecture probe, the `cmp` installed check, the install block). twins' own screens and update flow stay real. If the installer is not recognised (twins changed those strings) a clear message is shown and the details go to the log. twins' files are never edited.

## Linux
The new Twins engine ships prebuilt `.so` for x86_64; `linux/twins-engine.sh` copies `Twins.sc.in`/`Twins.so.in` into the SuperCollider extensions before sclang starts (as `twins-grain.sh` did for the old engine).

## OSC replies
The engine sends `/twins/*` to a hard-coded `127.0.0.1:10111`. In the plug-in every instance has its own matron port; the engine's class library is given a per-instance redirect (like the existing 57120 one), so replies never reach a running standalone or another instance.

## Not testable here
Compiling on Windows, Live, the owner's PC, real sound: CI and the owner (HARDWARE-CHECKLIST).


## What you see on a twins update, and which file is the record (corrected)
- A normal update of twins (its engine source changed) shows "Building Twins Engine" with the steps of the build, then twins' own "Engine Installed" and its restart prompt. After the restart twins plays.
- "Twins Engine Changed" is **not** the normal case. It appears only when the rebuild fails (a compile error, PowerShell cannot start the build, or the source cannot be read). Other failures have their own texts ("No Internet", "Download Failed", "Engine Build Failed", "Engine Build Stopped").
- The record of what was built is `twins-engine.txt` (its `hash=` line) in the **state folder**, `%USERPROFILE%\Verdandi\twins-engine\TwinsEngine\`. Only this one is compared with the script's source hash (`cmd_sync` in `windows/twins/twins-engine.c`). To simulate an update on purpose, change one character of that hash (a Verdandi file, never a twins file) and start the plug-in or the standalone again.
- The folder `extensions\TwinsEngine` of a home is only a working copy for sclang (`Twins.scx`, and copies of the manifest and the pack files). The manifest copy there is not compared with anything and sclang does not read it. The copy is put back (`tw_pair_install`, copy if different) each time `sync` runs: when a plug-in instance or the standalone starts. A copy deleted while it runs stays missing until the next start. A missing manifest copy is harmless for the sound; a missing `Twins.scx` there (or `Twins.sc` in the user extensions `twins` folder) would leave twins without its engine until the next start puts them back.

## Random tapes on Windows (the `nice find` fix)
- twins scans its sample library with `nice -n 10 find '<dust>/audio/' ... > /tmp/twins_audio_files.txt`. The `nice` stand-in (`windows/shims/shim_win.c`) asked Windows for a program called `find` first, and Windows has `System32\find.exe` (a text search): nothing was listed, so random tapes did nothing, without a message.
- The stand-in now runs a name from a short list (`shim_prefers_busybox` in `shim_logic.h`: only `find`) through the bundled busybox first, when it was written as a plain name. `find.exe` or a path is still that program. Only `find` is on the list because nothing else in twins runs a clashing name through `nice`; other names are added only when a script needs them. The change is in Windows-only files.
- The library: the standalone reads `%USERPROFILE%\Verdandi\dust\audio`. The plug-in instance's `dust\audio` is a junction (`link_to` in `companion_engine_win.c`) to the standalone's `dust\audio` when that folder exists, else to `companion\shared\audio`. So the plug-in reads the owner's library when the standalone has ever been started on that PC (its folder exists). The recordings (`dust\tape`) of the plug-in are a separate shared folder (`companion\tape`), not inside `dust\audio`; twins' scan looks only inside `dust\audio`.
- CI: the smoke test of the standalone on a clean Windows machine runs the same scan command on a small library (4 sample files, one hidden folder, one text file) and requires a list of exactly the 4 files; it also scans the same library through a junction (reported in the log, not required).


## Install stall, copy in use, Try again (D-TWINS-5, -6, -7)
See `plugin/DECISIONS.md`. Files: `matron/src/platform/windows/sidecar_job.h` (new), `sidecar_shell_win.cpp` (one line), `windows/twins/twins-engine.c`, `twins_engine.h`, `twins_hook.h`, `lua/core/twins_shim.lua` (gated on `VERDANDI_TWINS_STATE`), `companion_engine_win.c` (one message), `plugin/src/link.cpp` (a log text, Windows only). Tests: `linux/tests/twins_engine_test.sh`, `twins_shim_test.lua`, the recipe workflow (`jobrun.c`, a loaded DLL).
