# M67: a milky unlit grid key, stronger top levels, RESET WINDOWS keeps the size

Three small changes on top of M66 (build `eace5aa`, tested by the owner). Windows and Linux only (`VGRID_WINDOW`); macOS draws and behaves as before (the new constants are zero there and the macros are the identity).

## 1. The unlit grid key is light and milky

Before: the unlit key was the GRID (plate) colour plus a fixed offset, so on a dark plate the keys came out nearly black (the owner's dark plate gave about 4 5 6).

Now: the unlit key is a fixed light milky grey (the old silver value, 0.775 / 0.780 / 0.790, a little darker while pressed) plus `GRID_UNLIT_TINT` (12 %) of the way the GRID LEDS colour is from the default amber. It does not look at the GRID colour at all. Lit levels blend from this unlit colour towards the LED colour exactly as before.

- With the default amber LEDs the tint is zero, so the default grid is **exactly** the picture of M66 (measured: the unlit key is 198 200 202 before and after; the test checks it).
- A dark or saturated LED colour moves the grey a little (the tint is `0.12 x (LED - default amber)`), but every channel stays above 0.65: the key can not go dark whatever the colours are.
- The dark seam round each key, the plate and the bevel are still tinted by the GRID colour (they belong to the plate).

## 2. Stronger top levels (grid and arc)

Levels 12 to 15 get a growing share of a "top" boost (`top` is 0.25 at level 12 up to 1.0 at level 15). Levels 1 to 11 are drawn exactly as in M66 (the test compares them with numbers measured on the M66 build).

- Grid (`vgrid_skin.c`, the block of `GRID_TOP_*` constants): the core of the lit key mixes towards white (`GRID_TOP_WHITE`), is a little more opaque and wider (`GRID_TOP_CORE_ALPHA`, `GRID_TOP_CORE_REACH`), and the glow round the key is stronger and reaches further (`GRID_TOP_GLOW_ALPHA`, `GRID_TOP_GLOW_REACH`). The colour stays the LED colour (the key face itself is not whitened, and the white share is 40 %).
- Arc (`varc_flat.h`, the block of `VF_TOP_*`): the white share of the core at level 15 goes up (`VF_CORE_MAX`), and the glow of the top levels is stronger and larger (`VF_TOP_GLOW_ALPHA`, `VF_TOP_GLOW_REACH`). Level 7 to 11 glow and all strengths below level 12 are as in M66.
- Every constant has a comment which way to move it.

## 3. RESET WINDOWS only clears the positions

Checked against the code: `place_reset` never touched the 64/128/256 key count (`.vgrid-size`), and the owner confirmed what was seen was the **window scale** (the grid window going back to its automatic on-screen size; the arc window too, in the same code). Owner answer: keep the window's current width and height (grid and arc), move only the top-left corner to the automatic place; the key count stays.

`place_reset` now runs the automatic layout with the sizes of the open grid and arc windows kept (`place_keep_size`); the corner is still moved onto a screen if the kept size would not fit. The keys window is as before. The size button, ROT and the key count are untouched.

## Tests

- `linux/tests/vgrid_skin_levels_test.c` (in `run_all.sh`): the unlit key (default colours, dark plate, light plate, other LED colours: light, tinted by the LEDs, the same for every plate), the mid levels equal to the M66 numbers, the top levels stronger (a lighter core, a stronger glow) and still the LED colour.
- `linux/tests/varc_flat_test.c`: the arc's mid levels as before, the top levels stronger.
- `linux/tests/probe_window_pos.lua` / `probe_window_pos2.lua` (Linux, real window under Xvfb): RESET WINDOWS keeps the window size.
- Windows CI: `VERDANDI_PROBE=m67` in `windows/ci/maiden_probe.py` (`m67-run-probe`, `m67-check`): the unlit key read back from a saved picture on a dark and on the default plate, the top levels against the mid levels, the grid size button then RESET WINDOWS (the key count and the window size stay, the corner goes back to the automatic place), the arc likewise.

## Not testable here

The owner's own eyes on the unlit key and the top levels (listed in `HARDWARE-CHECKLIST.md`), a real mouse drag, and the **second monitor** case (a window left on a screen that is unplugged), which was never tested on real hardware.

## CI follow-up (first Windows run of M67)

All seven `m67-*` probes passed on Windows. Two M66 probes (`m66-grid-default`, `m66-grid-live`) failed
only because their bounds were written for the old, less white level-15 core: the default amber key
measured (255, 249, 192) against "blue at most 180", and the green key (98, 255, 215) against "red at
most 60". Both colours are still the chosen colour. The bounds now read "blue at most 215 and 40 under
red" (amber) and "red at most 130 and green 100 over red" (green). No skin code changed.
