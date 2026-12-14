Verdandi Companion Test  (build @COMMIT@)
=========================================

A VST3 instrument for Ableton Live on Windows (64 bit) with VERDANDI inside (stage P1).
When Live turns the plug-in on, it starts a companion Verdandi: a norns window of its own opens (choose and play a script there; the
scripts and engines of your standalone Verdandi are shared), its sound comes out of the plug-in's MAIN stereo output, the track's MIDI
notes and controllers play it, and it follows Live's tempo and transport. The extra outputs (six mono / three stereo) exist but are SILENT until stage P2.
The first start takes up to a minute (SuperCollider boots); the plug-in window shows "Verdandi is starting ..." and then "running".
Freeze and bounce are real-time only (the plug-in says so and outputs silence): record its output to an audio track, then freeze that.
The test tones of stage P0 are a button in the plug-in window (off by default).
Your standalone Verdandi can run at the same time. The companion owns no sound card and no ASIO; it never opens a grid or MIDI hardware.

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

NEEDS: Windows 10 or 11, 64 bit, about 400 MB free. No extra runtime and no Visual C++ package are needed.
The plug-ins start exactly one program, norns-companion.exe from  %ProgramData%\Verdandi Companion Test\runtime  (install.cmd copies it there; uninstall.cmd removes it).

THE LOG
  The plug-in writes what the host does to   %USERPROFILE%\Verdandi\logs\companion-test.log
  (the file is cut at 2 MB; the older part is kept as companion-test.log.1). Paste the relevant lines back when asked.
  The companion's own logs: %USERPROFILE%\Verdandi\companion\instance-<n>\logs\  (norns.log, sclang.log).
