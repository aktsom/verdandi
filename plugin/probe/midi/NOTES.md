# MIDI output probe (three plug-ins, one zip): approach note

Scope: probe only. Nothing in the Verdandi plug-ins, the standalone, macOS or Linux changed. A project of its own under `plugin/probe/midi/` (own CMake, own workflow `plugin-probe-midi.yml`, own zip `Verdandi-MIDI-Probe-<commit>.zip`, own scripts `plugin/ci/package-midiprobe.sh` and `publish-midiprobe.sh`).

## The question
The owner wants a Live MIDI track per MIDI channel from one Verdandi plug-in. Idea: the plug-in declares several VST3 event output buses and Live lists each as its own choice in the second MIDI From chooser. Earlier evidence (P2t, Live 12.4.17, four declared buses of 16 channels): Live listed ONE choice and merged the buses (`design-midi-devices.md`). Not tried then: 16 buses, buses that are off by default, buses of type auxiliary. This probe tries those.

## The three plug-ins (instruments, no sound; one event input bus "MIDI in", 16 channels, on by default, and one stereo audio output "Main")
| | declaration |
|---|---|
| A "Verdandi MIDI Probe A 16 buses" | 16 event output buses "MIDI ch 1".."MIDI ch 16", 16 channels each, type main, all on by default |
| B "Verdandi MIDI Probe B 1 main plus 15 off" | bus 1 main, on; buses 2..16 type main, NOT on by default (the host may switch them on) |
| C "Verdandi MIDI Probe C 15 aux" | bus 1 main, on; buses 2..16 type auxiliary, on by default |

Each active bus plays one note a second (0.4 s long): bus n = pitch 48 + 3 (n - 1) (48 .. 93), VST3 channel n - 1 (MIDI channel n). The buses are staggered by 62.5 ms so a recorded clip shows the 16 notes in order. Notes go only to buses the host activated. The window (Windows only) lists what was declared (read back from the plug-in's own bus list), what the host activated, and the notes sent per bus; the log is `%USERPROFILE%\Verdandi\logs\probe-midi.log`.

## Checked here (Linux, tests in `tests/midiprobe_host.cpp`)
Test host loads each module like a DAW: bus counts, names, channels, types and default flags as declared per variant; two scenarios (host activates by default flags / host activates all); about 2.6 s of audio blocks; every event checked: only active buses get events, bus n pitch/channel exact, one note a second, spacing, note-offs, events in time order within a block. Steinberg validator 47/47 on all three modules.

## NOT checked here (owner, Live 12.4)
Whether Live lists the buses; which buses Live activates; what arrives (listen or record a clip, do not use the MIDI Monitor); the Win32 window text; install and uninstall. See `docs/port/HARDWARE-CHECKLIST.md`.

## What the results would mean
* Second chooser lists several entries: build "split by channel" (decision D-MIDIPROBE-1 in `plugin/DECISIONS.md`).
* One entry only (as in P2t): fall back to real loopMIDI ports (`design-midi-ports.md`, section "Splitting by channel with ports").

## Round 2 (4ad201e failed to load in Live 12.4.17)
Live's log: "plugin has instrument category, but no valid event input bus". The first build declared the category Instrument and no event input bus. Fixed: every variant declares `MIDI in` (16 channels, main, on by default) as the Verdandi plug-in does, the category is Instrument|Synth like the Verdandi plug-in, the audio output is named Main and on by default. The sidechain audio input of the Verdandi plug-in is not copied (not needed for the check). The 16 event output buses are exactly as in 4ad201e. The window also shows whether the host activated the event input and how many outputs of 16 it activated.
