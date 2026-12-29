# Verdandi Companion (plug-in project)

A separate project next to the Verdandi standalone: a VST3 plug-in for Windows and Ableton Live that will one day start the standalone in
"companion mode" and give Ableton the stereo main and the six softcut voice stems as plug-in outputs, follow Ableton's tempo and transport,
receive the track's MIDI, and save its state in the Ableton project.

**Stage P0 (passed in Ableton Live 12.4.17): a tone-only test plug-in.** It answered the questions that only Ableton can answer (outputs, tempo and transport, MIDI, saving, two instances, freezing).

**Stage P1 (this folder today): Verdandi runs inside the plug-in.** Loading the plug-in starts a companion Verdandi (`norns-companion.exe`, its own runtime folder); its sound comes out of the
stereo main output, the track's MIDI reaches it and it follows Live's tempo and transport. The six mono / three stereo extra outputs are silent in the two older plug-ins; in the SINGLE plug-in they carry softcut's six voices (PARAMS > SOFTCUT > voice outputs, `plugin/docs/phase-voice-outputs.md`). The P0 tones are a switch in
the window (off by default). Details: `docs/phase-p1.md`, decisions: `DECISIONS.md`, state: `STATUS.md`.

## Separation (hard rules)
- Branch `plugin`, made from the tag `safe-before-plugin`. Nothing in the standalone is changed: everything is in `plugin/` and
  `.github/workflows/plugin-p1.yml` (plus a few inert lines in shared norns files that only act with the companion flag, listed in `STATUS.md`).
- Its own release `plugin-test-latest`, its own workflow. It never touches `windows-latest`, the Linux package or any other tag/release.
- Its own notes: `plugin/STATUS.md`, `plugin/DECISIONS.md`, `plugin/docs/`. The standalone's STATUS.md/DECISIONS.md are not edited.

## What it is
| Plug-in | Outputs |
|---|---|
| Verdandi Companion Test 6 mono | stereo main + 6 mono aux buses |
| Verdandi Companion Test 3 stereo | stereo main + 3 stereo aux buses |
| Verdandi Companion Test SINGLE | stereo main + 3 stereo aux buses ("Voices n+m (stereo)") + 6 mono aux buses ("Voice n (mono)"); `-DCOMPANION_SINGLE_STEREO_BUSES=0` keeps only the mono ones |

- VST3 instrument (`Instrument|Synth`), 64-bit Windows. Built from one source; the variants differ only in compile definitions (`CMakeLists.txt`, the
  variants table; `src/companion_config.h` holds every number: the number of aux outputs is changed in ONE place).
- Tones: main L/R C3 (130.81 Hz) and E3 (164.81 Hz); aux channel k: C4 (261.63 Hz) + 5 semitones per step, so every channel has its own
  rising pitch, and the same "voice" has the same pitch in both variants. Gain parameter (-60..0 dB, default -24 dB), Tones on/off.
- A small window (Windows): tempo, time signature, play state, beat position, project time, sample rate, block sizes, process mode and
  speed (offline detection), which output buses Ableton switched on, the test value, the last MIDI messages. Buttons change the test value.
- A log: `%USERPROFILE%\Verdandi\logs\companion-test.log` (override: environment variable `VERDANDI_COMPANION_LOG`), cut at 2 MB (the older half is kept as `.1`, the older `.1` is replaced). The log of the host sessions before is kept as `.previous`, `.previous2`, `.previous3` (nothing older): five files, about 10 MB at most. The heartbeat line is written when play/stop, the tempo or the block size changes, and once in five minutes otherwise (`plugin/src/log_policy.h`).
- State: one test value (0..999) plus gain and tones switch, saved in the host's state blob; an instance id and a save counter show in the log
  that the state really went through Ableton's project file.
- Audio thread: no allocation, no lock, no wait. It writes plain records into a lock-free ring; one log thread (started when the plug-in is
  switched on, never while Ableton scans) formats and writes the lines. Nothing starts another program (a CI lint checks the sources).

## Layout
```
plugin/CMakeLists.txt       the build (SDK via -DVST3_SDK_ROOT, two variants, the test host)
plugin/src/                 the plug-in (processor, controller, editor_win, log, config, ids)
plugin/tests/test_host.cpp  a small VST3 host: loads the module like a DAW and checks it (no Ableton needed)
plugin/install/             install.cmd, uninstall.cmd, README-zip.txt (the zip's README)
plugin/ci/                  fetch-sdk.sh, pe_imports.py, package.sh, publish-release.sh, test-install.ps1, lint-nospawn.sh
plugin/docs/phase-p0.md     the approach note and what was checked
```

## Build by hand
```
plugin/ci/fetch-sdk.sh /path/to/vst3sdk                     # the pinned Steinberg SDK 3.8.1 (MIT)
cmake -S plugin -B build -DVST3_SDK_ROOT=/path/to/vst3sdk   # Windows: -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release --target companion_6mono companion_3stereo companion_single validator companion_test_host
build/bin/Release/validator build/VST3/Release/companion_6mono.vst3
build/bin/Release/companion_test_host build/VST3/Release/companion_6mono.vst3 6 1 /tmp/companion.log
```
Licence: GPL-3.0 like the rest of the repository; the VST3 SDK is MIT (listed in `docs/phase-p0.md`).
