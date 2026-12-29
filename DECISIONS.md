---
## M72: clear on SHARE on, redraw on SHARE off (no gate; the owner's request was precise)
- **The script's layout is kept while a grid is shared** (it stays in the device's buffer; the script cannot draw on a shared grid because the device is gone from Lua), so SHARE off can redraw it at once. The old code zeroed it and waited for the script's next redraw.
- **Windows flushes the port after these writes** (`monome_platform_flush`, the call that already existed for closing a port). One flush per batch of the other program's LEDs. Reversible: three lines.
- One code path for Windows and Linux (`VGRID_SHARE`); the flush is the only `NORNS_WINDOWS` line.

## M71: SHARE for every real grid (no gate; the owner's requests were precise)
- **A shared grid stays open in Verdandi** (one handle to the serial port, so nothing else can take it) and is only taken away from scripts: Lua gets the normal remove event and, at SHARE off, the add event. The alternative (close the device and reopen it at SHARE off) would let another program grab the port in between and would lose the slot logic that already works for plug-in and removal.
- **Raw, unrotated**: rotation is set to 0 while shared and restored after, as serialosc passes a grid on; the picture is a 16 x 16 shadow written block by block, so any size (64, 128, 256) works.
- **Unplug while shared**: the switch stays on (the owner's rule); the other program gets `/serialosc/remove`; a replug with the same serial shares it again, with a new UDP port announced by `/serialosc/add`.
- **Linux uses the same front** (`VGRID_SHARE` now covers the Linux desktop), with the owner of UDP 12002 read from `/proc`. Verdandi never stops or changes a service; the existing hint in DEVICES stays.
- **A grid that serialosc holds on its serial port** is not opened by Verdandi (existing behaviour and note) and so has no row; sharing it would mean taking it from serialosc, which the owner ruled out. Revisit if the owner wants a row that only explains this.
- **Arcs**: not shared (no real arc to test); slots are generic (a slot with no columns answers the ring messages), so a real arc can be added later without changing the front.

## M70: small fixes (no gate; the owner's requests were precise)
- **Dark end of a colour row**: skipping a code below `min` ends the row at the last dim code of its own hue (a pink at about `060001`) instead of at `000001`. Pure black is still never reached on the SCREEN, GRID LEDS and ARC LEDS rows (that was the point of `min`). The alternative, ending at black like GRID and ARC, would hide the screen.
- **SHARE row value**: `on` / `off` / `blocked`, the program and the meaning in the detail line. The alternative (keep `blocked: <program>` and shorten the label) would cut the program name for most names.
- **Program names for held ports**: where the system can tell, the name is shown (SHARE on Windows, MIDI on Linux via `/proc`); where it cannot (Windows MIDI and COM ports) the help says so. No name is guessed. The Linux lookup reads `/proc/<pid>/fd` of processes the user may read, nothing is written.
- **`(not connected)`** is decided by `vport.device == nil` with a name other than `none` (not by a stored list), so it can never mark a connected device.
- **.deb**: only printed text changed; the scripts do the same as before. dpkg's own `directory ... not empty` warning cannot be switched off without deleting files, which would change what the installer does, so a plain note comes before it.

## M69: the empty LED (no gate; the owner chose variant B for the grid and the arc)
- **Lit keys start from the plain neutral base, not the LED-tinted one** (the empty key must not take the LED tint, and the lit curve ran from it). With the default LEDs the lit curve is the same as M68; with other GRID LEDS colours level 1 to 14 differ from M68 slightly (at most 12 % of the colour's distance from amber, times one minus the level fraction). The outer glow is untouched.
- **The inner light is the same 35 % at every lit level**, so level 1 is clearly not the empty key (contrast measured 29 to 38 RGB distance at level 1; the tests demand 24 on the grid).
- **Arc: empty LED neutral, no inner light.** The lit LED is 14 x 4.2 units; an inner light inside it would change how levels 1 to 15 look, which the owner asked not to touch, and a rim of a few tenths of a unit is not visible. So only the empty LED changed (box colour 7 % toward white; on a light box toward black so it still reads as pressed in). If the owner wants an inner light anyway: it needs a change to the level look, so it should be asked first.
- Mac: the old drawing is kept under `#else`, so nothing changes there.

## M68: how the size is remembered (no gate; the owner's request was precise)
- **Size is saved as width, height and the layout units of its shape**, not as one scale number: the same shape (same key count, same ROT) comes back as the exact width and height the owner dragged (a window that is not in the shape of its units stays so); another shape takes the owner's scale, the smaller of width/units-width and height/units-height, applied to the new units. `uw`/`uh` are new optional keys in `win_state` (the main window's file does not have them; old M66 files have no size and are read as before).
- **What counts as the owner's resize**: a size event that is not within half a second after our own `SDL_SetWindowSize` (layout, ROT, the first show) and is not the size we set. Same rule as the position. Dragging back to exactly the size the program set is not noticed (a pixel-exact coincidence).
- **ROT with the window open** uses the owner's saved scale (not the current window's, which a small screen may have squeezed), so ROT four times gives the owner's size back even when a turned shape had to be clamped.
- **RESET WINDOWS** removes `x` and `y` and keeps the size in the file (the file goes only when no size is saved). The windows that are open keep their current size as in M67. This is the owner's wording ("clears the positions only").
- **Clamp**: the screen the window opens on (the one with the saved or automatic corner); the whole window, title bar included, inside its usable area, the shape kept; never under a third of the units (the window's minimum).
- **The M67 top levels are removed, not set to zero**: no constants for them are left because nothing else needs them (`GRID_UNLIT_TINT` is the unlit key's; `VF_CORE_FROM` and `VF_CORE_MAX` are M66's own).


## M67: RESET WINDOWS and "the size" (answered by the owner; no gate left)
- The request said RESET WINDOWS also reset the grid's size setting. The code did not touch the 64/128/256 key count (`.vgrid-size`), only the automatic layout put the window back to its automatic scale. I asked; the owner answered: it was the window scale. So RESET WINDOWS now keeps the current width and height of the grid and arc windows and moves only their corners to the automatic place (a corner is still moved onto a screen if the window as it is would not fit). The key count stays.
- Unlit key: it is the old silver grey plus 12 % (`GRID_UNLIT_TINT`) of the way the GRID LEDS colour is from the default amber, instead of "12 % of the LED colour mixed in" (a plain 12 % mix would have turned the default grid yellow: the owner asked for the default to look as now). Same result for the owner's words (light, milky, slight tint), exactly the old grey at the default. Easy to change: one constant.
- The top levels: the numbers are my first choice (core white 40 % on the grid and 60 % on the arc at level 15, glow +0.25 / +0.30 stronger and 0.5 key / 5 units larger); the owner's eyes decide, and each is one named constant with a comment which way to move it.
- `vgrid_skin_rot_test`'s golden picture used a level 15 key; it now uses level 11 (the Mac build is unchanged, its new golden was made with the M66 source). Level 15 is covered by `vgrid_skin_levels_test`.

## M66: the owner's three answers (no gate left)
- **Grid colours tint the skin** (A): the aluminium look stays; GRID shifts the plate and the keys, GRID LEDS the lit keys and their glow; the defaults are today's colours (`FFC21A`, `DEDFE1`: the default picture is unchanged). Mechanism: every colour is its old value plus the distance of the chosen colour from the default, clamped (no hue maths, no new image). Not tinted: the size switch, the latch and stage outlines.
- **Window places: one file per window, the saved place wins** (A): `grid-window.conf`, `arc-window.conf`; a window never moved keeps the automatic place; a place that no screen shows is moved onto a screen (the file keeps what the owner left); ROT and size keep the top left corner unless that leaves the screen; **RESET WINDOWS is the last row of THEME** (K3 deletes both files and puts the windows back at once). Places are not in presets. The keys window has no saved place.
- **Rows** (A): `GRID LEDS, GRID, ARC LEDS, ARC, STYLE, PIXEL LOOK, PRESET, NORNS, KEYS, ENCODERS, BUTTONS, FONT, SAVE, DELETE, RESET WINDOWS`. The old BOX row is NORNS. All names fit.
- **Punchier arc (B)**: unlit 6 %, lit `0.38 + 0.62 x level/15`, lighter core from level 12 (to 38 % white at 15), glow from level 7; default box `#17121C`. A box colour the owner saved stays (even `231C2B`).
- My choices inside that: the preset files write the four colours on Windows and Linux only; a damaged or black-LED colour in a file is left out (the others apply); choosing a look that has the colours changes ui.conf as well as box.conf.

## M65: touch-free lift (answered by the owner; no gate left)
- The owner chose: the touch note off is ignored; the wheel is let go when the turns stop and coasts at once from the flywheel speed with the ARC TRAIL friction, over a minimum speed; a touch on or a turn the other way grabs. My choices inside that: `ARC_TRAIL_FLY_TIME` 0.04 s, `ARC_TRAIL_COAST_GAP` 0.02 s, `ARC_TRAIL_COAST_MIN` 300 ticks/s, `ARC_TRAIL_FOLLOW_TIME` 0.020 s (one place each, `arc_trail.h`, comments say which way to move them).
- The owner then asked (precise, smooth, not abrupt; the wheel must be stoppable and settable to a point, also at 64): a turn the other way grabs (stops for the scripts, new motion from rest); a turn the same way pushes on; the drawn ring brakes smoothly in both.
- Consequence to know: a hand that turns fast and stops dead with the finger still down coasts (there is no held-finger friction; the owner asked for no hold-brake). The grab is a touch on or a turn. The old M60 rule "turns with no touch end give no trail" is gone.

# DECISIONS

## GATE A: fork vs upstream-as-platform-folders (DECIDED: option 1, by the owner)

**Question:** where does the Linux (and later Windows) code live, and do we approach ha1dcre?

Findings from the inventory (`docs/port/INVENTORY.md`): the reusable desktop layer (skins,
key mapping, vgrid protocol, GIF writer) sits in `matron/src/platform/macos/`; upstream
norns already builds on desktop Linux and has the Linux device code, so most Linux work is
the desktop layer (window, menu, picker, drop, SYS input) plus build/launcher/packaging.

**Options**
1. Platform folders in this fork: new `matron/src/platform/linux/` (later `windows/`), shared
   files moved or referenced from a `platform/common/` folder; macOS files untouched at first.
   Keeps the code offerable upstream.
2. Fork-only layout: Linux files added next to the macOS ones, no shared folder, no upstream
   intent. Least refactoring, most duplication risk.
3. Approach ha1dcre before starting: ask whether they want a Linux/Windows port upstream and
   in what layout. Highest coordination cost; I will not contact anyone without the owner.

**Recommendation:** Option 1, with shared files left in place in Phase 1-2 and moved to
`platform/common/` only in a separate commit once Linux works (keeps macOS behavior and its
tests unchanged meanwhile). Whether to approach ha1dcre is the owner's call, after Linux works.

**Needed from the owner:** pick 1, 2 or 3 (and if 3, who contacts ha1dcre).

Notification: not sent. `SANDBOX.md` (notification hook) is missing from the repo.

## Phase 2 decisions (DECIDED by the owner)
1. libmonome pty: patch (A) for now (`linux/patches/libmonome-pty-serial.patch`). Phase 5.5 (OSC / serialosc,
   see PLAN.md) is meant to replace the pty trick on all platforms (Gate F).
2. "norns keys": both the internal device (A) and the ALSA sequencer port (B). B is runtime-optional and
   stays untested until the hardware checklist.
3. `sdl_bridge.cc`: option A, the same file on Linux, platform seams behind `desktop_shell.h`.
4. Menu: in-window menu (no menu bar). The dust link folder keeps the name `mac` for now.
Order of work: `docs/port/phase-2.md` section 6; stop after step 5 with `HARDWARE-CHECKLIST.md` updated.

## Phase 3 decisions (DECIDED by the owner, after `docs/port/phase-3.md`)
1. Steps 1 and 2 first (SPP/continue, then JACK MIDI input), tests first. Steps 3-5 wait for the owner's laptop output.
2. The probe readiness fix is applied (`linux/tests/norns_probe.sh`).
3. crone without physical JACK ports starts **unconnected with a warning that is visible in the norns window or
   menu, not only in the log**. Pi and macOS behavior unchanged. (Step 3, waits.)
4. `norns.sh` re-runs itself under `pw-jack` only when PipeWire is running and no JACK server answers;
   `NORNS_AUDIO_SERVER` override stays. (Step 3, waits.)
5. SYSTEM > AUDIO rows are read-only under PipeWire; `PIPEWIRE_QUANTUM` is marked experimental. (Step 4, waits.)
6. JACK MIDI client "Verdandi", device "Verdandi JACK in" (renamed "virtual" when the device also got an output port, `Verdandi:midi_out`: the same device in and out, as upstream's virtual port), no auto-connect.
7. MIDI start after SPP begins at the SPP position (once).
8. The owner runs the laptop checklist and sends the output.

## Decision 9 (APPROVED by the owner, after the laptop results): which device crone uses
crone follows the system default sink for the output and the default source for the input; `audio.conf` can
override each by port-name prefix (`out_ports=`, `in_ports=`); SYS uses the monitor ports of the chosen output.
Details, the `wpctl` query and the risks: `docs/port/phase-3.md` ("Decision 9"). Hardware note: the RME Fireface is
not class-compliant on Linux; Windows still needs ASIO (Gate D).

## Decision 10 (DECIDED by the owner, built in step 5): SYS and feedback
SYS = **all application clients except norns' own clients** (no feedback: norns' output is not among the sources).
The sink monitor exists only as an **optional extra** (`NORNS_SYS_MONITOR=1` or `sys_monitor=1` in `audio.conf`), as its
own input mode "sink monitor (hears norns too)" with a standing warning on the device screen while it is on and the input
monitor switched off. Decision 9 (crone follows the default sink, `audio.conf` overrides) is unchanged.

## Plug-in: instances, first platform, framework (DECIDED by the owner, after `docs/port/multi-instance.md`; framework still open)
- **One plug-in instance at a time with a clear message (option D)**, built into the plug-in design from the start, together with a settable bridge port and an instance id and version field in the protocol. Option A (one norns per instance, supervisor) is **not wanted now**; documented as a future option with the namespace measurement and its limits (`multi-instance.md`). Options B and C are not pursued.
- **The first plug-in is a Linux VST3**, tested in Reaper on the owner's Linux Mint laptop (PipeWire); Windows follows later and reuses what it teaches. `PLAN.md`: Phase 7 = Linux VST3, Phase 8 = Windows VST3.
- The AUv3 (macOS) is not touched; its two-instance problem is in `KNOWN-ISSUES.md` item 12.

## GATE E (OPEN): the plug-in framework, and the open decisions of `docs/port/linux-vst3.md`
Options: the **VST3 SDK directly** (MIT since 3.8; includes the validator; recommended), **JUCE 9** (AGPL-3.0 or a commercial licence; large dependency for a thin client), **DPF** (ISC; one code base for several formats). Recommendation, reasons and what could not be verified: `docs/port/linux-vst3.md` sections 3 and 13. Also open there: auto-start of norns from the plug-in, how much project recall in the first version, whether the bridge switches norns' clock source itself, a plug-in editor window or none, how to refer to "VST" in documents (Steinberg's usage guidelines), the offline-render limit.

