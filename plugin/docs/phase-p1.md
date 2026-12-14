# Phase P1: Verdandi runs inside the plug-in (stereo main out, MIDI in, host clock)

Written BEFORE the code. It says what will be built, how it is checked, and what is risky. Facts say whether they were read in the code
("read") or are my expectation ("expected"). Nothing here was run yet.

## 1. Goal and what P1 is not
Loading the plug-in starts a companion Verdandi; its sound comes out of the plug-in's stereo main output, the track's MIDI goes into it, and
it follows the host's tempo and transport. Nothing to set up. Not in P1: the six stems (P2), script state in the project (only the place for it),
Linux/macOS plug-ins, code signing. The P0 behaviour stays (window, log, state, tones, aux buses present but silent, offline detection).

## 2. Processes
```
Ableton Live (host)
  `-- plug-in (VST3 DLL, small, no Lua, no SuperCollider)            one per instance
        |  starts at setActive(true) (never at scan), stops at setActive(false)/terminate
        |  shared memory + events  (Local\VerdandiCompanion-<instance>)
        v
      norns-companion.exe   (matron + crone + softcut, the SAME sources as norns.exe, built with -DVERDANDI_COMPANION)
        |  starts sclang.exe (which starts scsynth with the null/bridge audio driver, read: windows/patches/scsynth-null-audio.patch)
        |  scsynth <-> norns-companion: the EXISTING bridge (verdandi_bridge.h, Local\ named memory), under an instance-specific name
```
- **One companion per plug-in instance.** The plug-in starts it with its own instance number and shared-memory name; everything the companion
  opens (ports, bridge name, home folder, log files) derives from that number.
- **The standalone may run at the same time.** The companion shares nothing with it: other ports, other names, its own home. It never kills or
  adopts the standalone's programs (the standalone launcher's "stale program" clean-up only works by its own job, see risk R3).
- **norns-companion.exe never opens an audio card or ASIO** (the pump backend replaces PortAudio; PortAudio is not even linked into the
  companion target), **never opens a grid, Push 2 or MIDI hardware, and never starts SHARE** (compiled out / not started in companion mode).
  Windows and ASIO: the standalone owns the interface; the companion has no code path that opens one (checked by an import check of the exe in CI:
  no `libportaudio`, no `winmm` midiIn, no ASIO) and a runtime log line "audio: pump (no sound card)".
- The plug-in finds the companion runtime through `%ProgramData%\Verdandi Companion Test\runtime.txt`, written by `install.cmd` (or the
  environment variable `VERDANDI_COMPANION_DIR`). The P1 zip carries its own runtime folder (norns-companion.exe, SuperCollider, plug-in packs, Lua,
  SC classes), about 100 MB. Reason: the standalone zip does not contain norns-companion.exe and must stay unchanged.

## 3. Shared memory layout (`plugin/ipc/companion_ipc.h`, plain C, shared by the plug-in and norns-companion)
One mapping `Local\VerdandiCompanion-<id>` plus two named events `...ev.block` (plug-in -> companion: work waits) and `...ev.ready`.
All counters are 64-bit, single writer, read with acquire/release (the style of verdandi_bridge.h).
| part | writer | content |
|---|---|---|
| header | plug-in at create | magic, version 1, struct size, instance number, instance id, sample rate, max block, ring sizes, plug-in pid |
| companion status | companion | state (starting / ready / running / failed / stopped), pid, blocks done, underruns, frames of engine delay, text of the last error (128 bytes), heartbeat counter |
| plug-in status | plug-in | heartbeat counter (+1 per process call), `stop` flag, `offline` flag, tones fallback flag |
| block descriptors (ring of 64) | plug-in | per host block: frames, transport snapshot (tempo, ppq at block start, bar start, project samples, time signature, flags playing/looping/jump), number of MIDI events and their start index |
| MIDI ring (1024 events) | plug-in | status, data1, data2, frame offset in the block, block number |
| audio FIFO (stereo, float, 16384 frames) | companion writes, plug-in reads | rendered main output |
Input audio: none in P1 (an instrument). A field and ring for a later effect mode are NOT reserved now; the version number covers it.

## 4. Real-time rules and threads
- **Plug-in audio thread (`process`)**: copies the transport and MIDI into the next descriptor slot, signals the event (a non-waiting `SetEvent`,
  which is a system call but does not block), pops the stereo block from the audio FIFO with plain atomics. It never waits for the companion.
  No allocation, no locks, no file or log calls (records go to the P0 ring as before). The heartbeat is a counter.
- **Plug-in supervisor thread** (not real-time; started at `setActive(true)`): creates the shared memory, starts norns-companion.exe
  (`CreateProcess`, in a Job object with kill-on-close so Live crashing also ends it), watches `ready` (up to 90 s), the process handle and the
  companion heartbeat; on a crash it logs the exit code and the last status text, sets the window status, and keeps the plug-in outputting silence.
  After a crash it does not restart in a loop: one automatic restart, then "failed" with the reason until the plug-in is deactivated/activated
  or the "Restart Verdandi" button is pressed. It is the only new place that starts a program; the P0 lint is changed to allow exactly this one file.
- **Companion pump thread** (real-time priority class, MMCSS "Pro Audio"): waits for the block event (100 ms timeout so it sees `stop`), reads the
  descriptors that are new, applies the host clock and the MIDI of each block, and calls the same engine block routine the PortAudio callback calls
  (`vaud_callback`, which re-blocks to the engine period, 256 by default), then writes the frames to the audio FIFO.
- Matron's Lua, clock and event threads run as in the standalone. The host clock source is read by the clock threads without locks
  (a sequence-numbered snapshot).
- The only blocking call that is allowed anywhere near the audio path is the wait of the companion's own pump thread.

## 5. Latency and start-up
- **Latency**: the companion runs behind the host: the audio FIFO is primed with `P` frames of silence; each host block the plug-in takes `n`
  frames and the companion adds `n`. `P = clamp(2 x host max block, 512, 2048)`. The plug-in reports `P + the engine's own delay` to Live
  (`getLatencySamples`), once, at `setupProcessing` (Live applies plug-in delay compensation). The engine's own delay (re-blocking and the bridge to
  scsynth: one engine block) is measured by the companion and shown in the window; it is NOT in the reported latency in this first version
  (reporting it needs `restartComponent` after start-up; open question Q2). Expected total: about 2 host blocks + 1 to 2 engine blocks (e.g. 512-sample
  blocks at 48 kHz: 21 ms + 5 to 11 ms). **Measured only in the owner's tests.**
