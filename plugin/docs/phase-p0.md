# Phase P0: the Ableton-side questions, with tones only

## Why
Before any Verdandi code goes into a plug-in, the questions that only the host (Ableton Live on Windows) can answer must be answered with the
simplest possible plug-in: does Live offer more than one stereo output of a VST3 instrument, does it give tempo, play state and beat
position, does it send MIDI and controllers, does it keep the plug-in state in the project, does it run two instances independently, and
what does Freeze / offline rendering do to a plug-in that would, later, depend on a separate program running in real time.

## Choices
| What | Choice | Why |
|---|---|---|
| SDK | Steinberg VST3 SDK **3.8.1 (v3.8.1_build_84)**, commit `3cdf9ca5d1f5b1b21e0a86832aa4abe55607bd96`, MIT licence | the current release; the commit is checked in `ci/fetch-sdk.sh`, so a moved tag cannot change the build. Only `base`, `cmake`, `pluginterfaces`, `public.sdk` are fetched |
| Compiler / runner | Visual Studio 2022 (MSVC, `-G "Visual Studio 17 2022" -A x64`) on `windows-2022`, Release | pinned image, Ableton's own world |
| C runtime | **static** (`/MT`, `SMTG_USE_STATIC_CRT`) | the owner's PC needs no Visual C++ package; CI reads the import table of the DLLs (`ci/pe_imports.py`) and fails when it names VCRUNTIME/MSVCP/UCRT |
| Category | `Instrument\|Synth` | Live puts such a plug-in on a MIDI track and offers its output buses in "Audio From" |
| Aux buses | `kAux`, **inactive by default** (`COMPANION_AUX_DEFAULT_ACTIVE`) | what Steinberg recommends; if Live does not offer the outputs, one switch in `companion_config.h` makes them active by default |
| Two variants | 6 mono aux, 3 stereo aux, same source | one table in `CMakeLists.txt` |
| Host info | processor to window through atomics; the window finds its processor via a token in an `IMessage` | works when both are in one process (Ableton: yes). If not, the window says so |
| MIDI | note events on the event bus; controllers through `IMidiMapping` to hidden parameters (131 controllers) | this is how VST3 hosts deliver CC. The channel of a controller is lost in VST3; notes keep it |
| Logging | lock-free ring, one log thread, started at `setActive(true)` | no waiting and no allocation in `process()`; scanning starts nothing |
| Offline | `processMode == kOffline` is logged and shown; plus a speed measure (audio time per wall time) that flags "OFFLINE or freeze suspected" | Live may render with the real-time process mode: the measure catches that |
| Not distributable | factory class flags 0 | the window finds the processor in-process |

## What is checked in CI (no Ableton)
1. Steinberg validator, both variants, on the Linux build and on the packaged Windows plug-ins.
2. `companion_test_host`: loads the module like a host; class and category; buses (main stereo, aux count and channels, aux type, default
   inactive); renders blocks of changing size with all buses on and checks every channel for its own pitch and level (and no other channel's tone);
   gain change; tones off (silence flags and zeros); an inactive aux bus; state round trip into a new instance (test value, instance id), a garbage state
   is refused; two instances at once (different ids, independent values and levels); transport and MIDI lines in the log, position jump,
   an offline-mode instance; load time; time per block; **zero allocations in 4000 `process()` calls** (Linux build, operator new counting on the audio thread); on Windows the editor window text.
3. Windows only: static runtime (PE imports), install.cmd/uninstall.cmd (system folder and own folder, unrelated files untouched).

## What CI cannot check
Ableton itself: whether and how it lists the outputs, what tempo/transport it passes, MIDI delivery, project save/restore, two instances inside
Live, Freeze and Flatten, and how the window looks inside Live. See the end of the report / `STATUS.md`: "FOR THE OWNER".

## Third-party code
| Dependency | Licence | Use |
|---|---|---|
| Steinberg VST3 SDK 3.8.1 (base, pluginterfaces, public.sdk, cmake) | MIT | build-time, linked statically into the plug-in |
