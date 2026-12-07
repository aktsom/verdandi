# M53 step C4: SYSTEM > PORTS (Linux desktop and Windows; the Mac is unchanged)

## What changes
- One new page, **PORTS**, in the SYSTEM list right after DEVICES. It is read only: it shows what is connected and the state of each item. It saves nothing, has no setting, and no OSC code.
- Built the way FILES and LOOK are: a thin page (`lua/core/menu/ports.lua`) over what was there. `gridwin.lua` and `midiwin.lua` keep all their logic and got one line each (`m.refresh`, so that PORTS reads the same data); `virmidi.lua` got `M.state` (the same checks as the start-up note).
- The two DEVICES entries "grid ports" and "midi routes" (Windows) are gone from the DEVICES list. Their code stays: PORTS opens the old page with K3 on a row of its section (K2 there comes back to PORTS), so SERIALOSC stop, AUTO STOP and the route tests are still there.

## The rows
| Section | Windows | Linux |
|---|---|---|
| GRID | SERIALOSC (only while a live process or a Running service holds the ports: the rule of the fixed present() check, taken from the old page), the grids found (name, port), the ports with a problem, VIRTUAL GRID (`open <slot>` or `closed`) | VIRTUAL GRID (the same) |
| MIDI ROUTES | the ports another program holds (`held`), the virtual MIDI cables (`up`; one `CABLES none` row when there is none) | VIRMIDI: `working`, `waiting` (no port yet) or `not loaded`; no row and no heading when `alsa_midi_out_to=` is not set |

- A section with no row has no heading. Nothing from the Windows-only parts shows on Linux.
- One line per item; a name that is cut in its row is shown in full in the information area under the list (two lines, a page every 3 seconds), as on the other pages.
- VIRMIDI uses `virmidi.state`, built from the same conditions as `virmidi.note`: a route the note calls broken (module not loaded, no port yet) is never "working" here (tested).
- Left on the old pages (not on PORTS): OSC IN, the tests, the other serial ports ("not a monome"), AUTO STOP, the grid count.

## The SYSTEM list (the owner asked for "shorter or the same, never longer")
- The two entries to remove are in the DEVICES list, not in the SYSTEM list. The SYSTEM list on Linux and Windows goes from 8 entries to **9** (PORTS added); the DEVICES list on Windows goes from 7 to **5** entries. See DECISIONS.md "M53 C4": the owner decides whether to fold another entry to keep SYSTEM at 8.
- The Mac list is exactly as it was (10 entries; tested).
- The glance warnings the DEVICES list had ("MIDI: 1 HELD", "GRID: 1 PROBLEM") are on the PORTS rows now (`held`, `problem`).

## Later (not built)
Two switch rows, SHARE GRID and SHARE ARC, will be added to the GRID section. The page builds its sections from a list of rows, so they only add rows. No OSC code here.

## Tests
`linux/tests/ports_page_test.lua` (Windows, Linux, Mac): rows per platform, hiding, the virtual grid, K3 into the old page and K2 back, no setting changed, widths with the real font, the SYSTEM and DEVICES lists, the Mac list unchanged. Proof on the old code: `docs/port/c4-ports-without.txt` (the Mac run passes on both: it is the "unchanged" test). Existing tests that list SYSTEM or DEVICES were updated to the new lists.
