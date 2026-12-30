# Probe plug-in changes

## Round 2 (owner's first test: touching slot 077 adds "Slot 077" to the device and the automation chooser)
- Buttons: "Touch next slot", "Touch previous slot" (20 steps, about 1 s each; ignored while one is moving), "Name next 16 slots (A)" (one announce at the end), "Rename already-touched slots" (" v2", " v3"; touched = touched since this instance was created, not saved).
- Fixed names list: 48 entries (short, long about 30 characters, with slash and colon), then "norns param nnn".
- Status text: last touched slot, its current name and value; the log has one line per rename.
- Unchanged: the old buttons, the units variant, install/uninstall, class ids, the state format.