- **Underrun**: the FIFO is empty when a block is needed: the plug-in outputs the part it has and silence for the rest, counts it, logs it (rate
  limited), and the FIFO is primed again to `P` (a click, but never a stall). Overrun (FIFO full): the oldest frames are dropped.
- **Start-up** takes 5 to 20 s (sclang compiles the class library, scsynth boots; `multi-instance.md` measured 4.5 to 7 s per instance on Linux;
  Windows: the standalone's logs have the numbers, expected 10 to 20 s). While `starting` the plug-in outputs silence and the window says
  "Verdandi is starting (n s)". The host's transport can already run. The MIDI that comes during start-up is **dropped and counted**, not queued (a
  queue would play a burst when ready); the window says so (open question Q3).
- **Sample rate / block size**: the companion is told the host's sample rate at start-up (`VERDANDI_AUDIO_RATE`, engine block unchanged). If Live
  changes the sample rate (`setupProcessing` with another rate while active) the plug-in stops the companion and starts it again (the window says why).
  The host block size can vary every call (up to the max): the descriptors carry the real `n`.
- **Offline (Freeze, bounce)**: when `processMode == kOffline` (or the P0 speed measure says it) the plug-in does NOT send blocks to the companion: it
  outputs silence, and the window and the log say: "OFFLINE: Verdandi is real-time only. Record the output to an audio track, then freeze that." The
  companion keeps running (so the next real-time play is instant) but gets no descriptors; the FIFO is primed again when real-time returns.

