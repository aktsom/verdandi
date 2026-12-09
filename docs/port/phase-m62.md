# M62: ARC TRAIL as numbers (OFF, 1 to 64) and a mappable ARC KEY (HOLD or LATCH), Windows and Linux

macOS is not touched: the Mac gets no-op stubs of the three new bridge functions (as in M58 to M60) and `Script.clear` calls `_norns.arc_trail_stop` only if it exists.

## 0. The open question about the Push 2 touch notes (M61)

Answered in the M61 report and `phase-m61.md`: WATCH only recorded CCs, nothing filtered notes before it, "Ableton Push 2 2" is the User port. WATCH shows notes since `10c42c2e`. Nothing in this change depends on the answer.

## 1. ARC TRAIL as numbers

### The scale (one place: `lua/core/midimap_settings.lua`)

- `M.TRAIL_TAU_MIN = 0.035` (number 1) and `M.TRAIL_TAU_MAX = 5.0` (number 63). The time constant of number `n` (1 to 63) is `0.035 * (5 / 0.035) ^ ((n - 1) / 62)`: the same ratio (1.083) from each number to the next, so each step is the same step of feel, not of time. `M.trail_tau(n)` is that formula; 0 for OFF and 64.
- The window does not know the scale. `push_arc_config` hands it the number and the time constant in microseconds (`_norns.arc_trail_config(n, tau_us)`); `arc_trail.h` takes the time constant as an argument. To change the long end change `TRAIL_TAU_MAX`; nothing else has to follow (the info text and the C side read from it).
- **Number 63 = 5 s** for the time constant. A trail lasts about `tau * ln(v0 / 6)` (6 ticks per second is where the wheel counts as stopped): a hard flick (6000 ticks a second) about 35 s, a typical flick (3000) about 31 s. My choice, "tens of seconds"; easy to change in the one place above.
- **Number 64: no friction.** The speed does not fall at all (`f = 1`), and the stop-speed cut-off is not applied: the trail never ends by itself. A hand that was too slow at the release (under 6 ticks a second) still starts no trail: that is "was the wheel moving", not a friction cut-off.

### Saved values

- `arc_trail=off` stays OFF. The old names are read as numbers that give nearly the same time constants (the scale cannot hit the four old ones exactly, it is geometric from 0.035 with whole numbers): `short` is **1** (0.035 s), `medium` is **13** (0.091 s, was 0.09), `long` is **23** (0.204 s, was 0.20), `longest` is **31** (0.386 s, was 0.40). Largest difference 3.5 per cent. The file is written with the number at the next save; reading it again gives the same number.
- A damaged value (`sideways`, 65, 2.5) is OFF with a log line, as before.

### The page

- Row ARC TRAIL shows OFF or the number. E3 steps by one (up is longer), K3 steps up by one and 64 goes round to OFF. The value goes to the window at once (the M60 hook).
- The fixed line at the foot of the page (the hint line) says what the selected number means in plain words: `OFF: NO TRAIL`, `1: A FLICK STOPS IN 0.2 S`, `32: A FLICK STOPS IN 2.6 S`, `63: A FLICK STOPS IN 31 S`, `64: NO FRICTION, UNTIL TOUCHED`. The time is for a quick flick of 3000 ticks a second (about 3 turns), which is how a trail feels; a harder one lasts a little longer. The row stays short.

### What stops a trail (any number)

