# Plan (P2n, nothing built): one instance owns the Push

## The problem and the requirement
Every instance whose DEVICE is ABLETON PUSH 2 2 reads the same Push port directly, so one turn moves rows in all of them. Through "Verdandi host" only the track Live routes the Push to gets the messages, but Live drops a repeated identical value (a slow turn of a relative encoder is always "1"), so slow turns are lost. The owner wants the Push to control the instance on the track that is armed or selected in Live, as the standalone has one norns: smooth, nothing to click, no extra step. "Verdandi host" stays a choice; saved projects keep what they saved.

## The idea (hybrid) and the verdict
Live's routing decides WHO owns the Push; the direct port gives the smooth values to that owner only. **It works**, with one honest limit (below: what cannot be done). In short:
- Every instance reads the direct port as now, but a gate in front of the MIDI MAP lets the Push's messages through **only in the owner**.
- The owner is the instance whose "Verdandi host" feed last received a message that looks like the Push's (a "claim"). Live only sends the Push to the routed track(s), so a claim means "Live routes the Push here". Arming another track and touching the Push moves the ownership.

## What an instance can know, and how it is shared
- Each instance knows: its own host feed (what Live gives its track), the direct port (every message, in every instance, at once, with the system's time), its own number.
- Plug-in side (inside Live, where the instances live in one process): a small process-wide object `PushOwner` (a static table; all instances of the same DLL share it) with: the owner's instance id and the time of the last claim. No file, no window, no IPC between companions. If a host runs instances in separate processes (a sandboxed plug-in mode), the same table goes into a named shared memory block (Windows file mapping), same logic.
- Plug-in to its own companion: one flag in the existing shared memory (`push_owner` 0/1, plus a counter), written by the plug-in, read by the companion's MIDI MAP (Lua gets it through one small `_norns` function, like the other host flags). The companion drops direct-port messages **of the Push device** while the flag is 0. Other ports are not gated.
- What counts as "looks like the Push's": the host feed has no source name, so a claim is a message whose kind and number are the ones the MIDI MAP of this instance maps for the Push (the preset's encoders, buttons, pads) or a note on/off of the Push's touch strip/encoder touch/pads. Notes are the best claims: Live **always** passes a note on/off (no de-duplication), and the Push sends a note when an encoder is TOUCHED, before it turns. So the claim is made by the touch, before the first turn message.

## Speed of the handover and what the owner feels
The claim arrives with the host's block (about 3 to 45 ms at the owner's buffer sizes; the 3 ms pace of P2i adds a little). The first message after arming another track is the touch of an encoder or a pad (a note): ownership moves with it, and the turn that follows (50 ms and more later) already goes to the new owner by the direct port: smooth from the first step. The old owner stops reacting from the claim on. What the owner may feel: a message that arrives in the few milliseconds between the touch and the claim reaching the gate would still act in the old instance (one stray step); in practice the touch precedes the first turn by much more than a block. A pad or button pressed in the very first moment is applied in the new owner from the host feed (it carries the claim itself), so it is not lost.

## A repeated value dropped by Live right after a handover
Live passes a value to an instance's hidden parameter only when it differs from the last one that instance got, so a slow-turn "1" after "1" is dropped in the host feed. That is why the host feed cannot carry smooth turns, and why the claim must not depend on it: the claim comes from notes (touch, pads, buttons), which are never de-duplicated. If a turn comes with no touch note first (a controller without touch), the claim waits for the first message that Live does pass (a different value, a note); until then the previous owner keeps the Push. Rule: ownership is only taken, never lost by silence (the owner keeps it when nothing is armed). The smooth values always come by the direct port, which sees every message.

## Several instances armed, none armed, Monitor modes
- **Several armed** (Live sends the Push to all of them): all claim at the same moment. Tie rule: the claims of one message (same kind, number, value within 50 ms) are grouped, the lowest instance number wins, and it keeps the ownership until a different instance claims **alone**. So two armed tracks give one stable owner (the first), not a flapping Push. The other armed instances still receive the Push through the host feed (they are not blocked there).
- **None armed:** no host feed message, so no new claim: the last owner keeps the Push (like the standalone, which always has one norns). If Live has never routed the Push, no instance is owner: until the first claim every instance with DEVICE = the Push port acts as today (no regression for the owner's first use), then the gate starts.
- **Monitor Auto:** the track gets MIDI only while armed: ownership follows the arm. **Monitor In:** the track gets MIDI whether armed or not (the owner's wording: "selected"): ownership follows the track that is routed and touched. **Monitor Off:** Live does not pass the input to the instrument: that track never claims; if the owner wants that track to own the Push it must be In or Auto and armed (a limit of what Live sends).
- The Push's own routing must stay: "MIDI From" = Ableton Push 2 (User Port), and "Track" ON for the Push port in Live's MIDI settings (as the owner has now).

## Groups and instrument racks
A track inside a group or a rack chain only gets MIDI when Live routes it there: a plug-in inside an instrument rack chain gets the notes of the selected chain only; a plug-in on a track inside a group gets MIDI from the group only if its own track is armed (the group track itself passes nothing to its members). So: ownership follows what Live sends. What can go wrong: (1) a chain that is not selected never claims, so an instance in an unselected chain cannot take the Push; (2) a MIDI effect before the plug-in that changes or filters the messages (the claim is a different message than the map expects: the claim test then fails and the old owner keeps it); (3) a plug-in on a return or master (no MIDI): never claims.

## What cannot be done
- The plug-in cannot ask Live which track is armed or selected (the VST3 API has no such call). Ownership is inferred from the MIDI that Live routes, so a track that is armed but gets no Push message yet (nothing touched) is not the owner until the Push is touched.
- A message that Live does not pass (Monitor Off, dropped repeat, an unselected chain) is no claim.
- The stray step above (a message in the few ms before the claim) cannot be removed completely without delaying every direct message by a block; a delay of one block would cost smoothness, so I would not add it (a switch for it could be added if the owner sees strays).

## Other ways, if this one does not work
1. **Host feed only** (what exists): correct ownership by Live, but slow turns are lost (dedup). Could be improved only if Live passed repeats, which it does not.
2. **Direct port with a manual owner** (a button or a key to hand over): simple and exact, but the owner said no extra steps. As a later aid: a Push button that moves the ownership (later list: "Push 2 instance switching with a button").
3. **Owner = the instance whose plug-in window was last focused/shown:** the VST3 view gets focus events only when its window is open; fragile, rejected.
4. **A second MIDI port per instance** (loopMIDI): Live routes by the virtual port; heavy for the owner to set up, rejected.

## How to test
Automatic (CI, before the owner sees it):
- `PushOwner` as pure logic (like `dirty_track.h`): scenarios as a table of timed events, each instance fed (direct, host) messages: a handover by touch note; a repeated value dropped in the host feed (no claim, no loss: the old owner keeps it, and the new owner gets the direct messages after the next passed message); two armed instances (lowest number wins, no flapping); none armed (keeps the owner; before any claim all instances act); Monitor Off (no claim); a pad pressed in the first moment (applied once, in the new owner); the old owner drops messages from the claim on; bursts and slow turns (single messages 200 ms apart) all reach the owner exactly once and the others never.
- The existing `test_host` gets two instances with the stand-in companion: a host MIDI note into instance B moves the flag from A to B (read from the shared memory), and a direct-port message at the stub reaches only the owner.
By hand (the owner, Windows, Live, a real Push): two or three instances, DEVICE = the Push port in all; (1) arm track 1, touch an encoder, turn slowly: only instance 1 moves one row per click; (2) arm track 2, touch, turn: only instance 2, no stray step in 1; (3) two tracks armed: one owner, stable; (4) none armed: the last owner keeps it; (5) Monitor In/Auto/Off; (6) an instance in a rack chain and in a group; (7) save, reopen: DEVICE is as saved, ownership starts from the first touch.

## Cost and what I would build after a yes
About: the `PushOwner` table and claim rule (plug-in), one flag in the shared memory and one `_norns` function, the gate in the MIDI MAP layer for the Push device (companion), the tests above, a log line per handover (`Push owner: instance 2 (touch note 3)`), and one line on the status window. The standalone, macOS and every other port stay untouched; the gate is on only in the plug-in and only for a device chosen as the Push port.
Decision needed from the owner: yes or no to this plan (D-P2N-1 in `DECISIONS.md`).
