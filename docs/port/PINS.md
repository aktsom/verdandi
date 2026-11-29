# What the Windows build takes from outside, and how it is pinned (M49)

**The rule:** the same source, built a week later, must give the same program. On 2026-11-29 windows-m1 failed on unchanged code because the build installed the newest MSYS2 packages on every run (MSYS2's SDL2 had become sdl2-compat, which needs SDL3.dll; expat, libffi, zstd and ca-certificates changed too). Since M49 everything that goes into the program is named exactly, and the build stops loudly when something is not what was named.

## The inventory (as of M49) and what is pinned

| Input | Where it comes from | Pinned? | How |
|---|---|---|---|
| MSYS2 UCRT64 packages (89: gcc, cmake, ninja, cairo, SDL2/sdl2-compat, SDL3, freetype, ... and their dependencies) | the MSYS2 repository, newest on every run (before M49) | **yes** | `windows/ci/msys2-packages.lock`: exact version and sha256 of every package file, and which job needs it; `windows/ci/msys2-pin.sh install <job>` downloads those files from the MSYS2 archive (`repo.msys2.org`, then its mirror) and installs them in one `pacman -U`; `msys2-pin.sh check` stops the job when anything else is installed |
| MSYS2 base and tools (`msys` repository: git, base-devel, make, perl, openssh, ...) | the installer of setup-msys2 and the newest packages | **no** | build tools that do not enter the program (the zip holds no file of them); their versions are in the job log. The compiled program depends on the UCRT64 packages only |
| GitHub Actions (checkout, upload/download-artifact, setup-go, setup-msys2, msvc-dev-cmd) | moving major tags (`@v4`) | **yes** | every `uses:` is a commit hash with the version in a comment (the hashes of the green run of ec36352) |
| Go for maiden | `setup-go` with `1.24` (the newest 1.24.x) | **yes** | `1.24.13` |
| maiden source, node, yarn | git commit `2e64f7d5...`, node v16.20.2 (SHASUMS checked), yarn 1.22.22 with `--frozen-lockfile` | already pinned | `build-maiden.sh` |
| maiden's Go modules and npm packages | `go.sum` and `yarn.lock` of the pinned commit | already pinned | the lock files of the project |
| SuperCollider 3.14.1 | git tag `Version-3.14.1` | **yes** | the commit in `windows/ci/pins.env` (`SC_COMMIT`), checked after the clone |
| FFTW (a prebuilt zip) | fftw.org | **yes** | its sha256 (`FFTW_SHA256`) |
| sc3-plugins, mi-UGens, portedplugins | tag, **branch main** (mi-UGens), tag | **yes** | the commits `SC3P_COMMIT`, `MIUGENS_COMMIT`, `PORTEDPLUGINS_COMMIT` (those of the green zip) |
| NamAmp | not built (NAMAMP_URL empty) | n/a | |
| Lua 5.3.6, libmonome 1.4.9 | git tags | Lua already (commit), libmonome **yes** | `LUA_COMMIT` in msys2-deps.sh, `LIBMONOME_COMMIT` |
| PortAudio and the ASIO SDK | git commits | already pinned | `PA_COMMIT`, `ASIO_SDK_COMMIT` in build-portaudio-asio.sh |
| MinGit | "the latest release" of git-for-windows | **yes** | the release `v2.56.1.windows.1`, its sha256 |
| busybox-w32 | frippery.org "latest", then GitHub, then the previous release of this program | **yes** | the sha256 of the busybox.exe of ec36352; a source whose file differs is refused and the next source is tried |
| The runner image | the label `windows-2022` (moves with GitHub's image updates) | **no** | cannot be pinned by a label; the build prints the image version and `msys2-pin.sh` says when it is not the one of the lock (image 20261123.376.1). It supplies MSVC, the Windows SDK, vcpkg (SuperCollider) and Git Bash |
| The Linux runner for maiden and the tools | `ubuntu-latest` | **no** | only runs `go`, `curl`, `node` as pinned above |

## When a pin does not match
The build stops early with a message that names the thing, the pinned value and the value found, for example
`PIN MISMATCH: mingw-w64-ucrt-x86_64-zlib: pinned 1.4-2, installed 1.4-3` (`msys2-pin.sh check`), or
`PIN MISMATCH: SuperCollider Version-3.14.1: pinned commit X, got Y` (`pin-lib.sh`), or `... pinned sha256 X, got Y`.
Nothing is then updated by itself. If the MSYS2 archive no longer has a file, the download fails with its name (`could not download <file> from any of: ...`); keep a copy of the files (below) or take newer packages on purpose.

## Taking newer packages on purpose: the workflow "windows-update-pins"
Actions > windows-update-pins > Run workflow (on the branch linux-port). It
1. installs the **newest** UCRT64 packages the way the build did before M49 (two jobs, the norns set and the asio set) and lists them with the sha256 of their files;
2. makes a candidate lock and a list of what changed (`windows/ci/merge-lock.py`);
3. runs the **whole windows-m1** workflow with the candidate lock (`candidate_lock`; nothing is published);
4. only if every check of that run is green (`windows/ci/checks-green.sh`: a job of windows-m1 ends "success" even when a check failed, so the status files are read), commits the new lock to linux-port, with the list of the changed packages in the message.
If nothing changed it says so and stops. If a check fails, nothing is committed and the build stays on the old packages. Other pins (commits and hashes in `windows/ci/pins.env`) are changed by hand in a commit that says why, after a build with them is green.

## A copy of the package files (decision pending)
The MSYS2 archive keeps old package files for a long time but not forever. A cache of our own (a release `build-inputs` with the files of the lock) would survive its removal; `PIN_URLS` can name it first. It is **not set up**: re-hosting the packages is redistribution of GPL binaries (gcc runtime, binutils) and needs the owner's decision: `DECISIONS.md`.
