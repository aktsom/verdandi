/*
 * vgrid_features.h: which parts of the virtual grid a build has (docs/port/phase-m50.md, stage 0). two names, so that the Windows build can get them one by one:
 *
 *   VGRID_WINDOW  the window of the virtual grid with ROTATE, the saved rotation, Shift hold, Ctrl chord, right click latch, the hint line, Esc and focus loss, and the
 *                 one-write key batch of the device (M41, M43, M46). until M50 this was called VGRID_ROTATE
 *   VGRID_SWITCH  the switch between a real grid and the virtual grid below the window: the real grid that takes part (_norns.grid_peer), the copy of the LEDs, and the
 *                 test hooks with a second grid (M43, M45)
 *
 * both are defined for the Linux desktop only, as the old guard "NORNS_LINUX_DESKTOP and not NORNS_WINDOWS" said. the macOS build defines neither. the Windows build defines
 * neither yet (the Windows virtual grid is still switched off); a later stage of M50 turns them on there. VGRID_TEST_NO_ROTATE: a test builds the window code as the Mac and
 * Windows builds see it, on Linux (linux/tests/vgrid_no_rotate_build_test.sh).
 */

#pragma once

// (VGRID_TEST_NO_SWITCH: the same, with the window but without the switch: what the Windows build sees after stage 2 and before stage 3 of M50)
#if defined(NORNS_LINUX_DESKTOP) && !defined(NORNS_WINDOWS) && !defined(VGRID_TEST_NO_ROTATE)
#define VGRID_WINDOW 1
#ifndef VGRID_TEST_NO_SWITCH
#define VGRID_SWITCH 1
#endif
#endif
