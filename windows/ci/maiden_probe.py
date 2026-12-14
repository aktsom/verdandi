#!/usr/bin/env python3
"""windows/ci/maiden_probe.py HOME OUT: what a browser does with maiden, from the outside, while the program runs headless on the runner.
   1. maiden answers on 127.0.0.1:5000 (API and web app)  2. a script is installed from a zip over HTTP (an accented, spaced name) and lands in dust/code  3. the norns console (websocket 5555) runs a line of Lua
   4. a page from another site is refused by the console  5. the sclang console (5556) evaluates a line.
   every result is a line 'PROBE <name> ok|FAIL <what>' in OUT. stdlib only."""
import base64, math, re, http.server, json, os, socket, sys, threading, time, urllib.request, urllib.error, zipfile, tempfile

HOME, OUT = sys.argv[1], sys.argv[2]
PORT = int(os.environ.get("NORNS_MAIDEN_PORT", "5000"))
lines = []
def parse_vt_note(line):
    """M31: 'VT_NOTE mode|note|window note' -> (mode, note, window note); the window note may hold '|' and is never padded."""
    g = line[line.index("VT_NOTE ") + 8:].strip().split("|", 2)
    g += [""] * (3 - len(g))
    return g[0], g[1], g[2]


def result(name, ok, what=""):
    lines.append("PROBE %s %s %s" % (name, "ok" if ok else "FAIL", what))
    with open(OUT, "w", encoding="utf-8") as f:
        f.write("\n".join(lines) + "\n")

def get(path, timeout=5):
    with urllib.request.urlopen("http://127.0.0.1:%d%s" % (PORT, path), timeout=timeout) as r:
        return r.status, r.read()

def ws_connect(port, origin=None, timeout=10):
    s = socket.create_connection(("127.0.0.1", port), timeout=timeout)
    key = base64.b64encode(os.urandom(16)).decode()
    req = "GET / HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: %s\r\nSec-WebSocket-Version: 13\r\nSec-WebSocket-Protocol: bus.sp.nanomsg.org\r\n" % (port, key)
    if origin:
        req += "Origin: %s\r\n" % origin
    s.sendall((req + "\r\n").encode())
    buf = b""
    while b"\r\n\r\n" not in buf:
        chunk = s.recv(4096)
        if not chunk:
            raise ConnectionError("closed during the handshake: " + repr(buf))
        buf += chunk
    head, rest = buf.split(b"\r\n\r\n", 1)
    if b" 101 " not in head.split(b"\r\n")[0]:
        raise ConnectionError(head.split(b"\r\n")[0].decode())
    return s, rest

def ws_send(s, text):
    data = text.encode()
    mask = os.urandom(4)
    hdr = bytes([0x81])
    n = len(data)
    hdr += bytes([0x80 | n]) if n < 126 else bytes([0x80 | 126]) + n.to_bytes(2, "big")
    s.sendall(hdr + mask + bytes(b ^ mask[i % 4] for i, b in enumerate(data)))

def ws_frames(s, first=b"", seconds=10):
    """text of the frames that arrive within `seconds`"""
    s.settimeout(1.0)
    buf, out, end = first, [], time.time() + seconds
    while time.time() < end:
        while len(buf) >= 2:
            n = buf[1] & 0x7F
            off = 2
            if n == 126:
                if len(buf) < 4: break
                n, off = int.from_bytes(buf[2:4], "big"), 4
            if len(buf) < off + n: break
            out.append(buf[off:off + n].decode("utf-8", "replace"))
            buf = buf[off + n:]
        try:
            chunk = s.recv(4096)
            if not chunk:
                break
            buf += chunk
        except socket.timeout:
            continue
        except OSError:
            break
    return "".join(out)

def repl(port, line, want, seconds, origin=None):
    s, rest = ws_connect(port, origin)
    try:
        ws_send(s, line)
        text = ""
        end = time.time() + seconds
        while time.time() < end and want not in text:
            text += ws_frames(s, rest if not text else b"", 2)
            rest = b""
        vt = [l for l in text.splitlines() if 'VT_' in l]
        return want in text, ('\n'.join(vt) if vt else text[-200:])
    finally:
        s.close()

# VERDANDI_PROBE=twins: what the owner did with the script twins (M10): wait for the script and its engine (the real lib/engine_twins.sc), load a sample into both voices, look at the server for a while.
# nothing else of this file runs then. every result is a line 'PROBE <name> ok|FAIL <what>'
if os.environ.get("VERDANDI_PROBE") == "twins":
    WAV = "/home/we/dust/audio/ci/test.wav"
    _repl = repl
    def repl(port, line, want, seconds, origin=None):
        """the consoles take one connection at a time and sometimes refuse for a moment right after another: try again"""
        last = None
        for _ in range(8):
            try:
                return _repl(port, line, want, seconds, origin)
            except (ConnectionError, OSError) as e:
                last = e
                time.sleep(2)
        raise last
    def alive(tag, secs=30):
        try:
            ok, tail = repl(5556, '("VT_ALIVE " ++ Crone.server.serverRunning).postln;\x1b', "VT_ALIVE true", secs)
        except Exception as e:
            ok, tail = False, "sclang did not answer: %s" % e
        result(tag, ok, "the server answers (serverRunning)" if ok else "the server is not running: " + repr(tail))
        return ok
    # M10: a long file name under an [ext] folder (the owner's norns.log: "Tape Reader:: cannot open sndfile ... for input"): a wav with a 130 character name in a folder outside dust, linked as [ext] <folder>; the whole path is
    # over 260 characters. audio.file_info (matron) and the Tape Reader (crone, tape_play_open) must open it
    try:
        import wave, struct, math
        src = os.path.join(os.path.dirname(HOME.rstrip("\\/")), "long source " + "s" * 70)
        longname = ("a long sample name " * 8)[:126] + ".wav"
        def lp(p): return "\\\\?\\" + os.path.abspath(p)
        os.makedirs(lp(src), exist_ok=True)
        w = wave.open(lp(os.path.join(src, longname)), "wb"); w.setnchannels(1); w.setsampwidth(2); w.setframerate(48000)
        w.writeframes(b"".join(struct.pack("<h", int(8000 * math.sin(2 * math.pi * 330 * i / 48000))) for i in range(48000))); w.close()
        fwd = src.replace("\\", "/")
        ok, tail = repl(5555, "local ok, msg, name = _norns.ext_add('%s') print('VT_EXT ' .. tostring(ok) .. ' <<' .. tostring(name) .. '>>')\n" % fwd, "VT_EXT true", 60)
        import re
        m = re.search(r"VT_EXT true <<(.*?)>>", tail or "")
        name = m.group(1) if m else ""
        result("twins-ext-add", bool(name), "the long folder was linked as [%s]" % name if name else "ext_add: " + repr(tail))
        vpath = "/home/we/dust/audio/%s/%s" % (name, longname)
        ok, tail = repl(5555, "local ch, fr, sr = audio.file_info('%s') print('VT_INFO ' .. tostring(ch) .. ' ' .. tostring(fr) .. ' ' .. tostring(sr) .. ' len ' .. %d)\n" % (vpath, len(vpath)), "VT_INFO", 30)
        m = re.search(r"VT_INFO (\d+) (\d+) (\d+) len (\d+)", tail or "")
        good = bool(m) and int(m.group(2)) == 48000
        result("twins-longpath-info", good, "audio.file_info reads the %s character virtual path (frames %s)" % (m.group(4) if m else "?", m.group(2) if m else "?") if good else "audio.file_info could not open it: " + repr(tail))
        if os.environ.get("VERDANDI_PROBE_WAV") == "ext":
            WAV = vpath # the sample of this scenario is the file with the long name under the [ext] link
        ok, tail = repl(5555, "audio.tape_play_open('%s') audio.tape_play_start() print('VT_TAPE started')\n" % vpath, "VT_TAPE started", 30)
        time.sleep(3)
        repl(5555, "audio.tape_play_stop() print('VT_TAPE stopped')\n", "VT_TAPE stopped", 15)
        result("twins-longpath-tape", ok, "the Tape Reader was asked to play it (its log line is checked in norns.log)")
    except Exception as e:
        result("twins-longpath", False, "%s" % e)
    try:
        ok, tail = repl(5555, "print('VT_TW ' .. tostring(norns.state.name) .. ' ' .. tostring(engine.name))\n", "VT_TW twins twins", 240)
        result("twins-script", ok, "the script twins is loaded with engine twins" if ok else "twins did not load: " + repr(tail))
        ready = False
        for _ in range(60):
            ok, tail = repl(5555, "local n = 0 for _ in pairs(engine.commands or {}) do n = n + 1 end print('VT_CMDS ' .. n)\n", "VT_CMDS", 10)
            import re
            m = re.search(r"VT_CMDS (\d+)", tail or "")
            if m and int(m.group(1)) > 100:
                ready = True; result("twins-engine", True, "the engine reported %s commands" % m.group(1)); break
            time.sleep(2)
        if not ready:
            result("twins-engine", False, "the engine did not report its commands")
        alive("twins-alive-before")
        time.sleep(3)
        for v in (1, 2):
            ok, tail = repl(5555, "params:set('%dsample', '%s') print('VT_SET %d')\n" % (v, WAV, v), "VT_SET %d" % v, 120)
            result("twins-sample%d" % v, ok, "voice %d was given the wav through the script's own param (engine.read)" % v if ok else "param not set: " + repr(tail))
            time.sleep(8)
            alive("twins-alive-after-sample%d" % v)
        # run for a while, as the owner's session did
        for k in range(4):
            time.sleep(10)
            if not alive("twins-alive-%ds" % (10 * (k + 1)), 20):
                break
        result("twins-done", True, "")
    except Exception as e:
        result("twins-error", False, "%s" % e)
        try:
            import subprocess
            for im in ("norns.exe", "ws-wrapper.exe", "sclang.exe", "scsynth.exe"):
                r = subprocess.run(["tasklist", "/FI", "IMAGENAME eq " + im, "/NH"], capture_output=True, text=True)
                print("PROCESS", im, "->", (r.stdout or r.stderr).strip().replace("\n", " | ")[:200])
            r = subprocess.run(["netstat", "-ano", "-p", "TCP"], capture_output=True, text=True)
            print("LISTENING 5555/5556:", [l.strip() for l in r.stdout.splitlines() if ":5555" in l or ":5556" in l][:6])
        except Exception as e2:
            print("diagnostics failed", e2)
    sys.exit(0)

# VERDANDI_PROBE=kill: the server (scsynth.exe) is ended from outside, three times (M10, docs/port/phase-m10.md). the launcher has to notice, say so in launcher.log and on the norns screen, and start everything again twice;
# the third time it says that it stops trying and leaves norns running. every step is a line 'PROBE <name> ok|FAIL <what>'
if os.environ.get("VERDANDI_PROBE") == "kill":
    import subprocess, re
    LOG = os.path.join(HOME, "logs", "launcher.log")
    NLOG = os.path.join(HOME, "logs", "norns.log")
    def text(p):
        try:
            return open(p, "r", encoding="utf-8", errors="replace").read()
        except OSError:
            return ""
    def wait_for(fn, secs, step=2):
        end = time.time() + secs
        while time.time() < end:
            try:
                if fn(): return True
            except Exception:
                pass
            time.sleep(step)
        return False
    def norns_up():
        ok, _ = repl(5555, "print('VT_UP ' .. tostring(norns.state.name))\n", "VT_UP", 8)
        return ok
    def server_up():
        ok, _ = repl(5556, '("VT_ALIVE " ++ Crone.server.serverRunning).postln;\x1b', "VT_ALIVE true", 8)
        return ok
    # M21: VERDANDI_KILL_WHO=sclang ends sclang.exe itself (a crash of the language: nothing is printed in sclang.log) instead of the server
    who = os.environ.get("VERDANDI_KILL_WHO", "scsynth")
    exe = "sclang.exe" if who == "sclang" else "scsynth.exe"
    try:
        for k in (1, 2, 3):
            up = wait_for(lambda: norns_up() and server_up(), 240)
            result("kill-%d-up" % k, up, "norns and its server answer before the kill (round %d)" % k)
            if not up: break
            r = subprocess.run(["taskkill", "/F", "/IM", exe], capture_output=True, text=True)
            result("kill-%d-done" % k, r.returncode == 0, exe + " ended from outside: " + (r.stdout + r.stderr).strip()[:120])
            if k < 3:
                saw = wait_for(lambda: ("starting everything again (round %d)" % (k + 1)) in text(LOG), 90)
                more = ""
                if not saw:  # (what the processes and the log of sclang say: for a failure that has to be understood from the report alone)
                    try:
                        tl = subprocess.run(["tasklist", "/FO", "CSV", "/NH"], capture_output=True, text=True).stdout
                        more = " | processes: " + " ".join(l.split('","')[0].strip('"') + ":" + l.split('","')[1] for l in tl.splitlines() if any(n in l.lower() for n in ("sclang", "scsynth", "ws-wrapper", "norns", "verdandi")))
                    except Exception as e:
                        more = " | tasklist: %s" % e
                    more += " | sclang.log: " + repr(text(os.path.join(HOME, "logs", "sclang.log"))[-400:])
                result("kill-%d-restarted" % k, saw, "launcher.log says the round was started again (round %d)" % (k + 1) if saw else "no restart in launcher.log: " + repr(text(LOG)[-300:]) + more)
                noted = wait_for(lambda: ("sclang.exe itself ended on its own, exit code" if who == "sclang" else "stopped on its own, exit code") in text(LOG), 5)
                result("kill-%d-logged" % k, noted, "launcher.log names the stop and its exit code")
            else:
                gave = wait_for(lambda: "stopped on its own again" in text(LOG), 60)
                if who == "sclang": gave = gave and "sclang.exe stopped on its own again" in text(LOG)
                result("kill-3-gave-up", gave, "launcher.log says it does not restart again" if gave else "no 'again' line: " + repr(text(LOG)[-300:]))
                time.sleep(15)
                result("kill-3-no-round-4", "starting everything again (round 4)" not in text(LOG), "no fourth round was started")
                result("kill-3-norns-alive", norns_up(), "norns is still running and answers")
                shown = wait_for(lambda: ("sclang keeps stopping" if who == "sclang" else "SuperCollider keeps stopping") in text(NLOG), 30)
                result("kill-3-message", shown, "norns.log has the plain message that it keeps stopping" if shown else "message not in norns.log")
        # the messages of the first two stops reached the norns screen
        n = text(NLOG)
        result("kill-notes", n.count("### sclang (the SuperCollider language) stopped (error" if who == "sclang" else "### SuperCollider stopped (error") >= 2, "norns.log has the restart message of each of the two restarts (on the screen as well)")
        result("kill-done", True, "")
    except Exception as e:
        result("kill-error", False, "%s" % e)
    sys.exit(0)

# VERDANDI_PROBE=tape (M21): a tape recording runs while norns is ended in one of the ways (VERDANDI_TAPE_END: restart = SYSTEM > RESTART, request = the launcher's restart request after a server stop, quit = the quit event,
# shutdown = SLEEP without the tape page's own stop, launcher = the launcher's end at --exit-after). the file is checked by the shell (windows/ci/wav_check.py)
if os.environ.get("VERDANDI_PROBE") == "tape":
    mode = os.environ.get("VERDANDI_TAPE_END", "restart")
    def run(line, want, seconds=30):
        # M30: the console takes one connection at a time and refuses for a moment right after another one closed (WinError 10061): the twins probes already ask again after two seconds. on f599d36 one such refusal
        # between two steps of the reopen check ended the whole check ("asio-error"), and the ASIO zip was not published a third time
        last = None
        for _ in range(8):
            try:
                return repl(5555, line, want, seconds)
            except (ConnectionError, OSError) as e:
                last = e
                time.sleep(2)
        raise last
    try:
        up = False
        for _ in range(100):
            try:
                ok, _t = run("print('VT_UP ' .. tostring(norns.state.name))\n", "VT_UP", 8)
                if ok: up = True; break
            except Exception:
                pass
            time.sleep(2)
        result("tape-up", up, "norns answers (%s)" % mode)
        time.sleep(6)
        ok, tail = run("audio.tape_record_open(_path.tape .. 'm21.wav') audio.tape_record_start() print('VT_REC started')\n", "VT_REC started", 20)
        time.sleep(7)
        ok2, tail2 = run("print('VT_REC2 ' .. tostring(audio.tape_is_recording()))\n", "VT_REC2", 20)
        result("tape-recording", ok and "VT_REC2 true" in tail2, "the tape records: " + tail2.strip()[-30:])
        if mode == "restart":
            try: run("_norns.restart() print('VT_END restart')\n", "VT_END", 10)
            except Exception: pass
        elif mode == "request":
            with open(os.path.join(HOME, ".norns-request-restart"), "w") as f: f.write("1")
        elif mode == "quit":
            try: run("print('VT_END ' .. tostring(_norns.test_quit()))\n", "VT_END", 10)
            except Exception: pass
        elif mode == "shutdown":
            try: run("norns.shutdown() print('VT_END shutdown')\n", "VT_END", 10)
            except Exception: pass
        # (launcher: nothing is sent: the launcher ends norns.exe itself at --exit-after)
        time.sleep(5)
        result("tape-end-asked", True, "norns was ended the way '%s' says" % mode)
    except Exception as e:
        result("tape-error", False, "%s" % e)
    sys.exit(0)

# VERDANDI_PROBE=burst: a fast turning of the drawn knobs (M11): 4000 turns of E1 in a tight Lua loop (what a MIDI encoder can do), then the window gets a few seconds to catch up. the window logs one line
# ("enc display: N turns, M draws, slowest draw ..., a turn waited ... ms in the queue at the most, the last draw ... ms after the first turn") that the CI reads from norns.log
if os.environ.get("VERDANDI_PROBE") == "burst":
    try:
        up = False
        for _ in range(100):
            try:
                ok, _t = repl(5555, "print('VT_UP ' .. tostring(norns.state.name))\n", "VT_UP", 8)
                if ok: up = True; break
            except Exception:
                pass
            time.sleep(2)
        result("burst-up", up, "norns answers")
        time.sleep(5)
        ok, tail = repl(5555, "local t0 = util.time() for i = 1, 4000 do _norns.show_control(2, 1, (i % 2 == 0) and 1 or 1) end print('VT_BURST ' .. 'sent')\n", "VT_BURST sent", 60)
        result("burst-sent", ok, "4000 turns of E1 were sent to the window")
        time.sleep(8)
        result("burst-done", True, "")
    except Exception as e:
        result("burst-error", False, "%s" % e)
    sys.exit(0)

