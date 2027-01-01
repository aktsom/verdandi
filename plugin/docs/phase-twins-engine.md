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
