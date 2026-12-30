# Probe: Verdandi Probe Params (host parameters that get new names while the plug-in runs)

Approach note (written before the code; the owner's request, scope "probe plug-in only").

## Why
The owner's idea "LIVE MAP": in norns he picks parameters (norns' or the script's) into a short list (never more than 128 slots, saved with the Live project). Live and Push 2 (regular device mode) must show the picked parameters under their real names. This is only worth building if Live and Push 2 follow a plug-in that renames host parameters at run time. Nobody here can know that without trying it in Live, so this probe asks the question in the cheapest way and builds nothing of the idea itself.

## What it is
A separate plug-in project (`plugin/probe/`, its own `CMakeLists.txt`, its own workflow `plugin-probe.yml` and its own zip `Verdandi-Probe-Params-<commit>.zip`). `plugin/CMakeLists.txt`, `plugin/src` and the Companion plug-ins are not changed; nothing under matron, lua, crone, macos, linux or windows is changed; nothing talks to norns.
- Two modules from the same source, own class ids (never reused): "Verdandi Probe Params" (flat list) and "Verdandi Probe Params Units" (the same 128 in 8 VST3 units "Group A".."Group H" of 16; only to see whether Live or Push 2 shows folders).
- Stereo pass-through (no sound of its own), category Fx.
- 128 visible, automatable host parameters, ids 1..128, titled "Slot 001".."Slot 128" (title and short title the same). No hidden parameters.
- Window (Windows only; the Linux build has no editor): seven buttons and a status text.
  - A "Name next slot": renames the next unnamed slot from a fixed list of norns-style names (one per press), then `restartComponent(kParamTitlesChanged)` once, on the host's main thread.
  - B "Name next slot, then again": the same, plus the same `kParamTitlesChanged` again after 0.3 s and after 1 s (a re-announce, in case the host ignores the first).
  - C "Name next slot, reload flag": `restartComponent(kReloadComponent)` instead (riskier: the host may re-create the device; last resort).
  - "Rename all slots back" (uses the method used last), "Make slots 010 and 011 both 'level'", "Touch slot 077" (`beginEdit`, 40 `performEdit` steps up and down over 2 s, `endEdit`; for Configure and automation recording), "At load: announce the titles again" (ON/OFF, saved).
- State: names, the 128 values, the last method and the at-load switch are saved with the project (processor state; the controller keeps the names and sends them to the processor as a message; `setComponentState` restores them). When a saved project is loaded with names and the switch is ON, the controller announces the titles again after 0.15 s and 0.7 s from its own timer (a flag raised inside `setComponentState` may be ignored by a host).
- Log: `%USERPROFILE%\Verdandi\logs\probe-params.log` (one earlier session kept as `.previous`): what was sent, what the host answered, and whether the host read the parameter list again after an announce.

## What is checked here and what is not
Checked on Linux (test host `probe_host.cpp` that records the handler calls, and the Steinberg validator): 128 parameters with exact titles, ids and flags; A, B and C send exactly the calls above and from the calling thread; B's later calls come at 0.3 s and 1 s; reset; duplicates; touch (1 begin, 40 perform in 0..1, 1 end); state round-trip into a new instance; the at-load announce ON/OFF; a foreign state is ignored; the audio passes through unchanged; units variant has 8 units. Windows CI compiles the same sources (the Win32 window and the timer only there) and runs the same test host and validator.
NOT testable here: Live, Push 2, the Win32 window and its timer, what a host does with the flags. That is the question of the probe. Listed in `docs/port/HARDWARE-CHECKLIST.md`.

## Not done on purpose
No link to norns, no real LIVE MAP, no menu page. Parameter limits of Live (reports of 128 per plug-in) are not assumed: the probe shows what Live does with exactly 128.