# VERDANDI_PROBE=arc (M13): the virtual arc in the real program. the program runs with VERDANDI_TEST_HOOKS=1. the arc window is opened the way its button does it (window_action "arc"), a picture of it is saved with the LEDs off, a small script
# (windows/ci/arcprobe.lua, seeded in dust/code/arcprobe) draws on the rings and counts the deltas and keys, the window is driven through the functions its mouse events call (a wheel notch, a drag round a ring, a ring press, a turn the way a MIDI-mapped
# encoder sends it), a second picture is saved, the arc is closed and opened again. the results are 'PROBE arc-... ok|FAIL' lines
if os.environ.get("VERDANDI_PROBE") == "arc":
    def run(line, want, seconds=30):
        return repl(5555, line, want, seconds)
    try:
        up = False
        for _ in range(100):
            try:
                ok, _t = run("print('VT_UP ' .. tostring(norns.state.name))\n", "VT_UP", 8)
                if ok: up = True; break
            except Exception:
                pass
            time.sleep(2)
        result("arc-up", up, "norns answers")
        time.sleep(3)
        # the arc window, the way the ARC button opens it; the device must appear in the arc list a moment later
        ok, tail = run("print('VT_OPEN ' .. tostring(_norns.window_action('arc')))\n", "VT_OPEN true", 20)
        result("arc-open", ok, "the ARC action reached the window" if ok else "the window did not take the ARC action: " + repr(tail))
        found = False
        for _ in range(20):
            ok, tail = run("local n = 0 local nm = '' for _, d in pairs(arc.devices) do n = n + 1 nm = d.name end print('VT_ARCS ' .. n .. ' ' .. nm)\n", "VT_ARCS", 8)
            if ok and "VT_ARCS 1 " in tail:
                found = True; break
            time.sleep(1)
        result("arc-device", found, ("the virtual arc is in the arc list: " + tail.strip()[-60:]) if found else "no arc device after the window opened: " + repr(tail))
        # a picture with every LED off
        ok, tail = run("print('VT_SHOT0 ' .. tostring(_norns.arc_test(4, 1, 0)))\n", "VT_SHOT0", 10)
        result("arc-shot-dark", ok and "VT_SHOT0 true" in tail, "the arc window was saved with the LEDs off (arc_window_0.png)")
        # the small script
        ok, tail = run("norns.script.load('/home/we/dust/code/arcprobe/arcprobe.lua') print('VT_LOAD ' .. 'sent')\n", "VT_LOAD sent", 20)
        ready = False
        for _ in range(30):
            ok, tail = run("print('VT_READY ' .. tostring(ARCP and ARCP.ready) .. ' ' .. tostring(ARCP and ARCP.name))\n", "VT_READY", 8)
            if ok and "VT_READY true" in tail:
                ready = True; break
            time.sleep(1)
        result("arc-script", ready, "the script started and found the arc: " + tail.strip()[-70:] if ready else "the script did not start: " + repr(tail))
        time.sleep(1)
        # the window as a mouse drives it: ring 1 one wheel notch (+2), ring 2 a quarter turn round the ring (about +64), ring 3 pressed and let go (a key, no delta), ring 4 turned by 100 ticks the way a mapped encoder does (_norns.arc_turn);
        # ring 1 also gets a mapped turn of 50 on top of its notch: the sum is 52, nothing counted twice
        line = ("_norns.arc_test(1, 1, 100) _norns.arc_test(2, 2, 90) _norns.arc_test(3, 3, 1) _norns.arc_test(3, 3, 0) "
                "print('VT_TURN ' .. tostring(_norns.arc_turn(4, 100)) .. ' ' .. tostring(_norns.arc_turn(1, 50)))\n")
        ok, tail = run(line, "VT_TURN", 20)
        result("arc-input-sent", ok and "VT_TURN true true" in tail, "wheel, drag, ring press and mapped turns were sent to the window: " + tail.strip()[-40:])
        time.sleep(4)
        ok, tail = run("print('VT_RES ' .. table.concat(ARCP.sum, ',') .. ' ' .. table.concat(ARCP.msgs, ',') .. ' [' .. table.concat(ARCP.keys, ' ') .. ']')\n", "VT_RES", 20)
        m = None
        import re
        m = re.search(r"VT_RES (-?\d+),(-?\d+),(-?\d+),(-?\d+) (\d+),(\d+),(\d+),(\d+) \[([^\]]*)\]", tail)
        if m:
            s = [int(m.group(i)) for i in range(1, 5)]; c = [int(m.group(i)) for i in range(5, 9)]; keys = m.group(9)
            result("arc-wheel", s[0] == 52 and c[0] == 2, "ring 1: a wheel notch (+2) and a mapped turn (+50) arrived as %d in %d messages (52 in 2 expected: nothing counted twice)" % (s[0], c[0]))
            result("arc-drag", 60 <= s[1] <= 68, "ring 2: a quarter turn of the pointer round the ring arrived as %d ticks (64 expected, +-4)" % s[1])
            result("arc-press", keys == "3:1 3:0" and s[2] == 0, "ring 3: the press and the release reached the script as keys [%s] and no delta (%d)" % (keys, s[2]))
            result("arc-mapped", s[3] == 100, "ring 4: a mapped turn of 100 ticks arrived as %d" % s[3])
        else:
            result("arc-wheel", False, "no result line: " + repr(tail))
        # the drag up and down (ARC DRAG, Windows 0.10.5), through the functions the mouse events call, with real numbers: ring 1 up 86 points = one lap (1032 ticks, 12 a point), ring 2 down 86 = -1032, ring 3 up 86 with Shift = 258,
        # ring 4 up 20 with Ctrl = 960 (four times), ring 1 again up 200 points, which ends 110 points above the window: the drag goes on there until the release (3432 in all on ring 1). the program logs the state of the drag and of the capture
        ok, tail = run("ARCP.sum = {0, 0, 0, 0} _norns.arc_test(5, 1, 86) _norns.arc_test(5, 2, -86) _norns.arc_test(6, 3, 86) _norns.arc_test(7, 4, 20) _norns.arc_test(5, 1, 200) print('VT_UD sent')\n", "VT_UD sent", 20)
        result("arc-ud-sent", ok and "VT_UD sent" in tail, "five drags up and down were sent to the window: " + tail.strip()[-30:])
        time.sleep(4)
        ok, tail = run("print('VT_UDRES ' .. table.concat(ARCP.sum, ','))\n", "VT_UDRES", 20)
        m = re.search(r"VT_UDRES (-?\d+),(-?\d+),(-?\d+),(-?\d+)", tail)
        if m:
            u = [int(m.group(i)) for i in range(1, 5)]
            result("arc-ud-up", abs(u[0] - 3432) <= 24 and u[0] > 0, "ring 1: 86 points up (1032) and 200 points up, leaving the window (2400) arrived as %d (3432 expected, clockwise)" % u[0])
            result("arc-ud-down", abs(u[1] + 1032) <= 12, "ring 2: 86 points down arrived as %d (-1032 expected, counter-clockwise)" % u[1])
            result("arc-ud-shift", abs(u[2] - 258) <= 6, "ring 3: 86 points up with Shift arrived as %d (258 expected, a quarter)" % u[2])
            result("arc-ud-ctrl", abs(u[3] - 960) <= 12, "ring 4: 20 points up with Ctrl arrived as %d (960 expected, four times)" % u[3])
        else:
            result("arc-ud-up", False, "no result line: " + repr(tail))
        # M59 (docs/port/phase-m59.md): the trail, the key button and ROT, end to end. the window is driven through the functions its mouse events call. LONGEST is the trail (tau 0.4 s), so that it is still running when a press comes
        def sums():
            ok, tail = run("print('VT_SUMS ' .. table.concat(ARCP.sum, ',') .. ' [' .. table.concat(ARCP.keys, ' ') .. ']')\n", "VT_SUMS", 10)
            m = re.search(r"VT_SUMS (-?\d+),(-?\d+),(-?\d+),(-?\d+) \[([^\]]*)\]", tail)
            return ([int(m.group(i)) for i in range(1, 5)], m.group(5)) if m else (None, "")
        # the console answers in a fraction of a second to a second, a LONGEST trail is over in about two: so nothing here is timed from Python. what happens mid-trail is one console line (a flick, a busy wait of 0.25 s in Lua, then the press),
        # and the shape of the trail is read from 0.2 s buckets that the script itself fills
        WAIT = "do local t = os.clock() while os.clock() - t < 0.25 do end end "
        def flick(ring=1, deg=90, then_="", cfg=True):
            # cfg False: the setting is whatever the menu's path left (M60: ARC TRAIL changed while running)
            run("ARCP.sum = {0, 0, 0, 0} ARCP.keys = {} ARCP.b = {} ARCP.t0 = nil " + ("_norns.arc_trail_config(31, 386156) " if cfg else "") + "_norns.arc_test(11, %d, %d) " % (ring, deg) + ((WAIT + then_ + " ") if then_ else "") + "print('VT_FL sent')\n", "VT_FL sent", 10)
        def buckets():
            ok, tail = run("local t = {} for i = 1, 15 do t[i] = ARCP.b[i] or 0 end print('VT_BK ' .. table.concat(t, ','))\n", "VT_BK", 10)
            m = re.search(r"VT_BK (-?\d+(?:,-?\d+){14})", tail)
            return [int(x) for x in m.group(1).split(",")] if m else None
        time.sleep(3)
        # a fast flick and the release: the wheel goes on, fades and stops. 90 degrees round the ring are 64 ticks; the rest is the trail
        flick()
        time.sleep(4)
        bk = buckets()
        sm, _k = sums()
        control = sm[0] if sm else -1
        diffs = bk[1:] if bk else []
        result("arc-trail-runs", bk is not None and control > 64 + 20 and bk[1] > 10 and bk[2] > 0, "after the release the wheel goes on: %r ticks in 0.2 s steps (64 ticks of drag, %d in all)" % (bk, control))
        result("arc-trail-fades", bk is not None and all(diffs[i + 1] <= diffs[i] + 10 for i in range(len(diffs) - 1)) and all(d >= 0 for d in diffs), "the turns fade, none goes back: steps %r" % diffs)
        result("arc-trail-stops", bk is not None and bk[-1] == 0 and bk[-2] == 0 and bk[-3] == 0, "and it stops by itself: the last steps are %r" % (bk and bk[-3:]))
        # a press on the wheel mid-trail stops it at once: the left button (a click on the ring) and the right button (the ring's push)
        def stop_case(name, press, what):
            time.sleep(1.0)
            flick(then_=press)
            time.sleep(2.0)
            a, _k = sums()
            time.sleep(2.0)
            b, _k = sums()
            ok = a is not None and b is not None
            result(name, ok and b[0] == a[0] and control - a[0] >= 15, "%s 0.25 s into the trail: it had turned %s of about %s, %s after (%s then %s)" % (what, ok and a[0], control, "no more turns" if ok and b[0] == a[0] else "MORE TURNS", ok and a[0], ok and b[0]))
        stop_case("arc-trail-stop-left", "_norns.arc_test(12, 1, 0)", "a left click on the ring")
        stop_case("arc-trail-stop-right", "_norns.arc_test(3, 1, 1) _norns.arc_test(3, 1, 0)", "a right click on the ring")
        # a press on the key button is not a press on a wheel: the trail goes on to its end (about the control, which a press on the wheel cuts to a third)
        time.sleep(1.0)
        flick(then_="_norns.arc_test(8, 1, 1) _norns.arc_test(8, 1, 0)")
        time.sleep(4.0)
        b, kk = sums()
        result("arc-trail-button-goes-on", b is not None and b[0] >= control - 40 and "1:1 1:0" in kk, "a press on the key button leaves the trail alone: %s ticks in all (the control had %s), keys [%s]" % (b and b[0], control, kk))
        # closing the arc window mid-trail stops it (and it stays stopped when the window is opened again: the script is on the same port)
        time.sleep(1.0)
        flick(then_="_norns.window_action('arc')")
        time.sleep(1.5)
        a, _k = sums()
        run("_norns.window_action('arc') print('VT_OP sent')\n", "VT_OP sent", 10)
        time.sleep(3.0)
        b, _k = sums()
        result("arc-trail-stop-close", a is not None and b is not None and a[0] == b[0] and control - a[0] >= 15, "closing the window 0.25 s into the trail (%s of about %s) stops it: %s then, after opening it again, %s" % (a and a[0], control, a and a[0], b and b[0]))
        back = False
        for _ in range(15):
            ok, tail = run("local n = 0 local port for _, d in pairs(arc.devices) do n = n + 1 port = d.port end print('VT_BACK2 ' .. n .. ' port ' .. tostring(port))\n", "VT_BACK2", 8)
            if ok and "VT_BACK2 1 port 1" in tail:
                back = True; break
            time.sleep(1)
        # M60 (docs/port/phase-m60.md): ARC TRAIL changed while norns runs reaches the window at once. the owner found it was read only at the start: the menu saved it and the window kept the old step until the next MIDI message or
        # a restart. here the setting is changed the way the menu's page does (the settings module) and nothing else tells the window: OFF gives a flick without a trail, LONGEST one with
        SET = "local S = require('core/midimap_settings') S.set_arc_trail('%s') print('VT_SET sent')\n"
        run(SET % "off", "VT_SET sent", 10)
        time.sleep(1.0)
        flick(cfg=False)
        time.sleep(3.0)
        off_sum, _k = sums()
        run(SET % "longest", "VT_SET sent", 10)
        time.sleep(1.0)
        flick(cfg=False)
        time.sleep(4.0)
        on_sum, _k = sums()
        result("arc-trail-live-off", off_sum is not None and off_sum[0] > 40 and off_sum[0] < 100, "ARC TRAIL set to OFF while running: a flick has no trail (%s ticks, the drag alone is about 64)" % (off_sum and off_sum[0]))
        result("arc-trail-live-on", off_sum is not None and on_sum is not None and on_sum[0] > off_sum[0] + 150, "ARC TRAIL set to LONGEST while running: the next flick trails (%s ticks against %s)" % (on_sum and on_sum[0], off_sum and off_sum[0]))
        # the Push 2's touch notes. the A1 mapping of the PUSH 2 preset is CC 75, whose touch note is 4: a note on is the hand on the wheel, a note off lets it go and the trail runs as after the mouse. the messages are the ones
        # lua/core/midimap.lua gets from midi.lua; the turns come 7 ms apart (a busy wait in Lua, as the Push 2 sends them), through the gain of A1 and the same arc_turn path as a mapped encoder
        run("BW = function(s) local t = os.clock() while os.clock() - t < s do end end PUSHD = {name = 'Ableton Push 2 Live Port', id = 77, port = 77} local mm = require('core/midimap') mm.enabled = true require('core/midimap_settings').select_preset('PUSH 2') print('VT_PS sent')\n", "VT_PS sent", 10)
        def push_gesture(then_="", turns=15, touch_off=True):
            run("ARCP.sum = {0, 0, 0, 0} ARCP.b = {} ARCP.t0 = nil local mm = require('core/midimap') mm.event(PUSHD, {0x90, 4, 127}) for i = 1, %d do mm.event(PUSHD, {0xB0, 75, 5}) BW(0.007) end " % turns
                + ("mm.event(PUSHD, {0x80, 4, 0}) " if touch_off else "") + then_ + " print('VT_PG sent')\n", "VT_PG sent", 15)
        run(SET % "off", "VT_SET sent", 10)
        time.sleep(1.0)
        push_gesture(WAIT)
        time.sleep(3.0)
        poff, _k = sums()
        run(SET % "longest", "VT_SET sent", 10)
        time.sleep(1.0)
        push_gesture()
        time.sleep(4.0)
        pbk = buckets()
        pon, _k = sums()
        pdiffs = pbk[1:] if pbk else []
        result("arc-push-trail-off", poff is not None and poff[0] > 100, "Push 2 encoder with ARC TRAIL OFF: the turns arrive (%s ticks) and the touch ending gives no trail (the drag alone)" % (poff and poff[0]))
        result("arc-push-trail-runs", poff is not None and pon is not None and pon[0] > poff[0] + 150, "Push 2 encoder, touch off at LONGEST: the ring goes on by itself (%s ticks against %s with OFF)" % (pon and pon[0], poff and poff[0]))
        result("arc-push-trail-fades", pbk is not None and sum(pbk[1:]) > 150 and all(pdiffs[i + 1] <= pdiffs[i] + 25 for i in range(len(pdiffs) - 1)) and all(d >= 0 for d in pdiffs) and pbk[-1] == 0 and pbk[-2] == 0, "and it fades and stops by itself: %r ticks in 0.2 s steps" % (pbk,))
        # a new touch stops it at once
        push_gesture(WAIT + "mm.event(PUSHD, {0x90, 4, 127}) mm.event(PUSHD, {0x80, 4, 0})")
        time.sleep(1.5)
        a1, _k = sums()
        time.sleep(2.0)
        b1, _k = sums()
        result("arc-push-trail-stop-touch", pon is not None and a1 is not None and b1 is not None and a1[0] == b1[0] and pon[0] - a1[0] >= 100, "a new touch 0.25 s into the trail stops it: %s ticks (the whole trail made %s), nothing after (%s)" % (a1 and a1[0], pon and pon[0], b1 and b1[0]))
        # a new turn stops it at once
        push_gesture(WAIT + "mm.event(PUSHD, {0xB0, 75, 1})")
        time.sleep(1.5)
        a2, _k = sums()
        time.sleep(2.0)
        b2, _k = sums()
        # M65: a turn the same way is a push on the wheel, not a grab: the flywheel goes on from the coast's speed, so the coast carries on and ends about where it would have. only a touch note on (or a turn the other way, see arc-push-reverse) takes the wheel. this replaces
        # "arc-push-trail-stop-turn" (a turn stopped the trail dead)
        result("arc-push-trail-push-on", pon is not None and a2 is not None and b2 is not None and a2[0] == b2[0] and abs(b2[0] - pon[0]) <= 0.25 * pon[0] + 60, "a new turn the same way 0.25 s into the coast pushes it on: %s ticks in the end (the plain coast made %s), then nothing more (%s)" % (a2 and a2[0], pon and pon[0], b2 and b2[0]))
        # the touch of another encoder does not stop it, and without a touch the turns stop dead as before
        push_gesture(WAIT + "mm.event(PUSHD, {0x90, 5, 127}) mm.event(PUSHD, {0x80, 5, 0})")
        time.sleep(4.0)
        c1, _k = sums()
        result("arc-push-trail-other-touch", pon is not None and c1 is not None and c1[0] >= 0.8 * pon[0], "the touch of another encoder (note 5, A2) leaves A1's trail alone: %s ticks (the control had %s)" % (c1 and c1[0], pon and pon[0]))
        # M65 (docs/port/phase-m65.md): a controller that sends NO touch notes still coasts (the wheel is let go when the turns stop; the touch notes only grab). this replaces M60's "arc-push-no-touch-end" (turns with no touch
        # note off gave no trail): that rule is gone, the touch off is ignored. the gesture has no touch note on and none off
        def push_bare(then_="", turns=15):
            run("ARCP.sum = {0, 0, 0, 0} ARCP.b = {} ARCP.t0 = nil local mm = require('core/midimap') for i = 1, %d do mm.event(PUSHD, {0xB0, 75, 5}) BW(0.007) end " % turns + then_ + " print('VT_PG sent')\n", "VT_PG sent", 15)
        run(SET % "longest", "VT_SET sent", 10)
        time.sleep(1.0)
        push_bare()
        time.sleep(4.0)
        d1, _k = sums()
        result("arc-push-no-touch-notes", poff is not None and d1 is not None and d1[0] > poff[0] + 150, "a controller with no touch notes: the turns coast all the same (%s ticks, the drag alone made %s)" % (d1 and d1[0], poff and poff[0]))
        # the window's log (norns.log) tells what the wheel did: "arc trail: let go, ring 1, number N, T ms after the last turn, flywheel speed V ticks/s (minimum M): COAST started | under the minimum speed", and for the touch notes "touch on ..." and
        # "touch off, ring 1 (ignored), ..."
        def logtext():
            try:
                return open(os.path.join(HOME, "logs", "norns.log"), errors="replace").read()
            except Exception:
                return ""
        def coast_lines():
            return re.findall(r"arc trail: let go, ring 1, number (\d+), (\d+) ms after the last turn, flywheel speed (-?\d+) ticks/s \(minimum (\d+)\): (COAST started|[^\n]*)", logtext())
        def off_lines():
            return re.findall(r"arc trail: touch off, ring 1 \(ignored\), ([^,\n]*), speed at the lift (-?\d+) ticks/s, drawn ring (-?[\d.]+) ticks from the script position", logtext())
        # the drawn ring, frame by frame (the window's own record, CI hook arc_test 15/16): per frame the time in ms, the drawn angle and the script position, both in ticks (sub-tick for the drawn one)
        def rec_start():
            run("_norns.arc_test(15, 1, 0) print('VT_RS sent')\n", "VT_RS sent", 10)
        def rec_stop():
            run("_norns.arc_test(16, 1, 0) print('VT_RE sent')\n", "VT_RE sent", 10)
            pts = []
            for _ in range(20):
                txt = logtext()
                i = txt.rfind("arc test: rec ring")
                seg = txt[i:] if i >= 0 else ""
                j = seg.find("arc test: rec end")
                if j >= 0:
                    pts = [(float(a), float(b), float(c)) for a, b, c in re.findall(r"(-?[\d.]+),(-?[\d.]+),(-?[\d.]+);", seg[:j])]
                    break
                time.sleep(0.5)
            return pts
        def analyse(pts):
            # the speed between frames in ticks/s (frames closer than 2 ms are not used), its biggest change from frame to frame, the biggest step, how far the drawn ring was ever AHEAD of the script position (forward motion)
            t = [q[0] for q in pts]
            x = [q[1] for q in pts]
            sc = [q[2] for q in pts]
            v = []
            for i in range(1, len(pts)):
                if t[i] - t[i - 1] >= 2.0:
                    v.append((t[i], (x[i] - x[i - 1]) / (t[i] - t[i - 1]) * 1000.0, i))
            peak = max([abs(w[1]) for w in v] or [0.0])
            dv = max([abs(v[i][1] - v[i - 1][1]) for i in range(1, len(v))] or [0.0])
            gaps = [t[i] - t[i - 1] for i in range(1, len(pts))]
            return {"n": len(pts), "v": v, "peak": peak, "maxdv": dv, "x": x, "s": sc, "t": t, "maxgap": max(gaps or [0.0]), "end_err": (x[-1] - sc[-1]) if pts else 999.0}
        run(SET % "31", "VT_SET sent", 10)
        time.sleep(1.0)
        # 1: a Push 2 flick and the lift, the touch note off at once. the drawn ring is smooth all the way: the frames come at the display's rate, the speed never dips at the last turn (no seam: the coast begins at the last turn), the ring
        # is never ahead of the script position, and ends exactly on it, which is the sum of the ticks the scripts got
        n0 = len(coast_lines())
        rec_start()
        push_gesture()
        time.sleep(4.5)
        pts = rec_stop()
        smf, _k = sums()
        A = analyse(pts)
        cl = coast_lines()[n0:]
        # the dip: from the moment the speed first passes 80% of the peak, 30 to 250 ms later it stays over 25% of the peak (the coast of tau 0.39 s is about half of its start after 250 ms, and the drawn peak is a little above the coast's start, so the CI run shows 37 to 40%; a rest gap of 100 ms would show as a dip to nothing)
        tp = next((w[0] for w in A["v"] if abs(w[1]) >= 0.8 * A["peak"]), None)
        dip = min([abs(w[1]) for w in A["v"] if tp is not None and tp + 30 <= w[0] <= tp + 250] or [0.0])
        result("arc-push-smooth-flick", A["n"] >= 40 and smf is not None and A["peak"] > 500 and tp is not None and dip >= 0.25 * A["peak"] and A["maxdv"] <= 0.6 * A["peak"] and max(a - b for a, b in zip(A["x"], A["s"])) <= 0.05 and all(A["v"][i][1] >= -0.02 * A["peak"] for i in range(len(A["v"]))),
               "the drawn ring through a flick and its coast: %d frames (largest gap %.0f ms), peak speed %.0f ticks/s, slowest 30 to 250 ms after the peak %.0f, biggest change between two frames %.0f, never ahead of the script by more than %.3f ticks, never backwards; the log: %r" % (A["n"], A["maxgap"], A["peak"], dip, A["maxdv"], max([a - b for a, b in zip(A["x"], A["s"])] or [0]), cl[:2]))
        result("arc-push-smooth-final", A["n"] > 0 and smf is not None and abs(A["end_err"]) < 0.01 and abs(A["s"][-1] - smf[0]) < 0.5, "the drawn ring ends on the script position, which is the sum of the ticks the scripts got: drawn %.3f, script %.0f, the script's own count %s" % (A["x"][-1] if A["n"] else -1, A["s"][-1] if A["n"] else -1, smf and smf[0]))
        result("arc-push-log-lines", len(cl) >= 1 and cl[0][4] == "COAST started" and len(off_lines()) >= 1, "the log has the let go line (%r) and the ignored touch off line (%r)" % (cl[:1], off_lines()[-1:]))
        # 2: the touch note off comes late (100, 160 and 350 ms after the last turn): the same coast, no rest gap, nothing changes with the note (it is ignored)
        def late_case(lag, secs=4.5):
            before = len(off_lines())
            rec_start()
            run("ARCP.sum = {0, 0, 0, 0} ARCP.b = {} ARCP.t0 = nil local mm = require('core/midimap') mm.event(PUSHD, {0x90, 4, 127}) for i = 1, 15 do mm.event(PUSHD, {0xB0, 75, 5}) BW(0.007) end BW(%s) mm.event(PUSHD, {0x80, 4, 0}) print('VT_PG sent')\n" % lag, "VT_PG sent", 15)
            time.sleep(secs)
            pts = rec_stop()
            sm, _k = sums()
            an = analyse(pts)
            tp = next((w[0] for w in an["v"] if abs(w[1]) >= 0.8 * an["peak"]), None)
            dip = min([abs(w[1]) for w in an["v"] if tp is not None and tp + 30 <= w[0] <= tp + 250] or [0.0])
            return sm, an, dip, len(off_lines()) > before
        lates = {}
        for lag in (0.1, 0.16, 0.35):
            sm, an, dip, saw = late_case(lag)
            lates[lag] = sm
            result("arc-push-lag-%d" % int(lag * 1000), sm is not None and poff is not None and sm[0] > poff[0] + 150 and an["peak"] > 500 and dip >= 0.25 * an["peak"] and an["maxdv"] <= 0.6 * an["peak"] and abs(an["end_err"]) < 0.01 and saw,
                   "Push 2 touch off %d ms after the last turn: it coasts all the same (%s ticks against %s for the drag alone), no rest gap (slowest 30 to 250 ms after the peak %.0f of %.0f), the drawn ring ends on the script position (error %.3f), the touch off is in the log (%s)" % (int(lag * 1000), sm and sm[0], poff and poff[0], dip, an["peak"], an["end_err"], saw))
            time.sleep(1.0)
        result("arc-push-m65-same-length", all(lates.get(k) for k in (0.1, 0.16, 0.35)) and max(lates[k][0] for k in lates) - min(lates[k][0] for k in lates) <= 0.25 * max(lates[k][0] for k in lates), "the touch off does not change the coast: %s ticks for touch offs 100, 160 and 350 ms after the last turn" % ([lates[k] and lates[k][0] for k in (0.1, 0.16, 0.35)],))
        # 3: a flick that ends in one small tick still coasts normally
        n0 = len(coast_lines())
        run("ARCP.sum = {0, 0, 0, 0} ARCP.b = {} ARCP.t0 = nil local mm = require('core/midimap') mm.event(PUSHD, {0x90, 4, 127}) for i = 1, 15 do mm.event(PUSHD, {0xB0, 75, 5}) BW(0.007) end BW(0.045) mm.event(PUSHD, {0xB0, 75, 1}) BW(0.1) mm.event(PUSHD, {0x80, 4, 0}) print('VT_PG sent')\n", "VT_PG sent", 15)
        time.sleep(4.5)
        sm_w, _k = sums()
        result("arc-push-m65-weak", sm_w is not None and poff is not None and sm_w[0] > poff[0] + 300, "a flick that ends in one small tick still coasts: %s ticks against %s for the drag alone" % (sm_w and sm_w[0], poff and poff[0]))
        # 4: a held, still finger starts nothing. touch on, no turn for 1.5 s: no frame, no tick, no log line of a coast; and one small turn is under the minimum speed: no coast, no extra ticks
        n0 = len(coast_lines())
        rec_start()
        run("ARCP.sum = {0, 0, 0, 0} ARCP.b = {} ARCP.t0 = nil local mm = require('core/midimap') mm.event(PUSHD, {0x90, 4, 127}) BW(1.5) mm.event(PUSHD, {0x80, 4, 0}) print('VT_PG sent')\n", "VT_PG sent", 15)
        time.sleep(0.5)
        pts = rec_stop()
        sh, _k = sums()
        result("arc-push-held-still", sh == [0, 0, 0, 0] and len(pts) <= 2 and len(coast_lines()) == n0, "a finger held still for 1.5 s gives no trail: sums %s, %d frames drawn, %d coast lines" % (sh, len(pts), len(coast_lines()) - n0))
        run("ARCP.sum = {0, 0, 0, 0} ARCP.b = {} ARCP.t0 = nil local mm = require('core/midimap') mm.event(PUSHD, {0x90, 4, 127}) mm.event(PUSHD, {0xB0, 75, 1}) BW(0.3) mm.event(PUSHD, {0x80, 4, 0}) print('VT_PG sent')\n", "VT_PG sent", 15)
        time.sleep(1.5)
        sl, _k = sums()
        cl = coast_lines()[n0:]
        result("arc-push-slow-no-coast", sl is not None and abs(sl[0]) <= 12 and len(cl) >= 1 and cl[-1][4] != "COAST started", "one small turn: it gives its own ticks only (%s) and no coast: the log says %r" % (sl and sl[0], cl[-1:]))
        # 5: grab. a flick, 0.15 s into the coast a touch note ON: the scripts stop at once (no more ticks, ever), the drawn ring brakes without going past the script position, without a bounce, and lands on it
        rec_start()
        push_gesture("BW(0.15) mm.event(PUSHD, {0x90, 4, 127})", touch_off=False)
        time.sleep(2.0)
        g1, _k = sums()
        time.sleep(2.0)
        g2, _k = sums()
        pts = rec_stop()
        G = analyse(pts)
        # after the script position stops, the drawn speed only falls (no bounce): find the last frame at which the script moved
        last_move = max([i for i in range(1, len(pts)) if pts[i][2] != pts[i - 1][2]] or [0])
        after = [w for w in G["v"] if w[2] > last_move]
        bounce = max([after[i][1] - after[i - 1][1] for i in range(1, len(after))] or [0.0])
        result("arc-push-grab", g1 is not None and g2 is not None and g1[0] == g2[0] and pon is not None and pon[0] - g1[0] >= 100 and max(a - b for a, b in zip(G["x"], G["s"])) <= 0.05 and abs(G["end_err"]) < 0.01 and bounce <= 0.05 * G["peak"] and G["maxdv"] <= 0.6 * G["peak"],
               "a touch on 0.15 s into the coast: the scripts stop at %s ticks (the whole coast makes %s), nothing after (%s); the drawn ring never passes the script position (ahead by at most %.3f ticks), brakes without a bounce (speed up by at most %.0f of %.0f), no jump (biggest change %.0f), ends on it (error %.3f)" % (g1 and g1[0], pon and pon[0], g2 and g2[0], max([a - b for a, b in zip(G["x"], G["s"])] or [0]), bounce, G["peak"], G["maxdv"], G["end_err"]))
        run("local mm = require('core/midimap') mm.event(PUSHD, {0x80, 4, 0}) print('VT_ST sent')\n", "VT_ST sent", 10)
        time.sleep(0.5)
        # 6: grab and reverse. a flick, 0.15 s later the touch note on and 15 turns the other way: the speed passes through zero (one change of direction, no stutter, no jump) and the wheel then coasts the other way; the final
        # position is the script total
        rec_start()
        push_gesture("BW(0.15) mm.event(PUSHD, {0x90, 4, 127}) for i = 1, 15 do mm.event(PUSHD, {0xB0, 75, 123}) BW(0.007) end", touch_off=False)
        time.sleep(5.0)
        r1, _k = sums()
        pts = rec_stop()
        R = analyse(pts)
        sig = [w[1] for w in R["v"] if abs(w[1]) > 0.03 * R["peak"]]
        flips = sum(1 for i in range(1, len(sig)) if (sig[i] > 0) != (sig[i - 1] > 0))
        peak_pos = max(R["s"] or [0])
        result("arc-push-reverse", r1 is not None and R["n"] > 40 and flips == 1 and R["maxdv"] <= 0.75 * R["peak"] and abs(R["end_err"]) < 0.01 and r1[0] < peak_pos - 20 and abs(R["s"][-1] - r1[0]) < 0.5,
               "grab and reverse: the drawn speed changes direction %d time (1 wanted, a stutter would be more), biggest change between two frames %.0f of the peak %.0f, the script went up to %.0f and ended at %s, the drawn ring ends %.3f from it" % (flips, R["maxdv"], R["peak"], peak_pos, r1 and r1[0], R["end_err"]))
        run("local mm = require('core/midimap') mm.event(PUSHD, {0x80, 4, 0}) print('VT_ST sent')\n", "VT_ST sent", 10)
        time.sleep(0.5)
        # 7: a turn that arrives BEFORE the touch note on. a flick, 0.15 s later one turn the other way, 3 ms after it the touch on: the coast is over for the scripts at the turn, nothing is sent after it
        rec_start()
        push_gesture("BW(0.15) mm.event(PUSHD, {0xB0, 75, 123}) BW(0.003) mm.event(PUSHD, {0x90, 4, 127})", touch_off=False)
        time.sleep(2.0)
        t1, _k = sums()
        time.sleep(2.0)
        t2, _k = sums()
        pts = rec_stop()
        T = analyse(pts)
        result("arc-push-turn-before-touch", t1 is not None and t2 is not None and t1[0] == t2[0] and pon is not None and pon[0] - t1[0] >= 100 and abs(T["end_err"]) < 0.01 and T["maxdv"] <= 0.6 * T["peak"],
               "a turn the other way before the touch note on: the scripts stop at %s ticks (the whole coast makes %s) and nothing comes after it (%s), the drawn ring ends %.3f from the script position, biggest change between two frames %.0f of the peak %.0f" % (t1 and t1[0], pon and pon[0], t2 and t2[0], T["end_err"], T["maxdv"], T["peak"]))
        run("local mm = require('core/midimap') mm.event(PUSHD, {0x80, 4, 0}) print('VT_ST sent')\n", "VT_ST sent", 10)
        time.sleep(0.5)
        # 7b: a turn the other way with no touch note at all takes the wheel: the scripts stop at the turn (the new speed is under the minimum, so no coast follows) and the drawn ring brakes smoothly onto the script position
        rec_start()
        push_bare("BW(0.15) mm.event(PUSHD, {0xB0, 75, 123})")
        time.sleep(2.0)
        u1, _k = sums()
        time.sleep(2.0)
        u2, _k = sums()
        pts = rec_stop()
        U = analyse(pts)
        # the turn the other way takes the script position BACK by its own ticks (about 15): the drawn ring, moving on, can be ahead of it by at most that (it does not pass the position the scripts were at when they stopped)
        retreat = 0.0
        top = -1e9
        for q in pts:
            top = max(top, q[2])
            retreat = max(retreat, top - q[2])
        result("arc-push-grab-by-turn", u1 is not None and u2 is not None and u1[0] == u2[0] and pon is not None and pon[0] - u1[0] >= 100 and max(a - b for a, b in zip(U["x"], U["s"])) <= retreat + 0.05 and abs(U["end_err"]) < 0.01 and U["maxdv"] <= 0.6 * U["peak"],
               "a turn the other way, no touch notes: the scripts stop at %s ticks (the whole coast makes %s), nothing after (%s), the drawn ring is never ahead of the script position by more than the script's own step back (%.3f ticks, the step back %.1f) and ends %.3f from it, biggest change between two frames %.0f of the peak %.0f" % (u1 and u1[0], pon and pon[0], u2 and u2[0], max([a - b for a, b in zip(U["x"], U["s"])] or [0]), retreat, U["end_err"], U["maxdv"], U["peak"]))
        # number 64 (no friction): it runs on and on until a new touch ends it (the touch off 100 ms after the last turn changes nothing)
        run("require('core/midimap_settings').set_arc_trail(64) require('core/midimap').changed() print('VT_SET sent')\n", "VT_SET sent", 10)
        time.sleep(1.0)
        sm, an, dip, saw = late_case(0.1, secs=1.5)
        sm2 = sums()[0]
        time.sleep(2.5)
        sm3 = sums()[0]
        result("arc-push-lag-64", sm is not None and sm2 is not None and sm3 is not None and sm3[0] > sm2[0] + 1000 and saw, "number 64, touch off 100 ms after the last turn: the wheel goes on and on (%s then %s ticks 2.5 s later), the touch off is in the log (%s)" % (sm2 and sm2[0], sm3 and sm3[0], saw))
        run("mm = require('core/midimap') mm.event(PUSHD, {0x90, 4, 127}) mm.event(PUSHD, {0x80, 4, 0}) print('VT_ST sent')\n", "VT_ST sent", 10)
        time.sleep(1.0)
        run(SET % "off", "VT_SET sent", 10)
        # M62 (docs/port/phase-m62.md): ARC TRAIL as numbers. 1 is the shortest (0.035 s), 64 has no friction: the wheel turns until it is touched, turned, the window is closed, SHARE ARC changes or a script is loaded. the number
        # is set the way the menu's page does (S.set_arc_trail), the window gets it and its time constant at once
        run(SET % "1", "VT_SET sent", 10)
        time.sleep(1.0)
        flick(cfg=False)
        time.sleep(3.0)
        n1, _k = sums()
        run(SET % "31", "VT_SET sent", 10)
        time.sleep(1.0)
        flick(cfg=False)
        time.sleep(4.0)
        n31, _k = sums()
        result("arc-trail-num1", n1 is not None and n31 is not None and n1[0] < 64 + 60 and n31[0] > n1[0] + 100, "number 1 trails shortly (%s ticks, 64 of them the drag), number 31 much longer (%s)" % (n1 and n1[0], n31 and n31[0]))
        run(SET % "64", "VT_SET sent", 10)
        time.sleep(1.0)
        flick(cfg=False)
        time.sleep(4.5)
        bk64 = buckets()
        s64a, _k = sums()
        time.sleep(2.0)
        s64b, _k = sums()
        result("arc-trail-num64-runs", bk64 is not None and s64a is not None and s64b is not None and all(b > 0 for b in bk64[1:]) and bk64[-1] >= 0.8 * bk64[2] and s64b[0] > s64a[0] + 50, "number 64: no friction, 6.5 s after the release the wheel still turns at its speed: %r ticks in 0.2 s steps, %s then %s ticks" % (bk64, s64a and s64a[0], s64b and s64b[0]))
        def stopped(name, what, a_delay=1.5):
            time.sleep(a_delay)
            a, _k = sums()
            time.sleep(2.0)
            b, _k = sums()
            result(name, a is not None and b is not None and a[0] == b[0], "number 64, %s: the wheel stops (%s ticks, then %s 2 s later)" % (what, a and a[0], b and b[0]))
        run("_norns.arc_test(12, 1, 0) print('VT_ST sent')\n", "VT_ST sent", 10)
        stopped("arc-trail64-stop-left", "a left click on the ring", 1.0)
        flick(cfg=False)
        time.sleep(2.0)
        run("_norns.arc_test(3, 1, 1) _norns.arc_test(3, 1, 0) print('VT_ST sent')\n", "VT_ST sent", 10)
        stopped("arc-trail64-stop-right", "a right click on the ring", 1.0)
        push_gesture()
        time.sleep(2.0)
        run("local mm = require('core/midimap') mm.event(PUSHD, {0x90, 4, 127}) mm.event(PUSHD, {0x80, 4, 0}) print('VT_ST sent')\n", "VT_ST sent", 10)
        stopped("arc-trail64-stop-touch", "a new touch of the Push 2 encoder", 1.0)
        push_gesture()
        time.sleep(2.0)
        run("local mm = require('core/midimap') mm.event(PUSHD, {0xB0, 75, 1}) print('VT_ST sent')\n", "VT_ST sent", 10)
        # M65: at 64 a turn the same way pushes the wheel on (it goes on running); it is taken by a touch note on, a press, closing the window or a script load. replaces "arc-trail64-stop-turn"
        time.sleep(1.5)
        pa, _k = sums()
        time.sleep(2.0)
        pb, _k = sums()
        result("arc-trail64-push-on", pa is not None and pb is not None and pb[0] > pa[0] + 1000, "number 64, a new turn the same way: the wheel goes on running (%s then %s ticks 2 s later)" % (pa and pa[0], pb and pb[0]))
        # and a turn the OTHER way takes the wheel (at 64 too): it stops, nothing more comes, so it can be set to a point
        run("local mm = require('core/midimap') mm.event(PUSHD, {0xB0, 75, 123}) print('VT_ST sent')\n", "VT_ST sent", 10)
        stopped("arc-trail64-stop-by-turn", "a turn of the Push 2 encoder the other way", 1.0)
        flick(cfg=False)
        time.sleep(2.0)
        run("_norns.window_action('arc') print('VT_ST sent')\n", "VT_ST sent", 10)
        time.sleep(1.5)
        a64, _k = sums()
        run("_norns.window_action('arc') print('VT_OP sent')\n", "VT_OP sent", 10)
        for _ in range(15):
            ok, tail = run("local n = 0 local port for _, d in pairs(arc.devices) do n = n + 1 port = d.port end print('VT_BACK3 ' .. n .. ' port ' .. tostring(port))\n", "VT_BACK3", 8)
            if ok and "VT_BACK3 1 port 1" in tail:
                break
            time.sleep(1)
        time.sleep(3.0)
        b64, _k = sums()
        result("arc-trail64-stop-close", a64 is not None and b64 is not None and a64[0] == b64[0], "number 64, the window closed and opened again: the wheel stays stopped (%s then %s ticks)" % (a64 and a64[0], b64 and b64[0]))
        flick(cfg=False)
        time.sleep(1.5)
        run("norns.script.load('/home/we/dust/code/arcprobe/arcprobe.lua') print('VT_LD sent')\n", "VT_LD sent", 20)
        ready = False
        for _ in range(30):
            ok, tail = run("print('VT_READY ' .. tostring(ARCP and ARCP.ready) .. ' ' .. tostring(ARCP and ARCP.name))\n", "VT_READY", 8)
            if ok and "VT_READY true" in tail:
                ready = True; break
            time.sleep(1)
        time.sleep(3.0)
        sc, _k = sums()
        result("arc-trail64-stop-script", ready and sc == [0, 0, 0, 0], "number 64, a script loaded: the new script gets no turn from the old trail (ready %s, sums %s)" % (ready, sc))
        run(SET % "off", "VT_SET sent", 10)
        # M62: ARC KEY. a MIDI button is the arc's round button (key 1): a CC above 0 or a note on is down, 0 or a note off is up. HOLD: down while held. LATCH: each press toggles, the release is ignored. the messages go through the real
        # layer (core/midimap.lua), _norns.arc_key, the window's key button and the key to the script; the window tells what it holds in the log (arc_test 13: key_btn bit 4 is the mapped button, 2 the right click's latch, 1 the left button)
        AKS = "PADD = {name = 'Test Pad', id = 78, port = 78} local mm = require('core/midimap') local S = require('core/midimap_settings') mm.enabled = true S.assign('ak', '%s', %d, 'ANY') S.set('ak', 'mode', '%s') mm.changed() "
        def ak_all():
            try:
                found = re.findall(r"key_btn (\d+) keys_sent (\d+)", open(os.path.join(HOME, "logs", "norns.log"), errors="replace").read())
            except Exception:
                found = []
            return [(int(a), int(b)) for a, b in found]
        def ak_states(n, before):
            # the log is written in chunks: wait until the n new lines are there (up to 10 s) before taking them
            for _ in range(20):
                allv = ak_all()
                if len(allv) >= before + n:
                    break
                time.sleep(0.5)
            return allv[before:before + n]
        def ak_case(kind, num, mode, body, marks):
            D = "mm.event(PADD, {0xB0, %d, 127}) " % num if kind == "cc" else "mm.event(PADD, {0x90, %d, 100}) " % num
            U = "mm.event(PADD, {0xB0, %d, 0}) " % num if kind == "cc" else "mm.event(PADD, {0x80, %d, 0}) " % num
            line = body.replace("D", D).replace("U", U).replace("M", "_norns.arc_test(13, 1, 0) ").replace("R", "_norns.arc_test(9, 1, 0) ")
            before = len(ak_all())
            run("ARCP.keys = {} " + AKS % (kind, num, mode) + line + "print('VT_AK sent')\n", "VT_AK sent", 15)
            time.sleep(1.5)
            _s, kk = sums()
            return kk, ak_states(marks, before)
        kk, st = ak_case("cc", 40, "hold", "D M U M", 2)
        result("arc-key-map-hold", kk == "1:1 1:0" and st == [(4, 1), (0, 0)], "ARC KEY on a CC, HOLD: key 1 down while the device button is held, up at the release: keys [%s], the window held %r" % (kk, st))
        kk, st = ak_case("note", 36, "hold", "D M U M", 2)
        result("arc-key-map-note", kk == "1:1 1:0" and st == [(4, 1), (0, 0)], "ARC KEY on a note, HOLD: note on is down, note off is up: keys [%s], the window held %r" % (kk, st))
        kk, st = ak_case("cc", 40, "latch", "D M U M D M U M", 2)
        # (the log leaves out a line that repeats the one before: the ignored release shows as no new line, and the script got one down and one up in all)
        result("arc-key-map-latch", kk == "1:1 1:0" and st == [(4, 1), (0, 0)], "ARC KEY, LATCH: the first press holds the key, its release is ignored, the next press lets it go: keys [%s], the window held %r" % (kk, st))
        kk, st = ak_case("cc", 40, "hold", "D M _norns.arc_test(8, 1, 1) M _norns.arc_test(8, 1, 0) M U M", 4)
        result("arc-key-map-with-mouse", kk == "1:1 1:0" and st == [(4, 1), (5, 1), (4, 1), (0, 0)], "ARC KEY held, the left mouse button on top and let go, then the device button let go: one down, one up: keys [%s], the window held %r" % (kk, st))
        kk, st = ak_case("cc", 40, "latch", "D M U M R M D M U M R M", 4)
        result("arc-key-map-latch-with-mouse", kk == "1:1 1:0" and st == [(4, 1), (6, 1), (2, 1), (0, 0)], "ARC KEY latched, then the right click latches too, the next device press clears its own latch, the next right click the mouse's: keys [%s], the window held %r" % (kk, st))
        run("ARCP.keys = {} " + AKS % ("cc", 40, "hold") + "print('VT_AK sent')\n", "VT_AK sent", 15)
        flick(then_="local mm = require('core/midimap') mm.event(PADD, {0xB0, 40, 127}) mm.event(PADD, {0xB0, 40, 0})")
        time.sleep(4.0)
        b, kk = sums()
        result("arc-key-map-trail", b is not None and b[0] >= control - 40 and "1:1 1:0" in kk, "a mapped press on the key leaves a trail alone: %s ticks in all (the control had %s), keys [%s]" % (b and b[0], control, kk))
        run("local S = require('core/midimap_settings') S.clear('ak') require('core/midimap').changed() print('VT_AKC sent')\n", "VT_AKC sent", 10)
        run(SET % "off", "VT_SET sent", 10)
        run("require('core/midimap_settings').select_preset('NONE') print('VT_PN sent')\n", "VT_PN sent", 10)
        # the key button through the norns path: the left button is momentary, the right one latches
        run("ARCP.keys = {} _norns.arc_test(8, 1, 1) _norns.arc_test(8, 1, 0) print('VT_K sent')\n", "VT_K sent", 10)
        time.sleep(1.5)
        _s, kk = sums()
        result("arc-key-left", back and kk == "1:1 1:0", "a left click on the key button: key 1 down, key 1 up [%s]" % kk)
        run("ARCP.keys = {} _norns.arc_test(9, 1, 0) print('VT_K sent')\n", "VT_K sent", 10)
        time.sleep(1.5)
        _s, k1 = sums()
        run("_norns.arc_test(9, 1, 0) print('VT_K sent')\n", "VT_K sent", 10)
        time.sleep(1.5)
        _s, k2 = sums()
        result("arc-key-latch", k1 == "1:1" and k2 == "1:1 1:0", "a right click latches the key (down, and nothing else) and the next lets it go: [%s] then [%s]" % (k1, k2))
        # ROT four times: the program sees the same ring numbers, the same turn directions, the same keys at every turn of the window
        per = []
        for r in range(4):
            run("ARCP.sum = {0, 0, 0, 0} ARCP.keys = {} _norns.arc_trail_config(0) _norns.arc_test(1, 1, 100) _norns.arc_test(2, 2, 90) _norns.arc_test(3, 3, 1) _norns.arc_test(3, 3, 0) _norns.arc_test(8, 1, 1) _norns.arc_test(8, 1, 0) print('VT_R sent')\n", "VT_R sent", 10)
            time.sleep(2.0)
            per.append(sums())
            run("_norns.arc_test(4, 1, %d) _norns.arc_test(10, 1, 0) _norns.arc_test(13, 1, 0) print('VT_ROT sent')\n" % (10 + r), "VT_ROT sent", 10)
            time.sleep(1.0)
        same = all(x[0] is not None and x[0][0] == 2 and 60 <= x[0][1] <= 68 and x[0][2] == 0 and x[0][3] == 0 and x[1] == "3:1 3:0 1:1 1:0" for x in per)
        result("arc-rot-same-events", same, "at 0, 90, 180 and 270 degrees the program got the same: %r" % [(x[0], x[1]) for x in per])
        try:
            rots = re.findall(r"arc test: state rot (\d)", open(os.path.join(HOME, "logs", "norns.log"), errors="replace").read())
        except Exception:
            rots = []
        result("arc-rot-turns", rots[-4:] == ["1", "2", "3", "0"], "each ROT click turns the window by 90 degrees and four are a full turn: %r" % rots[-4:])
        # the picture with the LEDs the script drew
        ok, tail = run("print('VT_SHOT1 ' .. tostring(_norns.arc_test(4, 1, 1)))\n", "VT_SHOT1", 10)
        result("arc-shot-lit", ok and "VT_SHOT1 true" in tail, "the arc window was saved with the script's LEDs (arc_window_1.png)")
        # closed and opened again: the device goes and comes back, the script's port is the same
        ok, tail = run("print('VT_CLOSE ' .. tostring(_norns.window_action('arc')))\n", "VT_CLOSE", 10)
        time.sleep(3)
        ok, tail = run("local n = 0 for _ in pairs(arc.devices) do n = n + 1 end print('VT_AFTERCLOSE ' .. n)\n", "VT_AFTERCLOSE", 10)
        result("arc-close", ok and "VT_AFTERCLOSE 0" in tail, "closing the window removes the arc device: " + tail.strip()[-30:])
        ok, tail = run("print('VT_REOPEN ' .. tostring(_norns.window_action('arc')))\n", "VT_REOPEN", 10)
        back = False
        for _ in range(15):
            ok, tail = run("local n = 0 local port for _, d in pairs(arc.devices) do n = n + 1 port = d.port end print('VT_BACK ' .. n .. ' port ' .. tostring(port))\n", "VT_BACK", 8)
            if ok and "VT_BACK 1 port 1" in tail:
                back = True; break
            time.sleep(1)
        result("arc-reopen", back, "opened again: the arc is back on port 1: " + tail.strip()[-30:])
    except Exception as e:
        result("arc-error", False, "%s" % e)
    sys.exit(0)

