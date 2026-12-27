# S3: audio from Live's Sidechain chooser into norns' audio input (plug-in only), and one function for the AUDIO page and the window

Approach in plain words (the owner agreed to it in this form): whatever track is chosen in the "Sidechain" chooser of the Verdandi device becomes norns' audio input, left to left and right to right (a mono source on both). It is automatic: there is no MIC / SYS / OFF button. Nothing chosen (or the bus inactive) = silence. norns' own routing, the input level and the monitor level work as on a normal norns. No new monitoring is added.

## The path of the audio [checked in code]
1. **Live's Sidechain buffers** reach `process()` as the input bus 0 (`processor.cpp`, `renderMain`). The plug-in reads them only while the host has switched the bus on (`activateBus`, `sidechainOn_`), with at least one channel and a buffer. A channel the host flags silent (`silenceFlags`) is silence, whatever its buffer holds (the VST3 rule). One channel only = the same samples on both sides. No allocation, no lock: the host's own buffers are copied straight into shared memory.
2. **Shared memory (protocol version 10, `plugin/ipc/companion_ipc.h`):** a second FIFO `in_fifo` next to the audio FIFO. `cipc_plugin_push_block_in` writes the block's input first and then the descriptor, with the flag `CIPC_F_INPUT`. A block that cannot be queued takes its input back; an input that does not fit is dropped and counted (`plug_in_dropped`) and the block goes on with silent input. A block without the flag carries no input: its input is silence. This is what makes "no change when a track is chosen or removed while playing": the state is per block, nothing is carried over. The protocol version changed (9 to 10): the plug-in and the companion must come from the same zip (as always; a mismatch gives the known message).
3. **The pump in norns-companion** (`audio_backend_pump.c`, `run_block`): the block's frames (or zeros) go into a small queue in the order of the blocks; the engine takes the oldest chunk (256 frames) of it for each of its calls and gets it as its **input** (`cb(in, ...)`). The queue starts with one chunk of silence because the engine runs up to one chunk ahead of the host. If the chunk is all zeros the engine is given NO input pointer, exactly as before this phase.
4. **`audio_device.c`'s card callback** (unchanged): `raw = in`, input mode MIC sets `src = raw`, the input meter (`in_peak_db`) is measured there, then it is re-blocked to the engine block (128) and goes into `cap_l / cap_r` of jack_null: the same place a sound card's input arrives in the standalone. From there crone's own mixer applies the input level, monitor level and routing.
5. **Switching the input on:** `audio_win.c`, under `#ifdef VERDANDI_COMPANION`, calls `vaud_input_set(1, 0)` after the audio start; the pump reports the input as open (`in_active`). Nothing in the Lua or the window can switch it off (the button is not there).

