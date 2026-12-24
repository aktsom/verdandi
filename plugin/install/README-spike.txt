VERDANDI COMPANION: MIDI-OUT SPIKE 2 (build @COMMIT@)

This is an EXPERIMENT, not a feature. It is the normal Verdandi Companion Test zip with two plug-in files replaced. This second spike declares FOUR MIDI outputs, "MIDI out 1" to "MIDI out 4" (16 channels each), to see whether Ableton Live lists them one by one when another MIDI track chooses this track as its MIDI From source.

Nothing is sent unless the Windows user environment variable VERDANDI_MIDI_SPIKE is 1:
  switch on (PowerShell):   [Environment]::SetEnvironmentVariable("VERDANDI_MIDI_SPIKE","1","User")
  switch off (PowerShell):  [Environment]::SetEnvironmentVariable("VERDANDI_MIDI_SPIKE",$null,"User")
Start Live again after changing it (a program reads its environment when it starts).

When it is on, once a second every output sends one note on channel 1: output 1 note 60 (C3), output 2 note 64 (E3), output 3 note 67 (G3), output 4 note 72 (C4); each note ends after 200 ms.
On output 1 only: controller 1 (a new value every second) and a pitch bend, each sent on THREE channels in the same second (1, 2 and 3), so that a MIDI Monitor shows which channel numbers Live passes on and how it numbers them.
Every event sent is in the plug-in's log (logs\companion-test.log in the Verdandi folder), with the output number and the channel.

Install: unzip, run install.cmd (the same as the normal zip; it replaces the normal plug-in files). To go back: install the normal Verdandi-Companion-Test zip again. Then make Live rescan (Settings > Plug-ins > Rescan; hold Alt while you press it for a full rescan), because the plug-in's declaration changed.