# VERDANDI_PROBE=share (M57, docs/port/phase-m57.md): SHARE GRID and SHARE ARC in the real program (VERDANDI_TEST_HOOKS=1), with a small OSC client in this file (stdlib only) in the place of a Max for Live device.
# off at the start; a held UDP port 12002 blocks the switch and names the program; on: the window opens, the virtual grid is gone from norns' list, /serialosc/list names the grid (m0000001), LEDs sent to it light the window (_norns.test_vgrid_leds),
# a click in the window arrives as /monome/grid/key, the arc is the same (m0000002, /monome/enc/delta, /monome/enc/key); off gives the devices back to norns; /serialosc/notify hears /serialosc/remove; closing the window ends the share.
# the results are 'PROBE share-... ok|FAIL' lines
if os.environ.get("VERDANDI_PROBE") == "share" or os.environ.get("VERDANDI_PROBE") == "sharereal":
    import re, struct
    def pad(b):
        return b + b"\0" * (4 - len(b) % 4)
    def osc(path, *args):
        tags, data = ",", b""
        for a in args:
            if isinstance(a, int):
                tags += "i"; data += struct.pack(">i", a)
            else:
                tags += "s"; data += pad(a.encode() + b"")
        return pad(path.encode()) + pad(tags.encode()) + data
    def unosc(b):
        path = b[:b.index(b"\0")].decode()
        o = (b.index(b"\0") + 4) & ~3
        tags = b[o:b.index(b"\0", o)].decode()
        o = (b.index(b"\0", o) + 4) & ~3
        out = []
        for t in tags[1:]:
            if t == "i":
                out.append(struct.unpack(">i", b[o:o + 4])[0]); o += 4
            elif t == "f":
                out.append(struct.unpack(">f", b[o:o + 4])[0]); o += 4
            elif t == "s":
                e = b.index(b"\0", o); out.append(b[o:e].decode()); o = (e + 4) & ~3
        return path, out
    def run(line, want, seconds=30):
        return repl(5555, line, want, seconds)
    def lua(line, tag, seconds=10):
        ok, tail = run("print('%s ' .. tostring(%s))\n" % (tag, line), tag, seconds)
        m = re.search(tag + r" (.*)", tail)
        return ok, (m.group(1).strip() if m else tail)
    def status():
        ok, tail = run("print('VT_ST ' .. _norns.share_status():gsub('\\n', ';'))\n", "VT_ST", 10)
        m = re.search(r"VT_ST (.*)", tail)
        return dict(kv.split("=", 1) for kv in (m.group(1).split(";") if m else []) if "=" in kv)
    def drain(sock, seconds=1.0):
        got, end = [], time.time() + seconds
        while time.time() < end:
            sock.settimeout(max(0.05, end - time.time()))
            try:
                got.append(unosc(sock.recvfrom(2048)[0]))
            except (socket.timeout, OSError):
                break
        return got
    def listen():
        c = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        c.bind(("127.0.0.1", 0))
        return c
    def devices(c):
        c.sendto(osc("/serialosc/list", "127.0.0.1", c.getsockname()[1]), ("127.0.0.1", 12002))
        d = {}
        for path, a in drain(c, 1.5):
            if path == "/serialosc/device":
                d[a[0]] = (a[1], a[2])
        return d
    if os.environ.get("VERDANDI_PROBE") == "sharereal":
        # M71 (docs/port/phase-m71.md): SHARE of real grids (a fake 128 and a fake 256, VERDANDI_TEST_HOOKS=1): the same steps as linux/tests/probe_share_real.lua, with this client in the place of the other program.
        # a blocked port names the program, two grids at once, LEDs and keys both ways, removed from scripts and given back, unplug and replug while shared, ten times on and off
        try:
            up = False
            for _ in range(100):
                try:
                    ok, _t = run("print('VT_UP ' .. tostring(norns.state.name))\n", "VT_UP", 8)
                    if ok: up = True; break
                except Exception:
                    pass
                time.sleep(2)
            result("m71-up", up, "norns answers")
            time.sleep(3)
            import json
            lib = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "linux", "tests", "share_lib.lua")).read()
            ok, r = lua("(function() local f = assert(load(%s)) f() return 'loaded' end)()" % json.dumps(lib), "VT_LIB")
            result("m71-lib", ok and r == "loaded", "the helpers are loaded: %r" % r)
            def L(expr, tag="VT_X", seconds=10):
                return lua(expr, tag, seconds)[1]
            def real(name):
                return L("(function() local g = S.by_name('%s') return g and (g.serial .. '|' .. g.state .. '|' .. g.plugged) or 'none|none|none' end)()" % name)
            def leds(i):
                try:
                    return int(L("(S.leds(%d))" % i))
                except ValueError:
                    return -1
            f1 = L("_norns.fake_grid(16, 8, 'fake128')")
            f2 = L("_norns.fake_grid(16, 16, 'fake256')")
            time.sleep(3)
            result("m71-two-real-grids", f1 == "1" and f2 == "2" and L("#S.real()") == "2" and L("S.devices()") == "2", "two real grids are listed: %s %s" % (f1, f2))
            r1, r2 = real("fake128").split("|"), real("fake256").split("|")
            result("m71-off-at-start", r1[1] == "off" and r2[1] == "off", "both SHARE rows are off at the start: %r %r" % (r1, r2))
            ser1, ser2 = r1[0], r2[0]
            result("m71-serials-differ", ser1 != ser2 and ser1.startswith("m1") and ser2.startswith("m1"), "each grid has its own serial: %s %s" % (ser1, ser2))
            L("S.connect('fake128')")
            time.sleep(1)
            L("_norns.fake_grid_key(1, 2, 3, true)"); L("_norns.fake_grid_key(1, 2, 3, false)")
            time.sleep(1)
            result("m71-script-keys-before", L("S.counter") == "2", "a script on the grid gets its keys before sharing (%s)" % L("S.counter"))
            # a program holds 12002: the switch does not turn on and names it
            h = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
            if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
                h.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
            h.bind(("127.0.0.1", 12002))
            r = L("_norns.share_real_set('%s', 1)" % ser1)
            st = real("fake128").split("|")[1]
            result("m71-blocked", r == "-1" and st.startswith("blocked: ") and "python" in st.lower(), "a held port blocks the switch of a grid and names the program (%s, %r)" % (r, st))
            ok, rr = lua("(function() local P = require('core/menu/ports') for _, sc in ipairs(P.sections()) do for _, r in ipairs(sc.rows) do if r.label:find('^SHARE 128') then return r.value .. '|' .. tostring(r.program) .. '|' .. (screen.text_extents(r.label) + screen.text_extents(r.value) + 5) .. '|' .. r.label end end end return 'none' end)()", "VT_RB")
            parts = rr.split("|")
            result("m71-blocked-row", ok and len(parts) == 4 and parts[0] == "blocked" and "python" in parts[1].lower() and float(parts[2]) <= 124, "the row of the grid reads blocked and fits with its name whole (%r)" % (rr,))
            result("m71-blocked-still-script", L("S.has('fake128')") == "true" and L("S.g.device ~= nil") == "true", "a blocked switch leaves the grid with the scripts")
            h.close()
            time.sleep(1)
            r = L("_norns.share_real_set('%s', 1)" % ser1); r2_ = L("_norns.share_real_set('%s', 1)" % ser2)
            time.sleep(1)
            result("m71-two-shared", r == "1" and r2_ == "1" and real("fake128").split("|")[1] == "on" and real("fake256").split("|")[1] == "on", "both grids are shared at once (%s %s)" % (r, r2_))
            result("m71-removed", L("S.devices()") == "0" and L("S.has('fake128')") == "false" and L("S.has('fake256')") == "false" and L("S.g.device ~= nil") == "false", "scripts do not get a shared grid, and a running script keeps running without it")
            result("m71-slot-kept", "fake128" in L("grid.vports[1].name"), "the slot keeps the name of the grid")
            ok, rr = lua("(function() local P = require('core/menu/ports') for _, sc in ipairs(P.sections()) do for _, r in ipairs(sc.rows) do if r.label:find('^SHARE 128') then return r.value .. '|' .. (screen.text_extents(r.label) + screen.text_extents(r.value) + 5) end end end return 'none' end)()", "VT_RO")
            parts = rr.split("|")
            result("m71-on-row", ok and len(parts) == 2 and parts[0] == "on" and float(parts[1]) <= 124, "the row reads on and fits (%r)" % (rr,))
            c = listen()
            dev = devices(c)
            ids = sorted(dev.keys())
            result("m71-list", ids == sorted([ser1, ser2]) and dev[ser1][1] != dev[ser2][1], "/serialosc/list names each grid with its own id and port: %r" % dev)
            c.sendto(osc("/serialosc/notify", "127.0.0.1", c.getsockname()[1]), ("127.0.0.1", 12002))
            gp = {}
            for sid in ids:
                gp[sid] = ("127.0.0.1", dev[sid][1])
                c.sendto(osc("/sys/port", c.getsockname()[1]), gp[sid])
                c.sendto(osc("/sys/host", "127.0.0.1"), gp[sid])
            time.sleep(0.5)
            c.sendto(osc("/monome/grid/led/set", 3, 2, 1), gp[ser1]); c.sendto(osc("/monome/grid/led/set", 5, 4, 1), gp[ser1])
            c.sendto(osc("/monome/grid/led/all", 1), gp[ser2])
            n1 = n2 = -1
            for _ in range(20):
                n1, n2 = leds(1), leds(2)
                if n1 == 2 and n2 == 256:
                    break
                time.sleep(0.5)
            result("m71-leds", n1 == 2 and n2 == 256, "the other program draws on each grid on its own (%s, %s lit)" % (n1, n2))
            drain(c, 0.3)
            L("_norns.fake_grid_key(1, 4, 5, true)"); L("_norns.fake_grid_key(2, 15, 14, true)"); L("_norns.fake_grid_key(1, 4, 5, false)")
            keys = [(p, a) for p, a in drain(c, 2.0) if p.endswith("/grid/key")]
            result("m71-keys-to-other", ("/monome/grid/key", [4, 5, 1]) in keys and ("/monome/grid/key", [15, 14, 1]) in keys and ("/monome/grid/key", [4, 5, 0]) in keys, "keys of a shared grid arrive raw as /monome/grid/key: %r" % keys)
            result("m71-keys-not-to-script", L("S.counter") == "2", "the script gets none of them (%s)" % L("S.counter"))
            # one grid back to norns
            r = L("_norns.share_real_set('%s', 0)" % ser1)
            time.sleep(2)
            result("m71-given-back", r == "0" and L("S.has('fake128')") == "true" and L("S.has('fake256')") == "false" and L("S.g.device ~= nil") == "true", "SHARE off gives the grid back to norns and to its slot (%s)" % r)
            result("m71-leds-cleared", leds(1) == 0 and leds(2) == 256, "the picture of the other program is gone from the grid that went back, the other grid keeps its picture (%s %s)" % (leds(1), leds(2)))
            drain(c, 0.3)
            L("_norns.fake_grid_key(1, 6, 6, true)"); L("_norns.fake_grid_key(1, 6, 6, false)")
            keys = [(p, a) for p, a in drain(c, 1.5) if p.endswith("/grid/key")]
            result("m71-keys-after-back", not keys and L("S.counter") == "4", "after the hand-over the script gets the keys and the other program none (%r, %s)" % (keys, L("S.counter")))
            # unplugged while shared, then plugged in again
            L("_norns.share_real_set('%s', 1)" % ser1)
            time.sleep(1)
            dev = devices(c)
            c.sendto(osc("/serialosc/notify", "127.0.0.1", c.getsockname()[1]), ("127.0.0.1", 12002))
            time.sleep(0.5)
            drain(c, 0.2)
            L("_norns.fake_grid_plug(1, false)")
            got = drain(c, 3.0)
            rem = [a for p, a in got if p == "/serialosc/remove"]
            st = real("fake128").split("|")
            result("m71-unplug", bool(rem) and rem[0][0] == ser1 and st[1] == "on" and st[2] == "0", "an unplugged shared grid: the other program gets /serialosc/remove, the switch stays on (%r, %r)" % (rem, st))
            c.sendto(osc("/serialosc/notify", "127.0.0.1", c.getsockname()[1]), ("127.0.0.1", 12002))
            time.sleep(0.5)
            L("_norns.fake_grid_plug(1, true)")
            got = drain(c, 4.0)
            add = [a for p, a in got if p == "/serialosc/add"]
            st = real("fake128").split("|")
            result("m71-replug", bool(add) and add[0][0] == ser1 and st[1] == "on" and st[2] == "1" and L("S.has('fake128')") == "false", "plugged in again: /serialosc/add, shared again with no restart, still not with scripts (%r, %r)" % (add, st))
            if add:
                gp[ser1] = ("127.0.0.1", add[0][2])
                c.sendto(osc("/sys/port", c.getsockname()[1]), gp[ser1])
                c.sendto(osc("/monome/grid/led/set", 9, 5, 1), gp[ser1])
            time.sleep(1)
            result("m71-led-after-replug", leds(1) == 1, "the other program draws on the grid again (%s)" % leds(1))
            drain(c, 0.2)
            L("_norns.fake_grid_key(1, 7, 7, true)"); L("_norns.fake_grid_key(1, 7, 7, false)")
            keys = [(p, a) for p, a in drain(c, 2.0) if p.endswith("/grid/key")]
            result("m71-keys-after-replug", len(keys) == 2, "keys flow after the replug: %r" % keys)
            # on and off ten times
            L("(function() for i = 1, 10 do _norns.share_real_set('%s', 0) _norns.share_real_set('%s', 1) end _norns.share_real_set('%s', 0) return 1 end)()" % (ser1, ser1, ser1))
            time.sleep(3)
            st = real("fake128").split("|")
            result("m71-ten-times", st[1] == "off" and L("S.devices()") == "1" and L("S.g.device ~= nil") == "true" and leds(1) == 0, "ten times on and off: the grid is with norns once, dark (%r, %s devices)" % (st, L("S.devices()")))
            drain(c, 0.2)
            L("_norns.fake_grid_key(1, 1, 1, true)"); L("_norns.fake_grid_key(1, 1, 1, false)")
            keys = [(p, a) for p, a in drain(c, 1.5) if p.endswith("/grid/key")]
            result("m71-after-ten", not keys and L("S.counter") == "6", "after ten times the script gets the keys (%s) and the other program none (%r)" % (L("S.counter"), keys))
            L("_norns.share_real_set('%s', 0)" % ser2)
            time.sleep(2)
            result("m71-all-off", L("S.devices()") == "2" and leds(2) == 0 and real("fake256").split("|")[1] == "off", "all off: both grids are with norns, dark")
            # M72: the script's picture goes dark the moment SHARE is on (no key press), the other program's lights show as it sends them, the script's picture is back the moment SHARE is off (the script does not redraw)
            L("(function() S.g:all(0) S.g:led(2, 2, 15) S.g:led(3, 3, 8) S.g:led(4, 4, 4) S.g:refresh() return 1 end)()")
            time.sleep(1.5)
            n_script = leds(1)
            r = L("_norns.share_real_set('%s', 1)" % ser1)
            time.sleep(1.0)
            n_dark = leds(1)
            result("m72-dark-at-once", n_script == 3 and r == "1" and n_dark == 0, "the script lit 3 keys; SHARE on, and with no key press the grid is dark (%s lit before, %s after)" % (n_script, n_dark))
            drain(c, 0.2)
            c.sendto(osc("/serialosc/list", "127.0.0.1", c.getsockname()[1]), ("127.0.0.1", 12002))
            lst = [a for p_, a in drain(c, 1.0) if p_ == "/serialosc/device"]
            port1 = [a[2] for a in lst if a[0] == ser1]
            if port1:
                c.sendto(osc("/sys/port", c.getsockname()[1]), ("127.0.0.1", port1[0]))
                c.sendto(osc("/monome/grid/led/set", 9, 5, 1), ("127.0.0.1", port1[0]))
            time.sleep(1.5)
            n_other = leds(1)
            result("m72-other-lights", bool(port1) and n_other == 1, "the other program lights one key and it shows (%s lit)" % n_other)
            r = L("_norns.share_real_set('%s', 0)" % ser1)
            time.sleep(1.5)
            n_back = leds(1)
            result("m72-layout-back", r == "0" and n_back == 3, "SHARE off: the script's 3 keys are lit again at once, without a redraw by the script (%s lit)" % n_back)
            c.close()
        except Exception as e:
            result("m71-error", False, "%s" % e)
        sys.exit(0)
    try:
        up = False
        for _ in range(100):
            try:
                ok, _t = run("print('VT_UP ' .. tostring(norns.state.name))\n", "VT_UP", 8)
                if ok: up = True; break
            except Exception:
                pass
            time.sleep(2)
        result("share-up", up, "norns answers")
        time.sleep(3)
        st = status()
        result("share-off-at-start", st.get("grid") == "off" and st.get("arc") == "off", "both switches are off at the start: %r" % st)
        # a program holds 12002: the switch does not turn on and names it
        h = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
            h.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        h.bind(("127.0.0.1", 12002))
        ok, r = lua("_norns.share_set(0, 1)", "VT_B1")
        st = status()
        result("share-blocked", r == "-1" and st.get("grid", "").startswith("blocked: ") and "python" in st.get("grid", "").lower(), "a held port blocks the switch, with the name of the program (%s, %r)" % (r, st.get("grid")))
        # M70: the row (its label whole at the real font, the value short, the program named in the line under the rows)
        ok, rr = lua("(function() local P = require('core/menu/ports') for _, sc in ipairs(P.sections()) do for _, r in ipairs(sc.rows) do if r.label == 'SHARE GRID' then return r.value .. '|' .. tostring(r.program) .. '|' .. (screen.text_extents(r.label) + screen.text_extents(r.value) + 5) .. '|' .. r.help end end end return 'none' end)()", "VT_RB")
        parts = rr.split("|")
        result("m70-share-blocked-row", ok and len(parts) >= 4 and parts[0] == "blocked" and "python" in parts[1].lower() and float(parts[2]) <= 124 and ("Blocked by " + parts[1]) in parts[3], "the blocked SHARE GRID row reads blocked, fits with its name whole, and its line names the program: %r" % (rr,))
        h.close()
        time.sleep(1)
        # the switch on: the window opens and the device leaves norns
        ok, r = lua("_norns.share_set(0, 1)", "VT_ON")
        on = False
        for _ in range(20):
            st = status()
            if st.get("grid") == "on" and st.get("grid_open") == "1":
                on = True; break
            time.sleep(0.5)
        result("share-on", ok and r == "1" and on, "SHARE GRID on: the window is open: %r" % st)
        ok, rr = lua("(function() local P = require('core/menu/ports') for _, sc in ipairs(P.sections()) do for _, r in ipairs(sc.rows) do if r.label == 'SHARE GRID' then return r.value .. '|' .. (screen.text_extents(r.label) + screen.text_extents(r.value) + 5) end end end return 'none' end)()", "VT_RO")
        parts = rr.split("|")
        result("m70-share-on-row", ok and len(parts) == 2 and parts[0] == "on" and float(parts[1]) <= 124, "the SHARE GRID row reads on and its name is not cut at the real font (width %s of 124)" % (rr,))
        ok, r = lua("(function() local n = 0 for _, d in pairs(grid.devices) do if tostring(d.name):find('^virtual grid') then n = n + 1 end end return n end)()", "VT_NV")
        result("share-hidden", ok and r == "0", "the scripts do not get the virtual grid while it is shared (%s)" % r)
        c = listen()
        dev = devices(c)
        g = dev.get("m0000001")
        result("share-list", g is not None and g[0].startswith("monome") and "virtual" in g[0], "/serialosc/list names the grid: %r" % dev)
        c.sendto(osc("/serialosc/notify", "127.0.0.1", c.getsockname()[1]), ("127.0.0.1", 12002))
        if g:
            gp = ("127.0.0.1", g[1])
            c.sendto(osc("/sys/port", c.getsockname()[1]), gp)
            c.sendto(osc("/sys/host", "127.0.0.1"), gp)
            c.sendto(osc("/sys/info", "127.0.0.1", c.getsockname()[1]), gp)
            info = drain(c, 1.5)
            sz = [a for p, a in info if p == "/sys/size"]
            result("share-info", bool(sz) and sz[0][0] in (8, 16) and any(p == "/sys/id" and a[0] == "m0000001" for p, a in info), "/sys/info answers with the id and the size: %r" % info[:4])
            c.sendto(osc("/monome/grid/led/all", 0), gp)
            c.sendto(osc("/monome/grid/led/set", 3, 4, 1), gp)
            c.sendto(osc("/monome/grid/led/level/set", 5, 1, 9), gp)
            lit = ""
            for _ in range(20):
                ok, t = run("local n, s = _norns.test_vgrid_leds() print('VT_LED ' .. n .. ' ' .. s)\n", "VT_LED", 8)
                lit = t
                if "3,4=15" in t and "5,1=9" in t:
                    break
                time.sleep(0.5)
            result("share-leds", "3,4=15" in lit and "5,1=9" in lit, "LEDs sent over OSC light the window: %s" % lit.strip()[-60:])
            drain(c, 0.2)
            ok, t = lua("_norns.grid_test(1, 3, 2, 1)", "VT_K1")
            ok2, t2 = lua("_norns.grid_test(1, 3, 2, 0)", "VT_K2")
            keys = [(p, a) for p, a in drain(c, 2.0) if p.endswith("/grid/key")]
            result("share-key", ("/monome/grid/key", [3, 2, 1]) in keys and ("/monome/grid/key", [3, 2, 0]) in keys, "a click in the window arrives as /monome/grid/key: %r" % keys)
        # the arc
        ok, r = lua("_norns.share_set(1, 1)", "VT_AON")
        for _ in range(20):
            st = status()
            if st.get("arc") == "on" and st.get("arc_open") == "1":
                break
            time.sleep(0.5)
        result("share-arc-on", r == "1" and st.get("arc") == "on" and st.get("arc_open") == "1" and st.get("grid") == "on", "SHARE ARC on, independent of the grid: %r" % st)
        ok, r = lua("(function() local n = 0 for _ in pairs(arc.devices) do n = n + 1 end return n end)()", "VT_NA")
        result("share-arc-hidden", ok and r == "0", "the scripts do not get the virtual arc while it is shared (%s)" % r)
        dev = devices(c)
        a = dev.get("m0000002")
        result("share-arc-list", a is not None and "arc" in a[0] and "virtual" in a[0] and "m0000001" in dev, "the list has both: %r" % dev)
        if a:
            ap = ("127.0.0.1", a[1])
            c.sendto(osc("/sys/port", c.getsockname()[1]), ap)
            c.sendto(osc("/sys/host", "127.0.0.1"), ap)
            c.sendto(osc("/monome/ring/all", 3), ap)
            c.sendto(osc("/monome/ring/set", 0, 5, 12), ap)
            c.sendto(osc("/monome/ring/range", 1, 2, 9, 7), ap)
            c.sendto(osc("/monome/ring/map", 2, *([4] * 64)) if False else osc("/monome/ring/set", 2, 0, 1), ap)
            drain(c, 0.3)
            lua("_norns.arc_turn(2, 40)", "VT_T")
            lua("_norns.arc_test(3, 3, 1)", "VT_P1")
            lua("_norns.arc_test(3, 3, 0)", "VT_P0")
            got = drain(c, 2.0)
            delta = sum(x[1][1] for x in got if x[0].endswith("/enc/delta") and x[1][0] == 1)
            ekeys = [x[1] for x in got if x[0].endswith("/enc/key")]
            result("share-arc-delta", delta == 40, "a turn of 40 arrives as /monome/enc/delta (%d)" % delta)
            result("share-arc-key", [2, 1] in ekeys and [2, 0] in ekeys, "a ring press arrives as /monome/enc/key: %r" % ekeys)
            # M59 (docs/port/phase-m59.md): the key button, ROT and the trail through SHARE ARC. the newer arc's one button is reported as the key of encoder 0 (/monome/enc/key 0 z): an ASSUMPTION, monome's pages that were
            # readable name the key (norns: key 1) but not the OSC message; the same message as a ring's press, so that a program that reads /enc/key sees it
            def enc_keys(got): return [x[1] for x in got if x[0].endswith("/enc/key")]
            def enc_delta(got, ring): return sum(x[1][1] for x in got if x[0].endswith("/enc/delta") and x[1][0] == ring)
            drain(c, 0.3)
            lua("_norns.arc_test(8, 1, 1)", "VT_B1"); lua("_norns.arc_test(8, 1, 0)", "VT_B0")
            ek = enc_keys(drain(c, 1.5))
            result("share-arc-button", ek == [[0, 1], [0, 0]], "the key button, left click: /monome/enc/key 0 1 then 0 0: %r" % ek)
            lua("_norns.arc_test(9, 1, 0)", "VT_R1"); e1 = enc_keys(drain(c, 1.0))
            lua("_norns.arc_test(9, 1, 0)", "VT_R2"); e2 = enc_keys(drain(c, 1.0))
            result("share-arc-button-latch", e1 == [[0, 1]] and e2 == [[0, 0]], "the key button, right click: the first holds it (0 1), the next lets it go (0 0): %r then %r" % (e1, e2))
            per = []
            for r in range(4):
                drain(c, 0.2)
                lua("_norns.arc_turn(2, 40)", "VT_T"); lua("_norns.arc_test(3, 3, 1)", "VT_P1"); lua("_norns.arc_test(3, 3, 0)", "VT_P0")
                lua("_norns.arc_test(8, 1, 1)", "VT_B1"); lua("_norns.arc_test(8, 1, 0)", "VT_B0")
                got = drain(c, 1.5)
                per.append((enc_delta(got, 1), enc_keys(got)))
                lua("_norns.arc_test(10, 1, 0)", "VT_RT"); drain(c, 0.4)
            result("share-arc-rot", all(x == (40, [[2, 1], [2, 0], [0, 1], [0, 0]]) for x in per), "ROT at 0, 90, 180, 270 degrees: the other program gets the same deltas and keys: %r" % per)
            # the trail. a flick on ring 2 (index 1) with LONGEST; the control runs to its end, a press stops another one, SHARE ARC off or on stops the others
            lua("_norns.arc_trail_config(31, 386156)", "VT_TC") # (M62: number 31 is the old LONGEST)
            drain(c, 0.3)
            lua("_norns.arc_test(11, 2, 90)", "VT_F")
            control = enc_delta(drain(c, 4.0), 1)
            result("share-arc-trail", control > 64 + 20, "a flick and the release: the trail goes on through SHARE ARC (%d ticks, 64 of them the drag)" % control)
            # the console is slower than a trail (see the arc probe): the flick, a busy wait of 0.25 s and the press are one console line
            def mid(then_):
                return "(function() _norns.arc_test(11, 2, 90) local t = os.clock() while os.clock() - t < 0.25 do end " + then_ + " return true end)()"
            drain(c, 0.3)
            lua(mid("_norns.arc_test(12, 2, 0)"), "VT_F")
            first = enc_delta(drain(c, 3.0), 1)
            after = enc_delta(drain(c, 1.5), 1)
            result("share-arc-trail-stop-press", control - first >= 15 and after == 0, "a press on the wheel 0.25 s into the trail (%d of about %d) stops it: %d turns after it" % (first, control, after))
            lua(mid("_norns.arc_test(8, 1, 1) _norns.arc_test(8, 1, 0)"), "VT_F")
            gotb = drain(c, 4.0)
            more = enc_delta(gotb, 1)
            result("share-arc-trail-button", more >= control - 40 and [0, 1] in enc_keys(gotb) and [0, 0] in enc_keys(gotb), "a press on the key button leaves the trail alone (%d ticks in all, the control had %d), keys %r" % (more, control, enc_keys(gotb)))
            # SHARE ARC off mid-trail: the trail does not go on into norns (a script counts what norns gets). M62: with number 64 (no friction) the trail never ends by itself: only the switch can stop it
            lua("_norns.arc_trail_config(64, 0)", "VT_TC64")
            ok, tail = run("norns.script.load('/home/we/dust/code/arcprobe/arcprobe.lua') print('VT_LD sent')\n", "VT_LD sent", 20)
            time.sleep(3)
            ok, tail = run("print('VT_RDY ' .. tostring(ARCP and ARCP.ready))\n", "VT_RDY", 10)
            result("share-arc-script", "VT_RDY true" in tail, "a script is running to count what norns gets: %s" % tail.strip()[-20:])
            drain(c, 3.0)
            run("ARCP.sum = {0, 0, 0, 0} print('VT_Z sent')\n", "VT_Z sent", 10)
            lua(mid("_norns.share_set(1, 0)"), "VT_AOFF")
            for _ in range(20):
                st = status()
                if st.get("arc") == "off":
                    break
                time.sleep(0.5)
            back = False
            for _ in range(20):
                ok, tail = run("local n = 0 for _ in pairs(arc.devices) do n = n + 1 end print('VT_NA2 ' .. n)\n", "VT_NA2", 8)
                if ok and "VT_NA2 1" in tail:
                    back = True; break
                time.sleep(0.5)
            time.sleep(3.5)
            ok, tail = run("print('VT_SUMS2 ' .. table.concat(ARCP.sum, ','))\n", "VT_SUMS2", 10)
            result("share-arc-trail-stop-off", back and "VT_SUMS2 0,0,0,0" in tail, "SHARE ARC off 0.25 s into the trail: norns gets no turn from it afterwards (%s)" % tail.strip()[-20:])
            # SHARE ARC on mid-trail: the window was turning for norns (the script), the switch goes on: the other program gets none of it
            time.sleep(2.0)
            drain(c, 0.3)
            lua(mid("_norns.share_set(1, 1)"), "VT_AON")
            for _ in range(20):
                st = status()
                if st.get("arc") == "on" and st.get("arc_open") == "1":
                    break
                time.sleep(0.5)
            dev2 = devices(c)
            a2 = dev2.get("m0000002")
            if a2:
                ap2 = ("127.0.0.1", a2[1])
                c.sendto(osc("/sys/port", c.getsockname()[1]), ap2)
                c.sendto(osc("/sys/host", "127.0.0.1"), ap2)
            late = enc_delta(drain(c, 3.0), 1)
            result("share-arc-trail-stop-on", a2 is not None and late == 0, "SHARE ARC on mid-trail: the other program gets no turn from it (%d)" % late)
        # off: the devices go back; the program that asked to be told is told
        drain(c, 0.2)
        # (/serialosc/notify is single shot, as in serialosc: the arc coming on used the first one up; ask again)
        c.sendto(osc("/serialosc/notify", "127.0.0.1", c.getsockname()[1]), ("127.0.0.1", 12002))
        time.sleep(0.5)
        lua("_norns.share_set(0, 0)", "VT_OFF")
        told = [x for x in drain(c, 2.0) if x[0] == "/serialosc/remove"]
        result("share-remove", bool(told), "/serialosc/remove arrives when the switch goes off: %r" % told)
        back = False
        for _ in range(20):
            ok, r = lua("(function() local n = 0 for _, d in pairs(grid.devices) do if tostring(d.name):find('^virtual grid') then n = n + 1 end end return n end)()", "VT_NV2")
            if ok and r == "1":
                back = True; break
            time.sleep(0.5)
        result("share-back", back, "the virtual grid is back in norns' list after SHARE GRID goes off (%s)" % r)
        dev = devices(c)
        result("share-list-after", "m0000001" not in dev and "m0000002" in dev, "only the arc is announced now: %r" % dev)
        # closing the window ends the share
        lua("_norns.window_action('arc')", "VT_CLOSE")
        gone = False
        for _ in range(20):
            st = status()
            if st.get("arc") == "off" and st.get("arc_open") == "0":
                gone = True; break
            time.sleep(0.5)
        result("share-close", gone, "closing the arc window ends SHARE ARC: %r" % st)
        time.sleep(1)
        try:
            c.sendto(osc("/serialosc/list", "127.0.0.1", c.getsockname()[1]), ("127.0.0.1", 12002))
            r = drain(c, 1.0)
        except OSError:
            r = []
        probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        if hasattr(socket, "SO_EXCLUSIVEADDRUSE"):
            probe.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        try:
            probe.bind(("127.0.0.1", 12002)); freed = True
        except OSError:
            freed = False
        probe.close()
        result("share-port-free", freed and not r, "with both switches off port 12002 is closed again (%s)" % ("free" if freed else "still held"))
    except Exception as e:
        result("share-error", False, "%s" % e)
    sys.exit(0)

