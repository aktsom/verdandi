# Voice outputs: softcut's six voices on the SINGLE plug-in's extra outputs (protocol version 11)

Decided by the owner (discussion note: `design-voice-outputs.md`): one switch "voice outputs" (main mix / separate / main + out), a second setting pre / post, a voice leaves the main mix only when its own output is in use in the host, SuperCollider engines stay on the main output, saved with the project like the MIX levels, shown in the status window and on the AUDIO page. **The SINGLE plug-in only.** The two older plug-ins, the standalone, macOS and Linux are not changed.

## What the owner sees
* **PARAMS > SOFTCUT** (after the three softcut inputs), two rows:
  * `voice outputs`: `main mix` (default: as always), `separate`, `main + out`.
  * `voice out level`: `pre`, `post` (default).
* `main mix`: nothing changes. `separate`: a voice whose output is in use in Live ("Voice n (mono)" or the pair that holds it is chosen as a track's "Audio From") is taken out of the main mix and goes only to its own output. `main + out`: it is in the main mix and on its output.
* A voice whose output is **not** in use always stays in the main mix: nothing becomes silent by switching to `separate`.
* The stereo pair "Voices 1+2 (stereo)" carries voice 1 on the left and voice 2 on the right (mono voices side by side, not a panned image). A voice on both its mono bus and its pair has the same signal on both; the voice leaves the main mix once.
* The status window has a line: the setting, pre/post, and the voices that are out of the main mix now. The AUDIO page has the same in two short lines (`out of main: 1 2` and, in `separate` with a voice taken out, `Monitor Off = silent`).
* Engines (SuperCollider: mxsynths, mxsamples, ...), the tape, the monitor and the input stay on the main output only.

## What "pre" and "post" are [checked in code: `crone/src/VoiceTapMix.h`, `SoftcutClient::voiceTap`]
* **pre**: the voice as softcut plays it (`output[v]`), before the voice's own level and pan.
* **post** (default): the voice times its own level (`softcut.level_cut`, the one a script sets per voice). **Without** pan, reverb, compressor, the MIX page's softcut level, the output level and the tape: these exist only on the sum. This is narrower than the owner's earlier wording "post is what the main output carries today": the main output carries those too. The numbers: a voice at level 0.5 on the output is 0.5 of itself, whatever the MIX page's softcut level is. (An earlier discussion note said the MIX page's softcut level was included: it is not.)

## Known limit: Monitor Off
Live counts a bus as "in use" as soon as a track has it chosen in "Audio From", **even when that track is set to Monitor Off and is not armed**. The plug-in only learns which buses are switched on (`activateBus`); the VST3 interface tells it nothing about the track that receives them. In `separate` the voice is then out of the main mix and the track plays nothing: silence. The plug-in cannot detect this. What helps: the window and the AUDIO page say which voices are out of the main mix ("out of main: 1 2"); `main + out` is the safe setting (the voice is in the main mix too); setting the track's monitor to In or Auto (arm it) makes it play. A voice that is out of the main mix is also missing from norns' own tape recording and from the reverb and compressor, which work on the main mix.

