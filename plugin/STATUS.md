# Plug-in project status

Branch `plugin` (from the tag `safe-before-plugin`). Separate from the standalone.

## Done
- Sources of the tone-only plug-in (two variants), editor window, log, state: `plugin/src`.
- Test host, validator on both variants, Linux build: all pass locally (384 and 368 checks; 0 allocations in process()).
- install.cmd / uninstall.cmd, README of the zip, CI scripts, workflow `plugin-p0.yml`.

## In progress
- First CI run on the Windows runner (windows-2022): build, validator, test host, static runtime, install test, zip, release `plugin-test-latest`.

## Not testable here (needs Ableton Live on Windows, see the report "FOR THE OWNER")
Outputs in "Audio From", tempo/transport values, MIDI delivery, saving and reopening a set, two instances in Live, record and freeze behaviour, the look of the window in Live.

## Next
Stage P1 (after the owner's results): start Verdandi in companion mode and pass audio.
