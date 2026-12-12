# M68: the M67 top levels go, each window remembers its size

Three requests on top of M67 (build 05bb59a, tested by the owner). Windows and Linux; the Mac build is not touched.

## 1. The top levels are back as in M66

The owner found that the stronger levels 12 to 15 made it harder to see what is going on. Both drawings are put back **exactly** as on the M66 build (eace5aa):

- Grid (`vgrid_skin.c`): the glow and the core of a lit key are drawn as in M66 for all 16 levels. The M67 constants `GRID_TOP_FROM`, `GRID_TOP_WHITE`, `GRID_TOP_CORE_ALPHA`, `GRID_TOP_CORE_REACH`, `GRID_TOP_GLOW_ALPHA`, `GRID_TOP_GLOW_REACH` and the helper `grid_top` are **removed** (nothing else uses them). What stays from M67 is the milky unlit key: `GRID_UNLIT_TINT` and the macro `UN`.
- Arc (`varc_flat.c`, `.h`): `VF_TOP_GLOW_ALPHA` and `VF_TOP_GLOW_REACH` are removed, `VF_CORE_MAX` is back at 0.38 and the glow is the M66 one (radius 11, strength `VF_GLOW_ALPHA * k`). `VF_CORE_FROM` and `VF_CORE_MAX` are M66's own constants and stay. `varc_flat.c` is byte for byte the M66 file.

Tests: `vgrid_skin_levels_test` now holds the M66 numbers for all 15 levels (the key, and the glow 6 and 11 pixels out) next to the unlit key checks; `varc_flat_test` holds the M66 numbers of all 15 levels (the middle of the led and the glow just outside it). Both fail against the M67 code and pass on the reverted code. The M67 tests for stronger top levels (`vgrid_skin_colours_test` level 15, `vgrid_skin_rot_test` goldens, `varc_flat_test` M67 block) are back to their M66 form. CI probes: the M67 probe `m67-top-levels` is replaced by `m68-levels-grid` (levels 1 to 15 at the M66 numbers) and `m68-levels-arc`.

## 2. Each window remembers its size

What is saved: next to the position, `grid-window.conf` and `arc-window.conf` get the window's width and height (`w=`, `h=`) and the layout units the window had when it was dragged (`uw=`, `uh=`, new optional keys of `win_state.h`; the main window's file does not use them). The units say which shape the size belongs to (16 x 8 or 8 x 16 for ROT, the key count; the arc's shape).

When it is saved: a size change that the program did not make itself (the same rule as the position: our own `SDL_SetWindowSize` is noted and its events ignored) is the owner's. It is saved 600 ms after the last change, with the position.

When it is used (`arrange_windows`, which every open and close of a device window passes through):
- same shape as when it was saved: the saved width and height;
- another shape (ROT, 64/128/256 keys): the owner's scale (the smaller of width/units-width and height/units-height of the saved window) applied to the new shape;
- the result is clamped to the screen the window opens on (usable area, title bar included) and never goes under the window's minimum;
- the corner is the saved place, fitted on a screen as in M66; with no saved place it is the automatic corner.

ROT with a window that is open keeps working as it did (the current scale applied to the new shape). The key count closes and opens the grid window, which now finds the scale in the file.

RESET WINDOWS (M67 rule, unchanged for the windows that are open): the windows keep their current width and height and only the corners go back. New: the file keeps the remembered size; only `x=` and `y=` are removed (the file is deleted when no size is saved).

## 3. The diag-01007c6 release

The release is a draft ("diag", tag name diag-01007c6, no assets, created 2026-12-10 by the failed M63 publish) and no git tag of that name exists. Deleting it with the GitHub API is refused for this session type (403), so it is left for the owner; see STATUS.

## Tests and probes

- Pure C: `pane_pos_test` (the size rules), `win_state_test` (`uw=`, `uh=`).
- Linux real-window scenario (`window_pos_scenario`, `probe_window_pos*.lua`): size remembered after close and open and after a restart, ROT and key count keep the scale, RESET WINDOWS keeps the size and the file.
- Windows CI: `m68-*` probes in the M66 probe run.

## Not testable here

The real mouse drag of a window edge and the second monitor: `docs/port/HARDWARE-CHECKLIST.md`.

## What changed in the code

- `vgrid_skin.c`, `varc_flat.c`, `varc_flat.h`: the top-level drawing is back as in M66 (`git diff eace5aa8 -- matron/src/platform/linux/varc_flat.c` is empty; the grid skin differs from M66 only by the M67 unlit key).
- `win_state.[ch]`: optional `uw`, `uh`.
- `pane_pos.[ch]`: `pp_size`, `pp_screen_of`.
- `sdl_bridge.cc` (Linux and Windows only, the Mac is not touched): `place_sized` (the owner's size event), `pane_set_size` and `pane_size_note` (our own sizes), `pane_owner_scale` (used by the two ROTs), `arrange_windows` applies the remembered size, `place_reset` keeps the size in the file, test hook ops 8 (ROT grid), 9 (ROT arc), 10 (key count) and the report fields `grid_size`, `grid_u`, `usable`.
- CI: `run_all.sh` (`window_pos_scenario` with `probe_window_pos.lua` / `probe_window_pos2.lua`), `maiden_probe.py` (`m68-*`), `smoke-m1.sh` (the list and a longer run).
