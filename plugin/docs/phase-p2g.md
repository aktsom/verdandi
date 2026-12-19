# Phase P2g: Push 2 stage 0, Ctrl+S, window notes, flaky test

Approach note (written for the owner before the code; decisions in `DECISIONS.md` D-P2G-1..4).

## What is built
1. **Push 2 stage 0.** The built-in preset "push 2" is the owner's akt01 mapping on Windows and Linux (the Mac keeps the old text). Choosing it also sets the device rows: `Verdandi host` in a plug-in instance, `Ableton Push 2 2` in the Windows standalone, nothing elsewhere. A saved "push 2" (file `push-2.midimap`) wins over the shipped one; the new menu row SAVE AS PUSH 2 writes the mapping lines (no device, no channel lines) over it.
2. **One place.** Options: (a) a new shared folder (needs the standalone to store somewhere new: stopped, rejected), (b) copying (two copies can differ: rejected), (c) link each instance's `midimap-presets` to the standalone's own folder `<standalone home>\midimap-presets` (chosen: no change in the standalone's storage). Done in `companion_engine_win.c` with the same junction helper as data and tape; the log line says whether the link worked.
3. **New instance default.** No `midimap.conf` in the instance home means a new instance: PUSH 2 selected, on clash params, arc keys on, arc drag up/down, arc trail 42, actions on, channel 1. An instance whose label is push 2 takes the mapping lines of the current preset again at each start (settings and devices stay).
4. **Gating.** Plug-in = `VERDANDI_COMPANION_ACTIVE`; shipped text by `NORNS_PLATFORM` (windows/linux new, Mac old).

## Not built
Ctrl+S forwarding (D-P2G-1: waits for the owner), window changes (design H in `design-next.md`), Push stages 1 to 3 and any MIDI output.

## Log cap
Every plug-in and companion log moves to `.1` at 5 MB, the old `.1` is replaced (D-P2G-6). Test in CI: `logcap-chain.ps1` with `VERDANDI_LOG_CAP_BYTES=20000`.

## Flaky test
Diagnostic output only (D-P2G-4).

## Standalone changes (Windows and Linux; Mac unchanged)
Content of the built-in PUSH 2; on the Windows standalone choosing PUSH 2 sets the DEVICE row, ARC KEY device and grid-action device to `Ableton Push 2 2`; a preset named "push 2" is allowed and wins; new row SAVE AS PUSH 2; ARC KEY readable in a built-in preset. Nothing about where files are stored.

## Tests
| Test | Where | What |
|---|---|---|
| `linux/tests/midimap_push2_p2g_test.lua` | linux job (standalone and plug-in variants, windows and linux) | mapping, devices, save as push 2, own wins, delete, fresh/refresh |
| adapted midimap and arc tests | linux job | old behaviour kept where it still applies |
| `plugin/ci/p2g-chain.ps1` | assemble job, real companion | shared file seen in an instance, link, save, a second host sees it, shipped fallback |

CI results are added below when the run is done.