## GATE B (DECIDED): how the Linux version is packaged and launched (`docs/port/packaging.md`)
Decided by the owner:
1. **`.deb` first**, for Ubuntu 24.04 and Mint 22. **Flatpak: not now. AppImage: later and optional.**
2. **Installed mode must be able to use an existing norns home** (the setting `~/.config/verdandi/home`, or the environment variable `NORNS_HOME`), so a developer checkout and the package can share one home. The default home of a fresh install may be `~/Verdandi`.
3. **One file per release, no apt repository.**
4. **A narrow udev rule for monome devices only**; check which USB IDs older monome grids and arcs use and say what could not be verified (`linux/udev/70-verdandi-monome.rules`, `docs/port/packaging.md` section 7).
5. AppImage stays a later option.
6. **Font licences: unresolved for now**, recorded in `docs/port/DEPS.md` as an open item **before any public release**.
Privacy: the package metadata (Maintainer, copyright file, changelog, any author line, the build user in the file ownership) must not contain the owner's personal name or email: a neutral project identity is used, upstream authors' notices stay as the licences require. `linux/package.sh` scans the finished package for identity words of the builder and fails if it finds one.
Done as the first step: see `STATUS.md` ("Gate B first step").

## GATE F (DECIDED): SuperCollider 3.14 rejects `Clip.ar` with a control-rate input (mod nb_mxsynths, `mx_malone`; `KNOWN-ISSUES.md` 21)
Decided by the owner: **(a)** fix the mod's Clip with `Clip.kr`, keep the general compatibility extension (`docs/port/synthdef-3.14/ClipKr.sc.proposal`) as a documented fallback only, **not installed**. The mod is installed by the user, so nothing may rewrite its files silently.
Built (options compared in `KNOWN-ISSUES.md` 21): `sc/linux-compat/NornsSynthDefCompat.sc`, a Linux-only extension loaded by the launcher that applies the `Clip.kr`-equivalent (`K2A.ar` on the first input) only while a SynthDef on a short name list (`mx_malone`) is built. No file of the user is edited; no manual step. A one-confirmation edit of the mod's file with undo remains the alternative if the owner prefers the file itself to carry the fix; the author of the mod should get the patch (`mx_malone-clip.diff`).

