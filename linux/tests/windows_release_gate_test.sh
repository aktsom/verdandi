#!/bin/bash
# M54 (docs/port/m54-release-gate.md): a cancelled or not-green run of the Windows workflow cannot publish windows-latest. a DRY RUN of the `if:` conditions of the jobs assemble, package, package-asio and release of
# .github/workflows/windows-m1.yml: the conditions are read from the file and evaluated for runs that are green, cancelled (a newer push), failed, skipped or green-with-a-red-check. what GitHub does with them:
# a job whose `if` has a status function (always(), !cancelled()) is not skipped just because a job it needs was skipped; always() is true even when the run is cancelled, !cancelled() is false then.
# (that GitHub evaluates always() and cancelled() like this is the documented behaviour; it cannot be run here, the first run on GitHub after this change is the real proof, see HARDWARE-CHECKLIST.)
cd "$(dirname "$0")/../.." || exit 1
fails=0
python3 - .github/workflows/windows-m1.yml << 'PY' || fails=1
import sys, re, yaml
d = yaml.safe_load(open(sys.argv[1]))
J = d['jobs']
def ev(job, results, cancelled, green, ref='refs/heads/linux-port', lock=''):
    cond = J[job]['if']
    cond = cond.strip()
    if cond.startswith('${{'): cond = cond[3:-2]
    e = cond.replace('!cancelled()', '(not CANCELLED)').replace('always()', 'True')
    e = re.sub(r'!inputs\.candidate_lock', '(not LOCK)', e)
    e = re.sub(r"needs\.([a-z-]+)\.result", lambda m: "R['%s']" % m.group(1), e)
    e = re.sub(r"needs\.report\.outputs\.green", "GREEN", e)
    e = e.replace('github.ref', 'REF').replace('&&', ' and ').replace("refs/heads/linux-port", "refs/heads/linux-port")
    return bool(eval(e, {}, {'CANCELLED': cancelled, 'R': results, 'GREEN': green, 'REF': ref, 'LOCK': lock, 'True': True}))
ok = {k: 'success' for k in ('sc', 'norns', 'asio', 'assemble', 'package', 'package-asio', 'report')}
bad = []
def want(label, got, expect):
    if got != expect: bad.append('%s: release job would %s' % (label, 'run' if got else 'not run'))
want('a whole green run', ev('release', ok, False, 'true'), True)
want('a green run that is CANCELLED (a newer push; every job finished, as in the 0fe6f24 run)', ev('release', ok, True, 'true'), False)
for job in ('assemble', 'package', 'package-asio'):
    want('%s in a cancelled run' % job, ev(job, ok, True, 'true'), False)
    want('%s in a normal run' % job, ev(job, ok, False, 'true'), True)
want('the report says green=false (a check is red)', ev('release', ok, False, 'false'), False)
want('the report gave no green output', ev('release', ok, False, ''), False)
for j in ('assemble', 'package', 'package-asio', 'report'):
    for st in ('failure', 'cancelled', 'skipped'):
        r = dict(ok); r[j] = st
        want('%s is %s' % (j, st), ev('release', r, False, 'true'), False)
want('a branch that is not linux-port', ev('release', ok, False, 'true', ref='refs/heads/main'), False)
want('a candidate-lock run', ev('release', ok, False, 'true', lock='x'), False)
# the report job must still run when the run is cancelled or failed (it is the report of what happened), the jobs that gate the zip must not
if J['report'].get('if') != 'always()': bad.append("report must keep if: always() (the report of a failed or cancelled run is still wanted)")
rel = J['release']
if any(s.get('env', {}).get('RUN_GREEN') is None for s in rel['steps'] if s.get('name') == 'Publish'): bad.append('the Publish step must be given RUN_GREEN')
print('\n'.join('FAIL ' + b for b in bad) if bad else 'ok   the release job cannot run for a cancelled, failed, skipped or not-green run (dry run of the conditions), and runs for a whole green one')
sys.exit(1 if bad else 0)
PY
grep -q 'cancelled()' .github/workflows/windows-m1.yml && ! grep -E "^\s+if: \\$\{\{ always\(\) &&" .github/workflows/windows-m1.yml > /dev/null && echo "ok   no job that gates the zip uses always() && ..." || { echo "FAIL a gating job still uses always()"; fails=1; }
exit $fails
