# Plan (nothing built): the plug-in follows Live's audio; norns gets Live's audio through a sidechain; the plug-in's menus are cleaned up

Status: **plan only, written in P2x. No code was changed, no zips were made.** Branch `plugin`. The standalone, macOS and Linux keep their behaviour: everything below is gated to the plug-in's companion (`VERDANDI_COMPANION`, the environment variable `VERDANDI_COMPANION_ACTIVE` in Lua).
Tags: **[code]** read in the code (file named), **[test]** covered by a test that exists now, **[assumption]** not verified (needs Live, the owner, or the host's documentation).

## 1. What the plug-in does with audio input today
- **No audio input bus is declared [code `processor.cpp`].** The constructor adds one event input ("MIDI in"), one event output ("MIDI out"), one stereo main audio output and `kAuxCount` auxiliary audio outputs (the variants: 6 mono or 3 stereo) and no audio input. `setBusArrangements` refuses any layout with an input (`numIns != 0` returns false) [code]. Class ids exist per variant (`ids.h`) [code].
- **What norns gets as its input (the ADC) in the plug-in: digital silence [code].** The plug-in sends the companion only a block descriptor, the MIDI events and the transport (`cipc_plugin_push_block`); no audio goes that way. In the companion the "card" is the pump backend (`audio_backend_pump.c`): it lists one device with `in_channels = 0`, ignores the input fields of the open request, and calls the engine's callback as `cb(NULL, tmp, k, ...)` (`run_block`). In `audio_device.c` the callback then has no input (`raw == NULL`), so `src` is NULL and zeros go into the input fifo (`fifo_push1(&fi, src ? ... : 0.f, ...)`), which is what `verdandi_jack_null_process(E, cap_l, cap_r, ...)` gets as the capture pair for crone and scsynth (via the audio bridge).
- **Where the input would come from in the standalone:** a PortAudio stream (WASAPI or ASIO) or the WASAPI loopback of the system sound, chosen with the MIC / SYS / OFF switch; the input is OFF at the start until MIC or SYS is chosen [code `audio_device.c`: `in_mode`, "input is OFF at the start"]. In the plug-in the MIC choice has no source (the pump has none; `be_open_sys` answers "no system sound in the plug-in") [code]; what the owner sees when pressing the window's input button in the plug-in is **not verified** [assumption; the strings of the note "MIC needs an INPUT: choose one on SYSTEM > AUDIO" exist in `audio_device.c`].

## 2. Feeding another Live track into norns: sidechain or effect variant
**Fact [assumption]:** a plug-in on a MIDI track gets no audio input from that track; a VST3 auxiliary input bus is what hosts show as a sidechain source. That Live shows its "Audio From" sidechain chooser for an **instrument** plug-in that declares an auxiliary input bus is **not verified here** and is the first thing the owner's test of step S2 must show.

**Option A (recommended): a sidechain (auxiliary stereo input) bus on the existing plug-in.**
- Declare one audio input bus "Sidechain", type auxiliary, stereo, **not active by default** (`addAudioInput(..., kAux, 0)`), so a project that does not use it is unchanged.
- Accept in `setBusArrangements`: no input, or one input that is mono or stereo (the output rules stay exactly as now).
- In `process()`: when the bus is active and has buffers, copy the block's samples to a new ring plug-in to companion (protocol version 10, next to the descriptor ring), as interleaved stereo; when it is not active, send nothing.
- Companion: `run_block` hands the samples to `cb(in, ...)` instead of `cb(NULL, ...)`, in the same chunking as it already does for the output; the input mode is set to "on" while the host says the sidechain is active (see D-P2X-3).
- **Mono and stereo, and the map to norns:** the bus is declared stereo. Left goes to norns input left (ADC 1), right to norns input right (ADC 2). If Live (or another host) gives a mono layout, the one channel goes to both [assumption on what Live delivers for a mono source: the plan is to accept both layouts and to copy mono to both sides, which needs no guess about Live].
- Latency: the input follows the same timeline as the output (one more block through the ring, the same as the audio out already has); the plug-in's reported latency stays as it is [code for the output path; the exact figure for the input is to be measured in S3, **assumption** until then].

**Option B: an effect-type variant** (a second class in the same file, with its own class id, sub category `Fx`, a normal stereo audio input on the main bus, and MIDI input if the host gives it).
- Pro: the host's normal routing (an audio track, a return or a group takes the effect) feeds the input directly.
- Con: **an effect on an audio track gets no MIDI in Live**, so scripts that need MIDI keys, notes, clock or the mapped controllers (the whole MIDI side built in P2a to P2w) would not work in that variant. It is a second plug-in to build, test, document and keep in step (two more class ids for the two bus variants), and an existing project cannot switch between the two. Effort about 3 to 4 days more than option A.
- **Recommendation: option A.** It adds audio to the plug-in that already has the MIDI, and changes nothing for projects that do not use it. Option B is worth a second look only if Live turns out not to show a sidechain chooser on an instrument.

## 3. Risk: a changed bus layout
- **Plug-in id:** unchanged (class ids in `ids.h` are not touched). **Audio output layout:** unchanged (main stereo plus the aux outputs; input and output buses are counted separately in VST3, so no output bus index moves) [code for the declaration; assumption for how Live numbers them, but Live reads the layout from the plug-in at load].
- **Saved state:** the plug-in's own state blob (`VCT1`, parameters and the project data of the companion) does not contain bus information [code `processor.cpp`/`controller.cpp`: the state is written by `getState`]. What Live stores about routing (which track feeds the sidechain) is Live's; a project saved before has no sidechain routing, so it loads with the bus off [assumption].
- **Existing Live projects:** they should open as before: the new bus is inactive and unrouted; Live may need a rescan of the plug-in before it shows the chooser (it caches plug-in information) [assumption]. This is the point the owner's first test of S2 checks: open an old project, confirm it plays as before.
- **A host that does not support the aux input:** the bus is simply inactive and nothing arrives [assumption, normal VST3 behaviour].
- **Test before release:** the Steinberg validator in CI (it checks bus handling) [test, exists for the current layout] and the test host, extended with the input bus.

## 4. Hard rule: norns-internal routing stays exactly as it is
- The sidechain would **only add** samples to the norns input pair, the same place where a sound card's input arrives today (`cap_l`, `cap_r` into `verdandi_jack_null_process`) [code]. Nothing inside crone and scsynth is touched: engine-to-softcut routing, an engine's audio recorded into another script's input, the tape and the mixer levels live inside norns and do not pass this place [assumption that nothing else writes to `cap_l`/`cap_r`; checked for the callback path only].
- **With nothing connected nothing changes:** the bus is inactive, the plug-in sends no samples, the companion keeps passing zeros. To be proven by a test in S3: the companion's output blocks with the sidechain inactive are sample-identical to the present build's for the same input (pump test and test host) [to be written; nothing exists now].
- If the owner routes a track into the sidechain, that audio **adds** to whatever else reaches the ADC (nothing, today, in the plug-in), then the existing norns input settings (the mixer's input level, the monitor level) apply as they do for a card.

## 5. Menu audit of the plug-in
How I know the list: `lua/core/menu/system.lua` has no plug-in case; the plug-in runs `NORNS_PLATFORM=windows`, so its SYSTEM list is the Windows standalone's [code]. Pages that differ in the plug-in are marked.

**Pages reached with K1 (the E1 ring of four) [code `menu.lua`]**
| entry | what it does today | verdict | reason |
|---|---|---|---|
| MIX | the six levels (output, input, monitor, engine, softcut, tape) and the VU | keep | norns mixer and internal routing stay |
| TAPE | record / play to the tape folder (made per plug-in project: `config.lua` sets the folder) | keep | |
| HOME | SELECT, SYSTEM, SLEEP | change | see SLEEP |
| PARAMS | the script's parameters (the plug-in saves them in the project) | keep | |

**HOME level [code `home.lua`, `sleep.lua`, `norns.lua`]**
| entry | what it does today | verdict | reason |
|---|---|---|---|
| SELECT | the script list, load a script | keep | |
| SYSTEM | the list below | keep | |
| SLEEP | asks "sleep?"; K3 stops a tape recording, saves the state, runs the cleanup, **sets the DAC level and the headphone gain to 0** and asks the system for "shutdown" | **hide** | a plug-in sleeps with its project; Live owns the life of the plug-in. What the Windows build does with the shutdown action inside the companion is **not checked**, the level 0 would mute the instance until a restart [code for the Lua part] |

**SYSTEM list [code `system.lua`]: DEVICES, PORTS, AUDIO, MODS, LOOK, CONTROLS, FILES, RESET, RESTART.** (WIFI, UPDATE, SETTINGS, SCREEN, THEME and EXT FOLDERS as separate entries are **not** in the Windows list: WIFI and UPDATE are already not shown in the plug-in.)
| entry | what it does today | verdict | reason |
|---|---|---|---|
| DEVICES > midi, grid, arc, hid, keyboard layout | the device slots; in the plug-in the per-instance device table (P2a/P2b) and the on/off words | keep | plug-in specific work already done |
| PORTS | read-only: GRID, ARC, MIDI ROUTES sections | keep | |
| AUDIO | see the rows below | **change** | Live owns the device |
| MODS | list of norns mods, enable/disable | keep | nb voices, sidvagn |
| LOOK: SCREEN (PRESET, COLOUR, BRIGHTNESS, CONTRAST, SCREENSAVER if present, SAVE, DELETE) and THEME (GRID LEDS, GRID, ARC LEDS, ARC, STYLE, PIXEL LOOK, PRESET, NORNS, KEYS, ENCODERS, BUTTONS, FONT, SAVE, DELETE, RESET WINDOWS) | the look of the window and the skins | keep | the plug-in has its own windows |
| CONTROLS (MIDI MAP): PRESET, DEVICE, CHANNEL, LEARN, E1 to E3, K1 to K3, A1 to A4, ARC KEY, UI BUTTONS, SAVE AS, SAVE AS PUSH 2, DELETE PRESET or RESET PUSH 2, MIDI MONITOR | maps MIDI to norns controls | keep | |
| FILES: CLEAN UP (ARM PLUG-INS, CLASSES, DISABLED, LOGS, CRASHES, SEEDED, CACHE, MI-UGENS, REMOVE) and EXT FOLDERS (ADD FOLDER, the folders, old import links) | disk cleaning, folders shown in the file browser | keep | |
| RESET | deletes system settings (pset, state, favorites, mods, display settings) and restarts | keep | not audio; it also restarts the companion (assumption for the plug-in) |
| RESTART | asks "restart?", K3 `_norns.restart()` (exit code 42; the plug-in starts the companion again, `link.cpp`) | keep | the one "power" entry a plug-in needs |

**AUDIO rows [code `audio_win.lua`, `audio_backend_pump.c`]:** what each does in the plug-in today.
| row | what it does today in the plug-in | verdict |
|---|---|---|
| DRIVER (normal / exclusive; low latency only with ASIO) | lists WASAPI choices; the pump has no WASAPI or ASIO, and ignores the choice (`be_open` does not read the device, exclusive or rate fields) | hide |
| OUTPUT (device, "default") | shows the one device "Verdandi plug-in"; nothing else to pick | hide |
| OUT CH (ASIO only) | never shown (no ASIO in the plug-in: `asio_usable` is 0) | n/a |
| INPUT (none or a device; "always OFF at the start, the MIC button switches it on") | lists input devices from the backend list: none (`in_channels = 0`); no effect | hide, replaced by a read-only line "sidechain: connected / not connected" once S3 exists |
| IN CH | shown only with an input chosen; no effect | hide |
| BUFFER (auto, 64 to 512) | the pump takes the host's block; the value is not used | hide |
| TEST (a click and listen, or a 2 s self-test) | without an input a self-test of the engine's output path | change: keep a self-test of the engine only if it works against the pump (**not checked**), else hide |
| status line ("normal  41 ms  u0 x0") and the audio numbers written to norns.log every 10 s | numbers of the pump | change: show rate, host block and the plug-in's latency (read-only) |
Whether pressing K3 on these rows writes the standalone's `audio.conf` (the page's file is `/home/we/audio.conf`) from the plug-in, so that a change made in the plug-in could change the standalone's settings, is **not checked** [assumption; to be answered before S1].

**The window's input button (MIC / SYS / OFF, one of the 14 UI buttons) [code]:** change: in the plug-in only OFF (mute the sidechain) and ON (the sidechain), no SYS (it cannot work: `be_open_sys` fails) and no device choice.

### Mock-up: the plug-in's menus before and after
Before (what the plug-in shows now [code]):
```
HOME            SYSTEM              AUDIO (rows)
 SELECT          DEVICES >           DRIVER   normal
 SYSTEM          PORTS >             OUTPUT   default
 SLEEP           AUDIO >             INPUT    none
                 MODS >              BUFFER   auto
                 LOOK >              TEST
                 CONTROLS >          normal  41 ms  u0 x0
                 FILES >
                 RESET
                 RESTART
```
After (proposal):
```
HOME            SYSTEM              AUDIO (read-only, "Live owns the sound card")
 SELECT          DEVICES >           RATE       48000 (from Live)
 SYSTEM          PORTS >             BLOCK      512 (from Live)
                 AUDIO >             LATENCY    ... frames
                 MODS >              OUTPUTS    main + 6 aux
                 LOOK >              SIDECHAIN  not connected   (or: connected, stereo)
                 CONTROLS >
                 FILES >
                 RESET
                 RESTART
```
The entry AUDIO stays in the list (so nobody looks for it) but shows no choices; SLEEP is gone from HOME. Everything else is as it is. (The owner would also see no AUDIO choices that did nothing.)

## 6. Steps, effort, risks
Small steps, each can be tested alone by the owner (days of work, without the owner's test rounds):
- **S1 menu cleanup, plug-in only (0.5 to 1 day).** Hide SLEEP; replace the AUDIO page by the read-only page; the input button reduced. Gated by `VERDANDI_COMPANION_ACTIVE`; Lua page tests with the plug-in flag on and off (the standalone's pages unchanged, tested by the existing audio page tests). Risk: low. Owner test: look at the menus.
- **S2 declare the sidechain bus (1 day).** Bus added (inactive by default), `setBusArrangements`, validator, test host with an input bus; **nothing is sent yet**. Owner test: Live shows a Sidechain chooser on the device; an old project loads and sounds as before. Risk: Live's behaviour with an instrument with an aux input (assumption) and the plug-in cache; the plan stops here if Live shows no chooser (then option B is reconsidered).
- **S3 audio in the ring and into norns (1.5 to 2 days).** Protocol version 10 with an input ring; copy in `process()`; companion passes it to `cb(in, ...)`; input mode on while the bus is active; the "sample-identical when not connected" test; a test with a tone; measure the latency. Owner test: a track with a sound routed into the sidechain, norns' MIX page IN meter moves, a script that records or processes its input hears it; the engine and softcut routing checked with sidvagn into another script as before. Risk: timing and the zero-allocation rule in `process()`; the input's alignment with the output.
- **S4 the read-only AUDIO page shows the sidechain state and the latency (0.5 day).** Owner test: connect and disconnect, watch the line.
- **S5 documentation, README, hardware list (0.5 day).**
Total about 4 to 5 days of work, plus the owner's test rounds. Option B would add 3 to 4 days.
**Risks overall:** (1) Live may not offer a sidechain on an instrument plug-in (found early in S2); (2) a changed bus layout changes what Live caches: a rescan; (3) any change in `process()` can break the "allocates nothing" rule (tested); (4) the AUDIO page and the standalone's `audio.conf` may share a file (to check in S1); (5) the effect of removing choices on people who used them: none in the plug-in (they did nothing) [code].

## Decisions for the owner
- **D-P2X-1 how audio gets in:** (a) sidechain bus on the instrument [recommended], (b) a separate effect variant, (c) nothing (keep silence).
- **D-P2X-2 the AUDIO page in the plug-in:** (a) read-only info page, same place [recommended], (b) remove the entry, (c) leave it.
- **D-P2X-3 the input switch when the sidechain is active:** (a) automatic on, the window button only mutes [recommended], (b) the owner switches MIC on by hand every time, (c) always on.
- **D-P2X-4 HOME > SLEEP:** (a) hide it in the plug-in [recommended], (b) keep it.
- **D-P2X-6 order:** (a) S1 first (menus, low risk), then S2, S3 [recommended], (b) S2 first to learn what Live does, then S1.
(D-P2X-5 is the controller spreading in `phase-p2w.md`.)


## Status after P2y (S1 and S2 built)
- S1 and S2 are built (`phase-p2y.md`); D-P2X-1..4 and D-P2X-6 are decided as recommended, D-P2X-3 in a changed form: no button in the window at all, the input is automatic from the Sidechain chooser ("No Input" = silence). The finding about what the button did in the plug-in is in `phase-p2y.md`.
- The mock-up of section 5 is built for HOME, the AUDIO page and the window buttons (see the mock-up in `phase-p2y.md`).
- Next: S3 (audio from the Sidechain into norns' input; the "input on" state follows the bus: active bus = input on, inactive = off), then S4/S5 as before. S3 must keep the hard rule of section 4 (norns-internal routing untouched).
