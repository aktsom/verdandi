# Plug-in project status

Branch `plugin` (from the tag `safe-before-plugin`). Separate from the standalone.

## Done
- Sources of the tone-only plug-in (two variants), editor window, log, state: `plugin/src`.
- Test host, validator on both variants, Linux build: all pass locally (384 and 368 checks; 0 allocations in process()).
- install.cmd / uninstall.cmd, README of the zip, CI scripts, workflow `plugin-p0.yml`.

## Done on the CI (run on windows-2022, all green)
- Build with MSVC 19.44 (VS 2022), Release, static C runtime: the DLLs import only KERNEL32, USER32, GDI32, ole32 (no extra runtime).
- Steinberg validator: 47 passed, 0 failed, for both variants (Linux build and the packaged Windows plug-ins).
- Test host on the packaged plug-ins: 393 / 377 checks, window text read from the real Win32 window; install.cmd / uninstall.cmd tested (shared folder and own folder, unrelated files untouched).
- Published to the release `plugin-test-latest` (zip with the commit in its name). `windows-latest` and the Linux package were not touched.

## Not testable here (needs Ableton Live on Windows, see the report "FOR THE OWNER")
Outputs in "Audio From", tempo/transport values, MIDI delivery, saving and reopening a set, two instances in Live, record and freeze behaviour, the look of the window in Live.

## Next
Stage P1 (after the owner's results): start Verdandi in companion mode and pass audio.
