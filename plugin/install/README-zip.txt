Verdandi Companion Test  (build @COMMIT@)
=========================================

A TEST plug-in for Ableton Live on Windows (VST3, 64 bit). It makes only steady test tones and shows what the host tells it.
There is no Verdandi inside yet. It answers questions about Ableton: outputs, tempo, transport, MIDI, saving, freezing.

Two plug-ins are in this zip (use whichever you want, both can be installed together):
  Verdandi Companion Test 6 mono     a stereo main output + SIX mono extra outputs
  Verdandi Companion Test 3 stereo   a stereo main output + THREE stereo extra outputs
Each output has its own pitch. Level is low (-24 dB, the Gain knob changes it).

INSTALL (default, for all users)
  1. Unzip the whole zip to a folder (not inside the zip).
  2. Double-click install.cmd.
     It copies the two folders into  C:\Program Files\Common Files\VST3
     That folder is protected by Windows, so install.cmd asks for ADMINISTRATOR rights (Windows shows a question; say Yes).
  3. Start Ableton Live. If the plug-ins are not found: Preferences - Plug-ins - Rescan.

INSTALL IN A FOLDER OF YOUR OWN (no administrator rights)
  Open a command prompt in the unzipped folder and run:   install.cmd "D:\MyPlugins\VST3"
  In Ableton Live: Preferences - Plug-ins - switch on "Use VST3 Plug-In Custom Folder", choose that folder, Rescan.

UNINSTALL
  Double-click uninstall.cmd. It removes exactly what install.cmd copied (the list is in
  %ProgramData%\Verdandi Companion Test\installed.txt) and that list. Nothing else is touched.
  Close Ableton first.

NEEDS: Windows 10 or 11, 64 bit. No extra runtime and no Visual C++ package are needed. The plug-ins start no other program.

THE LOG
  The plug-in writes what the host does to   %USERPROFILE%\Verdandi\logs\companion-test.log
  (the file is cut at 2 MB; the older part is kept as companion-test.log.1). Paste the relevant lines back when asked.
