# M72: a real grid goes dark the moment SHARE is switched on

## The problem (seen by the owner on Windows and on Linux, with a real grid)
Switching SHARE on for a real grid while a script was using it left the script's old layout lit. On Windows it stayed until a key was pressed on the grid; then the other program's picture appeared. On Linux the give-back (SHARE off) already redrew the grid with a short blink; Windows must do the same.

## Cause
`dev_monome_share_begin` (matron/src/device/device_monome.cc) only started to divert keys and LEDs. It never wrote to the grid, so nothing was dark until the other program drew its first LED. Only the end of sharing cleared the grid. The give-back also zeroed the script's layout and waited for the script's next redraw.
Nothing was flushed to the serial port on Windows after these writes either (the port driver can hold the bytes until the next write, which is what a key press then caused).

## Approach (one code path, Windows and Linux)
1. `dev_monome_share_begin`: after the take-over, clear the grid at once (`monome_led_all(0)`), and on Windows flush the port (`monome_platform_flush`, the existing call used by `dev_monome_leds_off`). No key is needed.
2. `dev_monome_share_end`: clear the other program's picture, restore intensity and rotation, then redraw the script's layout at once. The script's layout is still in the device's `data` buffer (set_led calls write it while the script runs), so it is no longer zeroed; every quad is marked dirty and sent with `refresh_raw`, then flushed on Windows. The script is also told (add event) as before, and may redraw over it.
3. `share_push` (other program's LEDs) flushes once per batch on Windows, so the lights appear as they are sent.
No look constants, no macOS code touched (everything is under `VGRID_SHARE`, which the Mac does not define).

## Probes (new, M71 probes stay as they are)
- Linux (`linux/tests/probe_share_real.lua`, checked by `run_all.sh`) and Windows (`windows/ci/maiden_probe.py`, `VERDANDI_PROBE=sharereal`, checks `m72-*`): a script lights three keys on the real grid; SHARE on gives 0 lit at once, with no key press; the other program lights one key and it shows; SHARE off gives the script's three keys back at once, without the script redrawing.

## Not checked here
Real grids (COM6, COM4, a Linux USB 128) by eye: HARDWARE-CHECKLIST.md "M72".
