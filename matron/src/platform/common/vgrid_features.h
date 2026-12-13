/*
 * vgrid_features.h: which parts of the virtual grid a build has (docs/port/phase-m50.md, stage 0). two names, so that the Windows build can get them one by one:
 *
 *   VGRID_WINDOW  the window of the virtual grid with ROTATE, the saved rotation, Shift hold, Ctrl chord, right click latch, the hint line, Esc and focus loss, and the
 *                 one-write key batch of the device (M41, M43, M46). until M50 this was called VGRID_ROTATE
 *   VGRID_SWITCH  the switch between a real grid and the virtual grid below the window: the real grid that takes part (_norns.grid_peer), the copy of the LEDs, and the
 *                 test hooks with a second grid (M43, M45)
 *
 *   VGRID_SHARE   (M57) SHARE GRID and SHARE ARC: the virtual grid and arc handed to other programs over OSC (osc_front), and (M71) every real grid. Windows and the Linux desktop, only with VGRID_SWITCH
 *
 * the macOS build defines neither. the Linux desktop and the Windows build define both: VGRID_WINDOW since M50 stage 2 (the window is the shared code of the Linux desktop: ROTATE, Shift,
 * Ctrl chord, right click latch, hint line) and VGRID_SWITCH since stage 3 (the switch between a real grid and the virtual one, with the M45 rules for the slots). VGRID_TEST_NO_ROTATE: a test
 * builds the code as the Mac build sees it, on Linux (linux/tests/vgrid_no_rotate_build_test.sh).
 */

#pragma once

// (VGRID_TEST_NO_SWITCH: the window without the switch: what the Windows build was between stage 2 and stage 3 of M50; kept so that the window code never needs the switch to compile)
#if defined(NORNS_LINUX_DESKTOP) && !defined(VGRID_TEST_NO_ROTATE)
#define VGRID_WINDOW 1
#ifndef VGRID_TEST_NO_SWITCH
#define VGRID_SWITCH 1
#endif
#endif

// M57: Windows (docs/port/phase-m57.md); M71: the Linux desktop too, the same service and the same rows (docs/port/phase-m71.md)
#if defined(NORNS_LINUX_DESKTOP) && defined(VGRID_SWITCH)
#define VGRID_SHARE 1
#endif
