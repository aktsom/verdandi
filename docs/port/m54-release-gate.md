# M54 (CI only): windows-latest moves only for a whole, green, not-older run

## What happened (read-only finding, reported to the owner)
Run 47658200275 (head 0fe6f24) was marked "cancelled" (a newer push cancelled it) but published windows-latest. Its jobs `assemble`, `package`, `package-asio` and `release` had `if: always() && needs.X.result == 'success'`; `always()` stays true when the run is cancelled, so the cancel stopped no job. All 133 checks of that run were green, so the content rule held, but the run state did not.

## The change (owner approved; it changes only what FUTURE runs do, it does not replace windows-latest)
- `windows-m1.yml`: `always()` becomes `!cancelled()` in the `if:` of `assemble`, `package`, `package-asio`, `release`. `report` keeps `if: always()` (the report of a failed run is still wanted). `release` also needs `needs.report.outputs.green == 'true'`, and the Publish step gets `RUN_GREEN`.
- `publish-release.sh`: windows-latest is left as it was (the per-commit release is still made) when RUN_GREEN is not `true`, when fewer than MIN_STATUS_FILES (100) status files exist (none at all counts), when the commit of the run is not `ahead`/`identical` to the commit the tag windows-latest names now (GitHub compare), or when that cannot be found out. An existing FAIL status still holds it back as before.

## Tests
- `linux/tests/release_publish_test.sh` (new M54 cases, stand-in for gh): not green, too few or no status files, compare behind / diverged / unanswered, tag unreadable: windows-latest untouched; same commit, newer commit, first creation: published. Proof on the old script: `m54-release-gate-without.txt` (9 failures).
- `linux/tests/windows_release_gate_test.sh` (new, registered in run_all.sh): a dry run of the `if:` conditions read from the workflow, for green, cancelled, failed, skipped and green=false runs. Proof on the old workflow: `m54-workflow-gate-without.txt`.
- Not provable here: GitHub's own evaluation of `!cancelled()` and the skip rules. The first run after the change that is cancelled on purpose is the real proof (HARDWARE-CHECKLIST).