## 6. Clock
`matron/src/clocks/clock_host.cc`, a fifth source `CLOCK_SOURCE_HOST` next to internal/midi/link/crow (read: `clock.cc`, `clock.h`), using the same
`clock_reference_t` mechanism as the MIDI source: per block the pump sets beat position (= host ppq at the block start), tempo and the wall time of the
block (the time base `clock_get_system_time` uses), so `clock_get_beats()` is the host position extrapolated and `clock_sync` in scripts lands on host
beats. Play start/stop from the host raise the existing `clock_start_from_source / stop / continue` events; a position jump (loop, locate) resets the
reference without a stop. In companion mode the source is set to host at start and the SYSTEM > CLOCK menu shows "host" (a fixed value). The standalone's behaviour
and the existing four sources are unchanged.

## 7. MIDI
Notes and the 131 controllers that the P0 controller maps (pitch bend, aftertouch, program change are added in P1 as controller numbers
128..130 already are) go from the plug-in's `process` into the MIDI ring, and the companion delivers them to norns' device layer as a virtual MIDI port
"Verdandi host" (the same hand-over the "osc:" extra port of `midi_win.cc` uses), so scripts see an ordinary MIDI device. The VST3 channel of a
controller is not known (P0 finding): controllers arrive on channel 1. Sample accuracy: the event keeps its frame offset in the descriptor, but the engine
processes MIDI at its own block boundary (256 frames): P1 delivers MIDI at the start of the engine block that contains it (timing resolution 5 ms at 48 kHz).
No MIDI output from the companion in P1.

## 8. Ports, names and files per instance
All values that are fixed in the code today (read: `multi-instance.md` section 2, `Crone.sc`, `OscInterface.cpp:39`, `osc.cc:23`, `midi_win.cc:20`) get a
**default that is the value of today** and an override from one environment variable `VERDANDI_PORT_BASE` (companion only; unset = nothing changes):
matron OSC in, matron remote, sclang, crone (9999), scsynth, the OSC MIDI-in extra (9201), the sidecar address, the bridge name, the shared-memory name,
the home folder `%USERPROFILE%\Verdandi\companion\<instance>\home` and its log folder `...\logs\companion-<instance>-*.log`. The companion probes free ports at
the plug-in's request: the plug-in picks a base (`20000 + 16 x n`) and tries the next one when bind fails. maiden and the REPL websockets are not started
in the companion. The home gets junctions `dust\code` and `dust\audio` to the standalone's folders when they exist, so scripts and samples are shared; `dust\data`
(psets, state) is the companion's own so the two never write the same file.

## 9. State
P0's blob (version 1: test value, gain, tones, instance id, save counter) becomes **version 2**: the same fields followed by `chunk` records
(`tag(4) length(4) bytes`). P1 writes one empty chunk `VRDS` ("Verdandi script state: path, params, psets") and reads and ignores unknown chunks; version 1 blobs still
load. That is the place for the script state later (design only).

## 10. How it is checked
| Level | What | Where |
|---|---|---|
| plug-in logic with a **stand-in companion** (`companion_stub`, the same protocol, plays a known sine and reports clock/MIDI it received) | start at activation not at scan, ready handshake, audio arrives and is at the right level, MIDI and transport reach the companion, latency, underrun handling, offline silence + message, crash of the companion (kill it) and failure to start (bad path), clean stop, two instances with two stubs, state v1 -> v2 | `companion_test_host` on Linux and on Windows in CI |
| norns-side logic in C | pump backend (blocks of any size through the real `audio_device.c` code with a fake card), host clock source maths (beats from ppq/tempo, jumps, start/stop), shared-memory ring code | unit tests built on Linux next to the existing `linux/tests/audio_*` |
| norns-companion.exe on the Windows runner | it builds (MSYS2), does not import PortAudio/ASIO/WinMM, starts headless with a stand-in plug-in driver, `audio: pump`, boots sclang/scsynth on the instance's ports **while a second standalone-style norns is running**, the log shows the host tempo and the MIDI note, the audio from the pump reaches the driver | a new job in `plugin-p1.yml` (extends P0's workflow) |
| standalone untouched | the existing `windows-m1`, `linux-package` workflows stay green; all changes to shared sources are inert unless `VERDANDI_COMPANION`/`VERDANDI_PORT_BASE` are set | CI of those workflows on the commit |
| Ableton | everything that needs Live: delay compensation, freeze, how the window behaves, start-up time in real use | **the owner**, "FOR THE OWNER" in the report |