## GATE G (OPEN): ASIO build as the default Windows zip? (`docs/port/asio-licence.md`)
Built in M3: two Windows zips, the **WASAPI-only zip is the default**, the **ASIO zip** is published next to it (SDK under its GPLv3 option, notices and sources in the zip). **Recommendation: keep WASAPI-only as the default** until you have read `licenses\ASIO-SDK-LICENSE.txt` of an ASIO zip (I could read the licence only through mirrors, not from Steinberg's file; GPL-3.0-only vs. or-later and the trademark rules are unread) and until the ASIO zip has run on your PC. Options: (1) keep as is; (2) make the ASIO zip the default after your reading; (3) drop the ASIO build (delete the `asio` and `package-asio` jobs). Not blocking: both zips work either way.

### GATE G, M53 addition: trademark line and the open-source offer
Reported by the owner (not read at Steinberg: its pages are blocked from the sandbox): Steinberg now offers the ASIO SDK under an open-source, GPLv3-based licence next to the proprietary one (heise.de/-10963451); its licensing FAQ (forums.steinberg.net/t/asio-sdk-proprietary-licensing-faq/1044024) asks products that use ASIO to carry "ASIO is a registered trademark of Steinberg Media Technologies GmbH" and says a logo needs the official artwork and the Usage Guidelines. Done: the line is in the notice, the docs and the AUDIO page (ASIO build); no logo is used. **Unverified:** "version 3 only" vs "or later"; whether the trademark rule applies under the open-source option. No legal claim is made. Does not change the recommendation above.

## M29: TwinGrain (the script twins) on Linux — licence and how it gets there
Fact: TwinGrain's source and its prebuilt x86_64 file live inside the twins repository, which has no licence file. Without a licence we have no right to redistribute it, so Verdandi does not ship or rebuild it.
Done (reversible): on Linux x86_64 the launcher copies the script's OWN files (`lib/ugens`, already on the owner's disk) to the place its K3 would copy them, only after the same load test, never over a foreign TwinGrain, never if the skip marker exists, `twins_grain=0` in `audio.conf` turns it off. Windows: twins never asks for TwinGrain there (it falls back to GrainBuf), nothing to do.
Options: (A) this copy from the script, (B) ship our own build (needs the author's permission or a licence), (C) do nothing and let K3 do it by hand. Recommendation: A. If the owner wants B, ask the twins author for a licence.

## M49: a copy of the MSYS2 package files (a release "build-inputs")
- **Question:** keep the exact package files of `windows/ci/msys2-packages.lock` on a GitHub release of this repository, so that an upstream removal from the MSYS2 archive cannot break the Windows build?
- **For:** the build is then independent of repo.msys2.org keeping old files. **Against:** it re-hosts about 90 MSYS2 binary packages, among them GPL toolchain parts (gcc runtime, binutils), for which the source offer would have to cover them too; the repository is public.
- **What exists now:** the build downloads the files from the MSYS2 archive and its mirror and checks the sha256 of every file; a removal makes the build stop with the name of the file. `PIN_URLS` in `msys2-pin.sh` can name a cache first (nothing else to change).
- **Recommendation:** do not re-host now. If the archive ever drops a needed file, run the workflow windows-update-pins (it takes the newest and checks everything). Re-hosting only the libraries that already ship in the zip (their licences and the source offer are in the zip) would be a smaller step if wanted.

## M53 C4: SYSTEM > PORTS: the SYSTEM list gets one entry longer (DECIDED: option A, keep PORTS as its own entry, nine entries)
- **Decided by the owner:** option A. PORTS stays its own SYSTEM entry, right after DEVICES; the list has nine entries. The owner never set a hard limit on the number of entries, only that the menu stays clean and simple. (Options B and C are dropped; nothing to change in `system.lua`.)
- **Question:** the owner asked for PORTS right after DEVICES and for the SYSTEM list to be "shorter or the same, never longer". The two entries to fold ("grid ports", "midi routes") are in the DEVICES list, so SYSTEM on Linux and Windows goes from 8 to 9 entries and DEVICES (Windows) from 7 to 5.
- **Done (reversible):** PORTS is in, placed right after DEVICES, as asked. The old entries are out of DEVICES; their pages open from PORTS with K3.
- **Options:** (A) keep it as built (9 entries). (B) keep SYSTEM at 8 by folding another entry into a page (candidates: RESET and RESTART as one page, or MIDI MAP as a section of PORTS: neither is built). (C) no PORTS in SYSTEM: PORTS as an entry of DEVICES (the SYSTEM list stays at 8; one more tap to get there).
- **Recommendation:** A for now; it is one line in `system.lua` to change. Say B or C and which entry, and I do it.
- Also decided in the build, reversible: K3 on a Windows row opens the old page (SERIALOSC stop, AUTO STOP and the route tests were reachable only from there, and they are not removed); the "MIDI: 1 HELD" / "GRID: 1 PROBLEM" labels of the DEVICES list moved to the rows of PORTS.

## M57: SHARE GRID and SHARE ARC, stage 1: what I chose (OPEN, tell me if you want it otherwise)
- **Closing the window of a shared device ends the share.** The switch goes off, the other program gets `/serialosc/remove`, nothing is left half on. The alternative (the share goes on without a window) leaves a device you cannot see. A new size is not a close: the share stays.
- **Rotation:** the window's rotation is visual only (the device keeps its coordinates), so `/sys/rotation` stays 0 and a program that sends `/sys/rotation` is not obeyed. The window shows the grid turned, the other program sees it unturned: like a real grid turned on the desk. The alternative is to report the window's rotation to the program (it would then turn its own pictures, so the picture in the window would look unturned again). You asked for "rotation as set in the window": I read it as the first. Say if you meant the second.
- **Type strings:** "monome <n> (virtual)" and "monome arc 4 (virtual)" so a program lists them as virtual. Ids m0000001 and m0000002 as on norns.
- **Blocked:** exclusive bind of 127.0.0.1:12002 decides; the program name is the file name of the process that holds the port ("another program" if Windows will not tell).
- **Port 12002 and a real serialosc:** if the owner runs the real serialosc (it uses 12002 too) the switch reads blocked and names it; nothing is stopped for you.

## M58: virtual arc GAIN scale and TRAIL (decided by the owner's task; details chosen by me)
- Conversion of saved GAIN: old n -> nearest step to 16 + 48 ln(n)/ln(64). A mapped arc row with no gain line counts as old 8 (-> 40); a row absent from the file gets 16. Reversible: edit the numbers in midimap.conf (`gain_scale=2`).
- TRAIL steps: OFF, SHORT, MEDIUM, LONG, LONGEST (tau 0.035, 0.09, 0.20, 0.40 s) in `ARC_TRAIL_TAU`. A wheel notch starts no trail but stops one. 1024 ticks per revolution is an assumption (sources disagree: 256 in a 2011 interview).

## M59: the arc window redesign (decided by the owner's task; details chosen by me)
- The flat look is a new file (`varc_flat.c`, Linux and Windows only); the Mac keeps `varc_skin.c`. Reversible: the old skin is still in the tree.
- The key button is the arc key 1 (the same message as ring 1's own push); through SHARE ARC it is `/enc/key 0 z`. ASSUMPTION (monome.org could not be fetched here): the real 2025 arc's message is not verified. The button's momentary use (friction/braking while held) is the owner's assumption, not found in a page I could read.
- MIDI MAP maps only the turns of arc encoders: no press mapping exists, so no UI was added for the button.
- ARC LEDS and ARC BOX are rows of the SCREEN section of LOOK, right under COLOUR (not in THEME, which saves box.conf), saved in ui.conf, not part of a SAVEd screen preset.
- ROT cycles 0, 90, 180, 270 with one button (as the grid's), its own file `.varc-rotation`. The key button stays in the box's bottom left corner on the screen at every rotation.
- Found while testing: M58 left the Mac build without a definition of `sdl_bridge_arc_trail_config` (the Lua binding is registered in every build); fixed with stubs.

## M60: arc window fixes, ARC TRAIL live, trail for Push 2 encoders (decided by the owner's task; details chosen by me)
- The key button is 26 across and part of the box: it turns with it and sits next to ring 1 (A1) with three equal gaps (to the two box edges and to ring 1's rim, 12.24 units each). Reversible: `VF_BTN_R` and the formula in `varc_flat_btn_inset`.
- Cause of "ARC TRAIL only at start-up": the settings were handed to the window only by the next MIDI message. Fixed with a hook on `S.save`; ARC DRAG and the arc keys' acceleration had the same fault and are fixed by it.
- The Push 2 trail needs no new UI: an A1 to A4 row that is a CC from 71 to 78 has its touch note `CC - 71` (Push 2 manual, not checked on hardware). Other controllers' touch signals are not handled; if the owner wants one, the least cluttered way would be a single "TOUCH NOTE" line in the A1 to A4 detail view (not built; asking first).
- The trail starts only from the end of a touch that was turning in the last 70 ms; never from "steps stopped arriving".


## M61: WATCH shows notes (no gate)
- WATCH now also lists notes. Reversible (the `kind == 0x90/0x80` branch in `M.event`). If the Push 2's touch notes turn out to arrive on the Live port ("Ableton Push 2 1"), options for the owner: (a) the touch pairing ignores the device and uses the channel only, (b) both ports are mapped by the owner choosing the Live port for the A rows, (c) a DEVICE row value "ANY". Recommendation: wait for the WATCH result before choosing.

## M62: ARC TRAIL numbers and ARC KEY (no gate)
- ARC TRAIL number scale: 1 = 0.035 s, 63 = 5 s (geometric), 64 = no friction. The long end (5 s, about 31 s for a flick) is my choice of "tens of seconds": one constant, `M.TRAIL_TAU_MAX` in `midimap_settings.lua`. Old names become 1, 13, 23, 31 (within 3.5 per cent of the old time constants). Reversible: the constants and `TRAIL_OLD`.
- ARC KEY and the mouse: three sources of key 1 with their own bits, down while any is set, each clears only its own (`arc_button.h`). The alternative (one shared latch) would let a mapped press undo the mouse's latch. A latch survives leaving the page, a held button does not.
- ARC KEY CC threshold default 0 (a value above 0 is down), not 63 as for K1 to K3, as asked. The row has no default in any built-in preset; selecting a built-in preset leaves the mapping alone.

## M63: touch release of an encoder trail (no gate)
- A touch that ends within 0.20 s of the last turn is a release at the last turn; later is a hand that had stopped (no trail). 0.20 s is my choice from "the sensor is later than the knob": one constant, `ARC_TRAIL_TOUCH_GRACE` in `arc_trail.h`. If the owner's log lines show a longer delay, raise it there. Slow hands at 64 (no friction) still need 6 ticks/s at the last 70 ms to start.

## M64: touch trail constants (no gate)
- `ARC_TRAIL_TOUCH_STRETCH` 0.15 s, `ARC_TRAIL_TOUCH_CAP` 4000 ticks/s, `ARC_TRAIL_CATCHUP_TIME` 0.04 s (half-sine): my choices, in `arc_trail.h`, one place each. The mouse constants are untouched. Alternative for the speed: the mean over the stretch (calmer, but an easy flick would then often be too slow): not taken.

## P2s: one switch per MIDI row
- **D-P2S-1** Port identity = the exact raw WinMM port name (the input's name, else the output's), compared without case, blanks, `_`, `-`. Two ports with exactly the same name cannot be told apart (numbers can swap after a replug), so they share one switch; that is the safest rule, because a switch never lands on the wrong device after a swap.
- **D-P2S-2** File format: `ports=1` marks per-port `off=` lines. A file without it is a P2r file: its `off=` lines are device-wide and are kept as `off_device=` lines when written back; `off*=` is unchanged. Switching one port on removes the line that kept it off and writes exact lines for the other connected ports that line caught (a port not connected at that moment is not remembered).
- **D-P2S-3** Resync is per port (a sink callback `remove_port`; without it the whole device is taken out and added again). The device-level "all off" is only used for the `(OFF)` label of the whole-device DEVICE choice.
- **D-P2S-4** A2: the list word follows the file (`_norns.midi_port_off`) when it differs from the device of the slot; MIDI MAP gets a one-second timer on `_menu.timer` (Windows only, only where `_norns.midi_port_off` exists).
- **D-P2S-5** The spike is a compile-time option, not a runtime switch alone: a build without it declares no output bus, so the normal zip cannot change what Live caches about the plug-in. The spike zip is the normal zip with two files replaced, under its own name, with no -latest copy.
- **D-P2T-1** The missing CC and the channel shift of the P2s spike were not fixed by a guess: our events follow the SDK, the cause is in Live and is not proved. Spike 2 sends the controller and the bend on channels 0, 1 and 2 so that the owner's monitor settles it.
- **D-P2T-2** B2 direction (the owner's choice): several virtual devices "Verdandi host 1..N", each tied to its own output; fallbacks channel plus filter, then real loopMIDI ports.

## P2u: real MIDI output ports (plan only)
- **D-P2U-1** The VST3 MIDI-output direction for B2 is dropped (Live merges outputs into one stream). Real ports made by the owner in loopMIDI replace it. Questions D1 to D6 for the owner are at the end of `plugin/docs/design-midi-ports.md`; nothing is built until they are answered.

## P2v: MIDI out of the plug-in (B2, one output per instance)
- **D-P2V-0** (the owner's) Real loopMIDI ports are parked; each instance has ONE output through "Verdandi host". Several outputs per instance later as real ports, if needed.
- **D-P2V-1** The "Verdandi host" switch: off = sends do nothing (and a hanging note is let go first); what the host sends IN is not switched off (the owner wrote "sends do nothing"). The switch is kept in `midi_devices.conf` under the exact name `Verdandi host`, so it is **shared by all instances** (as for every device). Alternatives for the owner: (b) off also stops what Live sends in, like every other device; (c) a switch per instance (kept in the project, not in the shared file).
- **D-P2V-2** Controllers, program change, channel pressure and pitch bend leave as `kLegacyMIDICCOutEvent` (the way the spikes did); notes and polyphonic pressure as their own events. Not changed until the CC probe says which variant Live passes.
- **D-P2V-3** Hanging notes after the host deactivates or removes the plug-in can only be let go in the next block the host gives (VST3 has no other way). Stated, not worked around.
- **D-P2V-4** Channels are sent as the script uses them. A compensation for the shift Live showed is offered in `phase-p2v.md` with its risks and is NOT built; the owner decides after the probe (recommendation: not before the probe shows the pattern; if wanted, a setting per kind, off by default).
- **D-P2V-5** The flush on script stop is one nil-guarded line in `lua/core/script.lua` (`_norns.host_midi_flush`, which exists only in the companion): macOS, Linux and the standalone do not change.
- **D-P2V-6** Protocol version 9, with an explicit "other version" answer (exit code 78) instead of a silent time-out.

## P2w: MIDI-out problems
- **D-P2W-1** No code change for the channel drift: our path was shown (code and test) not to change the channel. The debug log `VERDANDI_MIDI_LOG=1` and the sweep probe collect the evidence. If the log shows our events carry the right index while Live shows other numbers, Live is the cause and the plug-in cannot fix it (options then: a per-kind compensation setting, off by default, as D-P2V-4).
- **D-P2W-2** The debug log is in the normal build, off by default (one flag test per event when off). Alternative: only in the probe zip. Recommendation: keep it in the normal build, because the owner can then compare the real use with the monitor.
- **D-P2W-3** Yellow MIDI indicator: no change to the declaration (category, sub category, buses) without evidence; risks in `phase-p2w.md`. The owner decides after the `map+live` result whether to try a different declaration in a spike zip with its own plug-in id.

## P2x: results of the P2w tests, and the audio plan
- **D-P2W-2 (decided):** keep the event log in the normal build, off by default.
- **D-P2W-3 (decided):** no change to the plug-in declaration; the "live" flag did nothing.
- **D-P2W-4 (decided):** channels through Live are not usable to separate sources; one instance = one MIDI stream; separate sources need separate instances or real ports (parked).
- **D-P2X-5 (open):** option C, spreading same-controller events over following blocks (`phase-p2w.md`): build / probe first / leave. Recommendation: probe first.
- **D-P2X-1 to D-P2X-4, D-P2X-6 (open):** the audio routing and menu plan, see `plugin/docs/design-plugin-audio.md` (section "Decisions for the owner").

## P2y: the owner's decisions on the audio plan (S1, S2 and the controller probe)
- **D-P2X-1 (decided):** audio into norns from Live through a sidechain (auxiliary input) bus on the existing plug-in. Not a separate effect plug-in.
- **D-P2X-2 (decided):** the AUDIO page in the plug-in is a read-only info page in the same place (rate, block, latency, sidechain state).
- **D-P2X-3 (decided, changed from the options):** NO MIC/SYS/OFF button in the plug-in window. The input is automatic: audio goes into norns when a track is chosen in Live's Sidechain chooser, silence when it says "No Input". To mute: set the chooser to "No Input" or lower the input level in norns' own menu. The standalone keeps its button. (The automatic part is S3, not built in P2y.)
- **D-P2X-4 (decided):** HOME > SLEEP hidden in the plug-in; RESTART (under SYSTEM) stays.
- **D-P2X-5 (decided):** controller spreading (option C) is NOT built; the Live probe (`VERDANDI_MIDI_SPIKE=ccblock`) comes first.
- **D-P2X-6 (decided):** order S1, then S2. S3 (audio into norns) is not part of P2y.

## P2z: late MIDI out and clock timing
- **D-P2Z-1 (decided by the task):** measurement only; no plug-in or standalone behaviour is changed in this phase. Options C1 to C7 are in `phase-p2z.md`, none is built.
- **D-P2Z-2 (my choice, reversible):** the analysis tool is a stdlib-only Python script, delivered as a zip on `plugin-test-latest` (`Verdandi-Timing-Tools-<commit>.zip`). Alternative: a Windows .exe (needs a build step and an unsigned file warning). Recommendation: Python first; an .exe only if Python is a problem for the owner.
- **D-P2Z-3 (open, for the owner after Tests 1 and 2):** which of C1 (count the first MIDI-clock tick, companion only), C2 (host clock source by default), C4 (no extra block in `midiOutOffset`) to build. Recommendation: decide after the numbers; C1 first if Test 2 shows about one tick.

## P2z part D: controller data of the P2y probe
- **D-P2X-5 (rewritten with facts; the owner confirms):** option C, controller spreading, is **not needed on present facts** (NOT built). Facts: the earlier belief "Live keeps one value per controller per block" came from Live's MIDI Monitor device, which hides events; the recorded clip of the P2y probe held controllers 2, 3 and 74 at the sent levels, so for different controller numbers the belief is wrong [owner]. Same controller several times in one block, on 16 channels, or in consecutive blocks: nothing is proven lost yet; the owner's set read with `p2z_timing.py cc --probe` answers cases 2, 3, 4 and 5. Spreading becomes a question again only if a case is incomplete in the clip AND the loss is confirmed on a device (a clip is also only one witness). All statements in the docs that rested on the monitor are marked "unverified". Details: `plugin/docs/phase-p2z.md` Part D.
- **D-P2Z-4 (open, for the owner):** the channel findings of `phase-p2w.md` also come from the MIDI Monitor device. Options: (a) leave them as they are, marked as monitor-only; (b) check them in a recorded clip too (the tool can read note channels only if the set stores them: it probably does not, so this may not be provable from a clip). Recommendation: (a) for now; nothing in the plug-in depends on it.

## P2z part D, result of the owner's set
- **D-P2X-5 (closed, owner's decision):** controller spreading (option C) is NOT needed. Facts: in the owner's saved set every value of the five probe cases is in the clip (several values of one controller in one block, 16 channels in one block, five blocks in a row). Live's MIDI Monitor device hides events. This is Live's recording of the stream, not proof of what an instrument downstream receives; channels cannot be checked in the clip (no channel stored).
- **D-P2Z-4 (stays open):** the channel drift of `phase-p2w.md` cannot be checked in a clip; it was read in the same monitor. Nothing in the plug-in depends on it.

## P2z: the clock decision (owner's call; written in `plugin/docs/decision-p2z-clock.md`)
- **D-P2Z-3 (open, rewritten with facts):** the cause of the late clock is one tick lost after every Play (35.7 / 20.8 / 17.9 ms at 70 / 120 / 140 BPM; confirmed at 70 and 140). Options: A count the first tick (plug-in only; click about 8 ms at every tempo), B correct tempo from the second tick (with A), C the host clock source (free experiment, no build), D engine step 128 (about 4.5 ms; setting may exist), E Live's shift of recordings by the declared latency (leave). Recommendation: A+B after trying C once; D afterwards; E not now. Nothing built.
- **D-P2Z-3 (decided by the owner: A+B; C not part of it):** built, plug-in only (see `phase-p2z.md`, "Options A + B built"). New open item **D-P2Z-5 (A2):** anchor each tick at its own time to remove the block-size term (the beat would be early by up to half a block, simulated). Recommendation: decide after the owner's 128 click recording, and test at 512 or 1024 only if A2 is wanted. Option D (engine step 128) and E (declared latency) stay open and untouched.
- **D-P2Z-6 (decided by the owner): grid held open while a mod uses it.** A device the plug-in has opened stays open until C removes it (unplug) or the owner takes it out of a slot on SYSTEM > DEVICES; no timeout. Lua only, plug-in only (`plugin/docs/phase-p2z-grid.md`).

## S3: audio input from the Sidechain
- **D-S3-1 (decided by the owner: option b, built):** in the plug-in only, the monitor starts at -inf; a saved level wins (see `plugin/docs/phase-s3.md`). Original question: the monitor level in the plug-in. norns' monitor default is 0 dB, so the Sidechain source is heard from Verdandi as well as from its own track in Live (twice, a few ms apart). Not changed. Options: (a) leave it, the owner turns the monitor down on the MIX page when he does not want it (nothing to build); (b) the plug-in starts with the monitor at -inf (a Lua default in the plug-in only: `state.mix.monitor`), the owner turns it up to hear the input; (c) a switch on the page. Recommendation: (b), because the usual use is a script that processes the input and the duplicate is a surprise; it is reversible and plug-in only.
- **D-S3-2 (decided by the owner): no MIC/SYS/OFF button; the Sidechain chooser is the input.** Built.


## Single plug-in (option A)
- **D-A-1 (decided by the owner, built):** one plug-in "Verdandi Companion Test SINGLE" with main stereo + 3 stereo buses + 6 mono buses, extra buses inactive by default, new class id, the old two variants kept until it is tested, no shared-memory tag, nothing routed to the extra outputs. The stereo buses can be dropped with one build setting. See `plugin/docs/phase-single.md`.

## Voice outputs (SINGLE plug-in)
- **D-V-1 (decided by the owner, built):** softcut's six voices on the SINGLE plug-in's extra outputs. Switch "voice outputs": main mix (default), separate, main + out (last). Only "post" (the voice with its own level, without pan, reverb and compressor: effects go on the track in Live); the "pre" option and the "voice out level" setting were removed after the owner's test of 766e36d. "main mix" sends nothing to the extra outputs. A voice leaves the main mix only when its own output is in use in the host (no setting for that). The Monitor Off case cannot be detected (documented). Engines stay on main. Saved per project like the MIX levels. The status window and the AUDIO page show which voices are out of main. SINGLE only; the two older variants unchanged. Protocol 11, then 12.