# VERDANDI_PROBE=vgrid (M50 stage 1, docs/port/phase-m50-1.md): the virtual grid on Windows in the real program (VERDANDI_TEST_HOOKS=1), together with two fake grids (a 128 and a 256) as the owner has them. the grid window is opened the way the GRID
# button opens it (window_action "grid"), the device must be listed with its name, serial m0000001 and size, a picture is saved dark, a small script (windows/ci/vgridprobe.lua) lights a diagonal and counts the keys, the window is clicked through the
# function the mouse events call (left button, right button latch, the size buttons), a picture is saved lit, the size files are read, the window is closed and opened again. the results are 'PROBE vgrid-... ok|FAIL' lines
if os.environ.get("VERDANDI_PROBE") == "vgrid":
    import re
    def run(line, want, seconds=30):
        return repl(5555, line, want, seconds)
    def wait_dev(cols, rows, tries=25):
        tail = ""
        for _ in range(tries):
            ok, tail = run("local n, v = 0, 'none' for _, d in pairs(grid.devices) do n = n + 1 if tostring(d.name):find('^virtual grid') then v = d.name .. ' ' .. tostring(d.serial) .. ' ' .. d.cols .. 'x' .. d.rows .. ' port ' .. tostring(d.port) end end print('VT_DEV ' .. n .. ' | ' .. v)\n", "VT_DEV", 8)
            if ok and ("%dx%d" % (cols, rows)) in tail:
                return True, tail
            time.sleep(1)
        return False, tail
    def size_file():
        try:
            with open(os.path.join(HOME, ".vgrid-size")) as f:
                return f.read().strip()
        except Exception as e:
            return "none (%s)" % e
    try:
        up = False
        for _ in range(100):
            try:
                ok, _t = run("print('VT_UP ' .. tostring(norns.state.name))\n", "VT_UP", 8)
                if ok: up = True; break
            except Exception:
                pass
            time.sleep(2)
        result("vgrid-up", up, "norns answers")
        time.sleep(3)
        # the owner's real grids: a 128 and a 256 (fakes that are listed like real ones)
        ok, tail = run("print('VT_G ' .. _norns.fake_grid(16, 8, 'fake 128') .. ' ' .. _norns.fake_grid(16, 16, 'fake 256'))\n", "VT_G", 20)
        time.sleep(3)
        ok, tail = run("local n = 0 for _ in pairs(grid.devices) do n = n + 1 end print('VT_N ' .. n)\n", "VT_N", 10)
        result("vgrid-fakes", ok and "VT_N 2" in tail, "two real grids (fakes) are listed: " + tail.strip()[-20:])
        # the grid window, the way the GRID button opens it
        ok, tail = run("print('VT_OPEN ' .. tostring(_norns.window_action('grid')))\n", "VT_OPEN true", 20)
        result("vgrid-open", ok, "the GRID action reached the window" if ok else "the window did not take the GRID action: " + repr(tail))
        ok, tail = wait_dev(16, 8)
        result("vgrid-device", ok and "virtual grid" in tail and "m0000001" in tail and "VT_DEV 3" in tail, "the virtual grid is listed beside the two real ones, serial m0000001, 128 keys: " + tail.strip()[-60:])
        ok, tail = run("print('VT_SHOT0 ' .. tostring(_norns.grid_test(4, 0, 0, 0)))\n", "VT_SHOT0", 10)
        result("vgrid-shot-dark", ok and "VT_SHOT0 true" in tail, "the grid window was saved with the LEDs off (grid_window_0.png)")
        # the small script
        ok, tail = run("norns.script.load('/home/we/dust/code/vgridprobe/vgridprobe.lua') print('VT_LOAD ' .. 'sent')\n", "VT_LOAD sent", 20)
        ready = False
        for _ in range(30):
            ok, tail = run("print('VT_READY ' .. tostring(GP and GP.ready) .. ' ' .. tostring(GP and GP.name))\n", "VT_READY", 8)
            if ok and "VT_READY true" in tail:
                ready = True; break
            time.sleep(1)
        result("vgrid-script", ready, "the script started and found the virtual grid: " + tail.strip()[-50:] if ready else "the script did not find it: " + repr(tail))
        time.sleep(2)
        ok, tail = run("print('VT_SHOT1 ' .. tostring(_norns.grid_test(4, 0, 0, 1)))\n", "VT_SHOT1", 10)
        result("vgrid-shot-lit", ok and "VT_SHOT1 true" in tail, "the window was saved with the script's LEDs (grid_window_1.png)")
        # the left button on key (3,2): down, up. the script hears x 4, y 3 (1-based)
        run("GP.keys = {} print('VT_CLR')\n", "VT_CLR", 10)
        ok1, _t = run("print('VT_K1 ' .. tostring(_norns.grid_test(1, 3, 2, 1)))\n", "VT_K1", 10)
        time.sleep(1)
        ok2, _t = run("print('VT_K2 ' .. tostring(_norns.grid_test(1, 3, 2, 0)))\n", "VT_K2", 10)
        time.sleep(1)
        ok, tail = run("print('VT_KEYS [' .. table.concat(GP.keys, ' ') .. ']')\n", "VT_KEYS", 10)
        result("vgrid-key", ok and "VT_KEYS [4,3:1 4,3:0]" in tail, "a click on key 4,3 reached the script as a down and an up: " + tail.strip()[-40:])
        # the right button latches a key: it stays down after the click and goes up with the second click
        run("GP.keys = {} print('VT_CLR')\n", "VT_CLR", 10)
        run("_norns.grid_test(2, 5, 1, 1) _norns.grid_test(2, 5, 1, 0) print('VT_R1')\n", "VT_R1", 10)
        time.sleep(1)
        ok, tail = run("print('VT_LATCH [' .. table.concat(GP.keys, ' ') .. ']')\n", "VT_LATCH", 10)
        down_only = ok and "VT_LATCH [6,2:1]" in tail
        run("_norns.grid_test(2, 5, 1, 1) _norns.grid_test(2, 5, 1, 0) print('VT_R2')\n", "VT_R2", 10)
        time.sleep(1)
        ok, tail2 = run("print('VT_LATCH2 [' .. table.concat(GP.keys, ' ') .. ']')\n", "VT_LATCH2", 10)
        result("vgrid-latch", down_only and "VT_LATCH2 [6,2:1 6,2:0]" in tail2, "the right button latches key 6,2 (down stays) and the next right click lets it go: " + tail.strip()[-22:] + " then " + tail2.strip()[-26:])
        # the size buttons: 256, 64, 128. the device is plugged out and in at the new size; the size is kept in the file
        for want, cols, rows, name in ((3, 16, 16, "256"), (1, 8, 8, "64"), (2, 16, 8, "128")):
            run("print('VT_SZ ' .. tostring(_norns.grid_test(3, %d, 0, 0)))\n" % want, "VT_SZ", 10)
            ok, tail = wait_dev(cols, rows)
            kept = size_file()
            result("vgrid-size-" + name, ok and kept == name and "VT_DEV 3" in tail, "the size button %s: the device is %dx%d and the file has %s: %s" % (name, cols, rows, kept, tail.strip()[-50:]))
            time.sleep(2)
        ok, tail = run("print('VT_ADDS ' .. GP.adds .. ' ' .. GP.removes .. ' ' .. GP.port)\n", "VT_ADDS", 10)
        m = re.search(r"VT_ADDS (\d+) (\d+) (\d+)", tail)
        result("vgrid-script-told", bool(m) and int(m.group(1)) >= 3 and int(m.group(2)) >= 3, "the script was told of every size change (adds, removes, port): " + (m.group(0) if m else repr(tail)))
        # closed and opened again: the device goes and comes back, the two real grids stay
        ok, tail = run("print('VT_CLOSE ' .. tostring(_norns.window_action('grid')))\n", "VT_CLOSE", 10)
        time.sleep(3)
        ok, tail = run("local n = 0 for _, d in pairs(grid.devices) do n = n + 1 end print('VT_AFTERCLOSE ' .. n)\n", "VT_AFTERCLOSE", 10)
        result("vgrid-close", ok and "VT_AFTERCLOSE 2" in tail, "closing the window removes only the virtual grid, the two real ones stay: " + tail.strip()[-30:])
        ok, tail = run("print('VT_REOPEN ' .. tostring(_norns.window_action('grid')))\n", "VT_REOPEN", 10)
        ok, tail = wait_dev(16, 8)
        result("vgrid-reopen", ok and "VT_DEV 3" in tail, "opened again: three grids, the virtual one at the saved size: " + tail.strip()[-50:])
        # ten more close/open toggles (five rounds): nothing is left behind, the window is open at the end and the program ends with it open
        for i in range(10):
            run("_norns.window_action('grid') print('VT_RND')\n", "VT_RND", 10)
            time.sleep(2)
        ok, tail = wait_dev(16, 8)
        result("vgrid-rounds", ok and "VT_DEV 3" in tail, "after five more rounds of closing and opening: three grids, the virtual one at 16x8: " + tail.strip()[-50:])
        # ---- stage 2 (docs/port/phase-m50-2.md): the window features the Linux desktop has: ROTATE, Shift hold, Ctrl chord, Esc, focus lost. the window is driven through the functions its mouse and key events call
        import struct
        def png_dims(n):
            try:
                with open(os.path.join(HOME, "grid_window_%d.png" % n), "rb") as f:
                    b = f.read(24)
                return struct.unpack(">II", b[16:24])
            except Exception:
                return (0, 0)
        def rot_file():
            try:
                with open(os.path.join(HOME, ".vgrid-rotation")) as f:
                    return f.read().strip()
            except Exception:
                return "none"
        def keys(clear=False):
            """the keys the script has recorded so far (as one string); with clear=True they are forgotten after they were read"""
            ok, tail = run("print('VT_KS [' .. table.concat(GP.keys, ' ') .. ']')\n", "VT_KS", 10)
            m = re.search(r"VT_KS \[([^\]]*)\]", tail)
            got = m.group(1) if m else "?"
            if clear:
                run("GP.keys = {} GP.times = {} print('VT_KC')\n", "VT_KC", 10)
            return got
        def hook(what, c=0, r=0, v=0):
            run("print('VT_H ' .. tostring(_norns.grid_test(%d, %d, %d, %d)))\n" % (what, c, r, v), "VT_H", 10)
        def click(c, r):
            hook(1, c, r, 1); hook(1, c, r, 0)
        hook(5, 1, 0, 0); hook(5, 2, 0, 0)  # no modifier held
        keys(True)
        # ROTATE: four presses turn the plate 90 degrees each; the device does not change: the same key (3,2) is always 4,3 for the script. a 128 is wide, turned 90 or 270 degrees it stands up
        shape = []
        rkeys = []
        for i in range(5):
            hook(4, 0, 0, 20 + i)
            shape.append(png_dims(20 + i))
            click(3, 2)
            time.sleep(0.5)
            rkeys.append(keys(True))
            if i < 4:
                hook(3, 4, 0, 0)
                time.sleep(1.5)
        wide = lambda d: d[0] > d[1] > 0
        tall = lambda d: 0 < d[0] < d[1]
        files = []
        result("vgrid-w2-rotate", wide(shape[0]) and tall(shape[1]) and wide(shape[2]) and tall(shape[3]) and wide(shape[4]), "ROTATE turns the plate: the window is wide, tall, wide, tall, wide: " + " ".join("%dx%d" % d for d in shape))
        result("vgrid-w2-rotkeys", all(k == "4,3:1 4,3:0" for k in rkeys), "the same click on the device key 4,3 reaches the script at every rotation: " + " | ".join(rkeys))
        # the rotation file: one number, 0 to 3. three presses now: 1, 2, 3
        got = []
        for i in range(3):
            hook(3, 4, 0, 0)
            time.sleep(1.5)
            got.append(rot_file())
        # the size switch while turned: 64 and back to 128 keep the rotation (3 now)
        hook(3, 1, 0, 0)
        ok1, t1 = wait_dev(8, 8)
        f64 = rot_file()
        hook(3, 2, 0, 0)
        ok2, t2 = wait_dev(16, 8)
        f128 = rot_file()
        hook(4, 0, 0, 30)
        d30 = png_dims(30)
        result("vgrid-w2-rotsize", got == ["1", "2", "3"] and ok1 and ok2 and f64 == "3" and f128 == "3" and tall(d30), "the rotation file went 1 2 3 (%s), the size switch kept it (%s %s) and the window is still tall (%dx%d)" % (",".join(got), f64, f128, d30[0], d30[1]))
        hook(3, 4, 0, 0); time.sleep(1.5)  # back to rotation 0
        # Shift: keys clicked while Shift is held are collected (nothing is sent); Shift up sends all their key-downs in one burst; they stay held until the next plain click lets them go (and that click is itself a key)
        keys(True)
        hook(5, 1, 0, 1)
        click(1, 1); click(2, 1)
        time.sleep(0.5)
        k1 = keys()
        hook(5, 1, 0, 0)
        time.sleep(1)
        k2 = keys()
        click(5, 5)
        time.sleep(1)
        k3 = keys()
        result("vgrid-w2-shift", k1 == "" and k2 == "2,2:1 3,2:1" and k3 == "2,2:1 3,2:1 2,2:0 3,2:0 6,6:1 6,6:0", "Shift collects (%r), Shift up sends both key-downs (%r), the next plain click lets them go and is a key itself (%r)" % (k1, k2, k3))
        # Esc lets held keys go
        keys(True)
        hook(5, 1, 0, 1); click(1, 3); hook(5, 1, 0, 0)
        time.sleep(1)
        e1 = keys()
        hook(6, 0, 0, 0)
        time.sleep(1)
        e2 = keys()
        result("vgrid-w2-esc", e1 == "2,4:1" and e2 == "2,4:1 2,4:0", "a Shift-held key stays down (%r) and Esc lets it go (%r)" % (e1, e2))
        # Ctrl: keys clicked while Ctrl is held are staged (nothing is sent); Ctrl up fires them in one batch, holds them 100 ms and lets them all go together. the left click with Ctrl is NOT a latch any more
        keys(True)
        hook(5, 2, 0, 1)
        click(1, 1); click(3, 3); click(5, 5)
        time.sleep(0.5)
        c1 = keys()
        hook(5, 2, 0, 0)
        time.sleep(1.5)
        ok, tail = run("print('VT_CH [' .. table.concat(GP.keys, ' ') .. '] ' .. table.concat(GP.times, ' '))\n", "VT_CH", 10)
        m = re.search(r"VT_CH \[([^\]]*)\] (.*)", tail)
        ck, ts = (m.group(1), [float(x) for x in m.group(2).split()]) if m else ("?", [])
        spread_dn = max(ts[:3]) - min(ts[:3]) if len(ts) >= 6 else 9
        spread_up = max(ts[3:6]) - min(ts[3:6]) if len(ts) >= 6 else 9
        hold = min(ts[3:6]) - max(ts[:3]) if len(ts) >= 6 else -1
        result("vgrid-w2-chord", c1 == "" and ck == "2,2:1 4,4:1 6,6:1 2,2:0 4,4:0 6,6:0" and spread_dn < 0.06 and spread_up < 0.06 and 0.06 < hold < 0.5, "Ctrl stages (%r), Ctrl up fires three key-downs within %.0f ms, holds %.0f ms, lets them go within %.0f ms: %s" % (c1, spread_dn * 1000, hold * 1000, spread_up * 1000, ck))
        # focus lost while keys are pending: nothing is sent, now or when Shift comes up
        keys(True)
        hook(5, 1, 0, 1); click(7, 7)
        hook(7, 0, 0, 0)
        time.sleep(0.5)
        hook(5, 1, 0, 0)
        time.sleep(1)
        f1 = keys()
        result("vgrid-w2-focus", f1 == "", "pending keys are thrown away when the window loses the focus, nothing is sent (%r)" % f1)
        hook(5, 1, 0, 0); hook(5, 2, 0, 0)
        # ---- stage 3 (docs/port/phase-m50-3.md): the switch between a real grid and the virtual grid, the M45 rules, with the owner's setup: a real 128 in slot 1 and a real 256 in slot 2 (the two fakes), the virtual grid opened and closed.
        # the fakes record what they are sent in <home>/fakedev-grid-<n>.log: n = 1 the 128, n = 2 the 256 (they were made first)
        def slots():
            # (the function is sent with every call: a script load clears the globals the console made)
            ok, tail = run("local t, p = {}, {} for i = 1, 4 do t[i] = grid.vports[i].name p[i] = grid.persistent_name(i) end print('VT_SL <' .. table.concat(t, '|') .. '> <' .. table.concat(p, '|') .. '>')\n", "VT_SL", 10)
            m = re.search(r"VT_SL <([^>]*)> <([^>]*)>", tail)
            return (m.group(1), m.group(2)) if m else ("?", "?")
        def led_lines(n):
            try:
                with open(os.path.join(HOME, "fakedev-grid-%d.log" % n), errors="replace") as f:
                    return [int(x) for x in re.findall(r" leds lit=(\d+)", f.read())]
            except Exception:
                return []
        def swkeys():
            ok, tail = run("print('VT_SW [' .. table.concat(SW.keys, ' ') .. ']')\n", "VT_SW", 10)
            m = re.search(r"VT_SW \[([^\]]*)\]", tail)
            return m.group(1) if m else "?"
        def vleds():
            ok, tail = run("print('VT_VL ' .. tostring((_norns.test_vgrid_leds())))\n", "VT_VL", 10)
            m = re.search(r"VT_VL (-?\d+)", tail)
            return int(m.group(1)) if m else -9
        def wait_lit(want_v=None, want_128=None, secs=10):
            # the picture follows the script's redraw: ask again for up to `secs` seconds (the runner can be slow) until it is as wanted
            t0 = time.time()
            while True:
                v = vleds(); l = led_lines(1)
                if (want_v is None or v == want_v) and (want_128 is None or (l and l[-1] == want_128)):
                    return
                if time.time() - t0 > secs:
                    return
                time.sleep(1)
        def toggle():
            run("_norns.window_action('grid') print('VT_TG')\n", "VT_TG", 10)
        # the virtual grid is open now: close it, then the script goes on the real 128 in slot 1
        toggle(); time.sleep(3)
        base, base_p = slots()
        names = base.split("|")
        result("vgrid-w3-base", len(names) == 4 and names[0].startswith("fake 128") and names[1].startswith("fake 256") and names[2] == "none" and names[3] == "none" and base == base_p, "closed: the real 128 is in slot 1 and the real 256 in slot 2 (%s), the saved names are the same" % base)
        ok, tail = run("norns.script.load('/home/we/dust/code/vgridswitch/vgridswitch.lua') print('VT_LOAD3 sent')\n", "VT_LOAD3", 20)
        ready = False
        for _ in range(30):
            ok, tail = run("print('VT_R3 ' .. tostring(SW and SW.ready))\n", "VT_R3", 8)
            if ok and "VT_R3 true" in tail:
                ready = True; break
            time.sleep(1)
        time.sleep(2)
        l128 = led_lines(1); l256 = led_lines(2)
        result("vgrid-w3-script", ready and l128 and l128[-1] == 8, "the script is on the real 128 (port 1) and drew its diagonal there: the 128 has %s lit keys" % (l128[-1] if l128 else "no LED line"))
        run("print('VT_K ' .. tostring(_norns.fake_grid_key(1, 2, 2, true)))\n", "VT_K", 10)
        time.sleep(1)
        k0 = swkeys()
        # open the virtual grid: it takes slot 1; the real 128 moves to the first free slot (3); the real 256 stays in slot 2; the saved names are the ones before; the key held on the 128 is let go for the script; the picture is on the virtual grid
        n256_before = len(led_lines(2))
        toggle(); ok, t = wait_dev(16, 8)
        time.sleep(2)
        so, po = slots()
        want = "virtual grid m0000001|%s|%s|none" % (names[1], names[0])
        result("vgrid-w3-slots", so == want and po == base, "open: the virtual grid is in slot 1, the 256 stays in slot 2, the 128 moved to slot 3 (%s); the saved names are unchanged (%s)" % (so, po))
        k1 = swkeys()
        result("vgrid-w3-keyup", k0 == "3,3:1" and k1 == "3,3:1 3,3:0", "the key held on the 128 was let go for the script when the grid was switched (%r then %r)" % (k0, k1))
        wait_lit(want_v=8, want_128=0)
        l128 = led_lines(1)
        result("vgrid-w3-leds", vleds() == 8 and l128 and l128[-1] == 0 and len(led_lines(2)) == n256_before, "the script's picture is on the virtual grid (%d lit), the 128 that was left is dark (%s), nothing was written to the 256" % (vleds(), l128[-1] if l128 else "?"))
        click(5, 5); time.sleep(1)
        k2 = swkeys()
        result("vgrid-w3-virtualkey", k2 == "3,3:1 3,3:0 6,6:1 6,6:0", "a click on the virtual grid reaches the script on port 1: %r" % k2)
        # what is saved at this moment: the names before the switch, not the virtual grid in slot 1 and the moved 128 in slot 3
        ok, tail = run("norns.state.save() local f = io.open(_path.data .. 'system.state') local t = {} for l in f:lines() do local i, n = l:match(\"^grid%.vports%[(%d)%]%.name = '(.*)'\") if i then t[tonumber(i)] = n end end f:close() print('VT_SAVED <' .. table.concat(t, '|') .. '>')\n", "VT_SAVED", 15)
        m = re.search(r"VT_SAVED <([^>]*)>", tail)
        result("vgrid-w3-saved", bool(m) and m.group(1) == base, "the saved settings while the virtual grid is on are the ones before the switch: %s" % (m.group(1) if m else repr(tail)))
        # close it: the 128 takes slot 1 back, the slots are as before, the picture is copied back to the 128, a key of the 128 reaches the script, the script was told of the grid again
        run("SW.keys = {} print('VT_C3')\n", "VT_C3", 10)
        toggle(); time.sleep(3)
        sc, pc = slots()
        wait_lit(want_128=8)
        l128 = led_lines(1)
        run("_norns.fake_grid_key(1, 0, 0, true) _norns.fake_grid_key(1, 0, 0, false) print('VT_K3')\n", "VT_K3", 10)
        time.sleep(1)
        k3 = swkeys()
        ok, tail = run("print('VT_AD ' .. SW.adds)\n", "VT_AD", 10)
        adds = int(re.search(r"VT_AD (\d+)", tail).group(1)) if re.search(r"VT_AD (\d+)", tail) else -1
        result("vgrid-w3-back", sc == base and pc == base and l128 and l128[-1] == 8 and k3 == "1,1:1 1,1:0" and adds >= 2, "closed: the slots are as before (%s), the picture is copied back to the 128 (%s lit), a key of the 128 reaches the script (%r), the script was told of the grids %d times" % (sc, l128[-1] if l128 else "?", k3, adds))
        # five rounds: the slots are right every time and the 256 is never written to
        n256_before = len(led_lines(2))
        bad_rounds = []
        for i in range(5):
            toggle(); time.sleep(2.5)
            so, po = slots()
            if so != want or po != base:
                bad_rounds.append("open %d: %s / %s" % (i + 1, so, po))
            toggle(); time.sleep(2.5)
            sc, pc = slots()
            if sc != base or pc != base:
                bad_rounds.append("closed %d: %s / %s" % (i + 1, sc, pc))
        result("vgrid-w3-rounds", not bad_rounds and len(led_lines(2)) == n256_before, "five rounds of open and close: the slots are right every time, the 256 was not written to" + (": " + "; ".join(bad_rounds) if bad_rounds else ""))
        # a real grid that is unplugged and plugged in again while the virtual grid is on gets its slot back (the test grid of M43 as a third real grid: slot 4)
        toggle(); time.sleep(3)
        run("print('VT_F ' .. tostring(_norns.test_fake_grid(true)))\n", "VT_F", 15)
        time.sleep(3)
        s1, _p = slots()
        run("print('VT_F ' .. tostring(_norns.test_fake_grid(false)))\n", "VT_F", 15)
        time.sleep(3)
        s2, _p = slots()
        run("print('VT_F ' .. tostring(_norns.test_fake_grid(true)))\n", "VT_F", 15)
        time.sleep(3)
        s3, _p = slots()
        ok, tail = run("local port for _, d in pairs(grid.devices) do if tostring(d.name):find('^fake real grid') then port = d.port end end print('VT_FP ' .. tostring(port))\n", "VT_FP", 10)
        fl = s1.split("|")
        result("vgrid-w3-replug", len(fl) == 4 and fl[3].startswith("fake real grid") and s2 == s1 and s3 == s1 and "VT_FP 4" in tail, "a real grid in slot 4 unplugged and plugged in again is in slot 4 again with the virtual grid on (%s | %s | %s, port %s)" % (s1, s2, s3, tail.strip()[-8:]))
        run("print('VT_F ' .. tostring(_norns.test_fake_grid(false)))\n", "VT_F", 15)
        time.sleep(2)
        # ---- stage 4 (docs/port/phase-m50-4.md): the setting "virtual grid slot" in PARAMS (1 to 4, default 1) with the same rules for any slot; the LED copy only for slot 1
        run("grid.vports[4].name = 'none' grid.update_devices() print('VT_C4')\n", "VT_C4", 10)
        toggle(); time.sleep(3)  # the virtual grid is closed: the real 128 is in slot 1 with the script and its picture
        sb, pb = slots()
        # M53 C1: the entry is gone from PARAMS; the slot is chosen on SYSTEM > DEVICES > GRID, which calls grid.set_virtual_slot (the calls below are what that menu choice does)
        ok, tail = run("local i = params.lookup['virtual_grid_slot'] print('VT_PM ' .. tostring(i ~= nil) .. ' ' .. tostring(grid.vslot))\n", "VT_PM", 10)
        result("vgrid-w4-param", sb == base and "VT_PM false 1" in tail, "there is no 'virtual grid slot' entry in PARAMS any more and the slot is 1 by default: %s (slots %s)" % (tail.strip()[-14:], sb))
        def param_listing():
            ok, tail = run("print('VT_LST <' .. table.concat(require('core/menu/params').listing(), ' / ') .. '>')\n", "VT_LST", 15)
            m = re.search(r"VT_LST <(.*)>", tail)
            return m.group(1) if m else "?"
        def state_slot():
            ok, tail = run("local f = io.open(_path.data .. 'system.state') local v = 'none' if f then for l in f:lines() do local x = l:match('^norns%.state%.grid_virtual_slot = (%d)') if x then v = x end end f:close() end print('VT_ST ' .. v)\n", "VT_ST", 10)
            m = re.search(r"VT_ST (\S+)", tail)
            return m.group(1) if m else "?"
        lst_closed = param_listing()
        result("vgrid-w4-visible", "virtual grid slot" not in lst_closed.split(" / ") and len(lst_closed) > 5, "the PARAMS page has no 'virtual grid slot' entry with the virtual grid CLOSED: " + lst_closed[:200])
        run("grid.set_virtual_slot(2) print('VT_P2')\n", "VT_P2", 10)
        time.sleep(1)
        kept = state_slot()
        result("vgrid-w4-keptnow", kept == "2", "the setting is in system.state at once (no save was asked): %s" % kept)
        sc, pc = slots()
        n256_before = len(led_lines(2))
        run("SW.keys = {} print('VT_C5')\n", "VT_C5", 10)
        toggle(); ok, t = wait_dev(16, 8)
        time.sleep(2.5)
        s4, p4 = slots()
        want4 = "%s|virtual grid m0000001|%s|none" % (names[0], names[1])
        result("vgrid-w4-open", sc == base and s4 == want4 and p4 == base, "setting 2, virtual grid opened: slot 1 is untouched (the real 128 and the script stay), the virtual grid is in slot 2, the 256 of slot 2 moved to slot 3 (%s); the saved names are unchanged (%s)" % (s4, p4))
        lst_open = param_listing()
        result("vgrid-w4-visible-open", "virtual grid slot" not in lst_open.split(" / ") and len(lst_open) > 5, "and with it OPEN: " + lst_open[:200])
        wait_lit(want_v=0, want_128=8)
        l128 = led_lines(1)
        result("vgrid-w4-nocopy", vleds() == 0 and l128 and l128[-1] == 8, "no LED copy for slot 2: the virtual grid has %d lit keys, the real 128 in slot 1 still has its picture (%s lit)" % (vleds(), l128[-1] if l128 else "?"))
        click(5, 5)
        run("_norns.fake_grid_key(1, 4, 4, true) _norns.fake_grid_key(1, 4, 4, false) print('VT_K5')\n", "VT_K5", 10)
        time.sleep(1.5)
        k5 = swkeys()
        result("vgrid-w4-keys", k5 == "5,5:1 5,5:0", "the script on port 1 hears the real 128 (5,5) and not the click on the virtual grid in slot 2: %r" % k5)
        ok, tail = run("norns.state.save() local f = io.open(_path.data .. 'system.state') local t, v = {}, 'none' for l in f:lines() do local i, n = l:match(\"^grid%.vports%[(%d)%]%.name = '(.*)'\") if i then t[tonumber(i)] = n end local x = l:match('^norns%.state%.grid_virtual_slot = (%d)') if x then v = x end end f:close() print('VT_SAVED4 <' .. table.concat(t, '|') .. '> ' .. v)\n", "VT_SAVED4", 15)
        m = re.search(r"VT_SAVED4 <([^>]*)> (\S+)", tail)
        result("vgrid-w4-saved", bool(m) and m.group(1) == base and m.group(2) == "2", "the saved settings while it is on at slot 2: the slots before (%s) and the setting 2 (%s)" % (m.group(1) if m else "?", m.group(2) if m else "?"))
        # changed while it is on: it goes back where it was and takes the new slot at once. 1: it takes slot 1 (the real 128 to slot 3); 3: slot 3 is free, nothing moves
        run("grid.set_virtual_slot(1) print('VT_P1')\n", "VT_P1", 10)
        time.sleep(2.5)
        sl1, _p = slots()
        run("grid.set_virtual_slot(3) print('VT_P3')\n", "VT_P3", 10)
        time.sleep(2.5)
        sl3, pl3 = slots()
        ok, tail = run("local port for _, d in pairs(grid.devices) do if tostring(d.name):find('^virtual grid') then port = d.port end end print('VT_VP ' .. tostring(port))\n", "VT_VP", 10)
        result("vgrid-w4-live", sl1 == "virtual grid m0000001|%s|%s|none" % (names[1], names[0]) and sl3 == "%s|%s|virtual grid m0000001|none" % (names[0], names[1]) and pl3 == base and "VT_VP 3" in tail, "changed while on: 1 gives (%s), 3 gives (%s) with nothing moved and the saved names unchanged (%s)" % (sl1, sl3, pl3))
        run("grid.set_virtual_slot(2) print('VT_P2')\n", "VT_P2", 10)
        time.sleep(2)
        toggle(); time.sleep(3)
        sx, px = slots()
        result("vgrid-w4-back", sx == base and px == base, "closed: the slots are as before (%s)" % sx)
        # the restart: the setting 3 is chosen with the virtual grid closed, system.state has it, and what core/state.lua does at the start (read the file, load the setting, clear the script: the PARAMS list is made again) gives 3
        run("grid.set_virtual_slot(3) print('VT_P3c')\n", "VT_P3c", 10)
        time.sleep(1)
        kept3 = state_slot()
        ok, tail = run("local ok, err = pcall(function() norns.state.grid_virtual_slot = nil grid.vslot = 1 dofile(_path.data .. 'system.state') grid.clean_virtual_names() grid.load_virtual_slot() norns.script.clear() end) print('VT_RS ' .. tostring(ok) .. ' ' .. tostring(grid.vslot) .. ' ' .. tostring(err))\n", "VT_RS", 20)
        result("vgrid-w4-restore", kept3 == "3" and "VT_RS true 3 " in tail, "the setting 3 is in the file (%s) and after the start-up steps (file read, setting loaded, script cleared) the setting is 3: %s" % (kept3, tail.strip()[-30:]))
        run("grid.set_virtual_slot(1) print('VT_P1')\n", "VT_P1", 10)
        toggle(); ok, t = wait_dev(16, 8)  # the window is open again for the end of the run
    except Exception as e:
        result("vgrid-error", False, "%s" % e)
    sys.exit(0)

