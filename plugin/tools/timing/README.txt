Verdandi timing tools (phase P2z). Measurement only: nothing here changes the plug-in.

What is in the folder
  p2z_timing.py                  the analysis tool (Python 3, nothing to install besides Python itself)
  scripts/p2z_midi_echo.lua      norns test script for TEST 1 (MIDI-out loopback)
  scripts/p2z_clock_click.lua    norns test script for TEST 2 (clock path)

Python: needs Python 3.8 or newer. Check with   python --version   in a Command Prompt. If it is missing:   winget install Python.Python.3.12
(then open a NEW Command Prompt).

Commands (run them in the folder of this README):
  python p2z_timing.py grid  C:\Temp\p2z\grid.mid          writes the MIDI clip that plays exactly on the grid
  python p2z_timing.py midi  --als C:\Temp\p2z\test1.als --dump                         lists the tracks and clips found in a saved Live set
  python p2z_timing.py midi  --als C:\Temp\p2z\test1.als --src "Source" --rec "Recording"    TEST 1: offset of the recorded notes, in ms
  python p2z_timing.py audio --wav C:\Temp\p2z\test2.wav                                TEST 2: how late norns' click is against Live's click, in ms

  python p2z_timing.py notes --als C:\Temp\p2z\awake128.als --rec "Awake"                A REAL SCRIPT (awake): offset of its recorded notes from Live's sixteenth grid, in ms, with a histogram

  python p2z_timing.py cc    --als C:\Users\<you>\cc-probe\cc-probe.als --raw       (PART D) shows what the set file holds for controllers
  python p2z_timing.py cc    --als <the set> --probe                                  (PART D) every controller event, and the five cases of the P2y probe checked value by value

Put everything you record in C:\Temp\p2z (outside the repository). Delete the folder when we are done: the files are only for the measurement.
The test scripts go into norns' dust folder like any script (a folder with the same name as the .lua file, for example dust\code\p2z_midi_echo\p2z_midi_echo.lua).
