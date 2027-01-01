#!/usr/bin/env python3
"""twins_check.py: does Verdandi ship and support everything the script twins needs? (docs/port/phase-m29.md item 4; updated for the engine of twins from 2026-12-23: docs/port/phase-twins-engine.md)

twins is updated often. Its engine is now its own (the UGens TwinVoice and TwinFx, built from lib/plugin, carried inside the script with a prebuilt file per processor), so the libraries of the old engine
(PortedPlugins: AnalogChew, AnalogLoss, AnalogDegrade; TwinGrain) are no longer asked for. This reads what twins asks for and says plainly when something Verdandi relies on has changed:
  - the script's own engine files (lib/plugin/Twins.sc.in, lib/plugin/x86_64/Twins.so.in, Twins.cpp): what linux/twins-engine.sh copies (Linux) and what the recipe builds (Windows)
  - the installer's commands that Verdandi answers on Windows (lua/core/twins_shim.lua): `od -An -tu1 -N20`, `cmp -s ... Twins.sc ... Twins.so`, the install block with python3 ctypes
  - every UGen class the engine (lib/engine_twins.sc) calls: Name.ar / Name.kr / Name.ir, except the ones the script defines itself (the classes of Twins.sc.in)
and resolves each class with the real sclang (SuperCollider itself and sc3-plugins come with that sclang; the shipped PortedPlugins pack is seeded as before, it is still part of Verdandi for other scripts).

  twins_check.py --source <twins clone>    the lists are read from that clone (or: --live, a shallow clone of the current twins is made; needs the network)
  twins_check.py --pin <dir>               the lists are read from the pinned copy (names only; the commit they were read from is in <dir>/COMMIT)
  twins_check.py --source <clone> --refresh-pin <dir>   writes the pin from the clone
  --pack <dir>   the PortedPlugins pack (default: build/linux/portedplugins/PortedPlugins)
exit 0: nothing missing; 1: something twins needs is not shipped or its layout changed (the text says what and where); 2: cannot run; 77: no sclang / no pack / no network (SKIP)
"""
import os
import re
import subprocess
import sys
import tempfile

REPO = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
CLASSES_SCD = os.path.join(REPO, "linux", "tests", "twins_classes.scd")
SEED = os.path.join(REPO, "linux", "portedplugins-seed.sh")


def read(path):
    with open(path, encoding="utf-8", errors="replace") as f:
        return f.read()


ENGINE_FILES = ("lib/plugin/Twins.sc.in", "lib/plugin/x86_64/Twins.so.in", "lib/plugin/Twins.cpp")
# what Verdandi answers or relies on in twins' installer (lua/core/twins_shim.lua, linux/twins-engine.sh): if one of these is gone from lib/installer.lua, twins changed its installer
INSTALLER_MARKERS = ("od -An -tu1 -N20", "command -v scsynth", "cmp -s", "Twins.sc.in", "Twins.so", "lib/plugin/", "ctypes")


def lists_from_source(src):
    inst = os.path.join(src, "lib", "installer.lua")
    if not os.path.isfile(inst):
        lua = read(os.path.join(src, "twins.lua")) if os.path.isfile(os.path.join(src, "twins.lua")) else ""
        if 'include("lib/installer/installer")' in lua:
            raise SystemExit("twins_check: this twins still has the OLD installer (lib/installer/installer, requirements = ...): this check is for the engine of twins from 2026-12-23 (lib/installer.lua, lib/plugin)")
        raise SystemExit("twins_check: cannot find lib/installer.lua in twins: twins changed its layout, this check has to be updated")
    text = read(inst)
    missing = [m for m in INSTALLER_MARKERS if m not in text]
    engine = read(os.path.join(src, "lib", "engine_twins.sc"))
    own = []
    cls = os.path.join(src, "lib", "plugin", "Twins.sc.in")
    if os.path.isfile(cls):
        own = sorted(set(re.findall(r"^\s*([A-Z][A-Za-z0-9]*)\s*:\s*\w*UGen\b", read(cls), re.M)))
    ugens = sorted(set(re.findall(r"\b([A-Z][A-Za-z0-9]*)\.(?:ar|kr|ir)\b", engine)) - set(own))
    return {"requirements": [], "bundled": own, "zip": "", "ugens": ugens, "installer_missing": missing}


