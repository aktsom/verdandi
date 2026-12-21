# P2o: one active instance for the Push (built), tests, and what the owner found

Owner's yes to D-P2N-1 with changes. Built as `docs/plan-push-owner.md` said, with these changes: the name is **active instance** (not "owner") everywhere; no new menu row or setting; the claim signal must come from the Push's port route.

## What the owner found by hand (Windows, Live 12.4.17, before this phase)
- MIDI From = "From Push" delivers **nothing** to the plug-in while the Push is in user mode: with DEVICE on Verdandi host the status window's "note on" and "controllers" counters stayed at 0 when encoders were touched and turned, and norns did not move.
- MIDI From = "Ableton Push 2 (Port 2)" **does** deliver: the counters rose when encoders were touched and turned.
So the claim signal can only come from the route of the Push's own port; "From Push" tracks never claim. The owner uses "From Push" on his other (non-Verdandi) tracks and the Push's port on Verdandi tracks: nothing here changes either.

## The rule (one line)
The Push controls the Verdandi track that is armed (or on Monitor In) and that the owner touched the Push for. Smooth turning values come from the direct port (DEVICE = ABLETON PUSH 2 2, still the default of a new instance); Live's route only decides which instance is active. "Verdandi host" stays as it is (clock, other controllers, fallback).

## How it works
- `plugin/src/push_active.h` (pure logic, one table per process: all instances in Live share it): who is active. A **claim** is a note on/off or a controller (0..127) that Live handed to an instance (the host feed). Notes are never dropped by Live, and the Push sends a note when an encoder is touched, before it turns, so the claim usually comes before the first turn.
- Which instances take part: only those whose companion says "I have a Push port open for reading" (`comp_push_reader` in the shared memory = a real port with "push" in its name is open). An instance on "Verdandi host" or another port never claims and is never held.
- **The gating rule, exactly:** before the first confirmed claim nobody is active and nobody is held (everything as in P2m). A claim of an instance that reads a Push port makes it the active instance after a confirm time; from then on the other instances that read a Push port are held. A single instance can never be held (it is the active one, or nobody is). Gating ends (everybody reads again) when the active instance is closed or stops reading a Push port (DEVICE changed). The active instance keeps the Push until another instance claims (nothing armed: nobody claims, nothing changes).
- **Confirm time:** a claim of an instance that is not the active one takes effect after 20 ms (or twice the host block when that is longer, at most 120 ms). In that time the other armed tracks claim the same message (Live hands it to all of them within one cycle); the lowest instance number wins, and the active one stays if it is the lowest. So two armed tracks give one stable active instance (the lowest) and no flapping. A tie that arrives late (a lower instance claims the same message within 50 ms after the switch) takes over at once.
- **The gate** sits in the companion's MIDI port (`midi_port.cc`, `vmidi_port_set_gate`), only for a real port with "push" in its name and only in the plug-in's companion. The plug-in writes one flag per instance (`plug_push_pass`) into the shared memory. While the flag is 0, what the Push sends is **held for 80 ms**; if the flag turns 1 in that time, the held messages are given to norns in order (a pad pressed in the very moment of the handover is not lost), else they are dropped. The MIDI clock is not gated. The Lua code is untouched.
- Handover time (stand-in tests, Linux, virtual and real clocks): **21 to 22 ms** from the first claiming message reaching the plug-in to the flag of both instances (20 ms confirm plus one 3 ms host block). The host's own delay of the MIDI to the plug-in comes before that (one host block, 3 to 45 ms) and cannot be measured here; the Push's first turn after a touch comes later than that, and the held-message replay covers a message that comes earlier. No click, no window change: only the flag. Not measured: a real Live, a real Push.
- The log has one line per handover, in the instance that became active: `Push active instance: 2 (touch note 3)   [was instance 1; 22.0 ms from the first message to the switch]`. The status window has one line: `Push: THIS is the active instance (taken 12 s ago)   given on N, dropped M` / `Push: instance 2 is the active instance; this one waits (arm this track and touch the Push once)` / `Push: no active instance yet, ...` / `Push: this instance reads no Push port`.

## Cases (what the owner asked for)
- **Repeated value dropped by Live after a handover:** the claim does not depend on turn messages (notes and any controller Live passes claim); ownership is only taken, never lost by silence. The smooth values come by the direct port, which sees every message.
- **Several armed:** lowest instance number wins and keeps the Push until another instance claims alone. **None armed:** the last active instance keeps it.
- **Monitor Auto / In / Off:** Auto: Live sends the Push to the armed track only; In: to the routed track armed or not; Off: nothing reaches the plug-in, that track never claims.
- **Groups / instrument racks:** the plug-in only claims what Live hands to it; an unselected rack chain or a track that Live does not feed never claims; a MIDI effect in front that changes the notes still claims (any note or controller claims; there is no match against the MIDI map).
- **Cannot be done:** the plug-in cannot ask Live which track is armed or selected (VST3 has no such call); a track that is armed but gets no Push message yet (nothing touched) is not active until the Push is touched. A message in the few ms before the switch can still reach the old instance once (a touch note in the old instance: its arc trail may start there; not tested with real hardware). If the host runs instances in separate programs (Live does not), the instances do not see each other: no gating (as in P2m). The one-claim-confirm time (20 ms) is the price of a stable choice with two armed tracks.
- **Not built (asked: ask first):** no setting. Ideas that would need one: a switch for the hold time, a switch to turn the whole thing off. I did not add them.

## Tests
- `plugin/tests/push_active_test.cc` (logic with a virtual clock): no claim (all read), one instance, handover by touch note, dropped repeat (silence never takes the Push), two armed in both orders (one handover only), a late tie, none armed, a track that does not read the Push port (Monitor Off / host), the active instance goes away or stops reading, a new instance while one is active.
- `plugin/tests/midi_push_gate_test.cc` (three real ports with a fake backend and the real logic, real clock): slow turns 200 ms apart reach only the active instance, each exactly once; a burst of 200 messages once, in order; a pad in the first moment of a handover reaches the new active instance once; a stale message (older than 80 ms) is not replayed; no active instance: every instance reads.
- `plugin/tests/test_host.cpp` (two plug-in instances with the stand-in companion): both may read before a claim; a note for the first instance: it keeps the Push, the second is held; a note for the second moves the Push; silence changes nothing; closing the active instance frees the other. Prints the handover time.
- The shared memory has a new version (8): plug-in and companion are built together.

## By hand (the owner, Windows, Live, a real Push)
See the report ("FOR THE OWNER"). Not proved here: a real Live, a real Push, real WinMM ports, the Windows UI, the feel.

## Findings recorded
- "From Push" delivers nothing to the plug-in in the Push's user mode; "Ableton Push 2 (Port 2)" delivers (counters rise).