## 11. Risks and open questions (say first)
- **R1 Size.** This is the largest step so far: a Windows runtime in the plug-in zip, per-instance ports in five places, a new clock source, a MIDI
  hand-over, a supervisor. I build it in the order of section 10 so that every layer is checked before the next one; layers that CI cannot prove are said so.
- **R2 sclang/scsynth on other ports** has never been run here. The SC code has `Crone.txPort` and `croneAddr` fixed in the class (`Crone.sc:14,29`) and
  scsynth's port comes from `Server.local`. I make them read the environment with today's values as defaults. If SuperCollider's own `-u` for the
  language port or the server port does not behave as expected on Windows, the CI smoke test shows it; I will not claim it works before that run is green.
- **R3 The standalone's launcher: resolved by reading it.** `kill_stale_programs` ends only `norns.exe`, `sclang.exe`, `scsynth.exe`, `ws-wrapper.exe`, `maiden.exe` whose image path starts with the standalone's OWN program folder. The companion's runtime is in another folder, so it is never touched, and no renamed copies of sclang/scsynth are needed. The launcher also keeps a one-per-session mutex, so the companion does not use the launcher at all (D-P1-6).
- **R4 Security software and Windows Firewall**: the companion listens on loopback UDP (not reachable from outside). Expected: no prompt (the standalone does the same).
- **R5 Live's plug-in window and keyboard**: the companion keeps its own norns window (not embedded), so the keyboard goes to it directly (as the feasibility note recommends). The plug-in window has "Show Verdandi" to raise it.
- **Q1** Where does the companion's window come from for a plug-in that was loaded on a project with several instances? Each has its own window titled "Verdandi (instance n)". OK for P1.
- **Q2** Should the engine delay be added to the reported latency? Needs `restartComponent(kLatencyChanged)` after start-up (Live re-reads it, expected to be fine; not verified).
- **Q3** MIDI during start-up: dropped (my choice). Alternative: queue up to 1 s. Say which you prefer.
- **Q4** Disk size and update: the runtime is part of the plug-in zip (about 100 MB). The standalone's `update-and-run` does not update it.
- **Q5** HiDPI/DPI and two norns windows: not examined.

## 12. Third-party code
No new dependency in the plug-in. norns-companion.exe uses what norns.exe uses, minus PortAudio.


## What was built (differences from the plan above)
- The plug-in starts `norns-companion.exe` directly. It is the norns of the standalone built with `VERDANDI_COMPANION` (CMake option `VERDANDI_BUILD_COMPANION`, OFF by default): matron + crone + softcut in one process; it starts sclang (and so scsynth) itself in a job object that ends with it. There is no launcher, no maiden, no ws-wrapper in the runtime.
- The "pump" is a `vaud_backend` (`audio_backend_pump.c`): crone's callback runs in engine blocks of 256 frames; a host block of any size is cut from them. State changes: STARTING (companion started), READY (pump running, SuperCollider still booting), RUNNING (first host block served), FAILED, STOPPED.
- Clock: `clock_host.cc` keeps a reference (beat, tempo) like the MIDI source; it re-sets it only when the host's beat differs by more than 4 ms from the extrapolation, on a tempo change, on a locate/loop (`CIPC_F_JUMP`, with a re-schedule of the sync events) and on start (beat 0: start; any other: continue). Stop sends a stop event; the clock runs on at the last tempo.
- MIDI: the host's note, controller, pressure, program and pitch bend events are pushed as raw bytes into a push port named "Verdandi host" (the device of the OSC input path); clock bytes are not sent (the host clock is its own source).
- Ports: `--port-base` sets `VERDANDI_PORT_*` in the companion's environment; matron (args.cc, osc.cc), crone (OscInterface.cpp) and sc/core/Crone.sc read them and keep the old values when they are absent.
- Window (Win32 text window of the plug-in): companion state and reason, offline warning, latency, engine delay, underruns, dropped blocks, restarts, MIDI counters and what Verdandi sees (tempo, beat, jumps), a button for the test tones.
- Verification layers and what each proves are in STATUS.md. The sound content of Verdandi inside Live is only verifiable by ear in Ableton.
