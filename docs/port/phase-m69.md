# M69: a clearer empty LED on the virtual grid and arc (Windows and Linux)

Approach (the owner chose variant B for the grid and the arc from mock-ups):
- **Grid** (`vgrid_skin.c`, `VGRID_WINDOW` only; the Mac `#else` is the old code): empty key = flat rounded rect in `(#C6C8CA + (#8A8C90 - #C6C8CA) * 0.18)`, clipped, with an inset shadow (0 2 3, 22 % black) and weaker side shadows; no gloss, no LED or plate tint. Lit keys: same colour curve and outer glow as M66/M68, face gradient top 32 % lighter, plus an inner light of 9 one-unit strokes in the LED colour at 35 %.
- **Arc** (`varc_flat.c`): the empty LED is the box colour mixed 7 % toward white (toward black on a light box). Lit levels untouched. No inner light: the slim 14 x 4.2 unit LED cannot take one without changing levels 1 to 15 (see DECISIONS.md).
- **Tests**: `vgrid_skin_levels_test`, `varc_flat_test`, `vgrid_skin_rot_test` goldens, and the Windows probes `m69-*` in `windows/ci/maiden_probe.py`, listed in `chk_m66` in `smoke-m1.sh`. Contrast metric: RGB distance between the empty key and a level-1 key at the face middle and 12 units to its left.
- **Constants** are named in one block each with a comment on which way to move them.
