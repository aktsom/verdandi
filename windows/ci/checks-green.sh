#!/usr/bin/env bash
# windows/ci/checks-green.sh <status folder> (M49): are all the checks of the run green? a job of windows-m1 ends "success" even when a check failed (the checks are steps that never stop the job, the report counts them), so the
# workflow "windows-update-pins" asks this: green only when no status file says FAIL (except the ones in NONBLOCKING_CHECKS, as the release job does) and the folder has the status files of a whole run.
# prints the verdict and, when GITHUB_OUTPUT is set, writes green=true or green=false to it. exit code 0: green.
set -u
DIR="${1:?the folder with the status files}"
MIN="${MIN_STATUS_FILES:-100}"
n="$(ls "$DIR"/*.status 2> /dev/null | wc -l)"
bad=0
for f in $(grep -l '^FAIL' "$DIR"/*.status 2> /dev/null); do
    name="$(basename "$f" .status)"
    case " ${NONBLOCKING_CHECKS:-} " in *" $name "*) continue ;; esac
    echo "not green: $name: $(cat "$f")"
    bad=$((bad + 1))
done
if [ "$n" -lt "$MIN" ]; then
    echo "not green: only $n status files (a whole run has more than $MIN: a job did not run its checks)"
    bad=$((bad + 1))
fi
if [ "$bad" -eq 0 ]; then verdict=true; echo "all $n checks are green"; else verdict=false; fi
[ -n "${GITHUB_OUTPUT:-}" ] && echo "green=$verdict" >> "$GITHUB_OUTPUT"
[ "$bad" -eq 0 ]
