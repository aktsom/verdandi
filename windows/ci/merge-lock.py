#!/usr/bin/env python3
"""windows/ci/merge-lock.py (M49): the candidate lock of the workflow windows-update-pins.
   merge-lock.py <norns.list> <asio.list> <old lock> <new lock> <changes.txt> [<runner image>]
the lists are what `msys2-pin.sh list` printed in the two jobs (ucrt64 <name> <version> <sha256 or ->). the new lock has every package of the norns list; those that are also in the asio list get the set asio too.
the changes file says what differs from the old lock (added, removed, version changed): it is the body of the commit. exit 1 when something is wrong (a package without a sha256, asio not a subset of norns, two versions of one package)."""
import re
import sys

# the packages of the set twins: the compiler the owner's PC downloads to build the engine of the script twins (windows/twins/twins-build.ps1): the closure of gcc (g++)
TWINS = set("binutils cc-libs crt gcc gettext-runtime gmp headers isl libgcc libiconv libstdc++ libwinpthread mpc mpfr windows-default-manifest winpthreads zlib zstd".split())


def read(path):
    d = {}
    for line in open(path):
        f = line.split()
        if len(f) >= 4 and f[0] == "ucrt64":
            d[f[1]] = (f[2], f[3])
    return d


def main(argv):
    if len(argv) < 6:
        print(__doc__)
        return 2
    norns, asio, old_path, new_path, changes_path = argv[1:6]
    image = argv[6] if len(argv) > 6 else "unknown"
    n, a, old = read(norns), read(asio), read(old_path)
    problems = []
    for which, d in (("norns", n), ("asio", a)):
        for name, (ver, sha) in d.items():
            if sha == "-":
                problems.append("no sha256 for %s %s in the %s list (the file was not in pacman's cache)" % (name, ver, which))
    for name, (ver, sha) in a.items():
        if name not in n:
            problems.append("%s is in the asio list but not in the norns list" % name)
        elif n[name][0] != ver:
            problems.append("%s: norns has %s, asio has %s (the two jobs installed different versions)" % (name, n[name][0], ver))
    if problems:
        print("\n".join("PROBLEM: " + p for p in problems))
        return 1
    lines = [
        "# windows/ci/msys2-packages.lock (M49): the MSYS2 UCRT64 packages of the Windows build (written by the workflow windows-update-pins; see docs/port/PINS.md).",
        "# format: ucrt64 <package> <version> <sha256 of the file name-version-any.pkg.tar.zst> <jobs that need it: norns, asio, twins>",
        "# the build installs exactly these (windows/ci/msys2-pin.sh install <job>) and stops when anything else is installed. never changed by hand.",
        "# runner image of that build (information only, the build prints a note when it differs): windows-2022 %s" % image,
    ]
    for name in sorted(n):
        ver, sha = n[name]
        sets = "norns,asio" if name in a else "norns"
        if re.sub(r"^mingw-w64-ucrt-x86_64-", "", name) in TWINS:
            sets += ",twins"
        lines.append("ucrt64 %s %s %s %s" % (name, ver, sha, sets))
    open(new_path, "w").write("\n".join(lines) + "\n")
    added = sorted(set(n) - set(old))
    removed = sorted(set(old) - set(n))
    changed = sorted(k for k in n if k in old and old[k][0] != n[k][0])
    out = ["MSYS2 UCRT64 packages: %d (before %d)" % (len(n), len(old))]
    short = lambda x: re.sub(r"^mingw-w64-ucrt-x86_64-", "", x)
    for k in changed:
        out.append("  updated  %s: %s -> %s" % (short(k), old[k][0], n[k][0]))
    for k in added:
        out.append("  added    %s %s" % (short(k), n[k][0]))
    for k in removed:
        out.append("  removed  %s %s" % (short(k), old[k][0]))
    if not (changed or added or removed):
        out.append("  no package changed (the sha256 values or the image may have)")
    open(changes_path, "w").write("\n".join(out) + "\n")
    print("\n".join(out))
    return 0


sys.exit(main(sys.argv))