## Latency and delay budget [checked in code]
* The **declared latency** is unchanged (`link.cpp`, two host blocks, 512 to 2048 frames: no line of it was touched). The output path is unchanged (the engine's hand-over, 5 to 11 ms, is as before).
* New: the **input path** (Sidechain to the engine's input) is delayed by the queue's level, between 1 and 256 frames at the 256 frame chunk (up to 5.3 ms at 48 kHz), constant while running. It is not part of the output alignment and does not enter the declared latency. A script that records or delays the input hears the Sidechain that much later than Live's timeline (plus the engine's own work).
* CPU: the copy of two blocks of floats per host block, nothing else. The test host counts allocations in `process()`: still 0.

## Monitoring: what is the default, and what happens if the owner changes nothing [checked in code]
* norns' monitor level default is **0 dB** (`lua/core/state.lua:16`, `state.mix.monitor = 0`; the parameter `monitor_level`, `audio.lua:637`), the monitor goes to the output mix (`MixerClient.cpp:322`, `monitor_out = true`). So **the sidechain source is audible out of Verdandi by default**, and since the source track also plays in Live, it would be heard twice, a few milliseconds apart (a comb filter). I did not change it (as asked). Options are in `DECISIONS.md` (D-S3-1).
* Where the owner changes the levels in the plug-in now that SYSTEM > AUDIO is read only [checked in code; the pages are shared and unchanged]:
  * **MIX page** (menu panel "MIX", `menu.lua:27`, `menu/mix.lua:12-21`): E2/E3 select a pair: output and input level (`input_level`), monitor and engine, softcut and tape. The input meter is on that page (`mix.lua:115`).
  * **PARAMS > LEVELS** (`audio.lua:618-644`): output, input, monitor, engine, softcut, tape, and the monitor mode (stereo/mono) below.
  * Both are unchanged by this phase. The AUDIO page itself still writes nothing.

## Display (task 2): one function for the AUDIO page and the window
Before: the page showed the engine's inner block (`ENGINE 128 frames`, `DELAY ~5 ms`) and the window said "engine delay up to 512 frames = 10.7 ms": two things called one name. Now `cipc_handover_range_text` / `cipc_handover_chunk` (`companion_ipc.h`) make the words from the one number the pump writes (`comp_engine_frames`, two chunks of 256). The page reads them through `_norns.companion_handover` (C: `vcomp_handover`), the window through the shared memory. The page says `CHUNK 256 frames`, `DELAY 5-11 ms` and the footer `sidechain: in use / silent`; the window says "hand-over chunk 256 frames, delay 5-11 ms (up to 512 frames = 10.7 ms; not added to the latency)" and "Sidechain into norns' input: a track feeds it / nothing (silent)". No sound or timing changed.

## How I made sure macOS, Linux and the standalone are untouched [checked in code and by test]
| What changed | Why it does not reach the others |
|---|---|
| `audio_win.c` (the call that switches the input on) | inside `#ifdef VERDANDI_COMPANION`; only the target `norns-companion` is built with it (`windows/cmake/CMakeLists.txt:146`) |
| `audio_backend_pump.c`, `companion_host.h` | the pump is only linked into `norns-companion` (`CMakeLists.txt:133`) |
| `weaver.cc` (`companion_handover`) | declaration (line 233), registration (826) and definition are inside `#ifdef VERDANDI_COMPANION` blocks (218, 814, 1865) |
| `audio_plugin.lua` | loaded only where `_norns.companion_dev_slots` exists (`menu.lua:907`) |
| `audio_device.c`, crone, the mixer, Lua levels | **not touched** (the Linux audio tests build it unchanged) |
| `companion_ipc.h`, plug-in sources, tests | plug-in and companion only |
Tests: `plugin_menu_test.lua` (the standalone's pages are unchanged), the Linux audio tests are not affected because no file they use changed.

## Tests (all in CI, `plugin-p1.yml`)
* `pump_test.c`: the pump with fake host blocks: left stays left, right stays right (a swapped-channel mutation fails), blocks of changing sizes, a block without input is silence and the engine is given no input pointer, removal and return while running leave no stale audio, a dropped block takes its input back, an input that does not fit is dropped and counted; 90 blocks without Sidechain never give the engine an input pointer.
* `pump_input_chain_test.c`: the real `verdandi_audio_boot()` of the companion with the real `audio_device.c`: the input is ON by itself, the meter is at the floor with nothing chosen, moves (about -6 dB for a 0.5 tone) with a track, falls back when it is removed.
* `test_host.cpp` with the stand-in companion (`STUB_IN_REPORT`), through the real plug-in's `process()`: stereo (left on left 0.25, right on right -0.5, exact), mono on both sides, buffers flagged silent send nothing, bus declared but not active and no bus send nothing, switching while running (stops when removed, back when chosen). A mutation that sends no input fails four of these.
* `handover_test.c`: the page's and the window's words (5-11 ms at 256 frames and 48 kHz). `plugin_menu_test.lua`: the page (CHUNK, DELAY, no ENGINE, width at 6 px per character, sidechain state).
* **Not tested here:** Live's real Sidechain chooser with a real track, and listening (owner test below). Whether Live passes a mono source as one channel or as two identical ones is not known; both are handled.

## Owner test (short)
1. Install the new zip. In Live, put a track with sound on (or any clip) and choose it in the **Sidechain** chooser of the Verdandi device ("Audio From").
2. In norns (the window): open the MIX page: the **input meter moves**. Load a script that uses the input (a looper or delay, e.g. one that has an audio input level) and check that it hears the track. For a first look turn the **monitor** up on the MIX page to hear the input (it is at 0 dB by default: you will hear the source twice, see D-S3-1).
3. Choose "No Input": the input meter falls to nothing. Choose another track while playing: no crash, no noise.
