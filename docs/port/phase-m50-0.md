# M50 stage 0: the guards of the virtual grid get two names (no behaviour change on any platform)

Part of the plan `phase-m50-windows-virtual-grid-plan.md` (the owner's answers are in its section 9). Nothing is switched on for Windows in this stage. The Windows virtual grid is still off; macOS and Linux behave exactly as before.

## What was done
Before: the window features of the virtual grid (M41/M43/M46) hung on one macro, `VGRID_ROTATE` (Linux desktop and not Windows), and the device level of the switch between a real grid and the virtual one (M43/M45) was guarded by the spelled-out condition `NORNS_LINUX_DESKTOP && !NORNS_WINDOWS` in eight places. The Windows build has to get the window features (stage 2) before the switch (stage 3), so they need two names.

After: `matron/src/platform/common/vgrid_features.h` defines, for the Linux desktop only (same condition as before):
- `VGRID_WINDOW`: the window's controls (ROTATE and the saved rotation, Shift hold, Ctrl chord, right click latch, the hint line, Esc and focus loss) and the device's one-write key batch. The old name `VGRID_ROTATE` is gone.
- `VGRID_SWITCH`: the real grid that takes part (`_norns.grid_peer`, `dev_list_grid_peer*`), the copy of the LEDs (`dev_list_grid_copy_leds`, `dev_monome_copy_leds`), and the test hooks with a second grid (`sdl_bridge_test_fake_grid*`, `_norns.test_fake_grid*`, `test_vgrid_leds`).
- Test switches: `VGRID_TEST_NO_ROTATE` (neither: the Mac view and today's Windows view) and the new `VGRID_TEST_NO_SWITCH` (the window without the switch: what Windows will be between stages 2 and 3).

## Every guard site that was looked at
| File | What | Now |
|---|---|---|
| `vgrid_skin.h` (defines the macro) | window controls | includes the header; `#ifdef VGRID_WINDOW` |
| `vgrid_skin.c`, `sdl_bridge.cc` (about 40 `#ifdef VGRID_ROTATE`) | window code | renamed `VGRID_WINDOW` |
| `vgrid_device.h/.c` | `vgrid_key_batch` | `VGRID_WINDOW` |
| `sdl_bridge.cc` (3 places: the LED copy when the grid closes and opens, the test grid) | switch | `VGRID_SWITCH` (nested where the window code used the switch's functions) |
| `sdl_bridge.h` | declarations of the test grid | `VGRID_SWITCH` |
| `weaver.cc` (declaration, registration of `grid_peer`, the test hooks, their definitions) | switch | `VGRID_SWITCH` |
| `device_monome.h/.cc` | `dev_monome_copy_leds` | `VGRID_SWITCH` |
| `device_list.cc` | the peer and the LED copy | `VGRID_SWITCH` |
| `device_list.h` | the peer and the copy are declared under `#ifndef NORNS_WINDOWS` (they are also declared for the Mac) | **left as it is** so that the Mac view stays identical; stage 3 changes it for Windows |
| `sdl_bridge.cc` (3 places), `device_list.cc` (1), `device_midi.h/.cc` | the capture folder, ALSA MIDI | **not the grid: unchanged**; the guard test lists them as the only places allowed to keep the old spelling |

## Proof that nothing changed
1. **The conditionals evaluated** for the three builds (Linux desktop, Windows, Mac) with `unifdef`, before and after (`docs/port/phase-m50-views.sh`, result in `phase-m50-preprocessed.txt`): the Mac view is identical in all 11 files; the Linux and Windows views differ only in the lines that include the new header and in the definition block of the macro in `vgrid_skin.h`; `sdl_bridge.cc`, `weaver.cc`, `device_list.cc`, `device_monome.cc`, `vgrid_skin.c` and `vgrid_device.c` are identical in all three views.
2. **Compiles** (`vgrid_no_rotate_build_test.sh`, extended): sdl_bridge.cc, weaver.cc, device_list.cc, device_monome.cc, vgrid_skin.c and vgrid_device.c build with `-fsyntax-only` in three ways: neither feature (a), the window without the switch (b), both (c). (b) is the state the Windows build will be in after stage 2, so a use of the switch outside `VGRID_SWITCH` is found now. It passes on the old code too (the flag did not exist), so it is not the failing test of this stage.
3. **The failing test of this stage** is `vgrid_view_guard_test.sh` (rewritten): the header exists and defines the two names only for the Linux desktop; `VGRID_ROTATE` is gone; the old spelling of the guard stays only in the allowed non-grid places (and nowhere else in `sdl_bridge.cc` than its 3 capture-folder places); the code of the switch is used only inside `#ifdef VGRID_SWITCH` in `sdl_bridge.cc` and `weaver.cc`. On the code before this stage it fails (`phase-m50-0-without.txt`).
4. The existing tests: `vgrid_view_test`, `vgrid_skin_rot_test` (Linux and Mac builds), `vgrid_rot_e2e_test` (through the real libmonome, 3 sizes x 4 rotations x 4 turns), `grid_switch_test.lua` and `grid_slots_test.lua` (Linux and "not Linux") all pass. The full linux-tests run and windows-m1 (which compiles the Windows build) are the check of the rest.

## Not tested here
Compiling the Windows and macOS builds happens in windows-m1 (Windows) and on the owner's Mac (macOS; its project file is not touched, the new header is included only under `NORNS_LINUX_DESKTOP`).
