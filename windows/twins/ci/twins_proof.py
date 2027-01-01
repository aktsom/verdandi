"""windows/twins/ci/twins_proof.py: the proof that the engine of twins, built by the recipe (windows/twins/twins-build.ps1) from the script's own source, WORKS in a real scsynth.
It is a test harness of the recipe: the result is thrown away, nothing of it is uploaded or kept (D-TWINS-1: twins has no licence).
 1. sclang (with the class file Twins.sc) writes the SynthDefs twvoice, twfx and twbounce, taken from the script's own engine file (lib/engine_twins.sc)
 2. scsynth in real time (VERDANDI_NULL_AUDIO=1, no sound card) loads the compiled Twins.scx
 3. the three buffers of the engine, the control busses, both voices and the fx are made as the engine does
 4. the /twst replies (the state the twins screen shows) come, with numbers that are finite
 5. the buffer generator twpeaks (the waveform the twins screen shows) gives numbers
 6. scsynth still answers /status and has not crashed
usage: twins_proof.py --sc-tree <folder with sclang and scsynth> --script <twins folder> --cls <folder with Twins.sc> --ext <folder with Twins.scx> --work <empty folder>"""
import argparse
import math
import os
import re
import socket
import struct
import subprocess
import sys
import time


def pad(b):
    return b + b"\0" * (-len(b) % 4)


def osc(addr, *args):
    tags = ","
    body = b""
    for a in args:
        if isinstance(a, bool):
            a = int(a)
        if isinstance(a, int):
            tags += "i"
            body += struct.pack(">i", a)
        elif isinstance(a, float):
            tags += "f"
            body += struct.pack(">f", a)
        else:
            tags += "s"
            body += pad(str(a).encode() + b"\0")[: len(pad(str(a).encode() + b"\0"))]
    return pad(addr.encode() + b"\0") + pad(tags.encode() + b"\0") + body


def parse(d):
    addr_end = d.index(b"\0")
    addr = d[:addr_end].decode()
    i = (addr_end + 4) & ~3
    tags_end = d.index(b"\0", i)
    tags = d[i + 1 : tags_end].decode()
    i = (tags_end + 4) & ~3
    out = []
    for t in tags:
        if t == "i":
            out.append(struct.unpack(">i", d[i : i + 4])[0]); i += 4
        elif t == "f":
            out.append(struct.unpack(">f", d[i : i + 4])[0]); i += 4
        elif t == "d":
            out.append(struct.unpack(">d", d[i : i + 8])[0]); i += 8
        elif t == "s":
            e = d.index(b"\0", i)
            out.append(d[i:e].decode()); i = (e + 4) & ~3
        elif t == "b":
            n = struct.unpack(">i", d[i : i + 4])[0]; i += 4
            out.append(d[i : i + n]); i += (n + 3) & ~3
        else:
            break
    return addr, out


def lists(text):
    t = re.sub(r"[\n\t \r]", "", text)
    r = {}
    for k in ("vk", "gk"):
        m = list(re.finditer(k + r"=#\[([^\]]*)\]", t))
        r[k] = m[-1].group(1).split(",")
    return r


def synthdefs(text):
    """the SynthDef(...) calls of the engine, each as text up to its balanced closing bracket"""
    out = {}
    for m in re.finditer(r"SynthDef\(\\(\w+),", text):
        i = m.start() + len("SynthDef")
        depth = 0
        j = i
        while True:
            c = text[j]
            if c == "(":
                depth += 1
            elif c == ")":
                depth -= 1
                if depth == 0:
                    break
            j += 1
        out[m.group(1)] = text[m.start() : j + 1]
    return out


