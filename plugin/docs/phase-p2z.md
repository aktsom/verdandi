# P2z: late MIDI out and clock timing (measurement and analysis only)

**Nothing in the plug-in or the standalone behaves differently after this phase.** Added: tools (`plugin/tools/timing/`), two tests (`plugin/tests/p2z_timing_test.py`, `plugin/tests/p2z_clock_phase_sim.cc`), one CI step that publishes a tools zip.
Tags: **[code]** checked in code (file:line), **[test]** checked by a test run here (simulation or unit test, not Live), **[assumption]** not checked, **[Live]** only the owner can see it in Live.

## The question
The owner's script (in a Verdandi Companion instance, synced to Live) sends notes to "Verdandi host"; another Live track records them; the recording sits late against the grid (eye reading, ±5 ms, unreliable: about 25 ms at buffer 128, about 33 ms at 1024; Live 12.4.17, 48 kHz, 70 BPM). "Keep Latency" on the receiving track gives the same.

## Part A: the delay budget

### A1. One note, from the script to Live (what the owner sees)
| # | Stage | What it costs | Tag |
|---|---|---|---|
| 1 | The script calls `midi_send`; `vcomp_host_midi_out` stamps the note with `cipc_now_us()` (the plug-in's wall clock) and puts it into the out ring | microseconds | [code] `audio_backend_pump.c:379`, ring `CIPC_MIDI_OUT` 4096 |
| 2 | The plug-in drains the ring **at the start of its next `process()` call** (step 2 of `emitMidiOut`, before the audio is handled), up to 512 events per block | up to one block of waiting | [code] `processor.cpp:566, 870, 646` |
| 3 | The event gets a sample offset: `midiOutOffset(t, start of the PREVIOUS block, rate, n)`. An event made while block k was played is put into block k+1 **at the same distance from the block's start**. So every event leaves exactly one block later than it was made, with the spacing kept; older events go to offset 0, newer to n-1 | **n frames extra, always** (2.67 / 10.67 / 21.33 ms at 128 / 512 / 1024) | [code] `midi_out.h:15`, `processor.cpp:652` |
| 4 | Live receives the event in the plug-in's output at that block and position. How Live applies **plug-in delay compensation (PDC) to a plug-in's MIDI output**, and where a recorded note lands, is not known | unknown, can be 0 or the declared latency | [assumption], decided by Test 1 [Live] |
| 5 | What the script saw: a note that came **from Live** to the script (Test 1's loopback) is delivered by the pump the moment it handles the block; the event's sample offset is ignored for notes (only used for controller pacing) | the source note's offset inside its block is lost: 0 to n | [code] `audio_backend_pump.c:468` (`pace_event`), delay 0 for notes |

For a script that makes the note on its own (clock-driven), stages 1 to 4 are the whole MIDI-out path; stage 5 and the loopback exist only in Test 1.

### A2. The clock, from Live's transport into norns
| # | Stage | What it costs | Tag |
|---|---|---|---|
| 1 | Each block: `tempo`, `ppq` (= `projectTimeMusic` at the **start** of the block), flags, `host_time_us = cipc_now_us()` (the wall time of the `process()` call, **not** the time the block is heard), are sent to the companion | one block of position information is "old" by up to n frames; the wall time of a call is not the audio timeline (Live may call early or in bursts) | [code] `processor.cpp:921, 971` |
| 2 | Companion thread (TIME_CRITICAL) waits for the event, up to 20 ms; handles the block | thread wake, assumption 0.1 to 1 ms | [code] `audio_backend_pump.c:574, 673`; size [assumption] |
| 3 | `vcg_block` makes 24-ppqn MIDI clock from tempo+ppq with a frame offset inside the block; each tick is stamped `host_time_us + frame/rate`; a smoothed offset `cur += (off-cur)*0.05` maps the plug-in's clock to norns' clock | wall-clock, not timeline; smoothing hides slow drift only | [code] `audio_backend_pump.c:496`, `vcomp_clockgen.c`, `device_midi_win.inc:60-71` |
| 4 | norns' clock source is **MIDI** by default (`VERDANDI_COMPANION_CLOCK=host` selects the direct source). `clock_midi.cc`: the tempo is the mean of the last 24 tick intervals; the beat is `counter/24` at the last tick, interpolated | see A3 | [code] `clock_midi.cc:50-115` |
| 5 | Scheduler: a polling thread, 1 ms loop; sync events fire when the beat passes; the Lua coroutine resumes through the event queue | about 0.5 ms average (1 ms loop) plus a queue hop | [code] `clock_scheduler.cc:135`; size [assumption] |

### A3. A finding about the clock (checked by test)
`clock_midi_handle_clock` returns early on the **first tick of a run** (`last_tick_time_set` false at boot, `clock_midi.cc:55`; or an interval above 4 s per beat, i.e. a pause of more than about 0.17 s since the last tick, "assume clock stopped", `:70`), before it counts. The counter starts at -1 (`:110`), so after this first tick it is still -1 and the beat is **one tick behind** the host for the whole run. At 70 BPM one tick is 60000/70/24 = **35.7 ms** [code]. The simulation below runs the real `clock_midi.cc` with the real `vcomp_clockgen.c` and a fake clock and shows norns' beat reaching a sixteenth note **34 / 28 / 24 ms late at 128 / 512 / 1024** (averages) with the MIDI source, and **0.4 ms late** with the host source [test: `p2z_clock_phase_sim.cc`; assumptions in it: the pump handles a block 0.4 ms after the plug-in pushed it, no jitter in the host's calls]. The size of the one-tick lag is explained by the code; **why it shrinks with the buffer size in the simulation (34 > 28 > 24) is not explained yet**, and the simulation does not model Live. Test 2 decides if this is real on the owner's machine.
In the same simulation, a note a script plays "on the beat" and which then goes out through the plug-in lands in Live's timeline **38 / 40 / 47 ms late** (MIDI source) and **4.6 / 12.6 / 23.2 ms late** (host source) at 128 / 512 / 1024 [test; assumptions: poll 1 ms, output 1 ms]. That is the clock error plus the stage 1 to 3 delays of A1.

### A4. Latency the plug-in declares, and buffer size
* `getLatencySamples()` returns `latencyFrames` (`processor.h:32`); it is the **prime** of the audio FIFO: `2*maxBlock` clamped to [512, 2048] frames (`link.cpp:88-94`), i.e. 512 / 1024 / 2048 frames = 10.7 / 21.3 / 42.7 ms for a maximum block of ≤256 / 512 / ≥1024 [code]. Whether Live's maximum block equals the buffer size is [assumption]; the plug-in's log line `setup: ... max block N` and the window line `Latency N frames (plug-in), engine delay N frames (not added)` say what it was [Live].
* Declaring latency tells Live to start the plug-in's audio earlier (PDC) so that it lines up; the plug-in's own MIDI output is a different question (A1 stage 4).
* Buffer size enters directly in A1 stage 3 (one block, exactly), in the declared latency, and in A2 stage 1 (the age of the position).

### A5. Expected total, with the parts that are known and the parts that are not
| Buffer | A1 stage 3 (one block) | Declared latency (audio) | Engine carry (period 256, `engine delay` in the window) | Expected delay of a script-made note against the grid, MIDI clock source |
|---|---|---|---|---|
| 128 | 2.7 ms [code] | 10.7 ms [code] | ≤ 5.3 ms [code] (`audio_backend_pump.c:641`) | clock lag 24 to 34 ms [test] + 2.7 + about 2 = **29 to 39 ms** [test+assumption] |
| 512 | 10.7 ms | 21.3 ms | ≤ 5.3 ms | **38 to 43 ms** [test+assumption] |
| 1024 | 21.3 ms | 42.7 ms | ≤ 5.3 ms | **43 to 51 ms** [test+assumption] |
| (host source, for comparison) | | | | 5 / 13 / 23 ms [test] |

These are **predictions from code and simulation**, not measurements. The eye readings of the owner (25 and 33 ms) are of the same order but do not follow the same trend (the simulation grows with the buffer, the readings grow by 8 to 11 ms where one block longer gives 18.7 ms): either PDC of Live takes part, or the readings are off. That is exactly what the tests below separate.

## Part B: the tools (nothing in the normal zip)
* `plugin/tools/timing/p2z_timing.py` (Python 3, standard library only): `grid` (the clip), `midi` (Test 1, reads the saved `.als`), `audio` (Test 2, reads a short WAV). It prints n, min, max, average, spread, standard deviation, and counts notes that find no partner.
* `plugin/tools/timing/scripts/p2z_midi_echo.lua` (Test 1) and `p2z_clock_click.lua` (Test 2): short, one job each.
* Tests here: `plugin/tests/p2z_timing_test.py` (synthetic Live set, MIDI file, WAV 16/24/32 bit; known offsets are found) and `p2z_clock_phase_sim.cc`. Both run in CI. **The structure of a real `.als` is from memory [assumption]**: the first step for the owner is `--dump`, which shows what the tool found; if it does not match, I adapt it from the dump output (nothing else needed).
* **How the owner gets the tools:** CI publishes `Verdandi-Timing-Tools-<commit>.zip` (+ `.sha256`) on `plugin-test-latest` (new `plugin/ci/publish-tools.sh`; the other assets are not touched; no `-latest` copy). The files the owner records stay in `C:\Temp\p2z`, outside the repository, at most 20 s of audio, and the owner deletes the folder afterwards. No audio file is committed.
* Test 1 (loopback): a Live clip plays one note per sixteenth, exact on the grid, into the Verdandi track; the script echoes every incoming note to "Verdandi host"; a second track records it (record quantisation None). Gives: **delay of the MIDI-out path including the loopback** at 128 / 512 / 1024. Reading the result: delay ≈ n − o + (pump) + (script) where o is the note's position inside its block; so the spread should be about one block and the average about n/2 + 2 ms, plus whatever Live adds [assumption].
* Test 2 (clock): norns plays a click on each beat locked to Live's clock; Live plays its own click on the same beats; both are recorded in one stereo file. Gives: **clock error plus the audio path** at 128 / 512 / 1024.

## Part C: options (none built; anything that changes how norns feels needs the owner's yes)
| # | Option | What it changes | Expected gain | Risk | Effort |
|---|---|---|---|---|---|
| C1 | Count the first tick of a run in `clock_midi.cc`, **companion only** (gate `VERDANDI_COMPANION`) | norns' beat is no longer one tick behind after a start | 35.7 ms at 70 BPM (1 tick; 14.3 ms at 175 BPM) [code] | the beat jumps one tick earlier than before: scripts sync to a slightly different phase; hardware and macOS/Linux unchanged by the gate | small; test with the simulation |
| C2 | Use the direct host source (`VERDANDI_COMPANION_CLOCK=host`) as the default | tempo and beat come from the host's own numbers, no tick stream | about 24 to 34 ms [test] | norns' clock feel changes (no MIDI-clock smoothing; tempo steps; transport events differ); the owner's yes needed | one line, needs testing in Live |
| C3 | Map the clock to the **timeline** instead of the wall time: use `projectTimeSamples`/ppq of each block plus the block's position in the output to stamp ticks | removes the jitter of Live's call times from the clock | spread only (not the mean), likely 1 to 5 ms [assumption] | needs the process-call-vs-audio-time relation Live gives (output latency); more code | medium |
| C4 | Place events in the same block when possible; keep spacing among events but not the whole extra block (offset 0 to the first event in the burst) | the constant one-block delay of `midiOutOffset` | up to n = 2.7 / 10.7 / 21.3 ms [code] | a burst is squeezed to the start of a block; wrong order impossible (kept) | small; test host covers it |
| C5 | Pass Live's note offset through in the pump for notes (`ev[i].offset`) | notes that come from Live arrive at the script with their true position (only matters for loopbacks and for scripts that echo notes) | up to n | the pump does not deliver in sample time: its own jitter remains | medium |
| C6 | Declared latency: smaller prime (shorter FIFO), or report 0 | what Live compensates | up to 10.7 / 21.3 / 42.7 ms of PDC; audio would arrive late and underruns more likely if the prime is cut | the real path stays: only Test 1 and 2 tell how Live treats the MIDI output | small to try, risky for audio |
| C7 | Reduce the engine period (256 to 128) | audio carry | up to 2.7 ms | more CPU, more underruns | small |

**Recommendation (not built):** first the owner's Test 1 and 2 at 128, then decide. If Test 2 shows the one-tick lag, C1 is the smallest change that matches the cause; C4 follows if Test 1 shows one block.
