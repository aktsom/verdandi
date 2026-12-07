# M55 step A (Linux desktop and Windows; macOS unchanged): the colour nudge on LOOK steps the BRIGHTNESS, not the hex number

Replaces the hex-number stepping of M53 C5 (`phase-m53-c5.md`) on the six colour rows (SCREEN colour, THEME box, keys, encoders, buttons, font).

## What it does
- **E3, the wheel and the keys - and =** make the colour lighter (up) or darker (down) in even steps. Hue and saturation stay. Up ends at FFFFFF, down at 000000 (the SCREEN colour stops at 000001: pure black would hide the screen, as before). The hex code on the row follows.
- **Colour model: OKLab lightness (OKLCH).** Its lightness is built to be perceptually even, so one step looks like the same change on a blue, a yellow and a grey. HSL lightness is not (a step is a big jump on yellow and a small one on blue). Hue and chroma (= saturation) are held; where the colour does not fit the screen's colour range at a lightness, the chroma is reduced as little as needed (bisection), and it comes back on the way back.
- **Hue is remembered while the owner stays on the row** (hue and chroma of the start colour): black or white and back gives the same colour. Leaving the row or the page, or a colour changed by the picker, a paste or a preset, starts the next nudge from the colour that is there.
- **No dead steps:** if a step of lightness gives the same 8-bit code (near black and white a 1 % step is smaller than one 8-bit step) the lightness goes on in the same direction until the code changes; only the real end (white or black) stops.
- **Step size** (E3 slow turn or one key press): fine 0.5 %, normal 1 % (default), wide 2 % of the lightness range. Fast turning: 3 times after 8 fast turns, 8 times after 24; slowing down or turning back returns to the step. The values were chosen as even, small and still quick enough: 1 % is 100 steps black to white, so a held key crosses the range in a few seconds at the accelerated speed.
- **CTRL+E3 and CTRL + - / =** cycle fine, normal, wide (the ends stay: a long turn does not flip round). Saved at once as `nudge_step=fine|normal|wide` in ui.conf (no LOOK row). An old saved number (M53 C5, hex amounts) is converted: 1, 2 fine; 4, 8 normal; 16, 32 wide; anything else normal. An older build that reads the new word ignores it (it keeps it as an unknown line).
- **No keep, no undo.** A nudge is applied and saved at once (the same call as the picker and the paste: `ui.set_custom`, `box.set_part`). K3 always opens the picker, K2 goes back as everywhere (no "restored" message). The hint under the row: "E3 BRIGHTNESS  K3 PICKER". The THEME warning "low contrast" of the picker still shows after a step that makes one. Ctrl+C / Ctrl+V as before.
- One small write of ui.conf (or box.conf) per step, like brightness and contrast; a held key writes at the repeat rate.

## Unchanged
macOS (no LOOK, the old pages alone, no nudge, no nudge_step in ui.conf); the old pages SCREEN and THEME by their own ids; every colour row, list, preset and saved value.

## Tests
`linux/tests/colour_nudge_test.lua` (linux, windows, macos): even steps on a grey, a blue and a yellow; hue and chroma kept; applied and saved at once; stops at both ends (SCREEN at 000001); no dead steps near black and white; hue remembered through black and white (SCREEN and THEME); acceleration; the three steps, cycling, saving, restart, and the conversion of the old setting; K3 opens the picker, K2 goes back; Ctrl+C/V; hint; old pages by their own ids; a held key. Proof it fails on the old code: `m55-brightness-nudge-without.txt` (64 failures). `ui_settings_test` and `ui_screen_test` now expect `nudge_step=normal`.