# VERDANDI_PROBE=m66 (M66, docs/port/phase-m66.md): the four look colours (GRID LEDS, GRID, ARC LEDS, ARC) and the places of the grid and arc windows, in the real program (VERDANDI_TEST_HOOKS=1): the rows of the THEME page, the
# defaults, the pictures of both windows with the default colours and with new ones (read back from the saved PNG), ui.conf, a preset that carries the four colours, an old preset that does not, the place of each window
# saved when the owner moves it (the hook _norns.pane_test), put back when the window is closed and opened, moved back onto a screen when it was left far off every screen, kept when the size or ROT changes, and RESET WINDOWS.
# the results are 'PROBE m66-... ok|FAIL' lines
if os.environ.get("VERDANDI_PROBE") == "m66":
    import struct, zlib
    def run(line, want, seconds=30):
        return repl(5555, line, want, seconds)
    def read_png(path):
        with open(path, "rb") as f:
            data = f.read()
        pos, idat, w, h, ctype = 8, b"", 0, 0, 6
        while pos < len(data):
            n, kind = struct.unpack(">I4s", data[pos:pos + 8])
            body = data[pos + 8:pos + 8 + n]
            if kind == b"IHDR":
                w, h, depth, ctype = struct.unpack(">IIBB", body[:10])
            elif kind == b"IDAT":
                idat += body
            pos += 12 + n
        bpp = 4 if ctype == 6 else 3
        raw = zlib.decompress(idat)
        stride = w * bpp
        rows, prev = [], bytearray(stride)
        i = 0
        for _ in range(h):
            ft = raw[i]; line = bytearray(raw[i + 1:i + 1 + stride]); i += 1 + stride
            for x in range(stride):
                a = line[x - bpp] if x >= bpp else 0
                b = prev[x]
                c = prev[x - bpp] if x >= bpp else 0
                if ft == 1: line[x] = (line[x] + a) & 255
                elif ft == 2: line[x] = (line[x] + b) & 255
                elif ft == 3: line[x] = (line[x] + ((a + b) >> 1)) & 255
                elif ft == 4:
                    p = a + b - c; pa, pb, pc = abs(p - a), abs(p - b), abs(p - c)
                    pr = a if pa <= pb and pa <= pc else (b if pb <= pc else c)
                    line[x] = (line[x] + pr) & 255
            rows.append(line); prev = line
        return w, h, rows, bpp
    def pixel(png, fx, fy):
        """the colour (r, g, b) at the fraction fx, fy of the picture; the picture is BGRA (cairo) or RGB"""
        w, h, rows, bpp = png
        x = min(w - 1, max(0, int(fx * w))); y = min(h - 1, max(0, int(fy * h)))
        p = rows[y][x * bpp:x * bpp + bpp]
        return (p[2], p[1], p[0]) if bpp == 4 else (p[0], p[1], p[2])
    def near(c, want, tol):
        return all(abs(a - b) <= tol for a, b in zip(c, want))
    def hexc(s):
        return (int(s[0:2], 16), int(s[2:4], 16), int(s[4:6], 16))
    def grid_png(n):
        run("print('VT_S ' .. tostring(_norns.grid_test(4, 0, 0, %d)))\n" % n, "VT_S", 10)
        return read_png(os.path.join(HOME, "grid_window_%d.png" % n))
    def arc_png(n):
        run("print('VT_S ' .. tostring(_norns.arc_test(4, 1, %d)))\n" % n, "VT_S", 10)
        return read_png(os.path.join(HOME, "arc_window_%d.png" % n))
    # (the grid: 16 x 8 is 780 x 478 units; key (1,1) is lit by the script's diagonal and centred at 60, 60; the plate's strip left of the keys at x 31, its middle at y 214.
    # the arc: 688 x 240 units; the box's strip left of ring 1 at x 16, y 104)
    def grid_at(png, ux, uy):
        w, h = png[0], png[1]
        s = min(w / 780.0, h / 478.0); ox, oy = (w - 780 * s) / 2, (h - 478 * s) / 2
        return pixel(png, (ox + ux * s) / w, (oy + uy * s) / h)
    def arc_at(png, ux, uy):
        w, h = png[0], png[1]
        s = min(w / 688.0, h / 240.0); ox, oy = (w - 688 * s) / 2, (h - 240 * s) / 2
        return pixel(png, (ox + ux * s) / w, (oy + uy * s) / h)
    def report(tok):
        run("print('VT_PR ' .. tostring(_norns.pane_test(3, 0, 0, %d)))\n" % tok, "VT_PR", 10)
        time.sleep(1.2)
        try:
            txt = open(os.path.join(HOME, "pane_report.log"), errors="replace").read()
        except Exception:
            txt = ""
        found = re.findall(r"pane report %d: (.*)" % tok, txt)
        out = {}
        if found:
            for name, a in re.findall(r"(\w+)=(\S+)", found[-1]):
                m = re.match(r"(-?\d+),(-?\d+),(\d+)x(\d+)$", a)
                m68 = re.match(r"(\d+)x(\d+)@(\d+)x(\d+)$", a) or re.match(r"(\d+)x(\d+)$", a)  # M68: grid_size=WxH@UWxUH, grid_u=UWxUH, usable=WxH
                if m: out[name] = tuple(int(v) for v in m.groups())
                elif m68: out[name] = tuple(int(v) for v in m68.groups())
                else:
                    m = re.match(r"(-?\d+),(-?\d+)$", a)
                    out[name] = tuple(int(v) for v in m.groups()) if m else ((int(a),) if re.match(r"\d+$", a) else None)
        return out
    def conf(name):
        try:
            t = open(os.path.join(HOME, name), errors="replace").read()
        except Exception:
            return None
        m = re.search(r"x=(-?\d+)", t); n = re.search(r"y=(-?\d+)", t)
        return (int(m.group(1)), int(n.group(1))) if m and n else "?"
    def conf_sz(name):  # M68: the size the file holds: (w, h, uw, uh), or None
        try:
            t = open(os.path.join(HOME, name), errors="replace").read()
        except Exception:
            return None
        v = [re.search(r"(?m)^%s=(\d+)" % k, t) for k in ("w", "h", "uw", "uh")]
        return tuple(int(m.group(1)) for m in v) if all(v) else None
    def toggle(which):
        run("print('VT_T ' .. tostring(_norns.window_action('%s')))\n" % which, "VT_T", 10)
        time.sleep(2.5)
    try:
        up = False
        for _ in range(100):
            try:
                ok, _t = run("print('VT_UP ' .. tostring(norns.state.name))\n", "VT_UP", 8)
                if ok: up = True; break
            except Exception:
                pass
            time.sleep(2)
        result("m66-up", up, "norns answers")
        time.sleep(3)
        # the rows of the THEME page and the defaults
        ok, tail = run("print('VT_ROWS ' .. table.concat(require('core/menu/box').rows(), ','))\n", "VT_ROWS", 10)
        want = "GRID LEDS,GRID,ARC LEDS,ARC,STYLE,PIXEL LOOK,PRESET,NORNS,KEYS,ENCODERS,BUTTONS,FONT,SAVE,RESET WINDOWS"
        result("m66-rows", ok and ("VT_ROWS " + want) in tail, "the THEME rows: " + tail.strip()[-110:])
        ok, tail = run("local u = require('core/ui_settings') print('VT_DEF ' .. u.state.grid_leds .. ' ' .. u.state.grid_box .. ' ' .. u.state.arc_leds .. ' ' .. u.state.arc_box)\n", "VT_DEF", 10)
        result("m66-defaults", ok and "VT_DEF FFC21A DEDFE1 FF7FB0 17121C" in tail, "the defaults (GRID LEDS, GRID, ARC LEDS, ARC): " + tail.strip()[-40:])
        ok, tail = run("local u = require('core/menu/ui') print('VT_SCR ' .. table.concat(u.rows(), ','))\n", "VT_SCR", 10)
        result("m66-screen-rows", ok and "ARC" not in tail.split("VT_SCR")[-1], "the SCREEN page has no arc rows: " + tail.strip()[-70:])
        # both windows and the script that lights the grid's diagonal
        run("print('VT_O1 ' .. tostring(_norns.window_action('grid')))\n", "VT_O1 true", 20)
        run("print('VT_O2 ' .. tostring(_norns.window_action('arc')))\n", "VT_O2 true", 20)
        time.sleep(3)
        run("norns.script.load('/home/we/dust/code/vgridprobe/vgridprobe.lua') print('VT_LOAD sent')\n", "VT_LOAD sent", 20)
        ready = False
        for _ in range(30):
            ok, tail = run("print('VT_READY ' .. tostring(GP and GP.ready))\n", "VT_READY", 8)
            if ok and "VT_READY true" in tail:
                ready = True; break
            time.sleep(1)
        time.sleep(2)
        result("m66-script", ready, "the script found the virtual grid")
        # the automatic places: nothing saved yet, no files
        r1 = report(1)
        result("m66-auto", r1.get("grid") is not None and r1.get("arc") is not None and r1.get("grid_saved") is None and r1.get("arc_saved") is None and conf("grid-window.conf") is None and conf("arc-window.conf") is None,
               "both windows open on the automatic places, nothing saved, no files: %r" % r1)
        # the pictures with the default colours
        g0 = grid_png(61); a0 = arc_png(61)
        pl, key = grid_at(g0, 31, 214), grid_at(g0, 60, 60)
        result("m66-grid-default", near(pl, hexc("DEDFE1"), 4) and key[0] >= 230 and key[1] >= 200 and key[2] <= 180, "the default grid: plate %r (wanted about #DEDFE1), lit key %r (amber)" % (pl, key))
        bx = arc_at(a0, 16, 104)
        result("m66-arc-default", near(bx, hexc("17121C"), 4), "the default arc box %r (wanted about #17121C)" % (bx,))
        # a new colour for each: live in the pictures, saved in ui.conf
        run("local u = require('core/ui_settings') u.set_look('grid_leds', '00FF40') u.set_look('grid_box', '3050A0') u.set_look('arc_leds', 'FFFF00') u.set_look('arc_box', '204060') print('VT_SET sent')\n", "VT_SET sent", 10)
        time.sleep(2)
        g1 = grid_png(62); a1 = arc_png(62)
        pl, key = grid_at(g1, 31, 214), grid_at(g1, 60, 60)
        result("m66-grid-live", near(pl, hexc("3050A0"), 4) and key[1] >= 200 and key[0] <= 60, "GRID #3050A0 and GRID LEDS #00FF40 applied at once: plate %r, lit key %r (green)" % (pl, key))
        bx = arc_at(a1, 16, 104)
        result("m66-arc-live", near(bx, hexc("204060"), 4), "ARC #204060 applied at once: box %r" % (bx,))
        try:
            ui_conf = open(os.path.join(HOME, "ui.conf"), errors="replace").read()
        except Exception:
            ui_conf = ""
        result("m66-ui-conf", all(s in ui_conf for s in ("grid_leds=00FF40", "grid_box=3050A0", "arc_leds=FFFF00", "arc_box=204060")), "ui.conf has the four colours: %r" % ui_conf[-120:])
        # a preset carries them; a colour changed after it is given back by choosing it
        run("local b = require('core/box_settings') print('VT_SAVE ' .. tostring(b.save_look('m66probe')))\n", "VT_SAVE true", 10)
        pf = ""
        try:
            pf = open(os.path.join(HOME, "box-presets", "m66probe.box"), errors="replace").read()
        except Exception:
            pass
        result("m66-preset-file", all(s in pf for s in ("grid_leds=00FF40", "grid_box=3050A0", "arc_leds=FFFF00", "arc_box=204060")), "the saved look has the four colours: %r" % pf[-130:])
        run("local u = require('core/ui_settings') u.set_look('grid_leds', 'FFC21A') u.set_look('grid_box', 'DEDFE1') u.set_look('arc_leds', 'FF7FB0') u.set_look('arc_box', '17121C') print('VT_BACK sent')\n", "VT_BACK sent", 10)
        time.sleep(2)
        g2 = grid_png(63)
        result("m66-preset-default-again", near(grid_at(g2, 31, 214), hexc("DEDFE1"), 4), "the defaults were put back: plate %r" % (grid_at(g2, 31, 214),))
        ok, tail = run("local b = require('core/box_settings') local u = require('core/ui_settings') print('VT_SEL ' .. tostring(b.select_look('m66probe')) .. ' ' .. u.state.grid_leds .. ' ' .. u.state.grid_box .. ' ' .. u.state.arc_leds .. ' ' .. u.state.arc_box .. ' ' .. b.label())\n", "VT_SEL", 10)
        time.sleep(2)
        g3 = grid_png(64); a3 = arc_png(64)
        result("m66-preset-load", ok and "VT_SEL true 00FF40 3050A0 FFFF00 204060 m66probe" in tail and near(grid_at(g3, 31, 214), hexc("3050A0"), 4) and near(arc_at(a3, 16, 104), hexc("204060"), 4), "choosing the look sets the four colours and both windows show them: %s, plate %r" % (tail.strip()[-70:], grid_at(g3, 31, 214)))
        # an old look (no four colours) loads as before and leaves them as they are
        run("local f = io.open('/home/we/box-presets/m66old.box', 'w') f:write('verdandi-box=1\\nname=m66old\\nbox=2C2E33\\nkeys=444853\\nencoders=5D6270\\nbuttons=3A3D45\\nfont=E4E6EA\\n') f:close() require('core/box_settings').reload_looks() print('VT_OLD sent')\n", "VT_OLD sent", 10)
        ok, tail = run("local b = require('core/box_settings') local u = require('core/ui_settings') print('VT_OSEL ' .. tostring(b.select_look('m66old')) .. ' ' .. b.state.colours.box .. ' ' .. u.state.grid_leds .. ' ' .. u.state.grid_box .. ' ' .. u.state.arc_leds .. ' ' .. u.state.arc_box)\n", "VT_OSEL", 10)
        result("m66-old-preset", ok and "VT_OSEL true 2C2E33 00FF40 3050A0 FFFF00 204060" in tail, "an old look loads and the four colours stay: " + tail.strip()[-60:])
        # back to the defaults for the rest
        run("local u = require('core/ui_settings') u.set_look('grid_leds', 'FFC21A') u.set_look('grid_box', 'DEDFE1') u.set_look('arc_leds', 'FF7FB0') u.set_look('arc_box', '17121C') require('core/box_settings').select_look('MAC') print('VT_BACK sent')\n", "VT_BACK sent", 10)
        # ---- the places of the windows
        run("print('VT_M1 ' .. tostring(_norns.pane_test(1, 211, 143, 0)))\n", "VT_M1", 10)
        run("print('VT_M2 ' .. tostring(_norns.pane_test(2, 433, 301, 0)))\n", "VT_M2", 10)
        time.sleep(2)
        r2 = report(2)
        result("m66-pos-saved", r2.get("grid_saved") == (211, 143) and r2.get("arc_saved") == (433, 301) and conf("grid-window.conf") == (211, 143) and conf("arc-window.conf") == (433, 301),
               "each window's place is saved in its own file: grid %r arc %r (%r)" % (conf("grid-window.conf"), conf("arc-window.conf"), r2))
        # closed and opened again: they open where they were left
        toggle("grid"); toggle("arc"); toggle("grid"); toggle("arc")
        r3 = report(3)
        result("m66-pos-restored", r3.get("grid") is not None and r3["grid"][:2] == (211, 143) and r3.get("arc") is not None and r3["arc"][:2] == (433, 301), "closed and opened again they are where the owner left them: %r" % r3)
        # the size button: the same top left corner
        run("print('VT_SZ ' .. tostring(_norns.grid_test(3, 3, 0, 0)))\n", "VT_SZ", 10)
        time.sleep(3)
        r4 = report(4)
        result("m66-pos-size", r4.get("grid") is not None and r4["grid"][:2] == (211, 143) and (r4["grid"][2:] != r3["grid"][2:]), "a new grid size keeps the top left corner: %r then %r" % (r3.get("grid"), r4.get("grid")))
        run("print('VT_SZ ' .. tostring(_norns.grid_test(3, 2, 0, 0)))\n", "VT_SZ", 10)
        time.sleep(3)
        # a place far off every screen: moved back onto a screen when it opens (and the file keeps what the owner left)
        run("print('VT_M1 ' .. tostring(_norns.pane_test(1, 20000, 15000, 0)))\n", "VT_M1", 10)
        time.sleep(2)
        toggle("grid"); toggle("grid")
        r5 = report(5)
        g = r5.get("grid")
        result("m66-pos-offscreen", g is not None and -100 <= g[0] < 8000 and -100 <= g[1] < 8000, "a window left far off every screen opens on one: %r" % (g,))
        # RESET WINDOWS: the files go and both windows go back to the automatic places
        run("print('VT_RW ' .. tostring(_norns.windows_reset()))\n", "VT_RW", 10)
        time.sleep(3)
        r6 = report(6)
        result("m66-reset", r6.get("grid_saved") is None and r6.get("arc_saved") is None and conf("grid-window.conf") is None and conf("arc-window.conf") is None and r6.get("grid") is not None and r6["grid"][:2] == r1["grid"][:2] and r6["arc"][:2] == r1["arc"][:2],
               "RESET WINDOWS: no files, nothing saved, both on the automatic places again: %r (at the start %r)" % (r6, r1))
        # ROT keeps the top left corner
        run("print('VT_M2 ' .. tostring(_norns.pane_test(2, 60, 40, 0)))\n", "VT_M2", 10)
        time.sleep(2)
        r7 = report(7)
        run("print('VT_ROT ' .. tostring(_norns.arc_test(10, 1, 0)))\n", "VT_ROT", 10)
        time.sleep(3)
        r8 = report(8)
        result("m66-pos-rot", r7.get("arc") is not None and r8.get("arc") is not None and r8["arc"][:2] == r7["arc"][:2] == (60, 40) and r8["arc"][2:] != r7["arc"][2:], "ROT keeps the top left corner and changes the size: %r then %r" % (r7.get("arc"), r8.get("arc")))
        run("_norns.arc_test(10, 1, 0) _norns.arc_test(10, 1, 0) _norns.arc_test(10, 1, 0) print('VT_ROT4 sent')\n", "VT_ROT4 sent", 10)
        time.sleep(3)

        # ---- M67 (docs/port/phase-m67.md), in the same run: the unlit key, the top levels, RESET WINDOWS keeps the sizes ----
        # (key c, r, counted from 0, is in the middle at 59 + 44 c, 59 + 44 r of the 780 x 478 units; its glow is read 22 units to the right, in the gap)
        def kx(c): return 59 + 44 * c
        # the unlit key: nothing lit; the default colours give the grey the grid always had
        run("local g = grid.connect(GP.port) g:all(0) g:refresh() print('VT_DARK sent')\n", "VT_DARK sent", 10)
        time.sleep(2)
        pu = grid_png(71)
        u0 = grid_at(pu, kx(3), kx(0))
        result("m67-unlit-default", near(u0, (187, 189, 192), 7) and min(u0) >= 170, "the empty key with the default colours is the neutral milky grey of M69: %r (about 187 189 192)" % (u0,))
        # a dark plate: the unlit key stays the same light grey and the plate is dark
        run("require('core/ui_settings').set_look('grid_box', '101014') print('VT_DP sent')\n", "VT_DP sent", 10)
        time.sleep(2)
        pd = grid_png(72)
        ud, plate = grid_at(pd, kx(3), kx(0)), grid_at(pd, 31, 214)
        result("m67-unlit-dark-plate", near(ud, u0, 7) and min(ud) >= 170 and near(plate, hexc("101014"), 6), "on a dark GRID plate (#101014, plate %r) the unlit key is still light and milky: %r (default plate: %r)" % (plate, ud, u0))
        # a slight tint of the LED colour: blue LEDs make it bluer, and it stays light
        run("local u = require('core/ui_settings') u.set_look('grid_box', 'DEDFE1') u.set_look('grid_leds', '2060FF') print('VT_BL sent')\n", "VT_BL sent", 10)
        time.sleep(2)
        pb = grid_png(73)
        ub = grid_at(pb, kx(3), kx(0))
        result("m69-empty-notint", near(ub, u0, 4), "GRID LEDS #2060FF do not tint the empty key any more (M69): %r (default %r)" % (ub, u0))
        run("local u = require('core/ui_settings') u.set_look('grid_leds', 'FFC21A') print('VT_BK sent')\n", "VT_BK sent", 10)
        time.sleep(2)
        # the levels with the default colours, as on the M66 build (M68: the M67 stronger top levels are gone). 15 isolated keys, every second column and row (the glows of two keys do not touch): level i + 1 at
        # column 2 (i % 8), row 2 (i // 8) (counted from 0); the middle of each key and a point 22 units to the right of it (in the glow) against the numbers measured on the M66 build for the glow and on the M69 look for the key face (R G B, R G B)
        gold_grid = [(210, 207, 196, 224, 223, 221), (215, 210, 185, 225, 223, 215), (221, 212, 176, 226, 221, 209), (225, 216, 167, 227, 221, 203), (230, 217, 161, 228, 219, 198), (234, 220, 154, 228, 219, 192), (237, 223, 150, 229, 218, 187), (241, 225, 145, 230, 218, 181), (244, 227, 142, 231, 216, 174), (246, 230, 139, 232, 216, 169), (249, 232, 138, 233, 215, 164), (251, 234, 137, 234, 213, 159), (252, 236, 137, 235, 213, 153), (254, 238, 138, 236, 212, 147), (254, 240, 141, 237, 211, 141)]
        run("local g = grid.connect(GP.port) g:all(0) " + " ".join("g:led(%d, %d, %d)" % (2 * (i % 8) + 1, 2 * (i // 8) + 1, i + 1) for i in range(15)) + " g:refresh() print('VT_LV sent')\n", "VT_LV sent", 10)
        time.sleep(2)
        pl_ = grid_png(74)
        bad = []
        for i in range(15):
            c, r = 2 * (i % 8), 2 * (i // 8)
            mid, glow = grid_at(pl_, kx(c), kx(r)), grid_at(pl_, kx(c) + 22, kx(r))
            if not (near(mid, gold_grid[i][0:3], 8) and near(glow, gold_grid[i][3:6], 8)):
                bad.append("level %d: key %r (M66 %r) glow %r (M66 %r)" % (i + 1, mid, gold_grid[i][0:3], glow, gold_grid[i][3:6]))
        k11, k9 = grid_at(pl_, kx(2 * (10 % 8)), kx(2 * (10 // 8))), grid_at(pl_, kx(2 * (8 % 8)), kx(2 * (8 // 8)))
        n11 = grid_at(pl_, kx(2 * (10 % 8)) + 22, kx(2 * (10 // 8)))
        result("m67-mid-levels", near(k11, (249, 232, 138), 10) and near(k9, (244, 227, 142), 10) and near(n11, (233, 215, 164), 10), "levels 9 and 11: the key face of the M69 look %r %r (about 244 227 142, 249 232 138), the glow of 11 as in M66: %r (about 233 215 164)" % (k9, k11, n11))
        result("m68-levels-grid", not bad, "levels 1 to 15 of the virtual grid are as measured (the key face of the M69 look, the glow as on the M66 build, 8 off at the most)" if not bad else "; ".join(bad[:4]))
        # the arc: ring n (0 to 3) is centred at 104 + 160 n, 104 (688 x 240 units); led 1 is at the top: its middle is 61 units above the centre, a point just outside the led 71 above. 4 pictures of 4 rings
        gold_arc = [((121, 64, 90), (23, 18, 28)), ((130, 68, 96), (23, 18, 28)), ((140, 73, 102), (23, 18, 28)), ((150, 77, 109), (23, 18, 28)), ((159, 82, 115), (23, 18, 28)), ((169, 86, 121), (23, 18, 28)), ((178, 91, 127), (25, 19, 29)), ((188, 95, 133), (27, 20, 30)), ((198, 100, 139), (28, 21, 31)), ((207, 104, 145), (29, 22, 32)), ((217, 109, 152), (31, 21, 33)), ((227, 124, 164), (33, 22, 34)), ((236, 140, 178), (35, 23, 36)), ((246, 158, 192), (36, 24, 36)), ((255, 176, 206), (38, 25, 37))]
        bad = []
        for pic in range(4):
            lv = [4 * pic + j + 1 for j in range(4) if 4 * pic + j + 1 <= 15]
            run("ARCP = ARCP or arc.connect() ARCP:all(0) " + " ".join("ARCP:led(%d, 1, %d)" % (j + 1, v) for j, v in enumerate(lv)) + " ARCP:refresh() print('VT_AL sent')\n", "VT_AL sent", 10)
            time.sleep(2)
            pa = arc_png(75 + pic)
            for j, v in enumerate(lv):
                mid, out = arc_at(pa, 104 + 160 * j, 104 - 61), arc_at(pa, 104 + 160 * j, 104 - 71)
                if not (near(mid, gold_arc[v - 1][0], 8) and near(out, gold_arc[v - 1][1], 8)):
                    bad.append("level %d: led %r (M66 %r) glow %r (M66 %r)" % (v, mid, gold_arc[v - 1][0], out, gold_arc[v - 1][1]))
        result("m68-levels-arc", not bad, "levels 1 to 15 of the virtual arc are as on the M66 build (the led and the glow just outside it, 8 off at the most)" if not bad else "; ".join(bad[:4]))
        # ---- M69 (docs/port/phase-m69.md): the empty key and the empty LED are clearly not level 1 ----
        # the grid (128 keys, 780 x 478 units): key (0, 0) is empty, key (2, 2) is at level 1; silver and dark plate, amber and pink LEDs. the empty key and level 1 are compared in the middle of the face and 12 units to the
        # left of the middle (where the inner light of the lit key is); the empty key must not depend on the LEDs or the plate, and is flat (the same near the bottom) with a darker top edge
        def dist(a, b): return sum((x - y) ** 2 for x, y in zip(a, b)) ** 0.5
        run("local g = grid.connect(GP.port) g:all(0) g:led(3, 3, 1) g:refresh() print('VT_E1 sent')\n", "VT_E1 sent", 10)
        emp, bad, n = [], [], 0
        for leds, plate in (("FFC21A", "DEDFE1"), ("FFC21A", "101014"), ("FF7FB0", "DEDFE1"), ("FF7FB0", "101014")):
            run("local u = require('core/ui_settings') u.set_look('grid_leds', '%s') u.set_look('grid_box', '%s') print('VT_E2 sent')\n" % (leds, plate), "VT_E2 sent", 10)
            time.sleep(2)
            pe = grid_png(81 + n); n += 1
            e_mid, e_edge, l_mid, l_edge = grid_at(pe, kx(0), kx(0)), grid_at(pe, kx(0) - 12, kx(0)), grid_at(pe, kx(2), kx(2)), grid_at(pe, kx(2) - 12, kx(2))
            emp.append((e_mid, grid_at(pe, kx(0), kx(0) + 12), grid_at(pe, kx(0), kx(0) - 14)))
            if dist(e_mid, l_mid) < 20 or dist(e_edge, l_edge) < 20:
                bad.append("%s on %s: contrast %.0f in the middle, %.0f at the edge (empty %r %r, level 1 %r %r)" % (leds, plate, dist(e_mid, l_mid), dist(e_edge, l_edge), e_mid, e_edge, l_mid, l_edge))
        result("m69-grid-contrast", not bad, "the empty key is clearly not level 1 with amber and pink LEDs on a silver and a dark plate (an RGB distance of 20 at least, in the middle and at the edge)" if not bad else "; ".join(bad))
        result("m69-grid-empty-neutral", all(near(e[0], emp[0][0], 4) for e in emp) and abs(emp[0][0][0] - emp[0][0][2]) <= 10, "the empty key is the same neutral grey whatever the LEDs and the plate: %r" % ([e[0] for e in emp],))
        result("m69-grid-empty-flat", all(abs(e[0][0] - e[1][0]) <= 4 and e[2][0] <= e[0][0] - 10 for e in emp), "the empty key is flat (the middle and near the bottom alike) with a darker top edge (the inset shadow): %r" % (emp[0],))
        run("local u = require('core/ui_settings') u.set_look('grid_leds', 'FFC21A') u.set_look('grid_box', 'DEDFE1') print('VT_E3 sent')\n", "VT_E3 sent", 10)
        # the arc: ring 1, led 1 (at the top) is at level 1, led 33 (at the bottom) is empty; the box is the default dark one. the ARC LEDS colour changes (pink, green): the empty led must not
        gold_empty = None
        results = []
        for leds in ("FF7FB0", "20FF40", "FFC21A"):
            run("require('core/ui_settings').set_look('arc_leds', '%s') ARCP = ARCP or arc.connect() ARCP:all(0) ARCP:led(1, 1, 1) ARCP:refresh() print('VT_E4 sent')\n" % leds, "VT_E4 sent", 10)
            time.sleep(2)
            pa = arc_png(90 + len(results))
            e_led, l_led = arc_at(pa, 104, 104 + 61), arc_at(pa, 104, 104 - 61)
            results.append((leds, e_led, l_led))
        e0 = results[0][1]
        result("m69-arc-empty-neutral", all(near(r[1], e0, 3) for r in results) and abs(e0[0] - e0[2]) <= 12, "the empty arc LED is neutral and the ARC LEDS colour does not tint it: %r" % ([(r[0], r[1]) for r in results],))
        result("m69-arc-contrast", all(dist(r[1], r[2]) >= 40 for r in results), "the empty arc LED is clearly not level 1 (an RGB distance of 40 at least): %r" % ([(r[0], r[1], r[2], round(dist(r[1], r[2]))) for r in results],))
        run("require('core/ui_settings').set_look('arc_leds', 'FF7FB0') print('VT_E5 sent')\n", "VT_E5 sent", 10)

        # ---- M70 (docs/port/phase-m70.md) ----
        # 1. SCREEN colour, dark end: a pink stepped darker keeps its hue at every step, ends at a dim pink (not 000001, which is pure blue); stepped brighter it still ends at white
        ok, tail = run("(function() local N = require('core/menu/nudge') local hex, page, steps, worst = 'FF7FB0', {}, 0, 0 local _, _, h0 = N.to_oklch(hex) while steps < 400 and N.turn(page, 'k', hex, 'normal', -1, function(x) hex = x return true end, 1) do steps = steps + 1 local _, C, h = N.to_oklch(hex) if C >= 0.006 and tonumber(hex, 16) > 0 then local d = math.abs(h - h0) % (2 * math.pi) if d > math.pi then d = 2 * math.pi - d end if d > worst then worst = d end end end local dark = hex local up, page2, n = dark, {}, 0 while n < 400 and N.turn(page2, 'k', up, 'normal', 1, function(x) up = x return true end, 1) do n = n + 1 end print(string.format('VT_N70 %d %.3f %s %s', steps, worst, dark, up)) end)()\n", "VT_N70", 20)
        mm = re.search(r"VT_N70 (\d+) ([\d.]+) ([0-9A-F]{6}) ([0-9A-F]{6})", tail)
        if mm:
            st_, wo, dk, upc = int(mm.group(1)), float(mm.group(2)), mm.group(3), mm.group(4)
            dr, db = int(dk[0:2], 16), int(dk[4:6], 16)
            result("m70-dark-hue", st_ > 20 and wo < 0.25 and dk != "000001" and dk != "000000" and dr >= db and upc == "FFFFFF", "pink stepped darker keeps its hue at all %d steps (worst %.2f rad), ends at a dim pink %s (not blue), and stepping up ends at white %s" % (st_, wo, dk, upc))
        else:
            result("m70-dark-hue", False, "no answer: %r" % (tail[-200:],))
        # 4. DEVICES: a slot with a saved name and no device reads (not connected), a connected one does not, an empty slot does not; the mark goes when the device is there
        ok, tail = run("(function() local texts = {} local st, sr, sc, su = screen.text, screen.text_right, screen.clear, screen.update screen.text = function(x) texts[#texts + 1] = x end screen.text_right = screen.text screen.clear = function() end screen.update = function() end local m = require('core/menu/devices') local sv = {grid.vports[2].name, grid.vports[2].device, grid.vports[3].name, grid.vports[3].device, grid.vports[4].name, grid.vports[4].device} grid.vports[2].name, grid.vports[2].device = 'probe gone', nil grid.vports[3].name, grid.vports[3].device = 'probe here', {} grid.vports[4].name, grid.vports[4].device = 'Arturia KeyLab mkII 61 MIDI Port Extra Long', nil m.init() for i, n in ipairs(m.list) do if n == 'grid' then m.pos = i end end m.key(3, 1) m.redraw() local a = table.concat(texts, '|') grid.vports[2].device = {} texts = {} m.redraw() local b = table.concat(texts, '|') m.deinit() grid.vports[2].name, grid.vports[2].device, grid.vports[3].name, grid.vports[3].device = sv[3], sv[4] grid.vports[4].name, grid.vports[4].device = sv[5], sv[6] screen.text, screen.text_right, screen.clear, screen.update = st, sr, sc, su print('VT_D70 A=' .. a .. ' B=' .. b) end)()\n", "VT_D70", 20)
        mm = re.search(r"VT_D70 A=(.*) B=(.*)", tail)
        if mm:
            a_, b_ = mm.group(1), mm.group(2)
            result("m70-not-connected", "probe go" in a_ and "probe go.. (not connected)" in a_.replace("probe gone (not connected)", "probe go.. (not connected)") and "probe here" in a_ and "probe here (not connected)" not in a_ and "none (not connected)" not in a_ and b_.count("(not connected)") == 1 and a_.count("(not connected)") >= 2 and a_.find("(not connected)", a_.find("Arturia")) > 0, "DEVICES > GRID (a long Arturia name keeps its whole mark) marks the saved slot with no device, not the connected one or the empty ones; the mark is gone when the device is there. first: %r second: %r" % (a_[:150], b_[:100]))
        else:
            result("m70-not-connected", False, "no answer: %r" % (tail[-200:],))
        # RESET WINDOWS keeps the sizes and the key count: the 64-key grid, both windows made larger, the grid moved by the owner, then RESET WINDOWS
        run("print('VT_S64 ' .. tostring(_norns.grid_test(3, 1, 0, 0)))\n", "VT_S64", 10)
        time.sleep(3)
        rA = report(21)
        run("print('VT_RS1 ' .. tostring(_norns.pane_test(6, 700, 520, 0)) .. tostring(_norns.pane_test(7, 640, 380, 0)) .. tostring(_norns.pane_test(1, 250, 180, 0)))\n", "VT_RS1", 10)
        time.sleep(3)
        rB = report(22)
        run("print('VT_RW2 ' .. tostring(_norns.windows_reset()))\n", "VT_RW2", 10)
        time.sleep(3)
        rC = report(23)
        gB, gC, aB, aC = rB.get("grid"), rC.get("grid"), rB.get("arc"), rC.get("arc")
        result("m67-reset-size", gB is not None and gC is not None and aB is not None and aC is not None and gB[2:] != (rA.get("grid") or (0, 0, 0, 0))[2:] and gC[2:] == gB[2:] and aC[2:] == aB[2:] and rC.get("grid_saved") is None and rC.get("arc_saved") is None and conf("grid-window.conf") in (None, "?") and gC[:2] != gB[:2],
               "RESET WINDOWS: the windows keep the sizes the owner made (grid %r then %r, arc %r then %r), the places go (grid %r then %r, nothing saved)" % (gB, gC, aB, aC, gB and gB[:2], gC and gC[:2]))
        result("m67-reset-keys", rA.get("gridkeys") == (64,) and rB.get("gridkeys") == (64,) and rC.get("gridkeys") == (64,), "the key count stays 64 through the resize and RESET WINDOWS: %r %r %r" % (rA.get("gridkeys"), rB.get("gridkeys"), rC.get("gridkeys")))
        run("print('VT_S128 ' .. tostring(_norns.grid_test(3, 2, 0, 0)))\n", "VT_S128", 10)
        time.sleep(3)

        # ---- M68 (docs/port/phase-m68.md): each window remembers the size the owner made ----
        # the grid is 128 keys (780 x 478 units), the arc 688 x 240; the owner makes the grid 0.9 times its units (702 x 430) and the arc 619 x 216. the report has the size saved with its units (grid_size=WxH@UWxUH),
        # the units of the window now (grid_u) and the room on the screen (usable)
        def size_near(got, want, tol=3):
            return got is not None and want is not None and len(got) >= 2 and abs(got[2] - want[0]) <= tol and abs(got[3] - want[1]) <= tol
        run("print('VT_D1 ' .. tostring(_norns.pane_test(1, 120, 90, 0)) .. tostring(_norns.pane_test(2, 160, 300, 0)))\n", "VT_D1", 10)
        run("print('VT_D2 ' .. tostring(_norns.pane_test(6, 702, 430, 0)) .. tostring(_norns.pane_test(7, 619, 216, 0)))\n", "VT_D2", 10)
        time.sleep(3)
        q1 = report(31)
        result("m68-size-saved", q1.get("grid_size") == (702, 430, 780, 478) and q1.get("arc_size") == (619, 216, 688, 240) and conf_sz("grid-window.conf") == (702, 430, 780, 478) and conf_sz("arc-window.conf") == (619, 216, 688, 240),
               "the size the owner made is saved with the units of its shape, in the files of the places: grid %r arc %r (report %r %r)" % (conf_sz("grid-window.conf"), conf_sz("arc-window.conf"), q1.get("grid_size"), q1.get("arc_size")))
        toggle("grid"); toggle("arc"); toggle("grid"); toggle("arc")
        q2 = report(32)
        result("m68-size-reopen", size_near(q2.get("grid"), (702, 430)) and size_near(q2.get("arc"), (619, 216)), "closed and opened again with the buttons the windows have the sizes the owner made: grid %r arc %r (wanted 702x430, 619x216)" % (q2.get("grid"), q2.get("arc")))
        # the key count 64 (428 x 478 units): the owner's scale 0.9 on the new shape (385 x 430); back to 128 keys: the size as it was left
        run("print('VT_K64 ' .. tostring(_norns.grid_test(3, 1, 0, 0)))\n", "VT_K64", 10)
        time.sleep(3)
        q3 = report(33)
        run("print('VT_K128 ' .. tostring(_norns.grid_test(3, 2, 0, 0)))\n", "VT_K128", 10)
        time.sleep(3)
        q4 = report(34)
        result("m68-size-keys", q3.get("gridkeys") == (64,) and q3.get("grid_u") == (428, 478) and size_near(q3.get("grid"), (385, 430)) and q4.get("gridkeys") == (128,) and size_near(q4.get("grid"), (702, 430)),
               "64 keys: the owner's scale on the new shape (%r, wanted 385x430), 128 keys again: the size as it was (%r, wanted 702x430)" % (q3.get("grid"), q4.get("grid")))
        # ROT with the window open: the shape stands up, the scale stays (the screen may have less room: then the window is kept on the screen and keeps its shape)
        usable = q4.get("usable") or (1024, 768)
        def rot_want(uw, uh, k=0.9):
            if uh * k + 30 > usable[1]: k = (usable[1] - 30) / uh
            if uw * k > usable[0]: k = usable[0] / uw
            return (uw * k, uh * k), True
        run("print('VT_R1 ' .. tostring(_norns.pane_test(8, 0, 0, 0)) .. tostring(_norns.pane_test(9, 0, 0, 0)))\n", "VT_R1", 10)
        time.sleep(3)
        q5 = report(35)
        gw, aw = rot_want(428, 830)[0], rot_want(208, 720)[0]
        result("m68-size-rot", q5.get("grid_u") == (428, 830) and q5.get("arc_u") == (208, 720) and size_near(q5.get("grid"), gw, 16) and size_near(q5.get("arc"), aw, 16) and q5["grid"][2] < q5["grid"][3] and q5["arc"][2] < q5["arc"][3],
               "ROT stands both windows up and keeps the owner's scale: grid %r (about %dx%d) arc %r (about %dx%d), room %r" % (q5.get("grid"), gw[0], gw[1], q5.get("arc"), aw[0], aw[1], usable))
        run("print('VT_R4 ' .. tostring(_norns.pane_test(8, 0, 0, 0)) .. tostring(_norns.pane_test(9, 0, 0, 0)))\n", "VT_R4", 10)
        time.sleep(2)
        run("print('VT_R5 ' .. tostring(_norns.pane_test(8, 0, 0, 0)) .. tostring(_norns.pane_test(9, 0, 0, 0)))\n", "VT_R5", 10)
        time.sleep(2)
        run("print('VT_R6 ' .. tostring(_norns.pane_test(8, 0, 0, 0)) .. tostring(_norns.pane_test(9, 0, 0, 0)))\n", "VT_R6", 10)
        time.sleep(3)
        q6 = report(36)
        result("m68-size-rot-back", q6.get("grid_u") == (780, 478) and q6.get("arc_u") == (688, 240) and size_near(q6.get("grid"), (702, 430)) and size_near(q6.get("arc"), (619, 216)),
               "four ROTs: the first shapes and the sizes the owner made again: grid %r arc %r" % (q6.get("grid"), q6.get("arc")))
        # RESET WINDOWS: the windows keep their sizes, only the corners go back; the sizes stay remembered (the files have no place any more, and still the size); closed and opened again: the same size
        run("print('VT_RW3 ' .. tostring(_norns.windows_reset()))\n", "VT_RW3", 10)
        time.sleep(3)
        q7 = report(37)
        toggle("grid"); toggle("arc"); toggle("grid"); toggle("arc")
        q8 = report(38)
        result("m68-reset-size", size_near(q7.get("grid"), (702, 430)) and size_near(q7.get("arc"), (619, 216)) and q7.get("grid_saved") is None and q7.get("arc_saved") is None and conf("grid-window.conf") in (None, "?") and conf("arc-window.conf") in (None, "?")
               and conf_sz("grid-window.conf") == (702, 430, 780, 478) and conf_sz("arc-window.conf") == (619, 216, 688, 240) and size_near(q8.get("grid"), (702, 430)) and size_near(q8.get("arc"), (619, 216)),
               "RESET WINDOWS keeps the sizes and the remembered sizes (now %r %r, after close and open %r %r; files %r %r, no place in them)" % (q7.get("grid"), q7.get("arc"), q8.get("grid"), q8.get("arc"), conf_sz("grid-window.conf"), conf_sz("arc-window.conf")))

    except Exception as e:
        result("m66-error", False, "%s" % e)
    sys.exit(0)

# VERDANDI_PROBE=cc2 (M15, docs/port/phase-m15.md): the owner's route to cheat codes 2, in the real program. maiden installs cheat_codes_2 from the community catalog (the real list, the real repository, with the git submodule
# lib/nb that the script checks for) and nb by its address; util.file_exists is asked about those folders; cheat codes 2 is loaded with the OLD util.file_exists (io.open only: the owner's failure: its own "something is missing"
# script is loaded inside the load and the next include fails) and then with the real one (it loads). no network (the catalog does not arrive): 'PROBE cc2-network SKIP', nothing else is asked.
if os.environ.get("VERDANDI_PROBE") == "cc2":
    import urllib.parse
    def run(line, want, seconds=40):
        return repl(5555, line, want, seconds)
    def post(path, timeout=240, method="POST"):
        req = urllib.request.Request("http://127.0.0.1:%d%s" % (PORT, path), method=method)
        try:
            with urllib.request.urlopen(req, timeout=timeout) as r:
                return r.status, r.read().decode("utf-8", "replace")[:300]
        except urllib.error.HTTPError as e:
            return e.code, e.read().decode("utf-8", "replace")[:300]
    try:
        up = False
        for _ in range(100):
            try:
                ok, _t = run("print('VT_UP ' .. tostring(norns.state.name))\n", "VT_UP", 8)
                if ok: up = True; break
            except Exception:
                pass
            time.sleep(2)
        result("cc2-up", up, "norns answers")
        # the catalog: maiden fetches it when it starts
        have = False
        for _ in range(45):
            try:
                st, body = get("/api/v1/catalog/community")
                if st == 200 and b"cheat_codes_2" in body: have = True; break
            except Exception:
                pass
            time.sleep(2)
        if not have:
            lines.append("PROBE cc2-network SKIP the community catalog did not arrive (no network?): nothing asked")
            with open(OUT, "w", encoding="utf-8") as f: f.write("\n".join(lines) + "\n")
            sys.exit(0)
        result("cc2-catalog", True, "the community catalog has cheat_codes_2")
        code = os.path.join(HOME, "dust", "code")
        st, body = post("/api/v1/catalog/community/install/cheat_codes_2")
        result("cc2-install", st in (200, 201), "maiden installed cheat_codes_2 from the catalog: %s %s" % (st, body.replace("\n", " ")[:120]))
        nbfile = os.path.join(code, "cheat_codes_2", "lib", "nb", "lib", "nb.lua")
        result("cc2-submodule", os.path.isfile(nbfile) and os.path.isfile(os.path.join(code, "cheat_codes_2", "lib", "cc_pattern_time.lua")),
               "the git submodule lib/nb came with the script: %s; lib/cc_pattern_time.lua is there" % (nbfile if os.path.isfile(nbfile) else "lib/nb/lib/nb.lua is NOT there"))
        st, body = post("/api/v1/project/install?url=" + urllib.parse.quote("https://github.com/sixolet/nb", safe=""))
        result("cc2-nb-install", st in (200, 201) and os.path.isfile(os.path.join(code, "nb", "lib", "player.lua")), "maiden installed nb by its address: %s %s" % (st, body.replace("\n", " ")[:100]))
        # util.file_exists for folders, the way scripts ask
        ok, tail = run("print('VT_FE ' .. tostring(util.file_exists(_path.code .. 'cheat_codes_2/lib/nb/lib/')) .. ' ' .. tostring(util.file_exists(_path.code .. 'nb')) .. ' ' .. tostring(util.file_exists(_path.code .. 'cheat_codes_2/lib/cc_pattern_time.lua')) .. ' ' .. tostring(util.file_exists(_path.code .. 'no_such_folder/')))\n", "VT_FE", 20)
        result("cc2-file-exists", ok and "VT_FE true true true false" in tail, "util.file_exists: lib/nb/lib/ (a folder with a slash), the folder nb, a file, a missing folder: " + tail.strip()[-60:])
        # the owner's failure: the check with io.open only (the old util.file_exists)
        ok, tail = run("do local fe = util.file_exists util.file_exists = function(n) local f = io.open(n, 'r') if f ~= nil then f:close() return true end return false end norns.script.load('code/cheat_codes_2/cheat_codes_2.lua') util.file_exists = fe end print('VT_OLD ' .. tostring(norns.state.shortname))\n", "VT_OLD", 60)
        result("cc2-old-way-ran", ok, "cheat codes 2 was loaded with the old util.file_exists: " + tail.strip()[-60:])
        time.sleep(3)
        # and with the real one
        ok, tail = run("norns.script.load('code/cheat_codes_2/cheat_codes_2.lua') print('VT_NEW ' .. tostring(norns.state.shortname) .. ' ' .. tostring(nb ~= nil) .. ' ' .. tostring(type(redraw)))\n", "VT_NEW", 90)
        result("cc2-load", ok and "VT_NEW cheat_codes_2 true function" in tail, "cheat codes 2 loaded: " + tail.strip()[-80:])
        time.sleep(8)
        ok, tail = run("print('VT_STILL ' .. tostring(norns.state.shortname))\n", "VT_STILL", 20)
        result("cc2-stays", ok and "VT_STILL cheat_codes_2" in tail, "the script is still the loaded script a few seconds later: " + tail.strip()[-40:])
        # remove it again through maiden (the removal is in maiden.log)
        st, body = post("/api/v1/project/cheat_codes_2", method="DELETE")
        result("cc2-remove", st == 200, "maiden removed cheat_codes_2: %s" % st)
    except SystemExit:
        raise
    except Exception as e:
        result("cc2-error", False, "%s" % e)
    sys.exit(0)

# VERDANDI_PROBE=pin (M16): the PIN button (always on top) in the real program, with real windows (the program runs WITHOUT --headless, with VERDANDI_TEST_HOOKS=1). the main window, the arc window and the detached screen window are opened, PIN is pressed the way the button
# is (the action "pin": button_action), and after every step the program writes one line "pin report N: ..." to norns.log with what SDL and Windows (WS_EX_TOPMOST) say about each window. then the MIDI action: learned from a note of a port, a note from the learned
# port toggles it, a note from another port does not. results are 'PROBE pin-... ok|FAIL' lines
if os.environ.get("VERDANDI_PROBE") == "pin":
    import re
    LOG = os.path.join(HOME, "logs", "norns.log")
    def run(line, want, seconds=30):
        return repl(5555, line, want, seconds)
    def report(tok):
        ok, tail = run("print('VT_PIN ' .. tostring(_norns.pin_report(%d)))\n" % tok, "VT_PIN", 15)
        asked = tail.strip()[-40:] if isinstance(tail, str) else repr(tail)
        end = time.time() + 12
        seen = ""
        while time.time() < end:
            for path in (os.path.join(HOME, "pin_report.log"), LOG):
                try:
                    with open(path, "r", encoding="utf-8", errors="replace") as f:
                        text = f.read()
                except OSError:
                    continue
                seen += "%s:%d " % (os.path.basename(path), len(text))
                for l in text.splitlines()[::-1]:
                    m = re.search(r"pin report %d: (.*)" % tok, l)
                    if m:
                        d = {}
                        for part in m.group(1).split():
                            k, v = part.split("=", 1)
                            d[k] = v
                        return d, m.group(1)
            time.sleep(0.5)
        return None, "no line 'pin report %d' (the call said: %s; files seen: %s; home %s)" % (tok, asked, seen[:80] or "none", HOME)
    def expect(name, tok, state, wins, what):
        d, raw = report(tok)
        if d is None:
            result(name, False, raw); return
        good = d.get("state") == str(state) and d.get("lit") == str(state)
        bad = []
        for w in ("main", "grid", "arc", "keys", "screen"):
            want = wins.get(w, "-")
            got = d.get(w, "?")
            if want == "-":
                if got != "-": good = False; bad.append("%s should be closed" % w)
            else:
                # SDL's flag / Windows's own topmost style: both must say what is wanted
                if got != "%s/%s" % (want, want): good = False; bad.append("%s is %s, wanted %s/%s" % (w, got, want, want))
        result(name, good, "%s: %s%s" % (what, raw, (" (" + "; ".join(bad) + ")") if bad else ""))
    try:
        up = False
        for _ in range(100):
            try:
                ok, _t = run("print('VT_UP ' .. tostring(norns.state.name))\n", "VT_UP", 8)
                if ok: up = True; break
            except Exception:
                pass
            time.sleep(2)
        result("pin-up", up, "norns answers")
        time.sleep(3)
        expect("pin-start-off", 1, 0, {"main": 0}, "at the start it is off and only the main window is open")
        ok, tail = run("print('VT_A ' .. tostring(_norns.window_action('arc')) .. ' ' .. tostring(_norns.window_action('detach')))\n", "VT_A", 20)
        result("pin-trace-open", True, "window_action arc/detach said: " + tail.strip()[-40:])
        time.sleep(4)
        expect("pin-windows-open", 2, 0, {"main": 0, "arc": 0, "screen": 0}, "the arc and the detached screen are open, still off")
        run("print('VT_P ' .. tostring(_norns.window_action('pin')))\n", "VT_P", 20); time.sleep(2)
        expect("pin-on", 3, 1, {"main": 1, "arc": 1, "screen": 1}, "PIN on: all three windows are on top, the button is lit")
        run("print('VT_C ' .. tostring(_norns.window_action('arc')))\n", "VT_C", 20); time.sleep(3)
        expect("pin-arc-closed", 4, 1, {"main": 1, "screen": 1}, "the arc window closed: the others stay on top")
        run("print('VT_O ' .. tostring(_norns.window_action('arc')))\n", "VT_O", 20); time.sleep(3)
        expect("pin-arc-reopened", 5, 1, {"main": 1, "arc": 1, "screen": 1}, "the arc opened again while it is on: on top at once")
        run("print('VT_D ' .. tostring(_norns.window_action('detach')))\n", "VT_D", 20); time.sleep(3)
        run("print('VT_D2 ' .. tostring(_norns.window_action('detach')))\n", "VT_D2", 20); time.sleep(3)
        expect("pin-screen-reopened", 6, 1, {"main": 1, "arc": 1, "screen": 1}, "the screen window closed and opened again: on top at once")
        run("print('VT_P2 ' .. tostring(_norns.window_action('pin')))\n", "VT_P2", 20); time.sleep(2)
        expect("pin-off", 7, 0, {"main": 0, "arc": 0, "screen": 0}, "PIN off: all three windows are normal again, the button is not lit")
        # the MIDI action: learned from a note, the port stored
        line = ("_norns.midi.add(97, 'PIN PROBE PORT', 'p97') _norns.midi.add(98, 'PIN OTHER PORT', 'p98') local mm = norns.midimap local S = require 'core/midimap_settings' "
                "mm.start_listen_action('pin') _norns.midi.event(97, {0x90, 62, 100}) _norns.midi.event(97, {0x80, 62, 0}) "
                "print('VT_L ' .. tostring(S.state.actions.pin.type) .. ' ' .. tostring(S.state.actions.pin.num) .. ' ' .. tostring(S.state.actions.pin.dev)) mm.cancel()\n")
        ok, tail = run(line, "VT_L", 20)
        result("pin-midi-learn", ok and "VT_L note 62 PIN PROBE PORT" in tail, "learned from a note: " + tail.strip()[-60:])
        time.sleep(1)
        run("_norns.midi.event(98, {0x90, 62, 100}) _norns.midi.event(98, {0x80, 62, 0}) print('VT_X other')\n", "VT_X", 20); time.sleep(2)
        expect("pin-midi-other-port", 8, 0, {"main": 0, "arc": 0, "screen": 0}, "the same note from another port does nothing")
        run("_norns.midi.event(97, {0x90, 62, 100}) _norns.midi.event(97, {0x80, 62, 0}) print('VT_M1 on')\n", "VT_M1", 20); time.sleep(2)
        expect("pin-midi-on", 9, 1, {"main": 1, "arc": 1, "screen": 1}, "a note from the learned port turns PIN on: the windows and the button follow")
        time.sleep(1)
        run("_norns.midi.event(97, {0x90, 62, 100}) _norns.midi.event(97, {0x80, 62, 0}) print('VT_M2 off')\n", "VT_M2", 20); time.sleep(2)
        expect("pin-midi-off", 10, 0, {"main": 0, "arc": 0, "screen": 0}, "the second note turns it off again")
        run("_norns.midi.remove(97) _norns.midi.remove(98) print('VT_R done')\n", "VT_R", 20)
        # M28: a press while the main window is not in view brings it up and turns PIN on (never off); in view it toggles. real Windows windows: minimized, and covered by a window of our own over all of it
        def view_expect(name, tok, state, view, what):
            d, raw = report(tok)
            if d is None:
                result(name, False, raw); return
            good = d.get("state") == str(state) and d.get("view") == view and d.get("main") == "%s/%s" % (state, state)
            result(name, good, "%s: %s" % (what, raw))
        def view_only(name, tok, view, what):
            d, raw = report(tok)
            if d is None:
                result(name, False, raw); return
            result(name, d.get("view") == view, "%s: %s" % (what, raw))
        run("print('VT_W1 ' .. tostring(_norns.window_test(1)))\n", "VT_W1", 20); time.sleep(3)
        view_only("pin-view-minimized", 11, "out", "the main window is minimized: not in view")
        run("print('VT_Q1 ' .. tostring(_norns.window_action('pin')))\n", "VT_Q1", 20); time.sleep(3)
        view_expect("pin-minimized-press", 12, 1, "in", "a press while it is minimized brings it back and PIN is ON (SDL restore, then topmost)")
        run("print('VT_W2 ' .. tostring(_norns.window_test(1)))\n", "VT_W2", 20); time.sleep(3)
        run("print('VT_Q2 ' .. tostring(_norns.window_action('pin')))\n", "VT_Q2", 20); time.sleep(3)
        view_expect("pin-minimized-press-on", 13, 1, "in", "minimized with PIN already on: a press brings it back and PIN stays ON")
        run("print('VT_Q3 ' .. tostring(_norns.window_action('pin')))\n", "VT_Q3", 20); time.sleep(2)
        view_expect("pin-in-view-toggles", 14, 0, "in", "in view: a press toggles PIN off")
        run("print('VT_W3 ' .. tostring(_norns.window_test(4)))\n", "VT_W3", 20); time.sleep(3)
        view_only("pin-view-covered", 15, "out", "another window covers all of the main window: not in view")
        run("print('VT_Q4 ' .. tostring(_norns.window_action('pin')))\n", "VT_Q4", 20); time.sleep(3)
        view_expect("pin-covered-press", 16, 1, "in", "a press while it is covered brings it in front and PIN is ON")
        run("print('VT_W4 ' .. tostring(_norns.window_test(5)))\n", "VT_W4", 20); time.sleep(2)
        run("print('VT_Q5 ' .. tostring(_norns.window_action('pin')))\n", "VT_Q5", 20); time.sleep(2)
        view_expect("pin-covered-gone-toggles", 17, 0, "in", "the cover is gone, in view: a press toggles PIN off")
    except Exception as e:
        result("pin-error", False, "%s" % e)
    sys.exit(0)

# VERDANDI_PROBE=extdrop (M27): a folder dropped on the window is added as an ext folder (a junction in dust\\audio), a dropped file is refused (nothing imported or copied), removing takes away only the link. the program runs with
# VERDANDI_TEST_HOOKS=1: _norns.test_drop posts the same SDL_DROPFILE event the window system sends. folders with a blank and an accent in the name. results are 'PROBE extdrop-... ok|FAIL' lines
if os.environ.get("VERDANDI_PROBE") == "extdrop":
    def run(line, want, seconds=30):
        return repl(5555, line, want, seconds)
    try:
        up = False
        for _ in range(100):
            try:
                ok, _t = run("print('VT_UP ' .. tostring(norns.state.name))\n", "VT_UP", 8)
                if ok: up = True; break
            except Exception:
                pass
            time.sleep(2)
        result("extdrop-up", up, "norns answers")
        time.sleep(3)
        src = os.path.join(HOME, "extdrop-src")
        folder = os.path.join(src, u"Drop M\u00fasica")
        os.makedirs(folder, exist_ok=True)
        with open(os.path.join(folder, "kick.wav"), "wb") as f: f.write(b"RIFF-kick")
        dfile = os.path.join(src, "dropped-file.wav")
        with open(dfile, "wb") as f: f.write(b"RIFF-file")
        def lua_path(p): return p.replace("\\", "/")
        link = os.path.join(HOME, "dust", "audio", u"[ext] Drop M\u00fasica")
        ok, tail = run("print('VT_R ' .. tostring(_norns.test_drop ~= nil) .. ' ' .. tostring(_norns.ext_list ~= nil) .. ' ' .. tostring(_norns.ext_legacy_list ~= nil))\n", "VT_R", 20)
        result("extdrop-registered", "VT_R true true true" in tail, "the hook and the ext functions are there: " + tail.strip()[-40:])
        run("_norns.test_drop([[%s]]) print('VT_D1 posted')\n" % lua_path(folder), "VT_D1", 20); time.sleep(4)
        ok, tail = run("local l = _norns.ext_list() print('VT_L1 ' .. #l .. ' ' .. tostring(l[1] and l[1].state))\n", "VT_L1", 20)
        result("extdrop-folder-added", "VT_L1 1 ok" in tail, "a dropped folder is an ext folder: " + tail.strip()[-30:])
        result("extdrop-junction", os.path.exists(os.path.join(link, "kick.wav")), "a file of the folder is readable through the junction in dust\\audio")
        run("_norns.test_drop([[%s]]) print('VT_D2 posted')\n" % lua_path(dfile), "VT_D2", 20); time.sleep(4)
        ok, tail = run("print('VT_L2 ' .. #_norns.ext_list())\n", "VT_L2", 20)
        result("extdrop-file-refused", "VT_L2 1" in tail and not os.path.exists(os.path.join(HOME, "dust", "audio", "dropped-file.wav")) and not os.path.exists(os.path.join(HOME, "dust", "audio", "mac", "dropped-file.wav")) and not os.path.exists(os.path.join(HOME, "dust", "code", "dropped-file.wav")), "a dropped file adds nothing and is not imported or copied: " + tail.strip()[-20:])
        # M42: the file browsers list the ext folders together at the top, A to Z by their real name, then the normal folders as the platform lists them (docs/port/phase-m42.md). the owner's Windows
        # listing after M38 had them in the bytes' order ("[ext] cymatics" before "cc2_live-audio"); this asks the real program what _norns.listdir gives and what util.scandir makes of it
        try:
            import re
            for nm in ("cymatics", "01 dropbox samples"):
                d = os.path.join(src, nm)
                os.makedirs(d, exist_ok=True)
                with open(os.path.join(d, "kick.wav"), "wb") as f: f.write(b"RIFF-kick")
                run("local ok, msg, name = _norns.ext_add([[%s]]) print('VT_ADD ' .. tostring(ok))\n" % lua_path(d), "VT_ADD", 20)
            for nm in ("cc2_live-audio", "dronecaster"):
                os.makedirs(os.path.join(HOME, "dust", "audio", nm), exist_ok=True)
            ok, raw = run("print('VT_RAW ' .. table.concat(_norns.listdir('/home/we/dust/audio/'), '|') .. ' VT_END')\n", "VT_END", 20)
            ok, scan = run("print('VT_SCAN ' .. table.concat(util.scandir('/home/we/dust/audio/'), '|') .. ' VT_END')\n", "VT_END", 20)
            mr = re.search(r"VT_RAW (.*?) VT_END", raw or "", re.S)
            ms = re.search(r"VT_SCAN (.*?) VT_END", scan or "", re.S)
            rawl = (mr.group(1) if mr else "").split("|")
            scanl = (ms.group(1) if ms else "").split("|")
            result("extsort-raw", True, "what _norns.listdir gives: " + " | ".join(rawl))
            result("extsort-scan", True, "what util.scandir makes of it: " + " | ".join(scanl))
            exts = [x for x in scanl if x.startswith("[ext] ")]
            normal = [x for x in scanl if not x.startswith("[ext] ")]
            grouped = len(exts) >= 3 and scanl[:len(exts)] == exts and exts[0] == "[ext] 01 dropbox samples/" and exts[1] == "[ext] cymatics/" and exts[2].startswith("[ext] Drop M")
            # the normal entries come in the order the platform gave them (the raw listing without its ext entries)
            rest_raw = [x for x in rawl if not x.startswith("[ext] ")]
            same_rest = normal == rest_raw and "cc2_live-audio/" in normal and "dronecaster/" in normal
            result("extsort-grouped", grouped and same_rest, "ext folders together at the top A to Z, the others as the platform listed them: " + " | ".join(scanl))
        except Exception as e:
            result("extsort-grouped", False, "%s" % e)
        ok, tail = run("local ok, text = _norns.ext_remove('[ext] Drop M\\xc3\\xbasica') print('VT_X ' .. tostring(ok))\n", "VT_X", 20)
        result("extdrop-removed", "VT_X true" in tail and not os.path.exists(link) and os.path.exists(os.path.join(folder, "kick.wav")), "removing took away the junction and left the files: " + tail.strip()[-20:])
    except Exception as e:
        result("extdrop-error", False, "%s" % e)
    sys.exit(0)

# VERDANDI_PROBE=quitgrid (M17): two fake grids (a 128 and a 256) and the virtual arc are lit by a script (or by a metro of a "mod" with no script), then norns is ended in the way VERDANDI_QUIT_MODE says: sleep (the SLEEP row: norns.shutdown),
# sleepmod (SLEEP with no script, a metro draws: a mod; sleepmodfast: it draws every 2 ms), event (what the right-click menu's Quit and the window's close button post), launcher (the launcher stops norns.exe at the end of --exit-after: nothing is done here), restart (_norns.restart), stall (a grid whose port is busy, then SLEEP).
# the devices record every message they get (<home>/fakedev-*.log); windows/ci/grid_log_check.py reads them after the end. results: 'PROBE qg-... ok|FAIL'
if os.environ.get("VERDANDI_PROBE") == "quitgrid":
    mode = os.environ.get("VERDANDI_QUIT_MODE", "sleep").split("-")[0] # ("sleepmod-old" is sleepmod with the freeze left out: windows/ci/smoke-m1.sh)
    def run(line, want, seconds=30):
        return repl(5555, line, want, seconds)
    try:
        up = False
        for _ in range(100):
            try:
                ok, _t = run("print('VT_UP ' .. tostring(norns.state.name))\n", "VT_UP", 8)
                if ok: up = True; break
            except Exception:
                pass
            time.sleep(2)
        result("qg-up", up, "norns answers (%s)" % mode)
        time.sleep(3)
        ok, tail = run("print('VT_G ' .. _norns.fake_grid(16, 8, 'fake 128') .. ' ' .. _norns.fake_grid(16, 16, 'fake 256'))\n", "VT_G", 20)
        result("qg-fake-grids", ok and "VT_G 1 2" in tail, "two fake grids were added: " + tail.strip()[-30:])
        ok, tail = run("print('VT_A ' .. tostring(_norns.window_action('arc')))\n", "VT_A", 20)
        found = False
        for _ in range(25):
            ok, tail = run("local g, a = 0, 0 for _ in pairs(grid.devices) do g = g + 1 end for _ in pairs(arc.devices) do a = a + 1 end print('VT_DEV ' .. g .. ' ' .. a)\n", "VT_DEV", 8)
            if ok and "VT_DEV 2 1" in tail:
                found = True; break
            time.sleep(1)
        result("qg-devices", found, "norns lists two grids and the arc: " + tail.strip()[-30:])
        if mode in ("sleep", "launcher", "restart"):
            ok, tail = run("norns.script.load('/home/we/dust/code/gridprobe/gridprobe.lua') print('VT_LOAD sent')\n", "VT_LOAD", 20)
            ready = False
            for _ in range(30):
                ok, tail = run("print('VT_READY ' .. tostring(GP and GP.ready) .. ' ' .. tostring(GP and GP.frames))\n", "VT_READY", 8)
                if ok and "VT_READY true" in tail:
                    ready = True; break
                time.sleep(1)
            result("qg-script", ready, "the script draws on both grids and the arc: " + tail.strip()[-30:])
        else:
            # no script: a metro that nothing clears keeps drawing, as a mod does (sidvagn on the second grid). stall: the first grid only (the busy one must not block the drawing)
            targets = "{grid.connect(1)}" if mode == "stall" else "{grid.connect(1), grid.connect(2)}"
            arc_draw = "" if mode == "stall" else "ARC = arc.connect() ARC:all(15) ARC:refresh() "
            # "fast" draws every 2 ms: a redraw is then certain to come between the all-off and the end of the process, if nothing stops it (the plain mod draws 30 times a second)
            every = "0.002" if (mode.endswith("fast") or "-old" in os.environ.get("VERDANDI_QUIT_MODE", "")) else "1 / 30"
            line = ("norns.script.clear() local gs = %s MODFRAMES = 0 MODM = metro.init(function() for _, g in ipairs(gs) do g:all(15) g:refresh() end %sMODFRAMES = MODFRAMES + 1 end, %s, -1) MODM:start() "
                    "print('VT_MOD started')\n") % (targets, arc_draw, every)
            ok, tail = run(line, "VT_MOD", 20)
            result("qg-mod", ok, "a metro draws with no script loaded: " + tail.strip()[-30:])
        time.sleep(4)
        if mode == "stall":
            ok, tail = run("print('VT_STALL ' .. tostring(_norns.fake_grid_stall(2, true)))\n", "VT_STALL", 20)
            result("qg-stall", ok and "VT_STALL true" in tail, "the second grid stopped reading and its port is busy: " + tail.strip()[-20:])
            time.sleep(2)
        with open(OUT + ".request", "w") as f:
            f.write("%f\n" % time.time())
        try:  # (norns ends while it answers: the connection may break)
            if mode in ("sleep", "sleepmod", "sleepmodfast", "stall"):
                run("norns.shutdown() print('VT_END sleep')\n", "VT_END", 10)
            elif mode == "event":
                run("print('VT_END ' .. tostring(_norns.test_quit()))\n", "VT_END", 10)
            elif mode == "restart":
                run("_norns.restart() print('VT_END restart')\n", "VT_END", 10)
        except Exception:
            pass
        result("qg-request", True, "the end was asked for the way '%s' says (the launcher's own stop: nothing is sent)" % mode)
    except Exception as e:
        result("qg-error", False, "%s" % e)
    sys.exit(0)

# VERDANDI_PROBE=asio (M19): what the program and the AUDIO page say about ASIO, with the CI's stub ASIO driver registered (windows/ci/asio_stub.c) or not. VERDANDI_ASIO_MODE says which case it is: ok, busy, nostart, none. results 'PROBE asio-... ok|FAIL'
if os.environ.get("VERDANDI_PROBE") == "asio":
    amode = os.environ.get("VERDANDI_ASIO_MODE", "ok")
    def run(line, want, seconds=30):
        return repl(5555, line, want, seconds)
    try:
        up = False
        for _ in range(100):
            try:
                ok, _t = run("print('VT_UP ' .. tostring(norns.state.name))\n", "VT_UP", 8)
                if ok: up = True; break
            except Exception:
                pass
            time.sleep(2)
        result("asio-up", up, "norns answers (%s)" % amode)
        time.sleep(8)
        line = ("local i = _norns.audio_info() local d = _norns.audio_devices():gsub('\\n', ' ~ '):gsub('\\t', ' ') "
                "print('VT_INFO ' .. tostring(i.mode) .. '|' .. tostring(i.host_api) .. '|' .. tostring(i.device) .. '|' .. tostring(i.asio_flavour) .. '|' .. tostring(i.asio_registered) .. '|' .. tostring(i.asio_usable) .. '|' .. tostring(i.card_frames) .. '|' .. tostring(i.asio_note)) "
                "print('VT_DEVS ' .. d) print('VT_APIS ' .. tostring(i.host_apis))\n")
        ok, tail = run(line, "VT_APIS", 30)
        info = ""
        devs = ""
        for l in tail.splitlines():
            if l.startswith("VT_INFO "): info = l[8:]
            if l.startswith("VT_DEVS "): devs = l[8:]
        f = info.split("|")
        f += [""] * (8 - len(f))
        mode_, api, device, flavour, registered, usable, card_frames, note = f[0], f[1], f[2], f[3], f[4], f[5], f[6], "|".join(f[7:])
        result("asio-info", ok and bool(info), "mode=%s host_api=%s device=%s flavour=%s registered=%s usable=%s card_frames=%s note=%s" % (mode_, api, device, flavour, registered, usable, card_frames, note[:160]))
        # the page, as the owner sees it
        page = ("local p = _menu.m['AUDIO'] p.init() local st = p.status_text() p.pos = 1 p.redraw() local h = table.concat(p.help_lines(), ' ') "
                "p.cfg.driver = 'asio' p.cfg.output = 'asio:Verdandi Test ASIO' local bt = p.value_text('BUFFER') p.deinit() "
                "print('VT_PAGE status=[' .. tostring(st) .. '] help=[' .. h .. '] buffer=[' .. tostring(bt) .. ']')\n")
        ok, tail = run(page, "VT_PAGE", 30)
        result("asio-page", ok, tail.strip()[-300:])
        flav = flavour == "true"
        if amode == "ok":
            result("asio-listed", "ASIO" in f[1] or "ASIO" in (tail + info), "device opened through ASIO: host_api=%s" % api)
            result("asio-running", mode_ == "device" and api.startswith("ASIO") and usable == "1" and card_frames.isdigit() and int(card_frames) > 0, "the stub driver runs the engine: mode=%s host_api=%s card callbacks of %s frames" % (mode_, api, card_frames))
            result("asio-devices", "asio:Verdandi Test ASIO" in devs and "64,2048,256,-1" in devs and " 4 4 ASIO" in devs, "the device list has the driver with 4 in, 4 out and its buffer sizes: " + devs[-200:])
            result("asio-buffer-text", ("auto  256  5.3 ms" in tail) or ("auto  256  5.8 ms" in tail), "the BUFFER row shows the driver's preferred size in frames and ms (5.3 ms at 48000 Hz, 5.8 at 44100: the stub takes both)")
        elif amode == "busy":
            result("asio-busy-said", flav and usable == "0" and registered == "1" and "refused to start" in note, "a driver that refuses to start is named with its own message: " + note[:200])
            result("asio-busy-page", "ASIO" in tail and "will not start" in tail, "the AUDIO page says the driver will not start")
        elif amode == "none":
            result("asio-none-said", flav and registered == "0" and "no ASIO driver is installed" in note, "no driver registered: " + note[:200])
            result("asio-none-page", "ASIO" in tail and "no driver installed" in tail, "the AUDIO page says no driver is installed")
        elif amode == "normal":
            result("asio-normal", (not flav) and "normal build" in note and "ASIO" not in tail.split("help=[")[-1], "the normal build says it has no ASIO and the AUDIO page does not mention it: flavour=%s note=%s" % (flavour, note[:120]))
        elif amode == "nostart":
            result("asio-nostart", flav and registered == "1", "the driver is there and starts for the probe; opening it failed at the start: mode=%s host_api=%s" % (mode_, api))
        # M20: the stream is reopened while norns runs (the AUDIO page's apply runs on the Lua thread: the thread that the owner's PC failed on), and the engine's rate against the card's
        def rate_info(tries=3):
            # M30: the program's own log lines (the clock line every 10 s) share the stream and can cut the answer line in two: nothing is found then, and asking again is harmless (it only reads). on 0.10.18 (72380cf) this cut "VT_APPLY" in the ASIO reopen check and the ASIO zip was not published
            for _ in range(tries):
                r_ = rate_info_once()
                if r_["mode"] != "?":
                    return r_
            return r_
        def rate_info_once():
            ok_, t_ = run("local i = _norns.audio_info() print('VT_RATE ' .. tostring(i.mode) .. '|' .. tostring(i.host_api) .. '|' .. tostring(i.rate) .. '|' .. tostring(i.device_rate) .. '|' .. tostring(i.card_rate) .. '|' .. tostring(i.rate_warn) .. '|' .. (tostring(i.config):gsub('\\n', ',')))\n", "VT_RATE", 30)
            for l_ in t_.splitlines():
                if "VT_RATE " in l_:  # (the program's own log lines are written to the same stream: a line can start in the middle of another)
                    g = l_[l_.index("VT_RATE ") + 8:].split("|") + [""] * 7
                    return {"mode": g[0], "api": g[1], "rate": float(g[2] or 0), "dev": float(g[3] or 0), "card": float(g[4] or 0), "warn": g[5], "cfg": "|".join(g[6:])}
            return {"mode": "?", "api": "?", "rate": 0, "dev": 0, "card": 0, "warn": "?", "cfg": ""}
        def apply_conf(out_first=1, buffer=0, output="asio:Verdandi Test ASIO", tries=3):
            # M30: when the answer line was cut in two by a log line of the program (see rate_info), the same apply is asked again: it ends in the same state, so nothing is judged from a lost answer
            for _ in range(tries):
                rc_, msg_ = apply_conf_once(out_first, buffer, output)
                if rc_ != "?":
                    return rc_, msg_
            return rc_, msg_
        def apply_conf_once(out_first=1, buffer=0, output="asio:Verdandi Test ASIO"):
            conf = "output=%s\\ninput=\\nrate=48000\\nblock=128\\nbuffer=%d\\nexclusive=0\\nout_first=%d\\nin_l=1\\nin_r=2\\n" % (output, buffer, out_first)
            ok_, t_ = run("local rc, msg = _norns.audio_apply(\"%s\") print('VT_APPLY ' .. tostring(rc) .. '|' .. tostring(msg))\n" % conf, "VT_APPLY", 60)
            for l_ in t_.splitlines():
                if "VT_APPLY " in l_:  # (the program's own log lines share the stream: this one can start in the middle of another)
                    rc_, _, msg_ = l_[l_.index("VT_APPLY ") + 9:].partition("|")
                    return rc_, msg_
            return "?", t_[-200:]
        def near(a, b, pct=2.0):
            return b > 0 and abs(a - b) <= b * pct / 100.0
        if amode == "ok":
            time.sleep(6)
            ri = rate_info()
            result("asio-rate48-engine", ri["rate"] == 48000 and ri["dev"] == 48000, "the stub card runs at 48000 Hz and so does the engine: engine %s, card (driver) %s" % (ri["rate"], ri["dev"]))
            result("asio-rate48-measured", near(ri["card"], 48000) and ri["warn"] == "0", "the rate the card really delivers, measured: %.0f Hz (warning flag %s)" % (ri["card"], ri["warn"]))
        elif amode == "rate44":
            time.sleep(6)
            ri = rate_info()
            result("asio-rate44-engine", ri["mode"] == "device" and ri["rate"] == 44100 and ri["dev"] == 44100, "the card runs at 44100 Hz (another program's setting): the engine follows it: engine %s, card (driver) %s, mode %s" % (ri["rate"], ri["dev"], ri["mode"]))
            result("asio-rate44-measured", near(ri["card"], 44100) and ri["warn"] == "0", "the rate the card really delivers, measured: %.0f Hz (warning flag %s)" % (ri["card"], ri["warn"]))
        elif amode == "reopen":
            ri = rate_info()
            result("asio-reopen-start", ri["mode"] == "device" and ri["api"].startswith("ASIO"), "it started on the ASIO driver: %s %s" % (ri["mode"], ri["api"]))
            rc_, msg_ = apply_conf(3, 128)
            ri = rate_info()
            result("asio-reopen-pair-buffer", rc_ == "0" and ri["mode"] == "device" and ri["api"].startswith("ASIO") and "out_first=3" in ri["cfg"] and "buffer=128" in ri["cfg"], "outputs 3+4 and buffer 128 while it runs: rc=%s msg=[%s] %s %s %s" % (rc_, msg_, ri["mode"], ri["api"], ri["cfg"]))
            rc_, msg_ = apply_conf(1, 0)
            ri = rate_info()
            result("asio-reopen-back", rc_ == "0" and ri["mode"] == "device" and "out_first=1" in ri["cfg"], "and back to outputs 1+2, auto buffer: rc=%s msg=[%s] %s" % (rc_, msg_, ri["cfg"]))
            rc_, msg_ = apply_conf(1, 0, output="")
            ri = rate_info()
            result("asio-reopen-refused-goes-back", ri["mode"] == "device" and ri["api"].startswith("ASIO"), "a change that cannot be made (no Windows sound card on the runner) closes the driver and opens it again as it was: rc=%s msg=[%s] %s %s" % (rc_, msg_[:120], ri["mode"], ri["api"]))
            rc_, msg_ = apply_conf(3, 256)
            ri = rate_info()
            result("asio-reopen-again", rc_ == "0" and ri["mode"] == "device" and "out_first=3" in ri["cfg"] and "buffer=256" in ri["cfg"], "and once more, outputs 3+4, buffer 256: rc=%s msg=[%s] %s" % (rc_, msg_, ri["cfg"]))
        elif amode == "fromnull":
            ri = rate_info()
            result("asio-fromnull-start", ri["mode"] in ("fallback", "null"), "there is no sound card on the runner: it started without sound (%s)" % ri["mode"])
            rc_, msg_ = apply_conf(1, 0)
            ri = rate_info()
            result("asio-fromnull-apply", rc_ == "0" and ri["mode"] == "device" and ri["api"].startswith("ASIO"), "then the ASIO driver is chosen while it runs: rc=%s msg=[%s] %s %s" % (rc_, msg_, ri["mode"], ri["api"]))
        elif amode == "hold":
            ri = rate_info()
            result("asio-hold-start", ri["mode"] in ("fallback", "null") and ri["rate"] == 48000, "it runs at 48000 Hz without a card (%s %s)" % (ri["mode"], ri["rate"]))
            rc_, msg_ = apply_conf(1, 0)
            ri = rate_info()
            result("asio-hold-refused", rc_ != "0" and ri["mode"] != "device" and "44100 Hz" in msg_ and "48000 Hz" in msg_ and "does not change" in msg_, "the card is at 44100 Hz (another program has it), the engine at 48000: not opened, the reason in plain words: rc=%s msg=[%s]" % (rc_, msg_[:300]))
        elif amode == "vanish":
            # M31: the driver vanishes while the program runs (the stub stops calling back and refuses init: the cable is pulled), then comes back
            def note_info():
                ok_, t_ = run("local a = _norns.audio_info() print('VT_NOTE ' .. tostring(a.mode) .. '|' .. tostring(a.note) .. '|' .. tostring(_menu.audio_note))\n", "VT_NOTE", 20)
                for l_ in t_.splitlines():
                    if "VT_NOTE " in l_:
                        return parse_vt_note(l_)
                return "?", "", ""
            ctl = os.environ.get("VERDANDI_STUB_CTL", "")
            ri = rate_info()
            result("asio-vanish-start", ri["mode"] == "device" and ri["api"].startswith("ASIO") and bool(ctl), "it runs on the stub ASIO driver: %s %s (control file %s)" % (ri["mode"], ri["api"], ctl))
            with open(ctl, "w") as f_:
                f_.write("vanish")
            time.sleep(18)  # (2 s without a callback, the reopen that fails, the 3 s poll of the notes)
            mode_n, note_n, win_n = note_info()
            result("asio-vanish-alive", mode_n in ("fallback", "null"), "the program is alive and says it has no sound: mode=%s" % mode_n)
            result("asio-vanish-reason", "not there" in note_n or "stopped answering" in note_n or "no sound" in note_n, "the AUDIO page has the reason: %s" % note_n[:200])
            result("asio-vanish-window", win_n.startswith("NO SOUND"), "the note on the norns window says NO SOUND: %s" % win_n[:200])
            os.remove(ctl)
            time.sleep(14)  # (the retry every 3 s opens the driver again, then the note poll)
            ri = rate_info()
            mode_b, note_b, win_b = note_info()
            result("asio-vanish-back", ri["mode"] == "device" and ri["api"].startswith("ASIO"), "the driver is back and the sound with it: %s %s" % (ri["mode"], ri["api"]))
            result("asio-vanish-note-gone", win_b in ("", "nil"), "and the note on the window is gone: [%s]" % win_b[:120])
        elif amode == "lie":
            time.sleep(12)
            ri = rate_info()
            result("asio-lie-detected", ri["mode"] == "device" and ri["rate"] == 48000 and near(ri["card"], 44100, 3.0) and ri["warn"] == "1", "the driver says 48000 Hz but delivers 44100: engine %s, measured %.0f Hz, warning flag %s" % (ri["rate"], ri["card"], ri["warn"]))
    except Exception as e:
        result("asio-error", False, "%s" % e)
    sys.exit(0)

# 1. maiden is up
up = False
for _ in range(150):
    try:
        st, body = get("/api/v1")
        up = st == 200 and b"maiden" in body
        if up: break
    except Exception:
        pass
    time.sleep(1)
result("maiden-api", up, "GET /api/v1 on 127.0.0.1:%d" % PORT)
if up:
    try:
        st, body = get("/maiden/")
        result("maiden-web", st == 200 and b"<html" in body.lower(), "the web app is served (%d bytes)" % len(body))
    except Exception as e:
        result("maiden-web", False, str(e))

    # 2. install a zip: a folder name with an accent and a space, a file with an accent
    tmp = tempfile.mkdtemp()
    zname = "Café test script-main.zip"
    zpath = os.path.join(tmp, zname)
    with zipfile.ZipFile(zpath, "w") as z:
        z.writestr("Café test script-main/café_test.lua", 'print("hello from an accented script")\n')
        z.writestr("Café test script-main/lib/helper.lua", "return {}\n")
    class H(http.server.SimpleHTTPRequestHandler):
        def __init__(self, *a, **k): super().__init__(*a, directory=tmp, **k)
        def log_message(self, *a): pass
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), H)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    import urllib.parse
    url = "http://127.0.0.1:%d/%s" % (srv.server_address[1], urllib.parse.quote(zname))
    body = ""
    try:
        req = urllib.request.Request("http://127.0.0.1:%d/api/v1/project/install?url=%s" % (PORT, urllib.parse.quote(url, safe="")), method="POST")
        with urllib.request.urlopen(req, timeout=60) as r:
            status = r.status
    except urllib.error.HTTPError as e:
        status = e.code
        body = e.read().decode("utf-8", "replace")[:300]
    except Exception as e:
        status = str(e)
    found = None
    code = os.path.join(HOME, "dust", "code")
    for root, dirs, files in os.walk(code):
        for f in files:
            if f == "café_test.lua":
                found = os.path.join(root, f)
    result("maiden-install", status in (200, 201) and found is not None, "install answered %s %s; the accented script is %s" % (status, body.replace("\n", " "), found or "NOT in dust/code"))
    srv.shutdown()

# 3. the norns console
try:
    ok, tail = repl(5555, "print('REPL_'..(20+22))\n", "REPL_42", 60)
    result("repl-norns", ok, "matron's console on ws://127.0.0.1:5555 ran a line of Lua" if ok else "no answer: " + repr(tail))
except Exception as e:
    result("repl-norns", False, "%s" % e)

# 4. a page from another site is refused
try:
    s, rest = ws_connect(5555, "http://evil.example")
    ws_send(s, "print('REPL_EVIL')\n")
    text = ws_frames(s, rest, 3)
    s.close()
    result("repl-origin", "REPL_EVIL" not in text, "a page from another site gets no console" )
except Exception as e:
    result("repl-origin", True, "refused: %s" % e)

# 5. the sclang console
try:
    ok, tail = repl(5556, "(20+22).postln;\x1b", "42", 150) # maiden's web app ends every sclang command with ESC
    result("repl-sclang", ok, "sclang's console on ws://127.0.0.1:5556 evaluated a line" if ok else "no answer: " + repr(tail))
except Exception as e:
    result("repl-sclang", False, "%s" % e)
# 6. real SynthDefs with UGens of the plug-in packs (mi-UGens, sc3-plugins): they compile only when sclang knows the classes ("Class 'MiPlaits' not found" otherwise), and the server of crone answers
try:
    line = ('("VT_UGENS " ++ [ SynthDef(\\vt_miplaits, { Out.ar(0, MiPlaits.ar(60)) }), SynthDef(\\vt_mibraids, { Out.ar(0, MiBraids.ar(60)) }), '
            'SynthDef(\\vt_decimator, { Out.ar(0, Decimator.ar(SinOsc.ar(220), 8000, 8)) }) ].collect { |d| d.asBytes.size > 100 }.every { |x| x }).postln;\x1b')
    ok, tail = repl(5556, line, "VT_UGENS true", 60)
    result("repl-ugens", ok, "SynthDefs with MiPlaits.ar, MiBraids.ar (mi-UGens) and Decimator.ar (sc3-plugins) were built by sclang" if ok else "not built: " + repr(tail))
except Exception as e:
    result("repl-ugens", False, "%s" % e)
try:
    line = ('Routine({ var s = Crone.server; SynthDef(\\vt_decimator2, { Out.ar(0, Decimator.ar(SinOsc.ar(220, 0, 0.0), 8000, 8)) }).add; s.sync; '
            '("VT_SERVER " ++ s.serverRunning).postln; }).play(AppClock);\x1b')
    ok, tail = repl(5556, line, "VT_SERVER true", 60)
    result("repl-server", ok, "the server of crone took a SynthDef with Decimator.ar and answered (s.sync)" if ok else "the server did not answer: " + repr(tail))
except Exception as e:
    result("repl-server", False, "%s" % e)
# 7. the plug-ins (.scx) of the packs are loaded by the REAL server: a SynthDef with MiPlaits, MiBraids (mi-UGens), Decimator, MoogLadder and SawDPW (sc3-plugins) is sent, one synth of each is started and the server must
# announce every one (/n_go). before 0.8.2 the server looked for plug-ins only in its own folder: "exception in GraphDef_Recv: UGen 'MiPlaits' not installed" while s.sync still answered. NOT s.sync: five nodes
try:
    line = ('Routine({ var s = Crone.server, n = 0, fails = 0, r1, r2, defs; '
            'defs = [[\\vt_pl1, { MiPlaits.ar(60) }], [\\vt_pl2, { MiBraids.ar(60) }], [\\vt_pl3, { Decimator.ar(SinOsc.ar(220), 8000, 8) }], [\\vt_pl4, { MoogLadder.ar(SinOsc.ar(220), 800, 0.3) }], [\\vt_pl5, { SawDPW.ar(220) }]]; '
            'r1 = OSCFunc({ |m| n = n + 1 }, \'/n_go\', s.addr); r2 = OSCFunc({ |m| fails = fails + 1 }, \'/fail\', s.addr); '
            'defs.do { |d| SynthDef(d[0], { Out.ar(0, d[1].value.asArray.sum * 0.0) }).send(s) }; s.sync; '
            'defs.do { |d, i| s.sendMsg("/s_new", d[0], 3000 + i, 0, 1) }; 1.5.wait; defs.do { |d, i| s.sendMsg("/n_free", 3000 + i) }; r1.free; r2.free; '
            '("VT_PLUGINS " ++ n ++ " fails " ++ fails).postln; }).play(AppClock);\x1b')
    ok, tail = repl(5556, line, "VT_PLUGINS 5 fails 0", 90)
    result("repl-plugins", ok, "the real server started a synth of each of MiPlaits, MiBraids, Decimator, MoogLadder, SawDPW (5 nodes, no failure)" if ok else "the server did not load the plug-ins: " + repr(tail))
except Exception as e:
    result("repl-plugins", False, "%s" % e)
# 7b. M9: the three UGens the script twins needs (PortedPlugins pack), started on the REAL server with the argument shapes of twins' engine: every /n_go announced, no /fail, and the output is not NaN or inf
try:
    line = ('Routine({ var s = Crone.server, n = 0, fails = 0, r1, r2, b, got; '
            'r1 = OSCFunc({ |m| n = n + 1 }, \'/n_go\', s.addr); r2 = OSCFunc({ |m| fails = fails + 1 }, \'/fail\', s.addr); '
            'SynthDef(\\vt_ported, { var orig = SinOsc.ar(220, 0, 0.3), wet, loss, degrade; wet = AnalogChew.ar(orig, 0.5, 0.5, 0.5); loss = AnalogLoss.ar(wet, 0.5, 1, 0.5, 0.5); '
            'degrade = AnalogDegrade.ar(loss, 0.2, 0.5, 0.5, 0.5); Out.ar(0, degrade * 0.0) }).send(s); s.sync; '
            's.sendMsg("/s_new", \\vt_ported, 3100, 0, 1); 1.5.wait; s.sendMsg("/n_free", 3100); r1.free; r2.free; '
            '("VT_PORTED " ++ n ++ " fails " ++ fails).postln; }).play(AppClock);\x1b')
    ok, tail = repl(5556, line, "VT_PORTED 1 fails 0", 90)
    result("repl-ported", ok, "the real server started a synth with AnalogChew, AnalogLoss and AnalogDegrade (the ones twins needs): announced, no failure" if ok else "the server did not run the PortedPlugins UGens: " + repr(tail))
except Exception as e:
    result("repl-ported", False, "%s" % e)
# 7c. M9: twins' own library check, as the installer runs it, through norns's shell (find -printf is rewritten for the bundled busybox): the class files and the markers are found
try:
    line = ("local p = io.popen(\"find /usr/local/share/SuperCollider/Extensions /home/we/.local/share/SuperCollider/Extensions /home/we/dust/code -name .git -prune -o \\\\( -name 'AnalogChew.sc' -o -name 'AnalogChew.so' -o -name 'AnalogChew_scsynth.so' \\\\) -not -path '*ignore*' -type f -printf '%p!' 2>/dev/null\") "
            "local t = p and p:read('a') or '' if p then p:close() end print('VT_TWINSFIND ' .. (t:find('AnalogChew.sc!', 1, true) and 'sc' or 'nosc') .. ' ' .. (t:find('AnalogChew_scsynth.so!', 1, true) and 'so' or 'noso'))\n")
    ok, tail = repl(5555, line, "VT_TWINSFIND sc so", 60)
    result("repl-twinsfind", ok, "twins' find (with -printf) finds AnalogChew.sc and AnalogChew_scsynth.so" if ok else "twins' find does not find both halves: " + repr(tail))
except Exception as e:
    result("repl-twinsfind", False, "%s" % e)
# 7d. M11: every page of the menu in the REAL norns.exe: init, redraw, E1-E3 both ways, K1-K3 down and up, redraw, deinit, each call under pcall; any error is a failure. K3 is left out on the pages whose K3 does something that
# ends or changes the program (RESTART, RESET, UPDATE, SLEEP: restart / clear / update / sleep; SELECT: loads a script; CLEANUP, MODS, EXTRA, PICKER: change files); their other keys and encoders are called
try:
    line = ("local errs, n = {}, 0 local skip3 = {RESTART=1, RESET=1, UPDATE=1, SLEEP=1, SELECT=1, CLEANUP=1, FILES=1, MODS=1, EXTRA=1, PICKER=1} local names = {} "
            "for name in pairs(_menu.m) do names[#names + 1] = name end table.sort(names) "
            "for _, name in ipairs(names) do local p = _menu.m[name] if type(p) == 'table' then n = n + 1 "
            "local function try(what, f, ...) local ok, e = pcall(f, ...) if not ok then errs[#errs + 1] = name .. ' ' .. what .. ': ' .. tostring(e):sub(1, 110) end end "
            "if p.init then try('init', p.init) end if p.redraw then try('redraw', p.redraw) end "
            "if p.enc then for e = 1, 3 do for _, d in ipairs({1, -1, 5}) do try('enc' .. e, p.enc, e, d) end end end "
            "if p.key then for k = 1, 3 do if not (k == 3 and skip3[name]) then try('key' .. k, p.key, k, 1) try('key' .. k .. 'up', p.key, k, 0) end end end "
            "if p.redraw then try('redraw2', p.redraw) end if p.deinit then try('deinit', p.deinit) end end end "
            "print('VT_PAGES ' .. n .. ' pages ' .. #errs .. ' errors') for _, e in ipairs(errs) do print('VT_PAGE_ERR ' .. e) end print('VT_PAGES_' .. 'DONE')\n")
    ok, tail = repl(5555, line, "VT_PAGES_DONE", 120)
    import re
    m2 = re.search(r"VT_PAGES (\d+) pages (\d+) errors", tail or "")
    result("repl-menu-pages", bool(m2) and int(m2.group(2)) == 0 and int(m2.group(1)) >= 10, ("%s pages, no error in init, redraw, enc, key, deinit" % m2.group(1)) if m2 and int(m2.group(2)) == 0 else "page errors: " + repr(tail[-700:]))
except Exception as e:
    result("repl-menu-pages", False, "%s" % e)
# 7e. M12: the AUDIO page with a very long device name, drawn by the real program and saved as a picture (audio_page_long.png in the data folder of the running script; the CI copies it to its output)
try:
    line = ("local LONG = 'Digital Audio Interface (Professional Multichannel Studio Sound Card Extended Edition) 7-8' local real = _norns.audio_devices "
            "_norns.audio_devices = function() return (real() or '') .. 'wasapi:' .. LONG .. '\\t' .. LONG .. '\\t0\\t8\\tWASAPI\\t21\\t0\\t0\\n' end "
            "local p = _menu.m['AUDIO'] p.init() p.cfg.output = 'wasapi:' .. LONG p.pos = 2 p.redraw() screen.export_screenshot('audio_page_long') "
            "p.pos = 1 p.redraw() screen.export_screenshot('audio_page_short') p.deinit() _norns.audio_devices = real print('VT_SHOT ' .. 'done')\n")
    ok, tail = repl(5555, line, "VT_SHOT done", 60)
    result("repl-audio-shot", ok, "the AUDIO page with a long device name was drawn and saved (audio_page_long.png, audio_page_short.png)" if ok else "not drawn: " + repr(tail))
except Exception as e:
    result("repl-audio-shot", False, "%s" % e)
# 8. the check that the emplaitress mod makes before it downloads and unpacks a Linux copy of mi-UGens (lib/mod.lua, system_post_startup): `find /home/we/.local/share/SuperCollider/Extensions/ -name MiPlaits.sc`
# through norns's own shell. true = the mod finds the classes and does NOT copy anything (no second copy, no duplicate classes at the next start)
try:
    line = ("local a, b, c = os.execute('test -n \"$(find /home/we/.local/share/SuperCollider/Extensions/ -name MiPlaits.sc)\"') print('VT_MODCHECK ' .. tostring(a) .. ' ' .. tostring(b) .. ' ' .. tostring(c)) "
            "local p = io.popen('find /home/we/.local/share/SuperCollider/Extensions/ -name MiPlaits.sc 2>&1') print('VT_MODFIND ' .. tostring(p and p:read('a')))\n")
    ok, tail = repl(5555, line, "VT_MODCHECK true", 60)
    result("repl-modcheck", ok, "the mod's own check finds MiPlaits.sc in the per-user extensions folder (it will not download or copy anything)" if ok else "the mod's check says no: " + repr(tail))
except Exception as e:
    result("repl-modcheck", False, "%s" % e)
result("done", True, "")
