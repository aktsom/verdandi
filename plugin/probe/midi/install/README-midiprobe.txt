Verdandi MIDI Probe  (build @COMMIT@)
=====================================
A TEST plug-in, not Verdandi. It makes no sound and talks to nothing. It exists to answer one question:
does Ableton Live list several MIDI outputs of ONE plug-in (VST3 event output buses) as separate choices in the second "MIDI From" chooser?

Install: unzip the whole zip, double-click install.cmd (Windows asks once for administrator rights), close Live, start it, rescan.
Remove:  uninstall.cmd. It removes only the three folders listed in %ProgramData%\Verdandi MIDI Probe\installed.txt.

Three plug-ins are installed (instruments, category Instrument|Synth, with one MIDI input like the Verdandi plug-in; Live refuses an instrument without it). They differ only in how the 16 MIDI outputs are declared:
  A  "Verdandi MIDI Probe A 16 buses"          16 outputs, all on by default.
  B  "Verdandi MIDI Probe B 1 main plus 15 off" 1 main output on, 15 more outputs of the same kind that are OFF by default.
  C  "Verdandi MIDI Probe C 15 aux"            1 main output on, 15 more declared as auxiliary (on by default).
Output n is named "MIDI ch n". Once a second each ACTIVE output plays one short note: output n plays pitch 48 + 3 x (n - 1)
(output 1 = 48 = C1 in Live, output 2 = 51, ... output 16 = 93), on MIDI channel n. The 16 notes are spread over the second, 62.5 ms apart.
The plug-in window lists what was declared (names, types, default on/off) and what the host activated, and counts the notes sent per output.
The log is %USERPROFILE%\Verdandi\logs\probe-midi.log (the one before is kept as .previous).
Do not use Live's MIDI Monitor to judge: listen, or record a clip and read the notes.
