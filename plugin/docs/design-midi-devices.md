# MIDI devices on/off (built, P2r/P2s), and "Verdandi host" as a MIDI output to Live (B2: built in P2v, ONE output per instance)

Status: **B1 is built (P2r, see `phase-p2r.md`). B2 is built in P2v as ONE MIDI output per plug-in instance (the owner's decision after the spikes; see `phase-p2v.md` and the section "B2 as built (P2v)" at the end of this file).** The sections below are the plan as written in P2q and are kept as the record; where they say several outputs, that part is not built: real MIDI ports for several outputs per instance are parked (`design-midi-ports.md`). Written in P2q as a plan for the owner's decision.
Mock-up: the image reached me after the first version of this plan (P2q, second round) and the plan below follows it. Section "Comparison with the mock-up" says what matches and what still differs.

What I read to write this: `matron/src/platform/windows/midi/midi_core.h` (grouping of ports), `midi_win.cc` (`midi_ignore`, the companion's "nothing opened until a mapping names it"), `device_midi_win.inc` (the host device), `lua/core/menu/devices.lua`, `midiwin.lua`, `lua/core/midimap_settings.lua` (the DEVICE rows, ANY), `plugin/ipc/companion_ipc.h`, `plugin/src/processor.cpp`.

---

## B1. On/off per MIDI device (the Midronome problem): BUILT in P2r; P2s: the owner chose ONE SWITCH PER ROW (per port), not one row per physical device as in the mock-up. Each port of a Midronome or a Push is its own switch (`phase-p2s.md`)

The sections below are the plan as agreed; where the build differs, `phase-p2r.md` says so (rows stay per port, switch per device; E3 once per turn; migrated entries are `off*=` lines; `(OFF)` in upper case).

**Today.** `midi_ignore=Midronome` in `%USERPROFILE%\Verdandi\audio.conf` keeps the ports out of the standalone and the plug-in ANY (a name matches when any identifier of the device contains it). It is a hand-edited file, needs a restart, and a device that is ignored is not listed at all, so nothing in the app says it is ignored or lets the owner switch it back.

### Grouping: one row per physical device
The Windows layer already does this. WinMM lists every port as its own device ("Midronome", "MIDIIN2 (Midronome)", "MIDIIN3 (Midronome)"); `vmidi::parse_name()` takes the `MIDIINn ( )` / `MIDIOUTn ( )` wrapper and a `2- ` prefix off and `vmidi::group()` puts the ports of one base name together into one `Device` with up to MAX_PORTS ports (the three Midronome inputs become one device "Midronome" with three ports). The list row and the on/off key are that device (one slot, as the page shows today).
Failure cases (all known, none new):
1. WinMM cuts names at 31 characters, so two different devices whose names start the same can look the same ("Arturia MiniLab mkII ..."). They would be one row. Rare; a row can say "2 ports/devices".
2. A driver that gives its ports unrelated names (a port called "Foo MIDI" and another "Bar In") is two rows. The owner switches both.
3. Two identical devices ("X", "X 2"): the second is named by the order the system lists them, which can swap after a replug. Recommendation: the key that is stored is the base name without the number, so "off" applies to every device of that name (simple; the owner does not own two Midronomes).
4. A device that appears under another name after a driver update: the old "off" entry stays but matches nothing; the new name is "on". The list shows the old entry as "off, not connected" so it can be removed.
5. Matching is on the normalised base name (`midi_ignore::normalize`, case and spaces ignored), exact, as the grouping uses it; no substring.

### What "off" means
Off = none of the device's ports is opened, ever: not by the standalone's monitor, not by the plug-in's ANY, not by a DEVICE row that names a port of it. The ports are still *listed* (names come from `midiInGetDevCaps`, which opens nothing), so the row can be switched on again and so the list can say "off". This is the one change in the monitor: today an ignored port is not enumerated at all.
**A DEVICE row (MIDI MAP) that names a port of an off device: off wins.** Reason: the whole point is that the port must not be opened; a mapping must not undo that silently. The DEVICE row keeps its text (so the mapping survives) and shows the value with a mark, for example `Midronome (off)`; its help says "switched off in SYSTEM > DEVICES > MIDI". Nothing is opened until the owner switches the device on. (Alternative: the row wins, off only affects ANY. Rejected: the owner who switched the Midronome off would find it open again because of an old mapping, and U-SYNC breaks again without any hint.)
In the plug-in nothing is opened until a mapping names a port (P2k), and ANY opens every port that is not off. The Push default (ABLETON PUSH 2 2) is not affected unless the owner switches the Push off.

### Where it is stored
Per user, not per project, in a new small file `%USERPROFILE%\Verdandi\midi_devices.conf` (one line per device that is off: `off=Midronome`). Not in `audio.conf`: that file is for settings the owner edits by hand and that are read at start; this one is written by the menu. The standalone and every plug-in companion read the same file (`VERDANDI_HOME` as for the other files), so one switch applies to both. A change made in one program is picked up by the others at their next port scan (the monitor already rescans every 2 s and on a device change). Writing: temp file and rename (a second program never sees half a file). The project does not store it, so a project opened on another computer does not switch that computer's devices off.

### Migration of `midi_ignore`
Recommendation: on the first start of a build that has this, if `midi_devices.conf` does not exist and `audio.conf` has `midi_ignore`, write each entry as an `off=` line (the entry text is the base name or part of it; entries that are substrings keep working as a name match, so none is lost), write a marker line `migrated=midi_ignore`, and from then on do not read `midi_ignore` on Windows. The owner's `Midronome` entry becomes the "off" Midronome row. I see no reason to keep reading it afterwards: two places that can switch a device off are confusing, which is the thing the owner wants to avoid. Not changed: Linux and macOS keep `midi_ignore` (its default hides the virtual raw card there); the environment variable `VERDANDI_MIDI_IGNORE` stays as a test hook for the CI.

### What the list shows (as the mock-up)
The page that exists now (SYSTEM > DEVICES > MIDI: slots 1 to 16, `N. name`) gets one word at the right of every row that has a device: `on` or `off`. Nothing else is added to the page. **E3** on the selected row switches the device on or off (E3 is unused on that page today; K3 keeps its job of choosing the device of the slot). The change acts at once, no restart: the monitor is poked, opens or closes the ports within one scan (well under a second). No pop-up, no confirm.
- **An off device keeps its slot** (vport number and name), so scripts that connected to that vport keep their number; Verdandi just leaves the device alone (no port opened, no input; a send does nothing and returns no error). The device is in the list with `off`; when switched on, the same slot opens it. This needs one thing built: today an ignored device is not registered at all. An off device must be registered in its slot (name only) with its ports closed.
- **A new device** (never seen, not in `midi_devices.conf`) takes the next free slot as it does today and starts `on`. No pop-up.
- A device that is on but held by another program: the page shows `on`, as today; the existing "midi: N busy" mark of the DEVICES menu and SYSTEM > PORTS (`held`) stay. No extra word. (My first plan had `held` and a dimmed "not connected" word: dropped to keep to the mock-up.)
- An off device that is unplugged leaves the list like any device; the `off` is remembered by name and applies when it returns. It cannot be switched on while it is away (it is not in the list), which is acceptable.
No per-port switches and no input/output split (the Midronome problem is the opening itself).

### ANY in the plug-in
Keep it (the owner's wish), now meaning "every device that is on". Removing it would break every saved mapping with dev=ANY (all old files and presets use it) and the standalone model, for no gain once devices can be switched off. Assessment: ANY and on/off complement each other; the risk that was there (a port that is never wanted opened by ANY) is exactly what on/off removes.

### Branches
The list (`lua/core/menu/devices.lua`, `midiwin.lua`) and the Windows MIDI layer (`midi_core.h`, `midi_win.cc`, `midi_monitor.cc`) are shared by the standalone (branch `linux-port`) and the plug-in (branch `plugin`, which started from `linux-port` and carries the same files). Recommended flow: build it on `plugin` first, gated as other shared changes are (`NORNS_PLATFORM == "windows"` in Lua, the Windows MIDI folder only in C++), so macOS and the Linux build do not change; the standalone zip that is built from `plugin` then has the on/off too (the owner asked for it). To bring it to `linux-port` later: the same few files are cherry-picked there as one commit by the owner's decision; nothing else of the standalone changes (the only visible difference is the on/off row, an "off" in the list, and the end of `midi_ignore` on Windows after the migration).

### Tests
- `linux/tests/midi_core_test.cpp` (pure, Linux): the three Midronome ports, the three names above, give one device with three ports; off excludes all three; the truncated-name case; two identical devices; a name with no wrapper; names that differ only by case.
- The backend with a fake WinMM (as `midi_direct_port_test`): an off device's ports are listed but never opened (count the opens); on again opens them; ANY opens only the devices that are on; a DEVICE row naming an off device opens nothing and shows the "(off)" value.
- Migration: a `midi_ignore=Midronome;UC MIDI` file becomes two `off=` lines once, the marker is written, and a second start does not read `midi_ignore`.
- The Lua page test (as `midimap_page_test.lua`) with a fake `_norns`: rows, the toggle, the words.
- Not testable here: the real Midronome and U-SYNC (the owner's hands-on test: switch it off, start Live with U-SYNC, check sync).

### Comparison with the mock-up
Matches (built as shown): the word on/off at the right of every row of the existing page; the Midronome set `off` keeps its slot 4 and the slots after it stay as they are; E3 turns it `on` and no restart is needed; a new device takes the next free slot and starts `on`; no pop-up.
Where I still differ or add something (for your yes or no):
1. **Off wins over a DEVICE row in MIDI MAP** (not in the mock-up, needed to make "off" mean off): the MIDI MAP row keeps its text and shows `(off)`. Without it an old mapping would reopen the Midronome.
2. **Migration of `midi_ignore`** (not in the mock-up): once, on Windows, then no longer read. Without it the owner's `Midronome` line would be read in parallel to the page.
3. **Storage** `%USERPROFILE%\Verdandi\midi_devices.conf`, per user, shared by the standalone and every plug-in instance (the mock-up does not say where).
4. **Several identical devices** share one `off` (stored by base name).
5. **Dropped from my first plan:** `held` and "not connected" words, dimmed rows.
6. **Needs building and tests** beyond the list change: registering an off device in its slot with ports closed (today an ignored port is not enumerated at all).
7. Not shown in the mock-up and left as is: the plug-in's ANY (opens every device that is on).
Effort: about two days including tests; the risky part is the monitor change (register without opening).

---

## B2. "Verdandi host" as a MIDI output to Live

**Today.** "Verdandi host" is a norns MIDI *input* in the plug-in: the pump pushes the host's notes, controllers and a generated clock into a port with no backend (`device_midi_win.inc`). Sending to it goes nowhere: `dev_midi_send` hands the bytes to `vmidi_port_send`, which returns -1 for a port with no backend (`midi_port.cc`: `if (!p->be || !p->out ...) return -1`). The plug-in declares `addEventInput` only (`processor.cpp`); there is no MIDI path from the companion back to the plug-in (the shared memory has a plug-in-to-companion MIDI ring only).

**What I could not check.** I could not read Ableton's article "Accessing the MIDI output of a VST plug-in" (the page was not reachable from this session), so every statement about Live below is from my own knowledge and is marked *to verify in Live*. The owner's description of the routing (MIDI From: the Verdandi track) is taken as the target.

### Can the plug-in expose a VST3 MIDI output?
Yes in the VST3 format: the plug-in adds an event output bus in `initialize()` (`addEventOutput("MIDI out", 16)`) and in `process()` writes events into `data.outputEvents->addEvent()` (note on/off with channel, pitch, velocity, sample offset). It stays an instrument (`Instrument|Synth`) on a MIDI track; adding a bus does not change the class id, the audio buses or the state. Live: *to verify* that it then offers the track as a MIDI source on other tracks (the owner's article says so for VST plug-ins; I do not know the exact Live version or whether it works for VST3 as well as VST2 on the owner's 12.4.17). The plug-in cache: Live rescans a plug-in whose file changed; the zip's install notes must say "rescan" once.
Messages that are not notes: VST3 has no event for control change, pitch bend, program change or channel pressure in the output direction except `LegacyMIDICCOutEvent`. *To verify in Live* whether Live honours it. If not, only notes (and poly pressure) would come out of the track; that is enough for sidvagn and nb voices (notes), not for CC out. A fallback that I would not build first: output parameters that Live can map.

### Latency and the path from the companion
New ring in the shared memory, companion to plug-in (the same record as the existing `cipc_midi`, a counted ring, no locks, a version bump of the protocol). The companion writes the bytes that a script sends to the "Verdandi host" device with the sample position inside the engine block; the plug-in reads the ring in `process()` and puts the events into the block. The audio already goes through a two-block prime (`latencyFrames`), so MIDI that is time-stamped to its engine block can be released with the audio of the same block: sound and MIDI line up, and Live compensates both by the reported latency. The added delay is the same one-to-two host blocks the sound has; no extra thread, no extra waiting. A MIDI event may not leave before it is due: the plug-in holds events that belong to a later block (a short queue, a limit, overflow counted).

### What scripts and mods see on the norns side
Nothing new for scripts: "Verdandi host" is already a device in `midi.vports` (it is an input today). It needs the *output* capability: the device record that norns builds for a port tells the Lua layer whether it can send; for the host port the send function writes into the new ring instead of `vmidi_port_send` finding nothing. Then `midi.connect(n)` for that vport, `m:note_on`, `note_off`, `cc`, `program_change`, `pitchbend`, `send{...}` work like for any device, and the device lists of scripts and of mods (the `nb` voices and sidvagn pick a device from `midi.vports` by name) show it with its vport slot (1 to 16). What the norns side has to do: parse the outgoing bytes (running status, note on with velocity 0 as note off, channel), keep a table of open notes per (channel, note), send note off, cc etc. Clock bytes are not sent (next point).

### Clock out and transport
Rule: **realtime bytes (clock, start, stop, continue) are never sent to the plug-in's output.** VST3 events cannot carry MIDI clock, so there is nothing that could loop back, and Live's clock stays Live's. Norns' own clock follows the host (clock source host), as today. No setting.

### Hanging notes
The plug-in is the one place that sees everything leaving, so it keeps the list of notes it has sent that are still open and sends note off for each one: when the script stops or unloads (the companion sends "all notes off" for the device when a script is cleaned up), when the instance is removed or deactivated (terminate/setActive(false)), when Live stops playback (the plug-in sees the transport go from playing to stopped in the process context), and when the companion dies or restarts. Each case gets a test with the stand-in companion.

### MIDI channels
VST3 events carry a channel, and the event output bus can have 16 channels (the bus is declared with 16). Whether Live keeps the channels apart for the receiving track (a channel selector in the "MIDI From" routing, as for hardware ports) or merges them is *to verify in Live*: the test is a small script that plays one note on channel 1 and one on channel 2 to the "Verdandi host" vport, two receiving tracks, each routed to the channel it should get. I will write that script (`plugin/tests/host_out_channels.lua`) when this is built; it is a hands-on test for the owner, I cannot run Live here.

### Risks for what exists
- Input from the host: unchanged (a separate bus direction).
- The Push gate: unchanged (it works on the input messages of the Push's own port).
- Project saving: unchanged (no new state; the output bus is not saved).
- A new bus changes the plug-in's declaration: a rescan and a test that old projects load (the existing projects have the same class id).
- A feedback loop: Live does not let a track route to itself; a script that echoes its input to the host output feeds *another* track, never its own. The only way to loop is two Verdandi tracks routed to each other, which the owner would have to do on purpose.
- The protocol version changes again (the ring); the plug-in and the companion of one zip are matched, as now.

### Test plan
1. Stand-in tests on Linux (the existing test host): a stand-in companion writes notes into the new ring; the plug-in's `process()` outputs the events with the right channel and offset; held notes are flushed on stop, on deactivate and on terminate; the ring overflows safely.
2. Plain script: a ten-line script that plays a scale on channel 1 and a second voice on channel 2 to the host vport (`m:note_on` / `m:note_off`, a metro), no sidvagn.
3. Hands-on in Live (the owner): a second MIDI track with "MIDI From: Verdandi" plays a synth; check timing against the click, channels, stop of playback (no hanging notes), removing the Verdandi track while a note is held.
4. sidvagn and an `nb` voice: choose "Verdandi host" as the output device in the mod, play a sequence, same checks.
5. Regression: the existing P2 tests (input, clock, Push) and the install/scan of the plug-in.
Effort: about three days (declaration and ring one day, the norns send path and note tracking one day, tests and the two Live checks one day). The open questions that can stop it are the two *to verify in Live* points (Live offering a VST3 plug-in as a MIDI source on 12.4.17, and control changes); I recommend a half-day spike first: a build of the plug-in that only declares the output bus and sends one note per second, to settle both questions in Live before the real work.


---

## B2 findings from the MIDI-out spikes (P2s, P2t). DIRECTION DROPPED in P2u: real MIDI ports replace it, see `design-midi-ports.md`

What the owner found with the P2s spike (Live 12.4.17, Windows 11):
- Live offers the Verdandi track as a MIDI From source for another MIDI track. The second dropdown has only Pre FX, Post FX and the plug-in itself: **no channel chooser for a track source**, so "one output bus with 16 channels, one track per channel" does not work in Live as it stands.
- Notes arrive and play an instrument. Pitch bend arrives. CC 1 did not arrive. The channel numbers in Live's monitor differ from the ones sent (notes one higher, bend one lower than sent), see `phase-p2t.md` for the analysis: our events follow the SDK, the difference is in what Live makes of them, and the cause is not proved. **[From the MIDI Monitor device: WRONG for what Live records. The recorded clip held every value that was sent (owner, P2z part D): see `plugin/docs/phase-p2z.md` Part D.]**
- The track's yellow MIDI activity light did not light (cosmetic).

Preferred direction for B2 (the owner's choice): **several virtual devices, "Verdandi host 1" .. "Verdandi host N", each tied to its own plug-in MIDI output.** A norns script picks the device in the usual SYSTEM > DEVICES > MIDI slots; each device feeds its own event output bus, and the owner makes one MIDI track per output (MIDI From = the Verdandi track, second dropdown = that output), if the second spike shows that Live lists several outputs one by one.
Fallbacks, in this order:
1. **Channel plus filter:** one output bus, every device sends on its own channel, and the receiving track filters by channel. Weak in Live (no channel chooser for a track source; a MIDI Effect rack or a channel filter device on the receiving track would have to do it) and the channel numbers did not survive in the P2s test.
2. **Real loopMIDI ports:** the script sends to a loopMIDI port the owner has made; Live reads that port as an ordinary MIDI input. Works without any plug-in output, needs loopMIDI installed and set up by the owner.

What the second spike (P2t, four outputs) must answer before B2 is designed further: whether Live lists the four outputs separately, which note reaches which track, and what happens to CC and pitch bend. If Live shows only the first bus, the direction above falls back to the channel idea or to loopMIDI.

Not built: B2. Nothing in the normal plug-in changed.


### Final findings (P2u), short
- Live 12.4.17 offers a plug-in's MIDI output as a MIDI From source on another track, with only the tap points Pre FX, Post FX and the plug-in itself, and no channel chooser.
- Notes and pitch bend arrived. CC 1 did not arrive in either spike.
- A single output kept the channels, shifted by one.
- With four declared outputs Live listed only one choice, merged all four into one stream and showed the bus number in the channel number.
- So one plug-in gives one merged MIDI stream and cannot give several selectable outputs. The "Verdandi host 1..N" idea and the channel-plus-filter idea are dropped; real MIDI output ports (loopMIDI, made by the owner) replace them. Plan: `design-midi-ports.md`.


## B2 as built (P2v): one output per instance
The owner decided: real loopMIDI ports (`design-midi-ports.md`) are parked; each plug-in instance gets ONE MIDI output. What a script or mod sends to the device "Verdandi host" leaves the plug-in as the VST3 event output of that instance ("MIDI out", one bus, 16 channels), and a Live track takes it with MIDI From = the Verdandi track and the plug-in as source. Several outputs per instance would be real ports later, if needed.
- Built: the companion-to-plug-in ring (protocol version 9), the event output bus with sample offsets, note tracking and flushes, the on/off word and switch on the "Verdandi host" row (off = sends do nothing; what Live sends in keeps working), a line in the plug-in window. Only channel messages go out: **no MIDI clock, start, stop or other real-time message, no system exclusive.** Details, tests and what could not be verified: `phase-p2v.md`.
- Not built, as in the plan above: several devices "Verdandi host 1..N", channel-plus-filter, a channel selector. The spike findings above stay true: Live merges several declared outputs into one stream, so one output per instance is what the interface gives.
- Known from the spikes and not explained: in Live 12.4.17 the channels showed one higher than sent (notes) and CC 1 did not arrive. The plug-in sends exactly what the script sends (no compensation); the option and its risks are in `phase-p2v.md`, and the CC probe zip tests the variants.

## P2w findings on the MIDI output (see `phase-p2w.md`)
- Channel drift seen in Live 12.4.17 is not made by the plug-in's code (checked in code and by test); the evidence run is the debug log `VERDANDI_MIDI_LOG=1` next to Live's monitor and the mapping probe zip.
- Legacy CC out events: only the last of several events of one controller in one block arrived in the spike; hypothesis, tested by the sweep. Until the sweep is read, controllers from scripts may be merged or lost by Live; notes and pitch bend arrive. **[From the MIDI Monitor device: WRONG for what Live records. The recorded clip held every value that was sent (owner, P2z part D): see `plugin/docs/phase-p2z.md` Part D.]**
- No yellow indicator on the Verdandi track: cause unknown; probe `map+live`; declaration unchanged.

## P2x: the owner's results of the P2w build, recorded (see `phase-p2w.md`, section "Results of the owner's tests")
- Channels are not kept by Live (notes appear on other channels and the number changes from note to note; the rule is unknown; all non-note messages were shown on channel 1). The plug-in writes the right channel index (event log). One instance = one MIDI stream. **The idea of separating sources by channel through Live is not usable.** Separate sources need separate instances or real MIDI ports (`design-midi-ports.md`, parked).
- Controllers: only the last of several events of one controller in one block arrived; one per block all arrived (assumption: one value per controller per block). Unknown: different controller numbers in one block. Option C (spreading) is proposed, not built. **[From the MIDI Monitor device: WRONG for what Live records. The recorded clip held every value that was sent (owner, P2z part D): see `plugin/docs/phase-p2z.md` Part D.]**
- No yellow indicator: probably a Live limitation (the light belongs to MIDI ports). The declaration is unchanged (D-P2W-3).
- Web sources (forum posts, not opened here) say the same: Live merges a plug-in's MIDI output to one channel and CC from VST3 is unreliable.
