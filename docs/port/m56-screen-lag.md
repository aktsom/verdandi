# M56: the SCREEN colour row keeps moving after release on the Linux laptop

## What the owner saw
SYSTEM > LOOK, SCREEN colour row only (the THEME rows were fine), Linux laptop: a held `-` / `=` or a fast E3 turn kept the number and the on-screen encoder moving for 0.5 to 1 s after release. Windows stopped at once with the same build (the look_latest.h change of M55).

## Where the time goes (measured, not guessed)
Every step of the row ends in `_norns.ui_look`, which asks the bridge to redraw the screen picture (event code 3: LUT, view, `redraw(false)`, detached window), and the menu's own redraw of the changed number follows. Both redraws go through `skin_draw_oled`.
Between whole multiples of 128 x 64 (a laptop window almost never is one) the crisp way enlarges the picture to a multiple with nearest and scales it down with the best filter. `linux/tests/oled_draw_bench.c` (the real `device_skin.c`) measures one such redraw:

| window | crisp (before) | quick (after) |
|---|---|---|
| 900 x 640 | 6.8 ms | 0.06 ms |
| 1440 x 900 | 15.3 ms | 0.13 ms |
| 1920 x 1080 | 22.2 ms | 0.26 ms |
| 2880 x 1800 | 58.1 ms | 0.80 ms |

(`docs/port/m56-oled-draw-bench.txt`; a 4-core container, the laptop will differ.) A held key repeats about 30 times a second, so two crisp redraws per step are 60 to 3000 ms of drawing per second of holding. They run in the SDL loop that also reads the keys and the encoder, so what was pressed is processed after release for as long as the backlog needs: exactly the "keeps moving" the owner saw, and the reason one step is instant. look_latest.h (M55) stopped the events from piling up, but each processed step still cost the crisp draw. THEME was fine because its handler (code 4) calls `resize_begin()`, the quick way. Windows was fine most likely because its window or its drawing is cheaper there: it uses the same code, so it gets the same fix.

## The change (Linux and Windows; the Mac code is not touched)
`sdl_bridge.cc`, the handler of event code 3 (inside the `NORNS_LINUX_DESKTOP` block): `resize_begin()` before `redraw(false)`. The picture is drawn the quick way while the look changes (some screen pixels a device pixel wider) and the crisp frame follows 180 ms after the last step (event code 5), as for the THEME colours. The menu's own redraws during the burst are quick as well.
Not changed: the step sizes, the labels, the OKLab brightness steps, what is saved, look_latest.h (a burst is still one event that takes the newest values).

## The save
The nudge saves ui.conf at every step (`ui_settings.changed`): 0.05 ms per step here (a 2000-step loop). THEME saves at every step too and is fine, so the save is not what differs; it is left as it is (applied and saved at once, nothing to lose on a crash). If the laptop disk turns out to be slow, a debounce can be added; say so.

## Tests
- `linux/tests/screen_lag_test.sh`: the look handler calls `resize_begin()` before `redraw(false)` and sits inside the Linux/Windows block; the quick way is at least 5 times cheaper than the crisp way (and under 8 ms) at the in-between window sizes. Fails on the old code: `docs/port/m56-screen-lag-without.txt`.
- The coalescing of a burst (one event, the newest values, applied once) stays tested by `look_latest_test.cc`; `colour_nudge_test.lua` is unchanged and green.
