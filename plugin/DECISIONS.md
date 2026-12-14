# Decisions of the plug-in project

## D-P0-1 Static C runtime (decided here, reversible)
`/MT` so the owner's PC needs nothing installed. Cost: a larger DLL (a few hundred KB) and a runtime of its own inside each plug-in
(no sharing of heap between plug-ins: not needed, nothing crosses the DLL boundary).

## D-P0-2 One release `plugin-test-latest`, tag on the starting commit
GitHub does not let the workflow token create a tag at a commit that changes a workflow file. The release is created with its tag on
the commit the project started from (`safe-before-plugin`); the build commit is in the file names. The tag is moved to the build commit
when GitHub allows it.

## D-P0-3 Aux buses inactive by default
Recommended by Steinberg and what most multi-out instruments do. If Live does not show the outputs, the owner reports it and the
default is changed (`COMPANION_AUX_DEFAULT_ACTIVE`, one line).

## Open for the next stage (owner to decide after the Ableton tests)
- How the plug-in will find and start Verdandi in companion mode (installed path, one instance at a time).
- How audio crosses between the two programs (shared memory ring versus UDP/loopback, latency and what Live's Freeze does with it).
