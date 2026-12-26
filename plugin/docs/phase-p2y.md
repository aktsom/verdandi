# Phase P2y: S1 menu cleanup, S2 inactive Sidechain bus, controller probe

Plug-in only. Branch `plugin`. Tags: [code] = checked in code, [test] = checked by a test here, [assumption] = not checked, [owner] = only the owner can verify in Live.
Decisions of the owner (recorded in `DECISIONS.md`): D-P2X-1 sidechain bus on the existing plug-in; D-P2X-2 read-only AUDIO page; D-P2X-3 NO input button in the plug-in window (input automatic, from the Sidechain chooser); D-P2X-4 hide SLEEP; D-P2X-5 no controller spreading, probe first; D-P2X-6 S1, then S2, S3 not in this phase.

## What the MIC/SYS/OFF button did in the plug-in (found before removing it)
- The window button sends `_norns.window_button(6)`, which calls `_menu.next_input()` (`lua/core/menu.lua`). [code]
- In the plug-in the input is OFF at the start, and the cycle is OFF, MIC, SYS, OFF. [code]
- MIC cannot open: the pump backend lists a device with `in_channels = 0`; `audio_device.c` answers "MIC needs an INPUT: choose one on SYSTEM > AUDIO" (a page whose INPUT row does nothing in the plug-in). [code]
- SYS cannot open: `be_open_sys` fails with "no system sound in the plug-in". [code]
- So the button could only show a note and never change the sound: meaningless in the plug-in. It is removed from the window (drawing and clicking), in all three window looks. The mapped-button action "input" (MIDI MAP) is not offered a new meaning; in the plug-in `window_button(6)` does nothing. [code]
- Not removed: the standalone's button (default of `skin_hide_input` is 0 and only `sdl_bridge_init` under `VERDANDI_COMPANION` sets it). [code]
- What I did NOT check: the old state of "input" in saved MIDI MAP mappings (a mapping for the "input" action stays in `midi_devices.conf`, and does nothing in the plug-in). [assumption]

## S1: menu cleanup
| Item | Plug-in | Standalone, Mac, Linux |
|---|---|---|
| HOME | SELECT, SYSTEM (no SLEEP) | SELECT, SYSTEM, SLEEP |
| SYSTEM > AUDIO | read-only info page (`lua/core/menu/audio_plugin.lua`) | unchanged (`audio_win.lua` / `audio.lua`) |
| Window button MIC/SYS/OFF | not drawn, not clickable | unchanged |