def lists_from_pin(pin):
    def lines(name):
        p = os.path.join(pin, name)
        return [x.strip() for x in read(p).splitlines() if x.strip()] if os.path.exists(p) else []
    return {"requirements": lines("requirements.txt"), "bundled": lines("bundled.txt"), "zip": (lines("ZIP.txt") or [""])[0], "ugens": lines("ugens.txt"), "installer_missing": []}


def write_pin(pin, lists, commit):
    os.makedirs(pin, exist_ok=True)
    for name, key in (("requirements.txt", "requirements"), ("bundled.txt", "bundled"), ("ugens.txt", "ugens")):
        with open(os.path.join(pin, name), "w") as f:
            f.write("\n".join(lists[key]) + "\n")
    with open(os.path.join(pin, "ZIP.txt"), "w") as f:
        f.write(lists["zip"] + "\n")
    with open(os.path.join(pin, "COMMIT"), "w") as f:
        f.write(commit + "\n")


def resolve_classes(names, pack):
    """Which of the names does sclang know in an empty home with the shipped pack seeded? returns (known set, log text)"""
    sclang = subprocess.run(["sh", "-c", "command -v sclang"], capture_output=True, text=True).stdout.strip()
    if not sclang:
        print("SKIP twins_check: no sclang (supercollider-language)")
        raise SystemExit(77)
    home = tempfile.mkdtemp(prefix="twins-check-")
    seed = subprocess.run([SEED, "seed", pack, home], capture_output=True, text=True)
    if "seeded" not in seed.stdout:
        print("twins_check: the PortedPlugins pack was not seeded into the empty home: " + (seed.stdout + seed.stderr).strip())
        raise SystemExit(2)
    env = dict(os.environ, HOME=home, QT_QPA_PLATFORM="offscreen", QTWEBENGINE_CHROMIUM_FLAGS="--no-sandbox")
    try:
        r = subprocess.run([sclang, "-D", CLASSES_SCD] + sorted(names), env=env, capture_output=True, text=True, timeout=180)
    except subprocess.TimeoutExpired:
        print("twins_check: sclang did not answer in 180 s")
        raise SystemExit(2)
    out = r.stdout + r.stderr
    known = set(re.findall(r"^CLASS ([A-Za-z0-9_]+) true$", out, re.M))
    return known, out


