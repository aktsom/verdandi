Verdandi Probe Params  (build @COMMIT@)
=======================================
A TEST plug-in, not Verdandi. It has no sound of its own (the audio passes through) and talks to nothing. It exists to answer one question:
what do Ableton Live and Push 2 (regular device mode) do when a plug-in gives its host parameters new names while it runs?

Install: unzip the whole zip, double-click install.cmd (Windows asks once for administrator rights), close Live, start it, rescan.
Remove:  uninstall.cmd. It removes only the two folders listed in %ProgramData%\Verdandi Probe Params\installed.txt.

Two plug-ins are installed, "Verdandi Probe Params" (a flat list of 128 parameters) and "Verdandi Probe Params Units" (the same 128, in 8 groups of 16:
Group A .. Group H). Use the flat one for the test; use the Units one only for step 9.

The window has seven buttons and a status text. Names given by "Name next slot" come from a fixed list of norns-style names (reverb level, LEVELS output,
tape speed, delay feedback, filter cutoff, ...), one per press, in this order.
  A  titles flag          tells the host "the titles changed" once.
  B  titles flag + again  the same, and again after 0.3 s and 1 s.
  C  reload flag          tells the host "reload the plug-in" (riskier: Live may re-create the device; use it last).
Round 2 buttons: "Touch next slot" / "Touch previous slot" (slot 1, 2, 3 ... 128, wrapping; the status text shows the slot, its name and value),
"Name next 16 slots in one go" (method A, one announce at the end; includes long names and names with a slash or colon),
"Rename already-touched slots" (appends " v2", " v3" ... to every slot touched in this session and announces once). "Touch slot 077" is still there.
The log is %USERPROFILE%\Verdandi\logs\probe-params.log (the one before is kept as .previous). It says what was sent, what the host answered, and whether
the host read the parameter list again after an announce.

The test list is in the report you were sent with this zip (about ten minutes, one step at a time).
