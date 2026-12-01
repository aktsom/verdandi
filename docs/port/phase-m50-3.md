# M50 stage 3: switching on Windows (the M45 rules): the virtual grid takes slot 1, a real grid keeps or gets its slot back

Plan: `phase-m50-windows-virtual-grid-plan.md`. Stage 2 (`phase-m50-2.md`) was tested by the owner on his Windows PC (0.10.22 91f988e) and works: with real grids in slots 1 and 2 the virtual grid took slot 3. This stage turns on the switch of M43/M45 for Windows. macOS and Linux behave exactly as before.

## What changed
- `matron/src/platform/common/vgrid_features.h`: `VGRID_SWITCH` is defined for the Windows build as it is for the Linux desktop (not the Mac).
- `lua/core/grid.lua`: `switching` is true for `NORNS_PLATFORM` linux and windows (the Mac and the device: no). Everything else of the rules is the code of M43/M45 that the Linux desktop runs: it goes by the device's NAME and serial, not by how the grid is connected, so it is the same for a real grid on a COM port, a pipe, or a USB port.
- C side for Windows: `_norns.grid_peer`, `dev_list_grid_peer*` / `dev_list_grid_copy_leds` (declared for Windows in `device_list.h`), `dev_monome_copy_leds`, and the LED copy in `toggle_grid` (`sdl_bridge.cc`). No new logic: these files are compiled for Windows now (they were behind `VGRID_SWITCH` since stage 0).
- CI hooks (Windows, `VERDANDI_TEST_HOOKS=1`): `_norns.fake_grid_key(index, x, y, down)` (a key of a fake grid, to hold a key on the grid that is left) and the M43 hooks (`test_fake_grid*`, `test_vgrid_leds`) are registered as on Linux.

## The rules (as on Linux, M43 and M45)
- Opening the virtual grid: it is the active grid at once: it takes slot 1. The grid that was in slot 1 moves to the first free slot; a real grid in any other slot never moves. What the script drew on the grid that was in slot 1 is copied to the virtual grid; the grid that was left is dark unless a script listens on the port it is on now; keys that were held on it are let go for the script (a key-up each); the script is told of the grids again (`grid.add`).
- Closing it: the slots the switch wrote are put back, only while they still hold what it wrote; the real grid takes slot 1 back; the picture on the virtual grid is copied back to it; a real grid that was unplugged and plugged in again meanwhile gets its slot back.
- What is saved (`system.state`) while the virtual grid is on is what the slots were before: never the virtual grid in slot 1, never the moved real grid's new slot.

## CI
- Pure Lua (Linux CI, `NORNS_PLATFORM=windows`): `grid_switch_test.lua` and `grid_slots_test.lua` pass for windows as for linux; on the code of stage 2 they fail (`phase-m50-3-without.txt`). **Found on the way:** `grid_slots_test.lua` (written in M45) was not in `run_all.sh`; it is registered now (Linux, Windows, Mac skipped).
- windows-m1, the `vgrid` probe, ten new checks `vgrid-w3-*` with the owner's setup (the two fake real grids, a 128 in slot 1 and a 256 in slot 2, and the virtual grid): the script on the 128, a key held on the 128; opening: slots `virtual|256|128|none`, the saved names unchanged, the held key let go, the picture (8 keys) on the virtual grid, the 128 dark, nothing written to the 256; a click on the virtual grid reaches the script on port 1; `system.state` written while the virtual grid is on holds the names from before; closing: slots as before, the picture back on the 128, a key of the 128 reaches the script; five rounds; a third real grid in slot 4 unplugged and plugged in again gets slot 4 back. The real COM-port path cannot be reproduced in CI (the fakes are pipe devices listed like real grids): that is the owner's test.

## Not checked here
The windows-m1 compile of the Windows build; a real grid on a COM port with the virtual grid (the owner's 128 and 256), and sidvagn on slot 2. The list is in HARDWARE-CHECKLIST.md (M50 stage 3).