The plug-in is told apart by `_norns.companion_dev_slots ~= nil` (a function only the plug-in's norns has). [code]
The info page shows: RATE (from the host), BLOCK (host's last block / engine block), DELAY (engine), SIDECHAIN "not connected", and says "audio into norns: not wired yet" and "the host owns the sound card". K2 goes back. E1..E3 and K3 do nothing. It calls no function that writes: no `audio.conf`, no `os.execute`. [test: `linux/tests/plugin_menu_test.lua` traps every file open for writing and every `os.execute` while all keys and encoders are used]
The host block size comes from a new plug-in-only function `_norns.companion_audio_host` (the size of the host's last block, set in the pump). [test: `pump_test.c`]

### Text mock-up (screen of 128 x 64, as drawn)
```
HOME before                     HOME after (plug-in)
 SELECT >                        SELECT >
 SYSTEM >                        SYSTEM >
 SLEEP >

AUDIO after (plug-in)
 AUDIO (read only)
 RATE      48000 Hz (from the host)
 BLOCK     480 (host) / 512 (engine)
 DELAY     ~21 ms (engine)
 SIDECHAIN not connected
 audio into norns: not wired yet
 the host owns the sound card

Window buttons before:  K1 .. [MIX][TAPE][HOME][PARAMS][MIC][GRID][ARC][KEYS][MAIDEN]...
Window buttons after (plug-in): the MIC button is gone, the others keep their places and names
```
The gap left by MIC: the row is drawn from the same table, so the button is simply skipped and the others do not move. [code] [owner: look at it]

## S2: the inactive Sidechain bus
- `addAudioInput("Sidechain", stereo, kAux, 0)` (not default active) is the only addition to the buses. Output buses (Main + the aux outputs), event buses ("MIDI in", "MIDI out"), the class ids (`ids.h`) and the saved state code are not touched. [code]
- `setBusArrangements` accepts no input (as before) or ONE stereo input; a mono sidechain or two inputs are refused (the host then asks again with the bus's own arrangement). The output arrangement rules are as before. [code, test]
- `activateBus(input 0)` is logged ("input bus 0 (Sidechain) switched ON ... not used yet") and kept in an atomic flag that nothing reads yet. [code]
- `process()` never reads `data.inputs`. norns' input stays digital silence. [code]

### Tests (test host, Linux, stand-in companion)
- One input bus "Sidechain", stereo, aux, not default active; no second input; arrangement stereo; mono and two inputs refused; no input still accepted. [test]
- Output identical: four renders with the same blocks (24 blocks of 333 and 512 frames, all buses): without input (twice, as a control that the method repeats), with the bus declared but not active, and with the bus ACTIVE and loud noise in it. All four are byte-identical and not silent. [test]
- Old state: `plugin/tests/fixtures/state_p2w.bin` (52 bytes) was made by the build of HEAD before this phase (`bfe9686`, with the P2v/P2w MIDI out) through the test host's `COMPANION_STATE_DUMP`. The new build loads it (`setState` ok), prepares with the Sidechain declared, saves again with the same header and the same size. [test] CI runs this check on Linux and Windows (`COMPANION_STATE_FIXTURE`).
- Steinberg validator on 6mono and 3stereo: 47 tests passed, 0 failed (Linux). [test] The Windows build's validator runs in CI. [CI]
- What is not covered by a test: projects saved by earlier builds in Live. [owner]

### What only the owner can check in Live
1. That Live shows a "Sidechain" chooser on the device and that it says "No Input" by default. [owner] The documents say hosts show the chooser for an auxiliary input bus of an instrument, but I have not seen Live do it. [assumption]
2. That an older project with Verdandi instances loads and sounds as before, and that its MIDI out to another track still works. [owner]
3. That the Sidechain choice does not change anything you hear in this build (it is not read). [owner]
If Live does not show the chooser or refuses to load the plug-in with the new bus: report it, do not work around it (as agreed).

## Part C: the controller probe (separate zip)
`VERDANDI_MIDI_SPIKE=ccblock` (user environment variable, spike build only; inert otherwise). One round of 12 s, repeated; each case 2 s after the one before. Every send is in the log: "SPIKE ccblock round R case C step S: controller N value V, channel index I (= channel I+1) ...". [test: probe build, 55 checks incl. the five cases and the log lines]
| Case | At | What |
|---|---|---|
| 1 | 1 s | controllers 1, 2, 3, 74 on channel index 0 in the SAME block, values 11, 22, 33, 44 |
| 2 | 3 s | controller 1 on all 16 channel indexes in the SAME block, value = index + 1 |
| 3 | 5 s | controller 1, channel index 0, five values 51..55 in the SAME block (sample offsets 0..4) |
| 4 | 7 s | controller 1, channel index 0, ONE value per block, five blocks in a row, 61..65 |
| 5 | 9 s | controller 1 value 71 AND note 60 on in the SAME block; note off in the next block |
What it answers (for the owner to read in Live's MIDI Monitor, frozen at each case): does Live keep different controllers in one block (case 1)? different channels (case 2)? the five values (case 3)? one per block (case 4)? a controller together with a note (case 5)? From that the decision on option C (spreading) can be made on facts. The test host's block size is 512; Live's own block size may differ (the log says which block each send was in). **[From the MIDI Monitor device: WRONG for what Live records. The recorded clip held every value that was sent (owner, P2z part D): see `plugin/docs/phase-p2z.md` Part D.]**

## Not done (by decision)
S3 (audio from the Sidechain into norns), the automatic input, the sidechain line on the info page being anything but "not connected", and option C.