def main(argv):
    src = pin = refresh = None
    live = False
    pack = os.path.join(REPO, "build", "linux", "portedplugins", "PortedPlugins")
    i = 0
    while i < len(argv):
        a = argv[i]
        if a == "--source":
            src = argv[i + 1]; i += 2
        elif a == "--pin":
            pin = argv[i + 1]; i += 2
        elif a == "--refresh-pin":
            refresh = argv[i + 1]; i += 2
        elif a == "--pack":
            pack = argv[i + 1]; i += 2
        elif a == "--live":
            live = True; i += 1
        else:
            print(__doc__); return 2
    tmp = None
    commit = ""
    if live:
        tmp = tempfile.mkdtemp(prefix="twins-live-")
        r = subprocess.run(["git", "clone", "-q", "--depth", "1", "https://github.com/danielrigler/twins", os.path.join(tmp, "twins")], capture_output=True, text=True)
        if r.returncode != 0:
            print("SKIP twins_check: the current twins could not be cloned (no network?)")
            return 77
        src = os.path.join(tmp, "twins")
    if src:
        lists = lists_from_source(src)
        commit = subprocess.run(["git", "-C", src, "rev-parse", "HEAD"], capture_output=True, text=True).stdout.strip()
        what = "the current twins (commit %s)" % (commit[:7] or "unknown")
    elif pin:
        lists = lists_from_pin(pin)
        commit = (read(os.path.join(pin, "COMMIT")).strip() if os.path.exists(os.path.join(pin, "COMMIT")) else "")
        what = "the pinned list of twins (commit %s)" % (commit[:7] or "unknown")
    else:
        print(__doc__); return 2
    if refresh:
        if not src:
            print("twins_check: --refresh-pin needs --source or --live"); return 2
        write_pin(refresh, lists, commit)
        print("twins_check: pin written to %s from commit %s: %d requirements, %d bundled, %d UGens" % (refresh, commit[:7], len(lists["requirements"]), len(lists["bundled"]), len(lists["ugens"])))
    if not os.path.isfile(os.path.join(pack, ".verdandi-stamp")):
        print("SKIP twins_check: no stamped PortedPlugins pack at %s (linux/build.sh, or --pack)" % pack)
        return 77
    bundled = set(lists["bundled"])
    names = set(lists["ugens"]) | set(lists["requirements"])
    to_resolve = sorted(names - bundled)
    known, out = resolve_classes(to_resolve, pack)
    problems = []
    for n in to_resolve:
        if n not in known:
            where = ""
            if n in lists["requirements"] and lists["zip"]:
                where = " (the installer fetches it from %s)" % lists["zip"]
            problems.append("twins needs the SuperCollider library %s%s and nothing Verdandi ships provides it" % (n, where))
    # the installer's two halves for every requirement: the pack must hold the class file AND the plug-in
    for n in lists["requirements"]:
        if n in bundled:
            continue
        cls = os.path.join(pack, "Classes", n + ".sc")
        so = [os.path.join(pack, n + "_scsynth.so"), os.path.join(pack, n + ".so")]
        if n in known and not (os.path.isfile(cls) and any(os.path.isfile(p) for p in so)):
            # known from sclang but not from our pack: SuperCollider or sc3-plugins has the class; the installer still wants a plug-in file of that name
            problems.append("the installer of twins asks for %s (class file and plug-in file named %s.sc and %s_scsynth.so or %s.so) and the PortedPlugins pack does not have those two files" % (n, n, n, n))
    if src:
        for f in ENGINE_FILES:
            if not os.path.isfile(os.path.join(src, f)):
                problems.append("twins has no %s: Verdandi cannot copy (Linux, linux/twins-engine.sh) or build (Windows, windows/twins) its engine" % f)
        for m in lists.get("installer_missing", []):
            problems.append("lib/installer.lua of twins no longer contains %r, which Verdandi's answers to the installer depend on (lua/core/twins_shim.lua): twins changed its installer" % m)
    print("twins_check: %s: %d requirements (%s), own classes (%s), %d UGen classes in the engine" % (what, len(lists["requirements"]), " ".join(lists["requirements"]), " ".join(sorted(bundled)) or "none", len(lists["ugens"])))
    if pin and src is None:
        pass
    elif pin is None and os.path.isdir(os.path.join(REPO, "linux", "tests", "twins-pin")):
        old = lists_from_pin(os.path.join(REPO, "linux", "tests", "twins-pin"))
        new_names = sorted((names | bundled) - (set(old["ugens"]) | set(old["requirements"]) | set(old["bundled"])))
        if new_names:
            print("twins_check: note: twins now uses libraries that were not in the pinned list: %s (refresh the pin after looking: twins_check.py --live --refresh-pin linux/tests/twins-pin)" % " ".join(new_names))
    if problems:
        print("")
        for p in problems:
            print("twins_check: FAIL: " + p)
        print("twins_check: what to do: a library that is missing: build or ship it for Linux (linux/portedplugins-build.sh / linux/package.sh) and Windows (windows/ci/build-sc3plugins.sh); a changed installer or engine layout: update lua/core/twins_shim.lua, windows/twins and linux/twins-engine.sh; docs/port/phase-twins-engine.md says where each library comes from")
        return 1
    print("twins_check: ok: every library twins needs is shipped (%d resolved by sclang with the shipped pack)" % len(to_resolve))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
