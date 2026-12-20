# Phase P2h: Ctrl+S box, the X hides the window, Push encoder feel (investigation), CONTROLS menu (design)

Approach note. Decisions: `DECISIONS.md` D-P2H-1..4. Nothing is pushed until the run that publishes the standalone zip has finished.

## Built
1. **Ctrl+S box** (plug-in only): `lua/core/keyboard.lua` (Ctrl+S calls `norns.companion_hint`; with Ctrl held the letter knob keys Q W A S Z X do nothing), `lua/core/companion_snapshot.lua` (`M.hint`, the same box as the warning). Tests: `linux/tests/ctrl_s_test.lua`, `plugin/tests/companion_snapshot_test.lua`.
2. **The X hides the window** (companion only): `sdl_bridge.cc` (`VERDANDI_COMPANION`): the X, SDL's quit, Ctrl+Q and F10 hide the window; a 200 ms poll of `plug_show_seq` shows / hides it; `companion_ipc.h` (version 7: `plug_show_seq`, `comp_win_hidden`), `audio_backend_pump.c` (`vcomp_show_seq`, `vcomp_set_window_hidden`), plug-in: `shared_info.h`, `link.cpp` (copies the count), `editor_win.cpp` (button "Show/hide norns", line "norns window: HIDDEN / shown"). Test hooks 6, 7 and 8 of `_norns.window_test`. Test: `plugin/ci/p2h-chain.ps1`.
## Investigated, not built
3. Push encoder feel: `design-next.md` K.
## Design only
4. The CONTROLS menu: `design-next.md` J (the owner's message was cut off).

## Standalone and Mac
No change: every line is under `VERDANDI_COMPANION` (C++), `VERDANDI_COMPANION_ACTIVE` (Lua) or the plug-in's own files. The standalone variant of `sdl_bridge.cc` was compiled again (cross-compile), and `ctrl_s_test.lua` runs the standalone variant too.

## Tests
| Test | Where | What |
|---|---|---|
| `linux/tests/ctrl_s_test.lua` | linux job (windows and linux settings, plug-in and standalone) | box text and time, no knob from Ctrl+letter, standalone unchanged |
| `plugin/tests/companion_snapshot_test.lua` (18) | linux job | the box is drawn, goes after 5 s |
| `plugin/ci/p2h-chain.ps1` | assemble job, real companion | two X: the program lives; hidden / shown reports; the plug-in's log has no "ended" |

## Push measurement (step 1, approved by the owner)
Log line "push-measure" in norns.log every 5 s while controller messages arrive. Step 2 not built.
