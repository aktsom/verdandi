VERDANDI COMPANION: MIDI-OUT CC PROBE (build @COMMIT@)

This is an EXPERIMENT, not a feature. It is the normal Verdandi Companion Test zip (with the MIDI out of the plug-in, P2v) with two plug-in files replaced by a build that can also send test controllers. It tests which way of sending controller 1 gets through Ableton Live.

Nothing extra is sent unless the Windows user environment variable VERDANDI_MIDI_SPIKE is cc (or cc+data):
  switch on (PowerShell):   [Environment]::SetEnvironmentVariable("VERDANDI_MIDI_SPIKE","cc","User")
  the same plus variant d:  [Environment]::SetEnvironmentVariable("VERDANDI_MIDI_SPIKE","cc+data","User")
  switch off (PowerShell):  [Environment]::SetEnvironmentVariable("VERDANDI_MIDI_SPIKE",$null,"User")
Start Live again after changing it (a program reads its environment when it starts).

Once a second, on the one MIDI output, the plug-in sends controller 1 in these variants (each has its own values so you can tell them apart in a MIDI monitor):
  a   controller 1 as a legacy CC event on channel INDEX 0, 1 and 2 (= channels 1, 2, 3 as the VST3 rule counts)  values 16, 17, 18
  b   the same on channel INDEX 1, 2 and 3 (= channels 2, 3, 4)                                                values 49, 50, 51
  d   (only with cc+data) the three bytes B0 01 50 and B1 01 51 as a VST3 data event. That is OUTSIDE the VST3 specification (data events are for system exclusive): an experiment to see if Live passes it.
  c   a controller through the parameter route is NOT possible for a plug-in output (the parameter route maps incoming MIDI to parameters, and output parameters are automation, not MIDI): nothing is sent for it.
Every event sent is in the plug-in's log (logs\companion-test.log in the Verdandi folder): the variant letter, the channel index as sent, the value.

Install: unzip, run install.cmd (the same as the normal zip; it replaces the normal plug-in files). To go back: install the normal Verdandi-Companion-Test zip again and remove the environment variable. Then make Live rescan (Settings > Plug-ins > Rescan; hold Alt while you press it for a full rescan).
