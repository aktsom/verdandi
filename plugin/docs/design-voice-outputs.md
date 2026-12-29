# Softcut voices on the extra outputs: discussion note (built: see phase-voice-outputs.md, which also corrects the "post" wording below; the pre/post setting discussed here was removed after the owner's test, only "post" is left)

Owner's wish: the six softcut voices on the SINGLE plug-in's extra outputs, easy to use: one switch "voice outputs" (main mix / separate / main + out), a voice leaves the main mix only when its own output is in use in Live, a second setting pre / post for the level, engines stay on main, and how a voice appears on both a mono bus and a stereo pair.

## Is it possible? Yes. The pieces [code]
* **Where the voices are:** `crone/src/SoftcutClient.cpp`: six mono voice outputs (`output[v]`), summed with each voice's level and pan into one stereo `mix` (`mixOutput`), which goes on to the mixer (softcut level, reverb send, compressor, output level, tape). Engines (SuperCollider) arrive by another path and are not touched.
* **Same thread:** crone's `process()` runs inside the card callback (`verdandi_jack_null_process`, `jack_null.c:602,627`), so the six voices can be copied into a plain buffer in the same block, with no JACK ports.
* **The plug-in already knows which buses are in use** (`busActiveMask`, the window's bus line). It has to be told to the companion (one number in the shared memory).

## What it costs
| Part | Work | Cost |
|---|---|---|
| Copy the six voices (pre or post level) into a buffer in `SoftcutClient::process` | about 60 lines, only built with `VERDANDI_COMPANION` | cheap |
| "separate": skip a voice in `mixOutput` while its output is in use, with a short fade (about 10 ms) so that connecting a track does not click | in the same place | cheap, the fade needs care |
| "main + out": the voice stays in the main mix | nothing extra | free |
| In-use mask from the plug-in to the companion, voice mode to crone | one shared number each (protocol 10 -> 11, plug-in and companion from the same zip, as now) | cheap |
| Six more mono channels from the companion back to the plug-in, popped together with the main pair, so they have exactly the main output's latency (declared latency unchanged) | pump, shared memory (+ about 0.4 MB), plug-in `renderMain` fills the active buses | medium |
| The switch and pre/post as PARAMS (plug-in only), saved with the project like the MIX levels | about 40 lines Lua | cheap to medium |
| Tests (stand-in companion with known voices, test host checks every bus, pump test, Lua test) and CI | | medium (most of the work) |
Total about 3 days. CPU: six copies of one block, far below 0.1 % of a core. Memory: about 0.4 MB shared plus six small buffers.

## What it means for macOS, Linux and the standalone
`crone/src` is shared, but the Windows build compiles it into `norns` and `norns-companion` from one list (`windows/cmake/norns-sources.txt`) and only `norns-companion` defines `VERDANDI_COMPANION`. With everything behind that define, macOS, Linux and the standalone get the same code as now; I would show it as before (object code of `SoftcutClient` compiled without the define is identical; nothing under `macos/`, `linux/`). The Lua part is gated the same way as `audio_plugin.lua` (`_norns.companion_*`).

## Your five points
1. **The switch (main mix / separate / main + out):** all three are cheap; "main + out" costs nothing, so I would keep it as the last entry. One setting for all voices, saved with the project; default "main mix" (as today).
2. **A voice leaves the main mix only when its output is in use:** cheap, as proposed: no connected bus, the voice stays in main. **Known limit:** Live reports a bus as in use as soon as a track has it chosen, whatever that track's Monitor or Arm state. The VST3 interface tells the plug-in nothing about the consumer, so **the plug-in cannot detect a silent track**. What I can add cheaply: the window and the AUDIO page say which voices are currently taken out of main ("voices 1, 2 on their own outputs"), so a silent track is easy to explain; and "main + out" is the safe setting. Also: a voice that has left main is also missing from the norns tape recording and from the reverb send and compressor, which work on the main mix.
3. **pre / post:** cheap. Honest wording: "pre" = the voice as softcut plays it (before the script's level for that voice); "post" = after the voice's own level, **without pan, reverb, compressor and (corrected when it was built) without the MIX page's softcut level either**, which only exist on the sum. "Post" is therefore close to, not identical with, what the main output carries. Default post.
4. **Engines stay on main:** nothing to build.
5. **A voice on a mono bus and in a stereo pair:** the mono bus "Voice n (mono)" carries voice n. The pair "Voices 1+2 (stereo)" carries voice 1 on the left and voice 2 on the right (as the test tones do), a convenience for recording two voices on one stereo track; it is not a panned stereo image. A voice counts as "in use" when its mono bus or its pair is active; if both are active both carry the same signal (a copy, nothing is doubled in main, because the voice is removed from main once). No extra setting.

## Not testable here
How Live reacts when a track is chosen or removed while playing (clicks), the Monitor Off case, and the sound itself: owner test in Live.