## How it works [checked in code]
1. The plug-in (`processor.cpp`) writes `plug_voice_cap = 1` (only the SINGLE plug-in) when it makes the shared memory, and every block `plug_voice_mask` (bit v: the mono bus of voice v+1 or the pair that holds it is switched on).
2. The companion (`audio_backend_pump.c`) copies the mask and the flag into `g_vtap` (`crone/src/voice_tap.h`) at the start of every block. norns' Lua (`lua/core/audio.lua`) sets mode and pre/post with `_norns.companion_voice_outputs`.
3. crone's `SoftcutClient::process` (only with `VERDANDI_COMPANION`, and only while `g_vtap.active`) copies each voice's block into `g_vtap.buf` (`voiceTap`) and mixes a voice that is taken out with a gain that goes to 0 (and back to 1) in about 10 ms (`mixOutput`, no click). At gain 1 it mixes as it always did.
4. `audio_device.c` (only with `VERDANDI_COMPANION`) re-blocks the voices through a fifo that is pushed and popped exactly like the main output's fifo (including its start-up priming), so they leave with the main output's delay and alignment. `audio_backend_pump.c` carries them with the main pair into the shared memory (`vfifo`, six mono channels, same indices as the main pair); the plug-in pops them together with the main pair (`cipc_plugin_pop_audio_v`).
5. The plug-in puts voice v on "Voice v+1 (mono)" and on channel v&1 of the pair that holds it, for the buses that are on, after the test tones (`renderVoices`). With the test tones on, the extra outputs carry the tones (the test of what a bus carries) and not the voices.
6. The window and the AUDIO page read back which voices are out (`comp_voice_out`).
* Protocol 11: shared memory +384 KB (`vfifo`: 6 x 16384 floats; the layout is the same for all three plug-ins, the pages are touched only where voices are written), new fields `plug_voice_cap`, `plug_voice_mask`, `comp_voice_out/mode/post`. Plug-in and companion come from the same zip; an old companion with a new plug-in (or the reverse) is refused with the version message as for every earlier bump.
* Saved with the project: `norns.state.mix.voice_out` (1..3) and `voice_post` (1..2) in `system.state`, written when the choice changes (the snapshot's watcher looks at them, `companion_snapshot.lua mix_key`). They exist only where the C function `_norns.companion_voice_status` says the plug-in has voice outputs.
* Cost: a copy of six blocks per engine block plus the plug-in's six copies per host block: below 0.1 % of a core [assumption from the arithmetic; not measured]. Latency: unchanged (the voices travel with the main pair).

## Why macOS, Linux and the standalone are unchanged
* `crone/src/SoftcutClient.cpp`, `.h`, `matron/src/platform/windows/audio/audio_device.c`, `matron/src/weaver.cc`: everything new is inside `#ifdef VERDANDI_COMPANION`. Removing those blocks gives back the file as it was (checked by script: `IDENTICAL without VERDANDI_COMPANION`, all four), and **`audio_device.c` compiled without the define gives identical object code** (disassembly compared) [checked by test, local].
* `audio_backend_pump.c`, `voice_tap.h`, `VoiceTapMix.h` are compiled only into `norns-companion`.
* Lua: `state.lua`, `audio.lua`, `audio_plugin.lua`, `companion_snapshot.lua` check `_norns.companion_voice_status` (a C function that exists only in the plug-in's norns, and says true only for the SINGLE plug-in). Without it the params, the group size (3), the state file, the AUDIO page and the snapshot key are as before (`plugin/tests/voice_params_test.lua`, `linux/tests/plugin_menu_test.lua`).
* The two older plug-ins: `plug_voice_cap` is 0, `g_vtap.active` is 0: crone and the card layer take the old path (`pump_voice_test`: the voice fifo is not written, the main pair is as before).
* Nothing under `macos/`, `linux/` (except a test in `linux/tests`), `windows/` (the launcher and installer) changed.

## Tests
* `plugin/tests/pump_voice_test.c`: the real pump, card layer and jack_null with a stand-in for crone: voice v arrives sample-for-sample in step with the main pair, for host blocks of 512, 300 and 97 frames and engine blocks of 128, 192 and 64 (mutation check: without the fifo priming it fails at 192); mask reaches crone; taken mask reaches the plug-in; mode and pre/post reach the shared memory; cap 0 = old path.
* `plugin/tests/crone_voice_test.cc`: the arithmetic of the tap with crone's real `LogRamp`: pre, post (same level values as the mix), a silent voice, the taken mask (only in `separate`, only voices in use), the ramp (about 10 ms, no click, untouched at gain 1).
* `plugin/tests/test_host.cpp` (single): voice v on its mono bus and on its pair channel, nothing else on them, the mask (a voice counts when its bus OR its pair is on), inactive buses silent, main unchanged, tones override.
* `plugin/tests/voice_params_test.lua`: the params, their order and defaults, what they send, state file, snapshot.
* `linux/tests/plugin_menu_test.lua`: the AUDIO page lines.

## Not tested here
* The real `SoftcutClient` (softcut is a submodule this checkout does not have; the Windows build compiles it): the wiring is read-checked, the arithmetic is tested separately. Windows CI compiles it.
* Live: how a track reacts when the output is chosen, the sound itself, the Monitor Off case, the click-free switch (owner test).
