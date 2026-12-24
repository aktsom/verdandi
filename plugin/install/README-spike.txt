VERDANDI COMPANION: MIDI-OUT SPIKE (build @COMMIT@)

This is an EXPERIMENT, not a feature. It is the normal Verdandi Companion Test zip with two plug-in files replaced. The plug-in now declares a MIDI output ("MIDI out", 16 channels), so that Ableton Live may offer the Verdandi track as a MIDI source for another track.

Nothing is sent unless the Windows user environment variable VERDANDI_MIDI_SPIKE is 1:
  switch on (PowerShell):   [Environment]::SetEnvironmentVariable("VERDANDI_MIDI_SPIKE","1","User")
  switch off (PowerShell):  [Environment]::SetEnvironmentVariable("VERDANDI_MIDI_SPIKE",$null,"User")
Start Live again after changing it (a program reads its environment when it starts).

When it is on, once a second the plug-in sends test MIDI: note 60 on channel 1, then note 64 on channel 2 (each note off after 200 ms), a controller 1 on channel 1 (a new value every second) and a pitch bend on channel 2. Every event sent is in the plug-in's log (logs\companion-test.log in the Verdandi folder).

Install: unzip, run install.cmd (the same as the normal zip; it replaces the normal plug-in files). To go back: install the normal Verdandi-Companion-Test zip again. Then make Live rescan (Settings > Plug-ins > Rescan; hold Alt while you press it for a full rescan), because the plug-in's declaration changed twice.
