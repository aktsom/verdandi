# M49 (CI only): the Windows build inputs are pinned, and checked loudly

The program does not change: same source, same zip contents as the green build ec36352 (the same files, including SDL3.dll). Files: `windows/ci/` (the lock, `msys2-pin.sh`, `pin-lib.sh`, `pins.env`, `merge-lock.py`, `checks-green.sh`, edits to the build scripts), `.github/workflows/windows-m1.yml`, the new `windows-update-pins.yml`, two tests. The inventory of what the build takes from outside and what is pinned is in **`docs/port/PINS.md`**; how to update the pins is there too.

## Why
On 2026-11-29 windows-m1 failed on unchanged code (docs/port/phase-m48.md): the build installed the newest MSYS2 packages on every run; MSYS2's SDL2 became sdl2-compat (a layer over SDL3), the zip had no SDL3.dll and norns.exe never started. The same code built a week later must give the same program.

## What was done
1. **MSYS2 UCRT64 packages (89):** `windows/ci/msys2-packages.lock` has the exact version and the sha256 of every package file of the green build ec36352, and which job needs it (norns: 89, asio: 50). `windows/ci/msys2-pin.sh install <job>` downloads those files from the MSYS2 archive (`repo.msys2.org`, then `mirror.msys2.org`), checks their sha256 and installs them in one `pacman -U`; the jobs no longer name packages for setup-msys2 or `pacman -S` (msys2-deps.sh only checks them with `MSYS2_PINNED=1`). `msys2-pin.sh check` runs after the install and again after the build: any installed UCRT64 package whose version differs from the lock, or that is not in the lock, or a pinned one that is missing, stops the job with `PIN MISMATCH: <package>: pinned <v1>, installed <v2>`. The first run with the lock (windows-m1 run 46317591791): all 89 files were downloaded from the archive, the check passed twice.
2. **Other inputs** (`windows/ci/pins.env`, `pin-lib.sh`): the commits of SuperCollider (Version-3.14.1), sc3-plugins, mi-UGens (was the moving branch `main`), portedplugins and libmonome; the sha256 of the FFTW zip, of MinGit (a named release instead of "the latest") and of busybox.exe (a source whose file differs is refused, the next is tried); every GitHub action by commit; Go 1.24.13. A mismatch stops the step with `PIN MISMATCH: <what>: pinned ..., got ...`.
3. **Update on purpose:** the workflow `windows-update-pins` (started by hand): newest packages -> candidate lock -> the whole windows-m1 with it (nothing published) -> only when every check is green (`checks-green.sh`) a commit to linux-port that lists what changed. See `docs/port/PINS.md`. It could not be run before this commit was pushed: its first run is the owner's or the next session's check.
4. **Unpinned, on purpose:** the MSYS2 base tools (git, make, perl, ...: not in the program; versions in the job log) and the runner image label `windows-2022` (it moves; the build prints a note when the image is not the one of the lock).

## Tests (`docs/port/phase-m49-without.txt`)
`linux/tests/msys2_pin_test.sh` (fake pacman and curl): the check stops naming package, pinned and installed version for a changed entry, a package that is not in the lock, a pinned one that is missing; install with the right and a wrong sha256, the set of a job only, the next download place, a lock line without sha256; the real lock is well formed and has SDL3 and sdl2-compat; the workflow installs from the lock. `linux/tests/pins_test.sh`: `pin_commit` (also a branch that moved is fetched back), `pin_sha256`, `pins.env`, the scripts use the pins, every action by commit, Go exact, the update workflow only by hand and committing only when green, `merge-lock.py`, `checks-green.sh`. Both fail on the files of before.

## What the CI showed
Run 46317591791 (36acddc8, the first with the lock, still learning the hashes): the pinned install worked on both jobs; the run printed `PIN-LEARN` lines with the sha256 of the 89 files, the SuperCollider commit 426edf6d..., the libmonome commit dfff2bec..., the FFTW sha256: they are in the lock and in pins.env now, and the build requires them.

## The second run (windows-m1 run 46320142087, commit 02e11e6f, the strict pins)
Every pin held (the 89 and 50 package files matched their sha256, SuperCollider, libmonome, FFTW and MinGit matched; the installed packages equalled the lock twice per job) and 129 of 130 checks passed. One failed: `m20-check-asio-reopen`: its probe was refused ("WinError 10061") right after "asio-reopen-refused-goes-back ok" while the launcher log shows a normal end by `--exit-after=85` and no crash: on a slower runner the case's several driver reopenings need more than the 85 seconds the program is given, so the program ended before the probe's last step. Not a pin problem (the same check passed on ec36352 and earlier runs). Fix: the case `reopen` gets `--exit-after=140`, as the `vanish` case has (smoke-m1.sh); every check of the case is unchanged. Because a check failed, `windows-latest` was left as it was (ec36352, the same program); the per-commit release `windows-02e11e6` was published.

## Third run (e2d3a25): one probe wait too short

The run on e2d3a25 passed 129 of 130 checks. The failed one was `m10-check-twins-engine`, scenario `extlong`
(the sample under the 237-character path): the probe waited 30 s for the answer of `params:set('1sample', ...)` and
did not get it. The server answered every `serverRunning` probe afterwards (`twins-alive-*` all ok), norns.exe ended
normally with exit code 0 and there was no minidump, so this was no crash. The same step passed on ec36352 and 02e11e6.
The wait for that answer is now 120 s (`windows/ci/maiden_probe.py`). The check itself is unchanged: the answer must
come and the server must live. Because the release job leaves `windows-latest` alone when a check fails, the
windows-latest release still holds ec36352; the zip of e2d3a25 is published as `windows-e2d3a25` only.

## Result on 510d362 (all green)

- windows-m1: **130 passed, 0 failed, 1 skipped**; the release job replaced `windows-latest` (0.10.22, 510d362).
- Zip compared with the ec36352 zip: the same 1674 files, `SDL3.dll` included. The MSYS2 DLLs are byte-identical.
  What is built in the run (norns.exe, Verdandi.exe, libportaudio.dll, the SuperCollider binaries, the plug-in
  .scx files, the text files with the build id) differs byte for byte but has the same sizes; a new compile gives
  different bytes.
- The `SOURCE-REVISION.txt` of sc3-plugins, mi-UGens and PortedPlugins equal the pinned commits in `windows/ci/pins.env`.
- linux-tests on 510d362f: all six shards green.
- Not yet run: `windows-update-pins.yml` (manual; about 3 h).
