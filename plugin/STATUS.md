# Plug-in project status

Branch `plugin` (from the tag `safe-before-plugin`). Separate from the standalone.

## Stage P0: done, passed in Ableton Live 12.4.17
Install/scan, six mono and three stereo variants, tempo/transport, MIDI, state save/restore, two instances with separate ids, freeze (OFFLINE), uninstall.

## Stage P1: Verdandi runs inside the plug-in (stereo main out, MIDI in, host clock)
Code written and pushed (branch `plugin`); what the CI proves is listed below. NOT yet tried in Ableton.

Done in code:
- plug-in: starts `norns-companion.exe` when audio is activated (not at scan), stops it on deactivation, one per instance, restarts once after a crash, then shows FAILED with the reason and outputs silence (`plugin/src/link.*`, `launch.*`);
  shared memory protocol `plugin/ipc/companion_ipc.h` (descriptors, MIDI ring, audio FIFO, heartbeat, status); offline (Freeze, bounce): silence and the warning "real-time only ..."; latency reported; test tones a switch (off by default); state v2 (a placeholder chunk for Verdandi's own state).
- norns side (only with `VERDANDI_COMPANION`): pump backend in place of the sound card, host clock source (`clock_host.cc`), host MIDI device "Verdandi host", no grid / Push 2 / MIDI hardware / SHARE, own home and ports, sclang started by the companion.
- standalone code: shared files changed only so that nothing differs unless the companion's environment variables or flag are set (`clock.cc/.h`, `args.cc`, `osc.cc`, `OscInterface.cpp`, `Crone.sc`, `audio_win.c`, `midi_win.cc`, `stubs_win.cc`, `weaver.cc`, `main.cpp`, one CMake option that is OFF by default).

Checked here (Linux): plug-in against a stand-in companion (406 checks: audio path, start at activation, failures, crash and one restart, offline, tones, state v1 to v2, two instances, 0 allocations in process()); the pump backend and the clock source against the real code with fake input (pump_test, clock_host_test); Windows cross-compile check of every changed norns file with and without the flag.

Checked on the CI (run 49567674817, commit 74282ea, all jobs green, incl. the standalone workflow called on this branch): plug-in/companion/Linux builds, VST3 validator, install/uninstall test, and a full chain with the real `norns-companion.exe` (headless, 150 s): ready after 0.1 s of the plug-in's wait, RUNNING, no companion end or restart, standalone running at the same time, no program of the runtime left after stop. Release `plugin-test-latest` holds `Verdandi-Companion-Test-74282ea.zip` (also `-latest.zip`).
Bugs found by the CI on the way: the CRT keeps its own copy of the environment (ports not seen), matron's option parser saw `--companion`, missing `<home>\norns` junction, STARTING overwriting READY (race), the sound-card watchdog restarting the pump. All fixed.
Seen in the CI log, not yet explained: a warning that the "card" delivers about 43395 Hz instead of 48000 (the CI test host feeds blocks without real-time pacing; to check in Ableton).

Not testable here: everything in Ableton Live; a real norns-companion.exe on Windows beyond the CI smoke run (headless, 150 s, no sound content check).

## Next
Stage P2 (stems on the six mono / three stereo buses) after the owner's results of P1.
