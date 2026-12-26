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
| Buffer | A1 stage 3 (one block) | Declared latency (audio) | Engine carry (period 256; the window shows `engine delay` = 2 x period = 512 frames = 10.7 ms, "not added" to the declared latency) | Expected delay of a script-made note against the grid, MIDI clock source |
|---|---|---|---|---|
| 128 | 2.7 ms [code] | 10.7 ms [code] | 10.7 ms shown [owner, window] (`audio_backend_pump.c:650`: `vcomp_set_engine_frames(2 * period)`); how much is real carry is not known | clock lag 24 to 34 ms [test] + 2.7 + about 2 = **29 to 39 ms** [test+assumption] |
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

---

# Part D: the controller data of the P2y probe (second part of P2z; analysis only, nothing in the plug-in or standalone changed)

Tags as above; **[owner]** is something the owner reported from Live and which I have not seen myself.

## D1. What is known now
* [owner, plug-in log] Every case of `VERDANDI_MIDI_SPIKE=ccblock` was sent exactly as designed (cases 1 to 5, see Part C of `phase-p2y.md`).
* [owner] Live's **MIDI Monitor device** showed only the last controller of a block (case 1: only controller 74).
* [owner] The clip recorded from the same output held controllers **2, 3 and 74 at the levels that were sent** (case 1). So the MIDI Monitor device **hides events**, and different controller numbers in one block **do** reach a recording. (I was not told about controller 1 of case 1; the tool will show it.)
* **Consequence:** every statement in our documents that "Live keeps one value per controller per block" (or merges per block) rests on the MIDI Monitor device and is **unverified**. For different controller numbers it is **contradicted** by the clip. I found and marked every such statement with: *"From the MIDI Monitor device, unverified; contradicted for different controller numbers by the clip of the P2y probe"*: `STATUS.md` (P2x and P2w sections), `plugin/docs/phase-p2w.md` (three places), `phase-p2t.md` (CC 1 "did not show"), `phase-p2y.md` (how to read the probe), `design-midi-devices.md` (three places), `plugin/install/README-zip.txt`. The earlier observation "six events of controller 1 in one block, only the last arrived" (P2v spike) was also read in a monitor, so it is **unverified** as well, for the same reason.
* **Same caution for channels:** the channel drift of `phase-p2w.md` (notes on other channels than the log said) was also read in the MIDI Monitor device. That device may be wrong about channels too. I have not changed those statements (the owner asked about controllers); this is for the owner to decide: the clip from the same probe, case 2 and note events, can show it.
* **Still unproven** (needs the owner's set, read with the tool below): several values of the **same** controller in one block (case 3: 51 to 55), the same controller on **16 channels** in one block (case 2), values in **consecutive blocks** (case 4), a controller together with a note (case 5).

## D2. The tool: `p2z_timing.py cc`
`python p2z_timing.py cc --als SET.als [--track NAME] [--probe] [--raw] [--csv OUT.csv]` (the zip with the tools is the same as for Parts A to C).
* For every MIDI track with recorded clips and for each controller envelope: number of events, how many distinct times, how many events share a time with another, how many equal the one before, the channel if the file stores one, and every event with beat, seconds (at the set's tempo) and value, in the order of the file.
* `--probe` sorts the events into the five cases (events less than 0.5 s apart form a cluster; a case is a cluster; the controllers and values decide which case) and prints per case which of the sent values are in the clip and in how many rounds.
* `--raw` prints the structure that the tool found (the controller ids and the child elements of the first envelopes) so that I can adapt the tool if the real file differs.
* [test: `plugin/tests/p2z_timing_test.py`, a synthetic set with two rounds of the five cases] the five cases are recognised, missing values are named, the initial point of an envelope is not counted.

## D3. What the set file does and does not store (honest list)
| Question | Answer | Tag |
|---|---|---|
| Layout: a clip holds one envelope per controller (`ClipEnvelope`, target id, `FloatEvent Time/Value` points); a track's `MidiControllers` maps `ControllerTargets.N` to the ids; N = 0 pitch bend, 1 channel pressure, N-2 = controller number | written **from memory of Live's file format** | [assumption]. The tool prints N next to the controller number, and the probe's known values (CC 1 = 11/1..16/51..55/61..65/71, CC 2 = 22, CC 3 = 33, CC 74 = 44) make a wrong mapping obvious. `--raw` shows the rest |
| A first point at a huge negative time (the envelope's start value) | not an event; the tool does not count it | [assumption] |
| Channel of a controller event | a clip envelope belongs to a controller, **not a channel**: 16 values of controller 1 from 16 channels would all land in the same envelope, with nothing saying which channel they had. The tool prints a channel only if the file has a `Channel` attribute on the point | [assumption]; the tool says "none stored" if there is none |
| Events at the same time (case 3: five values at sample offsets 0 to 4 are about 0.03 ms apart, 0.00004 beat at 70 BPM) | Whether Live keeps them as separate points, merges them or keeps only the last when it records, **is not known**. The file shows what was kept. If five values are missing, that is **Live's recording** (or the file's), not necessarily what a device downstream would receive | unknown |
| Identical values one after another | whether Live drops a point that repeats the value before it, **is not known**. The tool counts "equal to the one before" so it is visible. In the probe all values are different, so this does not hide anything | unknown |
| What a **live** receiving device (a synth on the other track) gets | not in the file at all. The clip shows what Live records, not what Live sends on. The monitor device was one wrong witness already; the clip is another that may drop things | not provable from the set |

## D4. D-P2X-5 (controller spreading, option C) rewritten with facts
* **Option C** (`phase-p2w.md`): the plug-in would spread several events of the **same** controller over the following blocks so that Live does not merge them. It was built on the idea that "Live keeps one value per controller per block".
* **Facts now:** (1) that idea came from the MIDI Monitor device and is **not proved**; (2) for **different controller numbers** in one block the idea is **wrong** for a recording [owner, clip]; (3) for the **same** controller, several values in one block, other channels or several blocks, **nothing is proven lost yet**: the answer is in the owner's set, read with `cc --probe`.
* **Needed: NO, on present facts.** Nothing has been shown to be lost, so a feature that spreads events has no problem to solve, and it would cost 1 to 1.5 days plus a delay of events of one block per extra value [phase-p2w.md estimate].
* **When it would become needed (then a decision with the numbers):** only if case 3 (51 to 55 in one block) or case 2 (16 channels in one block) shows missing values in the clip **and** the owner confirms the loss is audible/visible on a device (a recording is only one witness). If case 3 is complete and case 4 is complete, spreading is not needed at all. If only case 3 is incomplete, a much smaller change than option C is possible: keep only the last value of the same controller per block (what Live would do anyway) or spread only that case; to be proposed then.
* The earlier decision "controller spreading is NOT built; the probe comes first" (D-P2X-5, P2y) stands and is now backed by this: the probe has been run, the first answer is "different controllers are recorded", the rest waits for the tool.

## D5. Result: the owner's set (cc-probe), read with `p2z_timing.py cc`  [owner]
* `--raw`: the tool understood the file. Envelopes: CC 1 = target N=3, CC 2 = N=4, CC 3 = N=5, CC 74 = N=76, so controller = N-2 is **correct** (this removes the assumption of D3). **No channel is stored in the file** (as expected).
* **Every value the plug-in sent is in the clip, in every round:** case 1 (11, 22, 33, 44, one sample apart), case 2 (1 to 16, one sample apart), case 3 (51 to 55, one sample apart), case 4 (61 to 65, 128 samples = one block apart), case 5 (71).
* So **Live records everything the plug-in sends, including several values of the same controller in one block and on 16 channels in one block**, and the MIDI Monitor device **hides events**. The statements that rested on the monitor are now marked "WRONG for what Live records".
* **Limits (stated plainly):** the clip is **Live's recording of the stream**. It is **not proof of what an instrument downstream receives** (a device that gets the output live may still see something else: not checkable here). **Channels cannot be checked in the clip** (none stored), so the channel drift of `phase-p2w.md` stays **open** (D-P2Z-4); it was seen in the same monitor device and is not shown to be wrong, nor right.
* A fault in my tool, **fixed**: the PROBE SUMMARY said "no cluster found" for cases 3 and 4. Live's recording writes, at the start of each cluster, a held point of the previous case's last value and a repeat of its own first value (16,51,51,... and 55,61,61,...), so the cluster was not one of the sets I expected. The tool now scores each cluster by how many of a case's sent (controller, value) pairs it holds (most pairs wins, share of the case's pairs breaks a tie). Test `holds:` in `plugin/tests/p2z_timing_test.py` (a synthetic set with these held points and repeats: all five cases recognised and complete); the same test **fails with the old tool** (checked).
* **D-P2X-5 is closed:** option C (spreading) is **not needed**. Reason: no case lost a value in Live's recording. Reopened only if a device downstream is shown to lose values (the clip cannot show that).

## Test procedures (the owner gets the steps one at a time in the report)
* **Test 1, loopback, buffer 128 first** (then 512, 1024): script `p2z_midi_echo.lua` in the Verdandi track; `grid.mid` (one note per sixteenth, pitch 60, 4 bars) on that track; second track "Recording": MIDI From = the Verdandi track, the plug-in as the second box; record in the Arrangement for about 14 s from a point on the grid; save the set; `python p2z_timing.py midi --als ... --dump`, then `--src ... --rec ...`.
* **Test 2, clock click:** `p2z_clock_click.lua` in the track; a Live drum/clap clip on every beat on another track (panned hard left), the Verdandi audio panned hard right; record the master (or resample) for 15 s as a WAV; `python p2z_timing.py audio --wav ...`.

## Owner's first readings (Test 1 set-up, buffer 128, Live 12.4.17) [owner]
* Window: `Latency 512 frames (plug-in), engine delay 512 frames (not added), block 128..128`. So the declared latency 512 frames (10.7 ms) is what the code gave for max block 128 (prime = 2 x 128 clamped up to 512) [code, now confirmed], and Live's max block equals the buffer size here (that assumption holds at 128). The engine delay is 2 x the engine period (512 frames), not "up to 5.3 ms" as the first table said: corrected above.
