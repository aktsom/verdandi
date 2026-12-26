VERDANDI COMPANION: MIDI-OUT PROBE (build @COMMIT@)

This is an EXPERIMENT, not a feature. It is the normal Verdandi Companion Test zip (with the MIDI out of the plug-in) with two plug-in files replaced by a build that can also send a fixed sweep of test events. The sweep shows which MIDI events Ableton Live accepts from a plug-in's MIDI output, and on which channel it shows them. Nothing is guessed: you read the monitor, we compare it with the plug-in's log.

Nothing extra is sent unless the Windows user environment variable VERDANDI_MIDI_SPIKE is set:
  map        the sweep below
  map+live   the same sweep, every event also flagged "played live" (kIsLive): to see if Live then lights the yellow MIDI indicator
  ccblock    NEW (P2y): controllers that share a block, five cases (see "THE CONTROLLER PROBE" below)
  cc / cc+data   the older controller probe (P2v): controller 1 in the variants a (channel index 0..2, values 16..18), b (1..3, values 49..51), and with cc+data the raw bytes B0 01 50 / B1 01 51 as a data event
switch on (PowerShell):   [Environment]::SetEnvironmentVariable("VERDANDI_MIDI_SPIKE","map","User")
switch off (PowerShell):  [Environment]::SetEnvironmentVariable("VERDANDI_MIDI_SPIKE",$null,"User")
Start Live again after changing it (a program reads its environment when it starts).

THE SWEEP (map): one cycle of 16 seconds, repeated for as long as the plug-in plays. A "channel index" is 0..15 (= channel 1..16 in the VST3 rule, the number Live should show as 1..16).
   at 1 s     controller 1 on channel index 0, 1, 2 ... 15, value = index + 1, one event every 100 ms
   at 3 s     controller 1 on all 16 channel indexes in ONE block, values 33 ... 48 (tests: are several events of one controller in one block merged?)
   at 4 s     controllers 7, 64 and 74 on the channel indexes 0, 1, 2, 3, 8, 15, values 100+i, 40+i, 20+i (i = channel index)
   at 6.5 s   note on, note 36 + channel index, on all 16 channel indexes, one every 150 ms, 100 ms long. Velocity = 60 + the round number
   at 9.3 s   the same notes again, each with its own note id (the first set has no note id)
   at 12.1 s  pitch bend (up, then back to the middle) on the indexes 0, 1, 2, 3, 8, 15; at 12.7 s channel pressure; at 13.3 s polyphonic pressure on note 60; at 13.9 s program change (it can change the sound of an instrument on the receiving track: use a track whose instrument you do not mind)
Every event is in the plug-in's log (the Verdandi folder, logs\companion-test.log), one line each: "SPIKE map round R: ..., channel index N (= channel N+1), ... value V".

THE CONTROLLER PROBE (ccblock): one round of 12 seconds, repeated. Each case is a second or two after the one before it, so you can freeze the MIDI Monitor on each. All on the plug-in's MIDI out.
   at 1 s   case 1: four DIFFERENT controllers 1, 2, 3 and 74 on channel index 0 in the SAME block. Values 11, 22, 33, 44 (value = which controller: 1 > 11, 2 > 22, 3 > 33, 74 > 44)
   at 3 s   case 2: controller 1 on all 16 channel indexes in the SAME block. Value = channel index + 1
   at 5 s   case 3: controller 1 on channel index 0, FIVE values (51, 52, 53, 54, 55) in the SAME block
   at 7 s   case 4: controller 1 on channel index 0, ONE value per block, five blocks in a row (61, 62, 63, 64, 65)
   at 9 s   case 5: controller 1 value 71 AND a note on (note 60) in the SAME block on channel index 0; the note off comes in the next block
Every send is in the log (logs\companion-test.log): "SPIKE ccblock round R case C step S: controller N value V, channel index I ...". Compare the monitor with the log, case by case.

HOW TO USE IT
 1. Install this zip (install.cmd), set the variable, start Live.
 2. Track A: the Verdandi Companion plug-in. Track B: a MIDI track, MIDI From = track A, the plug-in as the second box (not Pre FX / Post FX), Monitor = In. Put Live's "MIDI Monitor" device (Max for Live, if you have it) on track B, or any device that shows incoming notes and controllers.
 3. Press play / let the plug-in run for at least TWO full rounds (35 seconds). Do not use a script.
 4. Write down, for each kind of event, which arrive and on which channel Live shows them (in order, the oldest row first). Compare with the log lines (copy the "SPIKE map" lines into a text file).

Install: unzip, run install.cmd (the same as the normal zip; it replaces the normal plug-in files). To go back: remove the environment variable, install the normal Verdandi-Companion-Test zip again, rescan in Live (Settings > Plug-ins > Rescan; Alt held = full rescan). The log of the normal build then has no "SPIKE" line and the line "MIDI-out probe build" is gone.
The Sidechain input (P2y) is in this zip too (it is the normal build plus the probe); it is not used.
