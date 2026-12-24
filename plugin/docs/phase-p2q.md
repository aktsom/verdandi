# P2q: a higher instance must not take the Push with a touch note from a lower active one (Part A, built) and two plans (Part B, plan only)

Part B is in `docs/design-midi-devices.md` (on/off per MIDI device; "Verdandi host" as a MIDI output to Live). Nothing of it is built.

## Part A. What the owner found (P2p build a6ad22c)
Tracks 1 and 2 armed (both DEVICE = ABLETON PUSH 2 2, MIDI From = Ableton Push 2 (Port 2), Monitor Auto), instance 1 active. One touch note:
```
03:04:10.234 [#2] Push active instance: 2 (touch note 0) [was instance 1; 21.2 ms ...]
03:04:11.094 [#1] Push active instance: 1 (touch note 0) [was instance 2; 21.2 ms ...]
```
Instance 2 had the Push for about 0.9 s until the next touch note gave it back to instance 1. With track 1 disarmed the switch worked (03:07:24).

## Why: what I found, and what I did not find
- **Not the cause:** an active instance does not ignore touch notes. Its own note-on/note-off events are claims like any other (`processor.cpp`: every note on/off goes to `pushActive().claim`; for the active instance this is the lock-free fast path that remembers the message and the time). So instance 1 *did* count its own touch notes, and the rule that a note of a higher instance that is the *same message* the active lower one just got is a tie (A stays) was in place.
- **What the log proves:** instance 2's claim was decided in favour of instance 2 after the 20 ms confirm time (21.2 ms), and instance 1's claim of that note did **not** reach PushActive inside the 20 ms confirm time, nor before instance 2's claim (that would have been a tie), nor within the 50 ms in which a late claim of the same message takes the Push back at once. Then, 0.86 s later, a touch note (probably the release) came in and instance 1 claimed it first or together with 2 and won.
- **So, two possible reasons, and the log of the P2p build cannot tell which:** (1) instance 1 was not handed that touch note at all (Live delivered the note-on to one track only, or the note-on only reached track 2's plug-in); (2) Live handed it to instance 1's plug-in more than about 50 ms later than to instance 2's (a different audio callback; Live runs the tracks on several threads, and a track with a plug-in that reports latency can be fed later). The P2p rules cannot distinguish them; both end with the higher instance holding the Push.
- **What this build does about it:** the cause is measured now (below) and the rules are made safe for both: the note rule follows the controller rule, and a longer wait where the two instances are known to be armed together.

## Part A. What changed (`plugin/src/push_active.h`)
1. **Busy for notes too.** A higher-numbered instance's claim, of any kind (touch note, pad, controller), cannot take the Push from a lower active instance that has claimed in the last 150 ms (it is "still receiving claims"). The hold-off of 300 ms after a handover stays for controller messages only.
2. **Co-armed memory (2 s).** When two instances are seen getting the same message (a tie, or a lower instance getting the message the higher active one just got, or a late claim of the lower one), the pair is remembered for 2 s. During that time a higher instance that claims against the lower active one waits **60 ms** (instead of 20 ms) before it may take the Push. A take that happens with no claim of the lower one in the whole wait forgets the pair (it was not armed). A lower instance may still take the Push from a higher one at any time (20 ms confirm).
3. **Debug lines in the log** (the owner asked for the timestamps of both instances' claims):
   - at the handover: `Push active instance: 2 (touch note 0)   [was instance 1; 21.2 ms from the first message to the switch; instance 1 had claimed nothing in that time, its claim before was 840 ms earlier]` (or `; both were armed a moment ago: waited longer`);
   - in the log of instance 2: `debug: instance 2 took the Push from instance 1: instance 1 had claimed nothing in the 21.2 ms after instance 2's first message (its last claim before was 840 ms earlier)`;
   - in the log of instance 1, when its own claim comes after that (within 2 s): `debug: this instance's claim (note on 0) came 63.0 ms after instance 2's first message and 41.8 ms after instance 2 got the Push`.
   A line "claim came N ms after" means reason (2) above; no such line within 2 s means reason (1). The owner can send these lines back after one more try.

## What it costs, and one thing that cannot be had
- The switch to a track whose lower neighbour is disarmed stays at the confirm time, **about 21 ms** (regression test), except when both tracks were armed together within the last 2 s: then the first touch takes **about 60 ms**; it is back to 21 ms after 2 s without a tie.
- The owner asked for "at most one handover" when one touch note reaches both instances 0 to 30 ms apart. It holds for every case **except one**: lower instance active, the higher instance's note arrives first and the lower one's arrives **20 or 30 ms later** (the first time for that pair). The wait is 20 ms, so instance 2 takes the Push, and instance 1's late claim (the same message) takes it back at once: two handovers, the right owner at the end, one short flip. Making that one case a single handover needs a wait of more than 30 ms for every first takeover, i.e. a slower switch for everybody. I kept the 21 ms. After the first time the pair is remembered and the repeat of the same touch costs no handover at all (tested). If the owner prefers a longer wait for a higher instance (for example 35 ms), it is one constant (`kConfirmMinUs` for the higher-over-lower case); tell me.

## Tests (`plugin/tests/push_active_test.cc`, run on every CI build)
- 5 offsets (0, 5, 10, 20, 30 ms) x both orders x the lower or the higher number active before: the lower number ends with the Push; at most one handover (two only in the case above); the same touch again changes nothing.
- Regression: lower instance disarmed, a touch note of instance 2 takes the Push in 20 to 26 ms; a lower instance takes it from a higher one at any time.
- Within 2 s of two armed tracks the first touch of the higher one waits 60 ms; after 3 s it takes the normal 21 ms.
- The debug lines exist and say that instance 1 claimed nothing, and when its late claim came.
- Older cases (fast turns, 400 random turns, touch note, none armed, Monitor Off, ...) pass. Two old tests had to wait longer between two touches of different tracks (a touch of another track within 150 ms of the last claim of the active one is, by the new rule, not a switch).
- `test_host`: the P2o two-instance part waits 500 ms between its two touches.

## Not proved
Live and a real Push: why the instance 1 claim was missing (reason 1 or 2), whether the debug lines show reason 2, and the feel of the 60 ms in the first touch after both were armed.
