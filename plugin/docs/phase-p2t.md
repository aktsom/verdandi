# Phase P2t: findings of the MIDI-out spike, and a second spike with four outputs

## What the owner found with the P2s spike (commit 6d0fc78, Live 12.4.17, Windows 11)
1. Live offers the Verdandi track as MIDI From on another MIDI track. The second dropdown offers only "Pre FX", "Post FX" and the plug-in itself; there is no channel chooser for a track source.
2. Notes arrive and play an instrument on the receiving track. Pitch bend arrives and is audible.
3. CC 1 did not show in a MIDI Monitor in front of the instrument.
4. Channel numbers differ from the log: the log said note 60 channel 1, note 64 channel 2, CC 1 channel 1, bend channel 2; the monitor showed note 60 on channel 2, note 64 on channel 3, bend on channel 1.
5. The track's yellow MIDI activity light did not light although sound arrived (probably cosmetic).

## Part A: why (read from the code and the SDK headers; Live itself cannot be read)
**a) Channels.** There is no off-by-one in the spike code. The VST3 rule (`ivstevents.h`): `noteOn.channel`, `noteOff.channel` and `LegacyMIDICCOutEvent.channel` are channel INDEXES (0..15). The P2s spike sent notes on indexes 0 and 1, the controller on index 0 and the bend on index 1, and the log printed index + 1. So the log is the right 1-based reading of what was put in the events; the mismatch is in what Live makes of them. What the monitor showed, against the 1-based numbers sent: the notes arrived one higher (1 became 2, 2 became 3), the bend arrived one lower (2 became 1). Notes and legacy events were shifted in opposite directions, so Live seems to treat the two kinds of event differently (a note's index is not turned into a channel the same way as a legacy event's channel). One reading that fits the bend and the missing controller: Live takes the legacy event's channel as 1-BASED, so the bend on index 1 shows as channel 1 and the controller on index 0 would be channel 0, which does not exist and is dropped. That reading is NOT proved: the notes' shift is not explained by it, and I cannot see Live's code.
**b) CC 1.** The event is what the SDK describes (`kLegacyMIDICCOutEvent`, controlNumber 1, value 0..127, channel index 0). The pitch bend went through the same event kind and arrived, so "Live ignores legacy CC events altogether" does not hold for controller 129. Why controller 1 was dropped is not known. Candidates: (i) the channel reading above (index 0 read as an invalid channel); (ii) Live passes only some controller numbers; (iii) a version difference (search results, anecdotal and read from snippets only because the pages could not be fetched here: developers write that in some Live versions only notes pass from a VST3 and that in 11.3.25 and 12.0.10 CCs worked). The other method that those posts mention (a controller as an output parameter change through IMidiMapping instead of the legacy event) was not tried.
**Fix:** none made. Neither a nor b is certain, and a guess in the spike would hide the answer. Instead the second spike sends the controller and the bend on three channel indexes (0, 1, 2) in the same second, with different values on each channel, so the monitor shows which indexes Live passes and how it numbers them. With the notes of four outputs sent on index 0 as well, the owner's two tests together fix the mapping.

## Part B: second spike, four outputs
- Under `COMPANION_MIDI_SPIKE` (own zip, no -latest copy, inert unless `VERDANDI_MIDI_SPIKE=1`): four event output buses "MIDI out 1" to "MIDI out 4", 16 channels each (instead of one). Nothing of it is in the normal zip.
- Once a second each bus sends one note on channel index 0: bus 1 note 60, bus 2 note 64, bus 3 note 67, bus 4 note 72; note off after 200 ms. Bus 1 only: controller 1 (new value each second) and a pitch bend, each on channel indexes 0, 1 and 2 (the Part A probe).
- Every send is logged with bus number, channel index and channel (index + 1).
- Test host: four buses with names and 16 channels, notes on their own bus only, the probe channels, nothing without the variable (41 checks, Linux and Windows CI). The Steinberg validator passes with the four buses (47 tests passed locally; the Windows job runs it too). Whether Live loads a plug-in with four buses is what the owner's test shows; nothing is worked around.

## Design
`design-midi-devices.md` has the findings and the owner's preferred direction for B2. B2 is not built.