A press on the wheel (left click on the ring, right click on the ring's push), a new touch of a Push 2 encoder (M60), a new turn on that wheel, closing the arc window, SHARE ARC switched on or off: these were there. New: **loading or unloading a script** (`Script.clear` calls `_norns.arc_trail_stop`, which posts an SDL event, kind 19, and the SDL thread stops every trail; the window stays open). A trail with no friction therefore cannot run into another script. Nothing else stops a trail: it keeps pushing a mapped value against its limit until the owner touches or turns the wheel the other way (as asked). A press on the key button (mouse or mapped) leaves a trail alone.

## 2. ARC KEY

- **The row.** `ARC KEY` follows A4 on the page. Its internal id is `ak` (in the conf and preset files: `ak.type`, `ak.num`, `ak.dev`, `ak.ch`, `ak.threshold`, `ak.mode`). It has the same view as a key: LEARN, TYPE (CC or note), NUMBER, DEVICE, CHANNEL, THRESHOLD (a CC), and one more row: **MODE** (HOLD or LATCH, HOLD by default; E3 or K3 changes it), CLEAR. Same device and channel rules as the other rows, including the top DEVICE and CHANNEL rows.
- **Learn.** A CC above 0 or a note on is learned at once (it is a button: no "turn it both ways"); the same question is asked if another control has the message ("MOVE IT TO ARC KEY?").
- **Down and up.** A CC above the threshold (default **0**: any value above 0, the Push 2 buttons send 127) is down, 0 is up; a note on is down, a note off (or a note on with velocity 0) is up.
- **HOLD**: down while the device button is held. **LATCH**: each press toggles, the release is ignored.
- **What it does.** `_norns.arc_key(op)` (0 up, 1 down, 2 toggle) posts an SDL event (kind 20); the window sets the mapped bit of its key button (`ARC_BTN_MAP` in `arc_button.h`) and runs the same `arc_key_sync(0)` as the mouse: key 1 down/up to the script through the pty (`vgrid_enc_key`), and through SHARE ARC the same call reaches the other program. The round button in the window looks pressed while the mapped bit is set (it is drawn from `arc_key_btn != 0`). A press does not touch a trail.
- **Mouse and mapped press, the rule I chose.** Three sources of the same key, each with its own bit: the left mouse button (held), the right click (latch) and the mapped button (held in HOLD, toggled in LATCH). The key is down while ANY bit is set, and one down and one up reach the program for each change (never a second down). Each source clears only its own bit: a mouse latch is cleared by the next right click, a mapped latch by the next mapped press, and neither the mouse nor a mapped release can leave the other stuck. Ring 1's own push stays a fourth source, as in M59.
- **Letting go.** What a mapped press holds is let go when the row is cleared or changed (a preset, a mode change, a reload, the device unplugged, a learn starting). Leaving the page lets a held button go and leaves a latch alone (it is a key, like the mouse's latch). Closing the window clears every bit (`arc_release_keys`).
- **Closed window.** If the arc window is closed the press is said once ("ARC WINDOW IS CLOSED: F8", the same as a mapped encoder) and nothing is pretended. While WATCH is open, while a text entry is open and while MIDI MAP is off, nothing acts.
- **Presets.** Saved in `midimap.conf` and in the owner's own preset files (no device, no channel, like the others). The built-in presets (NONE, GENERIC REL 2S, PUSH 2) carry no ARC KEY and selecting them leaves the mapping alone; an own preset that has `ak` lines sets it. A file from before this has no `ak` lines: the row is empty.
- **Clash with the params MAP** (the CC of an ARC KEY that the script's params MAP also uses): the params MAP wins, as for every row, with the same toast ("ARC KEY CC9: PARAMS MAP WINS").

## 3. Tests (written first where they could be)

- `arc_trail_test.c`: number 1 trails about 0.2 s, 63 tens of seconds, each number at least as long as the one below, 64 never stops (10 minutes at two frame rates, a slow wheel too), 64 stops on a press, a new touch, a new turn, OFF; 64 changed to 1 fades; the old steps still last as in M58.
- `arc_button_test.c`: the mapped bit with the mouse's two (HOLD, LATCH, with the left button, the right latch, ring 1's push, a late release after the window closed).
- `arc_gain_test.lua`: the number scale (monotonic, the same ratio, 1 = 0.035, 63 = TRAIL_TAU_MAX, 64 and OFF none), the conversion of the old names (1, 13, 23, 31 within 4 per cent of the old time constants), damaged values, saving and reading, the number and its time constant reaching the window. `midimap_page_test.lua`: E3, K3, OFF to 64, the info text in the fixed line (widths with the real font), the window told at once.
- `arc_key_test.lua` (new): the row (defaults, fields, saving, reading, damaged values, an old file, presets, CLEAR), learn (CC, note, 0 is not a press, the question), the layer (HOLD, LATCH, CC and note, device and channel, the top rows, a closed window, let go on every change, leaving the page, WATCH, text entry, MIDI MAP off, no `arc_key` function).
- `metro_watchdog_test.lua`: loading and unloading a script call `_norns.arc_trail_stop`, an error in it never stops the load.
- Window probes (`windows/ci/maiden_probe.py`, the real program on Windows in CI): number 1 trails shortly, 64 still turns 6.5 s after the release, and stops on a left click, a right click, a new touch, a new turn, the window closed and opened again, a script loaded; SHARE ARC off and on stop a 64 trail (the share probe now runs those two cases at 64); mapped ARC KEY (CC and note, HOLD and LATCH, with the left mouse button and with the right click's latch, the window's state read from the log) through the norns path; a mapped press leaves a trail alone.

## 4. Not verified here (HARDWARE-CHECKLIST, M62)

The feel of the numbers (1, 32, 63, 64) with a real hand and a real Push 2; the Push 2 buttons as ARC KEY in HOLD and LATCH (which CC a given button sends); the old settings after the conversion; a Max for Live device on the other end of SHARE ARC.
