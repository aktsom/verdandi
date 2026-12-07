# M57: SHARE GRID and SHARE ARC, stage 1 (Windows)

Other programs (a Max for Live device, anything that speaks the monome OSC protocol) can use Verdandi's **virtual grid** and **virtual arc**, the normal monome way: Verdandi plays serialosc on this computer. Two independent switches on SYSTEM > PORTS. Stage 2 (real grids) is not part of this and is not started.

## Where it is
- `matron/src/platform/windows/osc_front/osc_front.{h,cc}`: the front. Portable C++ with liblo, tested on Linux (`linux/tests/osc_front_test.cc`, `osc_front_test.sh`). It knows nothing of the window or of norns.
- `matron/src/platform/windows/osc_front/osc_front_win.{h,cc}`: what only Windows knows: which program holds UDP port 12002 (`GetExtendedUdpTable` -> process id -> `QueryFullProcessImageName`, the file name only), and the host callbacks.
- `vgrid_device_win.c`: `vgrid_win_set_sink` (keys and turns of the device go to the front instead of the pipe) and `vgrid_win_feed` (the LEDs of the other program, as mext bytes into the device's state: the window draws them like a script's LEDs).
- `sdl_bridge.cc` (`VGRID_SHARE`, defined in `vgrid_features.h` for Windows with `VGRID_SWITCH`): `share_begin`, `share_end`, `share_apply` (SDL event 30).
- `weaver.cc`: `_norns.share_set(kind, on)` (0 grid, 1 arc; returns 1 on, 0 off, -1 blocked) and `_norns.share_status()` (`grid=`, `arc=`, `grid_open=`, `arc_open=`).
- `lua/core/menu/ports.lua`: the rows.

## The protocol
- Discovery on UDP 127.0.0.1:12002: `/serialosc/list`, `/serialosc/notify` (single shot, as serialosc), and the notifications `/serialosc/add` and `/serialosc/remove` to those that asked. A device is announced only while its switch is on.
- Each device has its own UDP port (the OS picks it), also bound to 127.0.0.1 only: `/sys/port`, `/sys/host`, `/sys/prefix` (default `/monome`), `/sys/rotation`, `/sys/info` (answers `/sys/id`, `/sys/size` for a grid, `/sys/host`, `/sys/port`, `/sys/prefix`, `/sys/rotation`).
- Grid in: `/grid/led/set all map row col intensity`, `/grid/led/level/set all map row col`. Out: `/grid/key x y s`. Sizes 64, 128 and 256 as chosen in the window (the device is announced again at the new size).
- Arc in: `/ring/set all map range`. Out: `/enc/delta n d`, `/enc/key n s`.
- Ids: the virtual grid keeps `m0000001`, type "monome <n> (virtual)"; the virtual arc is `m0000002`, "monome arc 4 (virtual)".
- The LED messages become the bytes the virtual devices already understand (`vgrid_proto.c`): a message does exactly what it does for a script.

## The two switches
- Both **off at every start**, not saved.
- **On:** if the window is closed it opens. The device leaves norns' device list (like a closed grid: scripts do not get it); the real grid in slot 1, if any, gets the LEDs the script had drawn (M45 rules). The window keeps working: it draws what the other program sends, and presses go to the other program.
- **Off:** the other programs are told (`/serialosc/remove`), the LEDs are wiped, the device goes back to the slot it had (M45 rules), and the real grid in that slot hands its LEDs over.
- Held keys and pushed rings are let go on the side that had them before every switch.
- **Blocked:** the front tries to bind 127.0.0.1:12002 with `SO_EXCLUSIVEADDRUSE` (liblo itself sets `SO_REUSEADDR` on Windows, which would bind next to a real serialosc and claim the port free). If it fails the switch stays off and reads `blocked: <program>`; K3 tries again. A port is never called free without being bound.
- Loopback only: liblo's own interface option still binds 0.0.0.0 (checked), so the front uses raw UDP sockets on 127.0.0.1 and liblo only to read and write messages. A destination outside 127.x is refused.

## Choices made (see DECISIONS.md)
- Closing the window of a shared device **ends the share** (the switch goes off, the program is told). The cleanest: no device without a window to look at, and nothing left half on. A resize is not a close: the share stays and the device is announced again at the new size.
- Rotation: the window's rotation is visual (the device keeps its coordinates), so the other program sees an unturned grid and `/sys/rotation` stays 0. It is what a real grid turned on the desk does.

## Tests
- `osc_front_test` (liblo client against the real front, `vgrid_proto` as the device): blocked by a held port with the owner's name, loopback-only bind (`/proc/net/udp`), list, notify, add, remove, `/sys/info` order, `/sys/port` and prefix, every LED message, keys, arc messages and encoders out, wipe on detach, discovery closed afterwards.
- `ports_share_test.lua`: the rows, places and texts (off, on, blocked), K3 at once, independent switches, the blocked case and trying again, widths with the real font, no rows off Windows. `m57-ports-share-without.txt`: it fails on the old page.
- CI: `VERDANDI_PROBE=share` (`windows/ci/maiden_probe.py`, step `m57-run-share-probe`): the real program, a Python OSC client as "the other program": off at start, a held port blocks and names the program, on, hidden from scripts, list, `/sys/info`, LEDs light the window, a window click is `/grid/key`, the arc (list, turns, ring press), off gives the devices back, closing the window ends the share, port closed after. `windows_share_probe_test.sh` keeps probe and check in step.

## Not done / limits
- Real grids and a real arc are not shared (stage 2).
- Not tested here: a real Max for Live device or another serialosc-aware program on the Windows PC (HARDWARE-CHECKLIST.md).
