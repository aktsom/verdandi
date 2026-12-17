# Phase P2b: real monome grids and arcs per plug-in instance (approach note, written before the code)

The owner has two real grids (a 128 on COM6, a 256 on COM4). Each plug-in instance must be able to use one real grid and an arc, chosen in norns SYSTEM > DEVICES > GRID / ARC as in the standalone, and keep the choice. The virtual grid and arc stay as they are.

Rule for this phase: norns works in the plug-in as in the standalone. What differs is listed here and in `DECISIONS.md` (D-P2B-*); nothing that changes how norns feels was built without being listed as an option.

## What the standalone does (read in the code)

* `grid_win.cc`: SetupAPI lists the COM ports (nothing opened), `grid_core.h` decides which are monome grids (USB id CAFE:1110, or an FTDI port whose serial looks like a monome's), `grid_monitor.cc` probes every grid it finds (a short exclusive open and the system query), adds it to norns' device list (`dev_list_add`), where libmonome opens it (`dev_monome_init`). **Every grid found is opened at once.** The name Lua sees is `<libmonome name> <serial>` (for example `monome 128 m1000123`); `grid.vports[i].name` holds the name of the slot's device, and `system.state` saves the four names (`state.lua`).
* The standalone's monitor is a set of statics (one monitor per process). The companion switched it off in P1 (`COMPANION_NO_GRID`); P2a only installed the serial hook for the virtual pipes.

## What the plug-in does (P2b)

### 1. One rule: an instance opens exactly the real devices that its own slots name
A real grid or arc is opened (and held) **only while one of this instance's four grid slots or four arc slots has the name of that device** (the last word of a saved or chosen name is the device's serial). Nothing is opened at scan, at start or at plug-in load without such a name. A slot gets a name in two ways, both as in the standalone:
* the owner chooses it in SYSTEM > DEVICES > GRID / ARC. The list shows, besides the open devices, the real devices that are plugged in and **free** (not held by another instance), written `monome <serial>`. Choosing one sets the slot; the instance claims the device and opens it; when it is open, its real name (`monome 128 m1000123`) replaces the placeholder in the slot (Lua `Grid.new` / `Arc.new`);
* the project: the slot names the project had saved come back at start (see 4).

When a slot is set to `none` or to another device, the device is **released** at once (closed, claim given up). In the standalone a grid stays open whatever the slots say; here it must not (another instance may want it): this is the one behaviour that differs, and it follows from the owner's rule that the device list selects the device.

### 2. The device manager (`comp_real.cc`, plain C++, tested on Linux with fake serial devices)
One manager per companion (one per instance). It uses the same pieces as the standalone: the SetupAPI list and the probe (`grid_win.cc`), the classification (`grid_core.h`), the device list and libmonome (`dev_list_add` = the serial path of the standalone), the hot-plug rule (a grid is the same grid by its serial on whatever COM port). What it adds is the **claim**: before a probe it takes a claim on the device; without the claim nothing is opened.
* `scan()` (every 2 s and on a Windows device-change notice): list, classify, then for every wanted device: claim; if free, probe and add; if the device is not plugged in, keep the claim and say so; if another program has the port, say so and try again in 3 s (the standalone's message, the standalone is "another program"). For every claimed device that is no longer wanted: remove it from the device list, give up the claim.
* Messages: norns.log lines (`devices: ...`), the status text for the plug-in window, and a short note that the norns DEVICES page shows in place of "(not connected)": `(in use by instance 2)`, `(held by another program)`, `(not plugged in)`.

### 3. The claim: one device, one instance, even across Ableton projects
A claim is a named Windows object `Local\VerdandiDevice-<serial>` (a small file mapping with the holder's instance number and process id). Creating it is atomic: the first wins, a second sees `ERROR_ALREADY_EXISTS` and reads who holds it. A crash frees it with the process. No file, no stale lock. Design notes: `design-next.md` B1 proposed a registry file plus a mutex; the named object does the same without a file. The **standalone does not know this object** (it must stay unchanged): it and the plug-in are kept apart by Windows itself (a COM port opens exclusively; the loser gets "access denied"), and each says so in its own words. This is described in the README.

Release: the instance is deleted or the host deactivates it past the 30 s keep-alive -> the plug-in stops the companion -> the companion's stop path removes the devices (LEDs off) and ends; the claim object goes with the process in any case (also after a crash or a kill).

### 4. How the choice is stored
Norns stores the four slot names in `dust\data\system.state` of its home. In the plug-in the home is `instance-N` where N is the order of the instances in the host process, which is **not stable** (delete a track and the numbers move). A `system.state` kept in the home would give a track the grid of another track. So:
* the **project** (the plug-in's state, the Verdandi chunk that has been empty since P1) keeps a small text record: `v1`, then `grid<slot>=<name>` and `arc<slot>=<name>` for the slots that name a real device. This is the same information, in the same words, as the lines in `system.state`;
* at start the companion applies the record to the four grid and four arc slots (an empty record = no real device) **before** norns reads the slots, so what the project says wins over the home's `system.state`; `system.state` is still written as in the standalone (a norns that is started by hand without the plug-in reads it);
* every change of a slot is passed to the plug-in (shared memory, protocol version 5), which writes it to the project at the next save.
A project from before P2b has no record: the instance starts with no real device (never with another track's).

### 5. Rotation and size
Same code as the standalone (`device_monome.cc` through the device list): ROT 0/90/180/270 on the DEVICES page and 64/128/256 by the grid's own size. A real device is another entry of the same list as the virtual one; the M43/M45 rules for the virtual grid taking a slot and giving it back are untouched.

### 6. The window
The plug-in window shows: `Real grid: <name> on <port> (<cols>x<rows>)` or `none`, `Real arc: ...`, and one line for each wanted device that cannot be used (`in use by instance 2`, `another program has the port`, `not plugged in`). The same words go to norns.log and to the plug-in log.

## Files
New: `matron/src/platform/windows/companion/comp_real.{h,cc}` (manager), `comp_claim_win.c` (claim object), `lua/core/companion_devices.lua`, tests `plugin/tests/comp_real_test.cc`, `plugin/tests/comp_claim_win_test.c`, `plugin/tests/companion_devices_test.lua`. Changed (companion only, inert in the standalone): `stubs_win.cc` (monitor hooks), `grid_win.cc` (three accessors under `VERDANDI_COMPANION`), `weaver.cc` (Lua calls, companion only), `audio_backend_pump.c`, `companion_host.h`, `plugin/ipc/companion_ipc.h` (v5), `plugin/src` (state chunk, window), small guarded lines in `grid.lua`, `arc.lua`, `state.lua`, `menu/devices.lua`.

## What cannot be tested here
Real grids, a real COM port, Ableton, two real instances opening one port. CI proves the logic with fake serial devices (claim, release, conflict, unplug, reclaim), the claim object on a real Windows runner (two claimants, a child process), the Lua glue against fakes, and that the real companion still starts and runs its modes unchanged.

## Push 2
Design only, in `design-next.md` (section B3). Nothing is built; the P2b choices that keep the door open are listed there.
