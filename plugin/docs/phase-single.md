# Option A: ONE plug-in with every output ("Verdandi Companion Test SINGLE")

Decided by the owner after the S3 test passed (decision paper: the three options A, B, C; A chosen). Plug-in only. Nothing is routed to the extra outputs: they stay silent (the test tones may stay).

## What it is
* One new plug-in, **"Verdandi Companion Test SINGLE"** (target `companion_single`, folder `Verdandi Companion Test SINGLE.vst3`). Its own class id (`ids.h`, variant 3; random numbers, never reused), so Live knows it as a third plug-in next to "6 mono" and "3 stereo".
* Outputs, in this order [code `processor.cpp`, `companion_config.h`]:
  * bus 0 `Main` (stereo, on by default, carries Verdandi's sound);
  * buses 1-3 `Voices 1+2 (stereo)`, `Voices 3+4 (stereo)`, `Voices 5+6 (stereo)`;
  * buses 4-9 `Voice 1 (mono)` ... `Voice 6 (mono)`;
  * all nine extra buses are **not active by default** (`COMPANION_AUX_DEFAULT_ACTIVE 0`, as before): Live switches on the ones chosen in a track's "Audio From".
  * 10 buses, 14 output channels (the two variants had 7 buses / 8 channels each).
* The Sidechain input (bus 0 of the inputs), MIDI in, MIDI out, the declared latency, the monitor default, everything the plug-in does with norns: **unchanged** (the same code; only the number and width of the aux buses changed).
* The two existing variants keep building, keep their class ids, bus names and behaviour, and are still in the zip and installed by `install.cmd`, until the single plug-in has been tested. A Live project made with one plug-in cannot be opened with another (different class id).

## Test tones (the owner's check that the names say what they say)
With the test-tone button on, every extra channel plays a sine; the pitch belongs to the **voice**: voice 1 = C4, each next voice 5 semitones higher. In the single plug-in:
* `Voices 1+2 (stereo)`: left = voice 1, right = voice 2; `Voices 3+4`: voices 3 and 4; `Voices 5+6`: voices 5 and 6;
* `Voice n (mono)` plays voice n, the **same pitch** as voice n in the stereo pairs, so mono and stereo can be compared by ear or by a tuner. (Main stays C3 left, E3 right.)
* The two older variants play the same pitches for the same voice as before (checked by the test host).

## Drop the stereo buses if Live handles 10 buses badly
One setting, no code change: configure with `-DCOMPANION_SINGLE_STEREO_BUSES=0` (default 3; `plugin/CMakeLists.txt`) and the single plug-in has the six mono buses only (7 buses, 8 channels, names unchanged). The class id stays the same. The test host checks both: `3+6 mixed` and (by hand) `0+6 mixed`. CI builds the default (3 stereo + 6 mono).

## What changed in the code (all of it in `plugin/`)
* `companion_config.h`: the layout is "S stereo buses first, then M mono buses" (`kStereoAux`, `kMonoAux`, `auxChannelsOf(bus)`, `toneVoice()`); the two old variants map onto it (6 mono = 0+6, 3 stereo = 3+0), names untagged as before; the single plug-in tags its names ("(stereo)", "(mono)").
* `processor.cpp`: bus declaration, `setBusArrangements`, the per-bus channel count in the tone loop and the pitch of a channel read the layout instead of one uniform width. No change in `renderMain`, the Sidechain code, the MIDI code or the link to the companion.
* `ids.h`: variant 3. `CMakeLists.txt`: one table line and the two settings above.
* Packaging: `package.sh`, `package-spike.sh`, `install.cmd`, `uninstall.cmd`, `test-install.ps1`, `README-zip.txt`, CI (build, validator, test host, packaged validator).
* Not touched: `matron/`, `lua/`, `linux/`, `macos/`, `windows/` (the standalone), the companion, the IPC protocol (still version 10), the shared memory (extra buses have no shared memory; nothing is sent to them).

## Instance numbers (the collision I mentioned in the paper)
Unchanged and not fixed here (the owner decided: no shared-memory tag). Two instances of the **same** plug-in count correctly (one registry per DLL). Instances of two **different** plug-ins in one Live set (for example SINGLE and 6 mono) may both get number 1 and then use the same shared-memory name: do not mix the Verdandi plug-ins in one set until this is fixed.

## Cost [code, assumption where marked]
* CPU: the tone loop touches only buses the host switched on [code]; with tones off and the buses inactive, nothing is written to them. Memory: arrays are sized for 64 channels (14 used), fixed, no allocation in `process()` (checked by the test host). Whether Live allocates buffers for inactive buses: assumption, not checkable here.

## Tests
* Test host (`companion_test_host`) now takes the layout as arguments (`3+6 mixed` for the single plug-in, `6 1`, `3 2` as before). It checks: 10 output buses; channel count of every bus (2, then 2,2,2,1,1,1,1,1,1); bus types and default-active flags; **the bus names**; the tone of every channel (voice pitch: mono voice n = stereo voice n); setBusArrangements accepting exactly this layout; and everything the test host already checked for the two variants (Sidechain input, MIDI, state, two instances, no allocation in process(), crash and restart, offline ...).
* Steinberg validator on all three modules (CI).
* Install and uninstall test with three folders (CI).

## Results here [checked by test, Linux]
* Test host: single 3+6 **1417 checks, 0 failed**; single built with `-DCOMPANION_SINGLE_STEREO_BUSES=0` (`0+6 mixed`) 816, 0 failed; 6 mono 816, 3 stereo 797, 0 failed (more checks than in S3: the bus-name checks). process(): no allocation; about 1.0 % of one core for 14 channels vs 0.5 % for 8 (tones on).
* Steinberg validator: 47/47 on all three. The Windows build, the packaged validator and the install test run in CI.
* One test rule changed: the "no cross-talk" check skips channels that have the same pitch by design (mono voice n and voice n of a stereo pair).

## Not testable here (owner, Live)
* How Live lists the 10 buses in another track's "Audio From" (grouping, order, whether inactive buses are offered), and that a plug-in with 10 buses loads, is rescanned and saves/loads a project without trouble.
* Whether the names show as written (Live may shorten them).

## Owner test
See the report of this build (install, rescan, Audio From, test-tone check of a mono and a stereo bus, Sidechain and MIDI still work).

## CI note: the Windows job failed twice on `test_host.cpp:807` (run of 1c706f5)
* **What failed:** "host cycles: the kept companion was used again twice" found 0 lines in the first attempt and 1 in the re-run. The same check had failed before on Windows and once on Linux and passed on re-run (comment in the test). The 6 mono module on Linux, and every earlier Windows run of the S3 builds, passed it. The failure is a count of **log lines**; the product checks next to it (companion started once, nothing ended by force, it plays after the cycles) passed.
* **What the log of the failing run shows** [checked in the CI log]: the lines of the second deactivate/activate cycle (the "activated" record, the "kept for 3 s" line, the "used again" line, the first block of the new activation) are missing, and nothing at all is written after them, even 3 s later.
* **Most likely cause** [code reading, not proven]: `writeLines` in `plugin/src/log.cpp` took the lines out of the queue and, when the log file could not be opened at that moment (on Windows a virus scanner or the test host reading the file can hold it briefly), returned without writing: the batch was lost. **Fix (plug-in log code only, never the audio thread):** try the opening five times 10 ms apart; if it still fails, put the lines back in front of the queue and write them at the next drain (the queue stays capped at 500 lines); when the file was opened only after retries, one line says so ("the log file was busy: ..."), so a later flaky log proves or disproves this cause.
* **Not changed:** the test, the product logic of keep and reuse, anything in norns, the standalone, macOS, Linux.
* **Checked here:** the 6 mono test host on Linux, 816 checks, 0 failed (the busy line did not appear on Linux). Whether this fixes the Windows flake can only be seen in CI.

## Result: PASSED (owner, build 7f706a1, Windows 11, Live 12.4.17)
Install, rescan and load without problems; Live lists "Verdandi Companion Test SINGLE" as a third plug-in. Live's output list for the SINGLE track (after Pre FX, Post FX, Post Mixer): "Voices 1+2 (stereo)", "Voices 3+4 (stereo)", "Voices 5+6 (stereo)", "Voice 1 (mono)" ... "Voice 6 (mono)", in the planned order and with the planned names. The status window's bus line shows only the buses in use (1100100000 with "Voices 1+2" and "Voice 1 (mono)" chosen). Test tones: "Voices 1+2" has voice 1 left and voice 2 right; "Voice 1 (mono)" plays voice 1 in both ears. The main output's own test tone is lower than the others on purpose (main C3 left, E3 right; the extra channels start at C4: `companion_config.h`). Sidechain "in" bar moves with the chosen track and goes quiet on No Input; MIDI note on 156 / off 156, none lost; save, close and reopen restores the plug-in, both audio tracks' output choices and the Sidechain track. The two older variants are kept until the owner decides.
