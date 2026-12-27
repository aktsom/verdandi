# P2z grid fix: a real grid is closed and opened again in a loop when a mod splits it (plug-in only)

The owner reported (one plug-in instance, a monome 256 `M0000163`, SHARE off, a mod that splits a real grid into parts for the slots): the first split works; after the mod is turned off and on again, every split is followed 20 ms later by `_norns.grid.remove` for the 256 and about 0.5 s later by `_norns.grid.add` with a new id (ids 4 to 21 in seconds). The standalone is fine. The owner agreed to the cause and the fix below; the mod needs no change.

## Cause [checked in code, and by the owner's log for the first split]
* The plug-in's norns opens a real grid **only while one of its four grid slots names it** (`lua/core/companion_devices.lua:3-5`; the last word of a slot's name is the serial). `slot_names` builds the text from `Grid.vports[1..4].name`; `Grid.update_devices` (`grid.lua:193`) sends it to C (`weaver.cc:2063`, `creal_set_wanted`, `comp_real.cc:131-153`), which wakes the scan thread at once.
* In `creal_scan` a serial that no slot names is **closed and released**: the claim, the LED blank, `sink.remove` (`comp_real.cc:276-301`), then `dev_list_remove` posts the remove to Lua (about 20 ms: the thread wake-up) and frees the device. When a slot names it again, the scan claims, probes and opens it again (`:254-270`), which is the new id about 0.5 s later.
* A mod that splits the grid gives the slots the names of its parts and takes the device out of `grid.devices`. If no slot still names the serial, the rule above closes the grid. **The standalone has no such rule** (`stubs_win.cc:103-125`: it scans what is plugged in and never looks at slot names).
* **Why the first split worked** (the mod's log, owner): the slots were `1=kollektiv 1 2=kollektiv 2 3=monome M0000163 4=none`. Slot 3 still held an old saved name with the serial, so the grid stayed named. After the mod was turned off and on slot 3 was `none`: no slot named the serial, and the loop started.
* After the close, the mod's writes to its old `dev` are ignored by `monome_alive` (`weaver.cc:2334`, which also logs the first five), so the grid shows nothing from the mod either.

## Fix [Lua only, plug-in only]
`lua/core/companion_devices.lua` keeps a table of the real devices this instance has **open**: `held[kind][name] = id`. `slot_names` adds the held names to the text sent to C, so the serial is always wanted while the device is held. A device leaves the table only when
1. C really removed it: `_norns.grid.remove(id)` / `_norns.arc.remove(id)` call `gone(kind, id)` first, also for an id a mod has taken out of `grid.devices` (an unplug; a remove of an OLD id after the same grid was added again under a new id does not drop the new one); or
2. the owner takes it out of a slot on SYSTEM > DEVICES: `devices.lua` calls `release(kind, old name)` before it changes the slot (a slot that still names the device keeps it wanted anyway).
No timeout (the owner's decision): a grid that a mod holds stays open until it is unplugged or released on the page.
The C side is **not changed**.

### Changed lines
| File | Change |
|---|---|
| `lua/core/companion_devices.lua` | `held` tables; `slot_names` adds them; `adopt(kind, name, serial, id)` records the id; new `gone`, `release`, `held_names` |
| `lua/core/grid.lua`, `arc.lua` | `adopt` gets `id` (same line); first line of `_norns.grid.remove` / `_norns.arc.remove`: `gone(kind, id)` |
| `lua/core/menu/devices.lua` | one line before the slot is set on the GRID and on the ARC list: `release(kind, old name)` |

### Why it does nothing on macOS, Linux and the standalone [checked in code, and by test]
Every new call is on one line behind `if _norns.companion_dev_slots then`. That function is registered by `weaver.cc` only under `#ifdef VERDANDI_COMPANION` (`weaver.cc:813-833`), and only the target `norns-companion` is built with `VERDANDI_COMPANION=1` (`windows/cmake/CMakeLists.txt:146`). On macOS, Linux and the Windows standalone it is `nil`, the line is skipped, nothing is required or called. `companion_devices_test.lua` checks that every such line is guarded and that `weaver.cc` registers the function under `VERDANDI_COMPANION`. The existing Linux Lua tests that load these files give the same results as before the change (`devices_grid_virtual`, `arc_virtual`, `devices_midi`, `devices_slots_save`, `grid_key_guard`, `grid_page_windows`, `plugin_menu`; `grid_remove`, `devices_not_connected`, `devices_serialosc` fail the same way without the change when run alone, outside run_all).

### Things that could go wrong
* A mod that hides a grid and never gives it back keeps it open (the owner can unplug it; ending the instance releases it).
* The names of a mod's parts (`kollektiv 1`) are read as serials ("1") by the manager: it claims them as "not plugged in (kept for this instance)". This was already so before the change, harmless, and still is.
* A grid that is held and a second instance that wants it: the second sees "in use by instance N", as before.

## Tests
* `plugin/tests/companion_devices_test.lua` (CI): the owner's case: slots `kollektiv 1`, `kollektiv 2`, the old name in slot 3 (first split: stays wanted), then slot 3 `none` (no slot names the serial: **still wanted**); give-back with the same id; add with a new id then a remove of the old id (stays); remove of the held id (not held, not wanted); release on the DEVICES page; a slot that names it; the same for an arc; no id holds nothing; the guards. With the held names left out of `slot_names` two of these checks fail.
* `plugin/tests/comp_real_test.cc` (CI): the manager with fake ports, case 12: first split (stays open), the text with the held name (no remove, no add, same port, same claim), and, for the record, the text without it (before the fix: closed and, on give-back, opened again).
* **Not tested here:** the real 256 with the mod in Live (hardware).

## Owner test (the real 256 with the mod)
1. Start Live with one Verdandi instance and the 256 plugged in (SHARE off). Turn the kollektiv mod on, off, on, off, on.
2. Open the plug-in's log (`norns.log` / `companion-test.log`). Before the fix: lines `devices: m0000163 is released (no slot of instance N names it any more)` and `... is opened for instance N`, and ids climbing. After the fix: no `released` and no `is opened` line after the first one, and the grid id stays the same. Send the `devices:` lines.

## Result of the owner test (build 5254a38, normal zip) [owner]
One plug-in instance, monome 256 `M0000163`, SHARE off, kollektiv toggled on/off/on/off/on about 5 s apart: the grid stayed open the whole time. The `real devices:` lines in `companion-test.log` at 01:57:05, 01:57:11, 01:57:16, 01:57:23 and 01:57:30 all show `Real grid: monome 256 M0000163 on COM4`, never `none`. Before the fix (19:22:12 to 19:22:15 the day before) the same lines flipped between `none` and the 256 every 0.3 to 0.7 s. No blinking or dropouts on the real grid. **Passed.**
Not checked: the `released` / `is opened` lines in `norns.log` (they do not show in `companion-test.log` under the pattern `devices:`; only the `real devices:` lines do). The `real devices:` lines are enough to show the grid was never closed.
