# M50 stage 2: the window features on Windows (ROTATE, Shift hold, Ctrl chord, right click latch, Esc and focus loss, the hint line)

Plan: `phase-m50-windows-virtual-grid-plan.md`. Stage 1 (`phase-m50-1.md`) was tested by the owner on the Windows PC (0.10.22 d07c376) and works. This stage turns the shared window code of the Linux desktop (M41, M43, M46) on for Windows. The switch between a real grid and the virtual one (stage 3) is NOT in this stage; the virtual grid still takes the next free slot. macOS and Linux behave exactly as before.

## What changed
- `matron/src/platform/common/vgrid_features.h`: `VGRID_WINDOW` is now defined for the Linux desktop AND the Windows build (not the Mac); `VGRID_SWITCH` stays Linux desktop only.
- `matron/src/platform/windows/vgrid_device_win.c`: `vgrid_key_batch` (several keys in ONE write to the pipe, as the Linux device: a chord arrives as one burst).
- Nothing else in the product: the click logic, the state machine (`vgrid_view.h`), the skin (`vgrid_skin.c`) and `sdl_bridge.cc` are the shared files that the Linux desktop already runs and tests; the macro now selects them on Windows.
- CI test hook (`_norns.grid_test`, `VERDANDI_TEST_HOOKS=1`, Windows only) extended: modifier keys (the key event and the state `SDL_GetModState` reports), Esc, focus loss, the ROTATE button; the hook no longer resets the modifier state by itself.

## What the owner gets (the same as the Linux window)
- Four buttons under the plate: 64, 128, 256 and ROTATE. They act when the mouse button is let go (the Mac rule of stage 1, "on the press", is gone: it made the next click get lost). ROTATE turns the picture of the device in the window by 90 degrees clockwise; the device, the script, the keys and the LEDs do not change. A 128 stands up (the window changes shape). The rotation is kept in `.vgrid-rotation` next to `.vgrid-size` and survives size changes and restarts.
- Left click: a key while the button is down; dragging over keys plays them one after the other. **Right click: latch** (the key stays down, orange outline, until clicked again). Ctrl + click is no longer a latch.
- **Shift hold:** keys clicked or dragged over while Shift is held are collected (white outline, nothing is sent); letting go of Shift sends all their key-downs in one burst; they stay held until the next plain click (which lets them go in one burst and is also a key of its own), Esc, or closing the window.
- **Ctrl chord:** keys clicked while Ctrl is held are staged (dashed blue, nothing sent); letting go of Ctrl fires them in one write, holds them 100 ms and lets them all go together (for gestures that a script reads from keys that go down at nearly the same moment).
- **Esc** lets held keys go; **losing the focus** throws away pending (not yet sent) keys.
- The hint line under the keys: "Shift = hold    Ctrl = chord    Right click = latch".

## CI (windows-m1, the `vgrid` probe, seven new checks `vgrid-w2-*`)
Through the functions the mouse and key events call: ROTATE five times (the window is wide, tall, wide, tall, wide; the key 4,3 is the same at every rotation; the rotation file goes 1 2 3; the size switch while turned keeps it; the window is still tall); Shift collects (nothing sent), Shift up sends two key-downs in order, the next plain click lets them go and is a key; Esc lets a Shift-held key go; Ctrl stages three keys, Ctrl up fires them within 60 ms, holds them (60 to 500 ms) and lets them go within 60 ms; focus lost with pending keys sends nothing. The step runs the real Windows program with two fake real grids as in stage 1.

## Tests here
- `vgrid_no_rotate_build_test.sh` has a fourth view (d): sdl_bridge.cc, weaver.cc, device_list.cc, device_monome.cc and vgrid_skin.c compile with `-DNORNS_WINDOWS` (the Windows build with the window and without the switch), next to neither feature (a), no switch (b) and both (c). All pass.
- `vgrid_skin_rot_test` is also built as the Windows build has it (new run_all entry): the turned plate, the fourth button, the pending outline and the hint line are in it.
- Guard test updated (the header's conditions, the Windows key batch); probe test (names agree, stub of the grid API with timestamps, the hook can do modifiers). On the code of stage 1 they fail: `phase-m50-2-without.txt` (the build view (d) compiles there too: it is not the failing test).
- Linux and Mac views unchanged (unifdef, `phase-m50-2-preprocessed.txt`): identical in all 11 files.

## Not checked here
The Windows build (windows-m1), the real mouse and keyboard on Windows (modifier keys, AltGr, Sticky Keys), and the first click into a window that has lost the focus: `SDL_HINT_MOUSE_FOCUS_CLICKTHROUGH` is set for every window of the program, but the CI has no real focus. The owner's list is in HARDWARE-CHECKLIST.md (M50 stage 2). If the first click is lost on his PC the fallback of the plan (section 3) is built.

## First CI run (4396b496): six of seven new checks passed, one was my probe's bug, and the job ran out of time
- windows-m1: `vgrid-w2-rotate`, `-rotsize`, `-shift`, `-esc`, `-chord` (downs within the timer resolution, hold 100 ms) and `-focus` were ok in the real Windows program. `vgrid-w2-rotkeys` failed because my probe helper cleared the recorded keys before it read them (every rotation read an empty list): fixed (read, then clear); the test now pins the order.
- The step "Start it headless and check" has a 100 minute limit and the run needed about 97 before stage 2; the longer probe (the program is given 400 s) took it over: the job was cut during the restart cycles, so 122 of 132 checks ran. The limits are now 120 for the step and 130 for the job (both were 100 and 110, M30). Nothing was weakened: the checks are the same; the run is longer by the probe.
