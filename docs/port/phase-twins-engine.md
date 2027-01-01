# The script twins: its own engine (Linux side)

From commit 317daee (2026-12-23) the script twins has a new engine of its own: the UGens `TwinVoice` and `TwinFx`, built from `lib/plugin` (C++ source, `Twins.sc.in`, prebuilt `x86_64`, `aarch64`, `armv7l` `Twins.so.in`), in one plug-in, with a new installer (`lib/installer.lua`) that asks for no library of anybody else. The old engine (TwinGrain and the PortedPlugins libraries AnalogChew, AnalogLoss, AnalogDegrade) is gone.

## What changed in Verdandi on Linux
- `linux/twins-engine.sh` replaces `linux/twins-grain.sh`. Before sclang starts it does what the installer's K3 would do: after the installer's own load test (`python3 ctypes.CDLL`), it copies `lib/plugin/Twins.sc.in` and `lib/plugin/x86_64/Twins.so.in` of the **user's own copy of the script** to `<extensions>/twins/Twins.sc` and `Twins.so`. So the screen "Twins Engine Plugin needs to be installed" does not come up and there is no restart to press. Nothing of twins is shipped in the package (twins has no licence); the files come from the folder the user already has.
- In the installer's own folder (`<extensions>/twins`) the files of the older engine (`TwinGrain.sc`, `TwinGrain.so`, `TwinGrain_scsynth.so`) are removed with the copy, exactly as twins' installer does when it installs the new engine. Nothing else is deleted; another `Twins.sc`/`Twins.so` elsewhere stops the copy (one line), because two copies stop sclang (duplicate class). A machine that is not x86_64 takes nothing.
- Off switch: `NORNS_TWINS_ENGINE=0` or `twins_engine=0` in `audio.conf` (the old `twins_grain=0` still works).
- `linux/twins_check.py` and the pin `linux/tests/twins-pin` check the real requirements of the new layout: the three engine files, the installer commands that Verdandi relies on (`od -An -tu1 -N20`, `cmp -s ... Twins.sc ... Twins.so`, `ctypes`), and every ordinary UGen the engine calls (resolved by the real sclang). `requirements` and `bundled` (the old installer line) are gone; the pin was refreshed from twins 88ae5ab.
- The PortedPlugins pack is still shipped (other scripts use it); twins no longer needs it.

## Tests
`twins_engine_copy_test.sh` (the copy; the older files replaced; foreign copies left alone; off switches), `twins_check_test.sh` (pinned list; invented library; missing x86_64 file; changed installer; old layout), `twins_boot_test.sh` with the real script (needs the network; the engine loads, nothing downloaded; control with the copy switched off shows no engine).

## Not tested here
A real Linux laptop (Mint, PipeWire): HARDWARE-CHECKLIST.md "twins engine, Linux". The pre-copy is tested against fake homes and (in CI) against the current twins on a headless norns, never by ear.
