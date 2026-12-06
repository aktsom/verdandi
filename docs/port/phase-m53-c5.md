# M53 step C5: colour nudge on a colour row of LOOK (Linux desktop and Windows, macOS unchanged)

On a colour row of LOOK (SCREEN: COLOUR; THEME: BOX, KEYS, ENCODERS, BUTTONS, FONT) the hex code is one 24-bit number, and E3 (the wheel, the keys - and =) steps it. K3 still opens the colour picker for exact colours when nothing is nudged.

## Behaviour
- **Step 8** by default. One slow turn or one key press moves by the step; **fast turns** (less than 0.2 s apart, same direction) make it 8 times as much after 8 turns and 64 times after 24 (8, 64, 512 at the default step); a gap or turning back returns to the step. A key release (delta 0) does nothing; an auto-repeat (delta 2) is one turn, so a held key is smooth.
- **Stops** at 000000 and FFFFFF, no wrap. On SCREEN the lowest is 000001: black is refused for the screen as ever (it would hide it).
- **Applied at once** with the same preview call as the picker (`ui.preview_custom`, `box.preview_part`); the row shows the nudged code. **Nothing is written per step and nothing is scanned**: one C call and the page's single redraw.
- **Kept** with K3, by leaving the row (E2, also across the SCREEN/THEME border) or by leaving the page: written once through the same functions the picker and the paste use (`ui.set_custom`, `box.set_part`, with the same messages "saved #HEX" / "kept: colour #HEX"). A nudge that came back to where it started writes nothing.
- **K2** shows the colour from before the nudging again (message "restored", the page stays); a second K2 goes to SYSTEM. K3 with nothing nudged opens the picker as before.
- Ctrl+C copies the colour shown (nudged); Ctrl+V keeps a pending nudge first, then pastes as before.

## The step setting (no new row)
The step (1, 2, 4, 8, 16, 32) is changed **on the colour row itself**: Ctrl+E3 (or Ctrl+= / Ctrl+-); the line says "STEP 16". Why there: the colour picker is full (four rows and the hint lines), a row in LOOK is what the owner did not want, Shift cannot be used (+ is Shift+= on many keyboards and the picker uses Shift and Ctrl for coarse and fine), and Ctrl is already the picker's "fine unit" key. The hint line under a colour row says "E3 NUDGE 8  K3 PICKER" (while nudging "K3 KEEP  K2 UNDO"). It is saved as `nudge_step` in ui.conf (Linux and Windows only, like the screensaver; the Mac's ui.conf is not changed; a missing key or a value that is not in the list is 8; older builds keep the line untouched).

## How it is built
`lua/core/menu/nudge.lua` (speed, move, step list, session turn/keep/cancel) is shared; `ui.lua` and `box.lua` hold the session per page and call it. The nudge works only while LOOK runs the pages (`look.nudge_colours`, passed like the owner): **SCREEN and THEME opened by their own ids behave as before** (no nudge there). LOOK calls `leave()` when E2 crosses the border and draws the hint.

Tests (fail on the code before C5: `phase-m53-c5-without.txt`, 45 failures): `linux/tests/colour_nudge_test.lua` on linux, windows and macos.

Needs a Linux tag (Lua in the package) and the Windows build.