def fail(msg):
    print("PROOF FAILED: " + msg)
    sys.exit(1)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--sc-tree", required=True)
    ap.add_argument("--classlib", required=True)
    ap.add_argument("--script", required=True)
    ap.add_argument("--cls", required=True)
    ap.add_argument("--ext", required=True)
    ap.add_argument("--work", required=True)
    ap.add_argument("--port", type=int, default=57188)
    a = ap.parse_args()
    exe = ".exe" if os.name == "nt" else ""
    sclang = os.path.join(a.sc_tree, "sclang" + exe)
    scsynth = os.path.join(a.sc_tree, "scsynth" + exe)
    os.makedirs(a.work, exist_ok=True)
    text = open(os.path.join(a.script, "lib", "engine_twins.sc"), encoding="utf-8").read()
    L = lists(text)
    vk, gk = L["vk"], L["gk"]
    sd = synthdefs(text)
    for n in ("twvoice", "twfx", "twbounce"):
        if n not in sd:
            fail("the SynthDef %s is not found in lib/engine_twins.sc" % n)
    defs = os.path.join(a.work, "defs")
    os.makedirs(defs, exist_ok=True)
    fw = lambda p: p.replace("\\", "/")
    job = "(\n\"TWPROOF-START\".postln;\n" + "\n".join(re.sub(r"\)$", ").writeDefFile(\"%s\")" % fw(defs), sd[n]) + ";" for n in sd) + "\n\"TWPROOF-DEFS-WRITTEN\".postln;\n0.exit;\n)\n"
    open(os.path.join(a.work, "job.scd"), "w").write(job)
    with open(os.path.join(a.work, "sclang.cfg"), "w") as f:
        f.write("includePaths:\n  - %s\n  - %s\nexcludeDefaultPaths: true\n" % (fw(a.classlib), fw(a.cls)))
    print("== sclang: class library with Twins.sc, writing the SynthDefs")
    r = subprocess.run([sclang, "-D", "-l", os.path.join(a.work, "sclang.cfg"), os.path.join(a.work, "job.scd")], cwd=a.work, capture_output=True, text=True, timeout=300)
    print(r.stdout[-3000:], r.stderr[-1000:])
    if "TWPROOF-DEFS-WRITTEN" not in r.stdout:
        fail("sclang did not write the SynthDefs (does Twins.sc compile with the class library? TwinVoice and TwinFx are the UGens)")
    for n in sd:
        if not os.path.exists(os.path.join(defs, n + ".scsyndef")):
            fail("no %s.scsyndef" % n)
    print("SynthDefs written:", sorted(os.listdir(defs)))

    print("== scsynth in real time (null audio), plug-ins: the standard ones and the compiled engine")
    plug = os.pathsep.join([os.path.join(a.sc_tree, "plugins"), a.ext])
    env = dict(os.environ, VERDANDI_NULL_AUDIO="1")
    log = open(os.path.join(a.work, "scsynth.out"), "w")
    p = subprocess.Popen([scsynth, "-u", str(a.port), "-a", "1024", "-i", "2", "-o", "2", "-m", "262144", "-U", plug], cwd=a.work, env=env, stdout=log, stderr=subprocess.STDOUT)
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    s.settimeout(0.5)
    dest = ("127.0.0.1", a.port)
    inbox = []

    def send(addr, *args):
        s.sendto(osc(addr, *args), dest)

    def pump(seconds):
        end = time.time() + seconds
        while time.time() < end:
            try:
                d, _ = s.recvfrom(65536)
            except (socket.timeout, ConnectionResetError):  # (Windows reports an ICMP 'port closed' of an earlier send this way)
                continue
            inbox.append(parse(d))

    def wait_for(addr, first=None, seconds=15):
        end = time.time() + seconds
        while time.time() < end:
            for m in inbox:
                if m[0] == addr and (first is None or (m[1] and m[1][0] == first)):
                    inbox.remove(m)
                    return m
            pump(0.2)
        return None

    try:
        ok = False
        for _ in range(40):
            send("/status")
            pump(0.5)
            if any(m[0] == "/status.reply" for m in inbox):
                ok = True
                break
        if not ok:
            fail("scsynth did not answer /status (does it start? see scsynth.out)")
        inbox.clear()
        send("/notify", 1)
        send("/g_new", 1, 0, 0)  # the default group (sclang makes it when it boots the server)
        send("/d_loadDir", fw(defs))
        if not wait_for("/done", "/d_loadDir"):
            fail("scsynth did not load the SynthDefs (the UGens TwinVoice/TwinFx are not found? the engine file was not loaded?)")
        print("SynthDefs loaded by scsynth: the UGens TwinVoice and TwinFx exist")
        # the buffers of the engine: mem = 3 buffers
        sizes = [int(x) for x in re.search(r"\[(\d+), (\d+), (\d+)\]\[i\]", text).groups()]
        for i, n in enumerate(sizes):
            send("/b_alloc", i, n, 1)
            if not wait_for("/done", "/b_alloc", 30):
                fail("buffer %d of %d frames could not be allocated" % (i, n))
        print("buffers allocated:", sizes)
        nv, ng = len(vk), len(gk)
        vbus, gbus, dry = 0, nv * 2, 16
        send("/c_fill", vbus, nv * 2, 0.0, gbus, ng + 32, 0.0)
        idx = lambda base, lst, k: base + lst.index(k)
        for v in (0, 1):
            for k, x in (("buf", -1.0), ("norm", 1.0), ("size", 0.5), ("density", 5.0), ("pitch_offset", 1.0), ("granular_gain", 1.0), ("probability", 1.0), ("smoothbass", 1.0)):
                if k in vk:
                    send("/c_set", idx(vbus + v * nv, vk, k), x)
        for k, x in (("report_rate", 30.0), ("grain_budget", 128.0), ("live_buffer_mix", 1.0), ("master", 1.0), ("width", 1.0), ("filter_pos", 1.0), ("tilt_pos", 1.0)):
            send("/c_set", idx(gbus, gk, k), x)
        for v in (0, 1):
            send("/s_new", "twvoice", 1000 + v, 1, 1, "v", v, "vb", vbus + v * nv, "gb", gbus, "mem", v, "out", 0, "dry", dry + v * 4)
        send("/s_new", "twfx", 1002, 1, 1, "gb", gbus, "vb", vbus, "mem", 2, "out", 0, "dry", dry)
        pump(1.0)
        inbox.clear()
        print("== 6 s of running: the /twst replies")
        pump(6.0)
        tw = [m for m in inbox if m[0] == "/twst"]
        print("/twst replies: %d" % len(tw))
        if len(tw) < 20:
            fail("too few /twst replies (%d): the engine does not report its state" % len(tw))
        vals = [x for m in tw for x in m[1][2:]]
        if not vals or any(not isinstance(x, float) or math.isnan(x) or math.isinf(x) for x in vals):
            fail("a /twst reply has a number that is not finite")
        print("first reply has %d numbers, all finite (%d numbers checked)" % (len(tw[0][1]) - 2, len(vals)))
        # the waveform: the buffer generator twpeaks over a buffer with a sine in it (what the engine does after a load)
        send("/b_alloc", 11, 48000, 1)
        wait_for("/done", "/b_alloc")
        send("/b_gen", 11, "sine1", 0, 1.0)
        wait_for("/done", "/b_gen")
        send("/b_alloc", 10, 32, 1)
        wait_for("/done", "/b_alloc")
        send("/b_gen", 10, "twpeaks", 11, 30)
        if not wait_for("/done", "/b_gen"):
            fail("the buffer generator twpeaks did not answer")
        send("/b_getn", 10, 0, 30)
        m = wait_for("/b_setn", 10)
        if not m:
            fail("no answer to /b_getn")
        pk = m[1][3:]
        print("twpeaks: %d values, max %.3f" % (len(pk), max(pk) if pk else -1))
        if len(pk) != 30 or any(math.isnan(x) or math.isinf(x) for x in pk) or max(pk) <= 0:
            fail("twpeaks gave no waveform")
        send("/n_query", 1002)
        if not wait_for("/n_info", 1002):
            fail("the fx synth is gone")
        inbox.clear()
        send("/status")
        pump(1.0)
        if p.poll() is not None:
            fail("scsynth ended (exit %s)" % p.returncode)
        if not any(m[0] == "/status.reply" for m in inbox):
            fail("scsynth does not answer /status after the run")
        print("scsynth is alive and answers")
    finally:
        try:
            send("/quit")
        except Exception:
            pass
        time.sleep(1.0)
        if p.poll() is None:
            p.kill()
        log.close()
        print("---- scsynth output (tail)")
        print(open(os.path.join(a.work, "scsynth.out"), errors="replace").read()[-2500:])
    out = open(os.path.join(a.work, "scsynth.out"), errors="replace").read()
    if "FAILURE" in out or "Exception" in out:
        fail("scsynth printed a failure")
    print("PROOF OK: the engine built by the recipe runs in a real scsynth (/twst, twpeaks, no crash)")


main()
