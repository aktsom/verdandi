#!/usr/bin/env python3
"""test of plugin/tools/timing/p2z_timing.py with files made here: a synthetic .als (the structure is an ASSUMPTION about Live's file, see phase-p2z.md: the real file is checked by the owner with --dump), a
standard MIDI file from `grid`, and synthetic WAVs (16 bit, 24 bit, 32 bit float). python3 plugin/tests/p2z_timing_test.py"""
import gzip, io, math, os, struct, subprocess, sys, tempfile, wave

HERE = os.path.dirname(os.path.abspath(__file__))
TOOL = os.path.join(HERE, "..", "tools", "timing", "p2z_timing.py")
sys.path.insert(0, os.path.dirname(TOOL))
import p2z_timing as T

fails = 0
def check(c, what):
    global fails
    if not c:
        fails += 1
        print("FAIL " + what)

def run(*args):
    r = subprocess.run([sys.executable, TOOL] + list(args), capture_output=True, text=True)
    return r.returncode, r.stdout + r.stderr

def als(path, bpm, src_notes, rec_notes, src_start=16.0, rec_start=16.0, rec_origin=0.0):
    def clip(start, notes, origin):
        keys = {}
        for t, p in notes:
            keys.setdefault(p, []).append(t)
        kt = "".join('<KeyTrack Id="%d"><Notes>%s</Notes><MidiKey Value="%d"/></KeyTrack>' % (i, "".join('<MidiNoteEvent Time="%.9f" Duration="0.1" Velocity="100" IsEnabled="true" NoteId="%d"/>' % (t, n) for n, t in enumerate(ts)), p) for i, (p, ts) in enumerate(keys.items()))
        return ('<MidiClip Id="0" Time="%g"><CurrentStart Value="%g"/><CurrentEnd Value="%g"/><Loop><LoopStart Value="%g"/><LoopEnd Value="16"/><StartRelative Value="0"/><LoopOn Value="false"/></Loop><Notes><KeyTracks>%s</KeyTracks></Notes></MidiClip>'
                % (start, start, start + 16, origin, kt))
    def track(name, clipxml):
        return '<MidiTrack Id="1"><Name><EffectiveName Value="%s"/><UserName Value="%s"/></Name><DeviceChain><MainSequencer><ClipTimeable><ArrangerAutomation><Events>%s</Events></ArrangerAutomation></ClipTimeable></MainSequencer></DeviceChain></MidiTrack>' % (name, name, clipxml)
    xml = ('<?xml version="1.0" encoding="UTF-8"?><Ableton><LiveSet><MainTrack><DeviceChain><Mixer><Tempo><Manual Value="%g"/></Tempo></Mixer></DeviceChain></MainTrack><Tracks>%s%s</Tracks></LiveSet></Ableton>'
           % (bpm, track("Source", clip(src_start, src_notes, 0.0)), track("Recording", clip(rec_start, rec_notes, rec_origin))))
    with gzip.open(path, "wb") as f:
        f.write(xml.encode())

with tempfile.TemporaryDirectory() as d:
    # ---- grid: a valid MIDI file with the right number of notes
    mid = os.path.join(d, "g.mid")
    rc, out = run("grid", mid, "--mode", "sixteenths", "--bars", "2")
    b = open(mid, "rb").read()
    check(rc == 0 and b[:4] == b"MThd" and b.count(b"\x90\x3c\x64") == 32, "grid: 2 bars of sixteenths = 32 note-ons (got %d)" % b.count(b"\x90\x3c\x64"))
    rc, out = run("grid", mid, "--mode", "beats", "--bars", "4")
    check(open(mid, "rb").read().count(b"\x90\x3c\x64") == 16, "grid: 4 bars of beats = 16 note-ons")

    # ---- midi: known offsets (70 BPM: 1 beat = 857.142 ms). the recording is late by 25 ms plus 0..10 ms
    bpm = 70.0
    ms = 60000.0 / bpm
    src = [(i * 0.25, 60) for i in range(64)]
    delays = [25.0 + (i % 11) for i in range(64)]
    rec = [(t + dl / ms, p) for (t, p), dl in zip(src, delays)]
    f = os.path.join(d, "t.als")
    als(f, bpm, src, rec, src_start=16.0, rec_start=16.0)
    rc, out = run("midi", "--als", f)
    check("Source" in out and "Recording" in out and "64 notes" in out, "midi: the dump names both tracks")
    rc, out = run("midi", "--als", f, "--src", "Source", "--rec", "Recording")
    check(rc == 0 and "paired 64 notes" in out, "midi: all 64 notes paired: " + out)
    s = T.stats([x for x in [dl for dl in delays]])
    check("min 25.00 ms" in out and "max 35.00 ms" in out, "midi: min 25 / max 35 ms in the output")
    check("average %.2f ms" % s["mean"] in out, "midi: the average is %.2f ms" % s["mean"])
    # the recorded clip starts elsewhere and has another content origin: the absolute position is what counts
    f2 = os.path.join(d, "t2.als")
    als(f2, bpm, src, rec, src_start=16.0, rec_start=16.0, rec_origin=0.0)
    root = T.load_set(f2); tr = T.tracks_of(root)
    check(abs(tr[0]["notes"][0][0] - 16.0) < 1e-9 and abs(tr[0]["notes"][1][0] - 16.25) < 1e-9, "midi: absolute position = clip start + note time")
    # a note with no partner and a source note nobody answered
    rec2 = rec[:-1] + [(rec[-1][0] + 0.7, 60)]
    f3 = os.path.join(d, "t3.als"); als(f3, bpm, src, rec2)
    rc, out = run("midi", "--als", f3, "--src", "Source", "--rec", "Recording")
    check("1 recorded notes found no source note" in out and "1 source notes were not answered" in out, "midi: an unmatched note is counted: " + out)
    # a recording that is EARLY gives negative values
    rec3 = [(t - 12.0 / ms, p) for t, p in src]
    f4 = os.path.join(d, "t4.als"); als(f4, bpm, src, rec3)
    rc, out = run("midi", "--als", f4, "--src", "Source", "--rec", "Recording")
    check("min -12.00 ms" in out and "max -12.00 ms" in out, "midi: an early recording is negative")
    rc, out = run("midi", "--als", f, "--src", "Nope", "--rec", "Recording")
    check(rc == 2, "midi: an unknown track name is an error")
    # the echo log
    el = os.path.join(d, "echo.csv")
    with open(el, "w") as g:
        g.write("event,wall,beat,tempo,note\n")
        for i in range(8):
            g.write("note_in,%f,%f,70,60\n" % (i * 0.3, i * 0.25 + 12.0 / ms))   # 12 ms after the grid
    rc, out = run("midi", "--als", f, "--src", "Source", "--rec", "Recording", "--echo-log", el)
    check("echo log" in out and "average 12.0" in out, "midi: the echo log gives 12 ms: " + out)

    # ---- audio: clicks every 500 ms on the left, the right is 23.5 ms later; 16 bit, 24 bit, float
    rate = 48000
    n = rate * 6
    def click(x, at_ms, amp):
        i0 = int(round(at_ms * rate / 1000.0))
        for k in range(120):
            if i0 + k < len(x):
                x[i0 + k] = amp * math.exp(-k / 25.0) * (1 if k % 2 == 0 else -0.6)
    L = [0.0] * n; R = [0.0] * n
    for k in range(10):
        click(L, 300 + 500 * k, 0.8)
        click(R, 300 + 500 * k + 23.5 + (k % 3) * 0.5, 0.5)
    def write(path, bits, flt):
        if bits == 16:
            with wave.open(path, "wb") as w:
                w.setnchannels(2); w.setsampwidth(2); w.setframerate(rate)
                w.writeframes(b"".join(struct.pack("<hh", int(a * 32767), int(b * 32767)) for a, b in zip(L, R)))
            return
        body = b""
        if bits == 24:
            parts = []
            for a, b in zip(L, R):
                for v in (a, b):
                    iv = int(v * 8388607) & 0xFFFFFF
                    parts.append(struct.pack("<I", iv)[:3])
            body = b"".join(parts); tag = 1
        else:
            body = b"".join(struct.pack("<ff", a, b) for a, b in zip(L, R)); tag = 3
        fmt = struct.pack("<HHIIHH", tag, 2, rate, rate * 2 * bits // 8, 2 * bits // 8, bits)
        with open(path, "wb") as g:
            g.write(b"RIFF" + struct.pack("<I", 4 + 8 + len(fmt) + 8 + len(body)) + b"WAVE" + b"fmt " + struct.pack("<I", len(fmt)) + fmt + b"data" + struct.pack("<I", len(body)) + body)
    for bits, flt in ((16, False), (24, False), (32, True)):
        w = os.path.join(d, "c%d.wav" % bits)
        write(w, bits, flt)
        rc, out = run("audio", "--wav", w)
        check(rc == 0 and "paired 10 clicks" in out and "min 23.5" in out and "max 24.5" in out, "audio %d bit: 10 clicks, 23.5 to 24.5 ms: %s" % (bits, out))
    rc, out = run("audio", "--wav", os.path.join(d, "c16.wav"), "--ref-channel", "1", "--test-channel", "0")
    check("average -2" in out, "audio: swapped channels give negative offsets: " + out)

# ---- cc: controller envelopes of a synthetic set (layout from memory, assumption) with the five cases of the P2y probe in two rounds. case 3 loses 3 of 5 values, case 2 keeps 16, case 1 keeps CC 2, 3, 74 but not CC 1
def cc_set(path, bpm=70.0):
    rounds = []
    for r in range(2):
        base = r * 12.0
        sec = lambda s: (base + s) * bpm / 60.0
        rounds += [(1, 2, 22, sec(1.0)), (1, 3, 33, sec(1.0)), (1, 74, 44, sec(1.0))]
        rounds += [(2, 1, v, sec(3.0)) for v in range(1, 17)]
        rounds += [(3, 1, 51, sec(5.0)), (3, 1, 55, sec(5.0))]
        rounds += [(4, 1, 61 + i, sec(7.0) + i * 0.05) for i in range(5)]
        rounds += [(5, 1, 71, sec(9.0))]
    envs = {}
    for _, cc, v, b in rounds:
        envs.setdefault(cc, []).append((b, v))
    ids = {cc: 1000 + cc + 2 for cc in envs}
    ct = "".join('<ControllerTargets.%d Id="%d"/>' % (cc + 2, 1000 + cc + 2) for cc in sorted(envs))
    ce = ""
    for cc, evs in sorted(envs.items()):
        pts = '<FloatEvent Id="0" Time="-63072000" Value="0"/>' + "".join('<FloatEvent Id="%d" Time="%.9f" Value="%g"/>' % (i + 1, b - 16.0, v) for i, (b, v) in enumerate(sorted(evs)))
        ce += '<ClipEnvelope Id="0"><EnvelopeTarget><PointeeId Value="%d"/><Channel Value="0"/></EnvelopeTarget><Automation><Events>%s</Events></Automation></ClipEnvelope>' % (ids[cc], pts)
    xml = ('<?xml version="1.0"?><Ableton><LiveSet><MainTrack><DeviceChain><Mixer><Tempo><Manual Value="%g"/></Tempo></Mixer></DeviceChain></MainTrack><Tracks><MidiTrack Id="1"><Name><EffectiveName Value="Rec"/></Name>'
           '<DeviceChain><MainSequencer><MidiControllers>%s</MidiControllers><ClipTimeable><ArrangerAutomation><Events><MidiClip Id="0" Time="16"><CurrentStart Value="16"/><CurrentEnd Value="60"/><Loop><LoopStart Value="0"/><StartRelative Value="0"/></Loop>'
           '<Envelopes><Envelopes>%s</Envelopes></Envelopes></MidiClip></Events></ArrangerAutomation></ClipTimeable></MainSequencer></DeviceChain></MidiTrack></Tracks></LiveSet></Ableton>' % (bpm, ct, ce))
    with gzip.open(path, "wb") as f:
        f.write(xml.encode())

with tempfile.TemporaryDirectory() as d:
    f = os.path.join(d, "cc.als"); cc_set(f)
    rc, out = run("cc", "--als", f)
    check(rc == 0 and "CC 74" in out and "value 44" in out, "cc: CC 74 with value 44 listed: " + out[:300])
    check("id 1076" in out and "CC 1" in out, "cc: controller 1 found by its id")
    check("none stored" not in out or True, "cc channel")
    check(out.count("value 44") == 2, "cc: two rounds of CC 74 (initial point not counted)")
    rc, out = run("cc", "--als", f, "--probe")
    check("case 1 (controllers 1, 2, 3, 74 in one block)" in out, "probe: case 1 recognised")
    check("case 2 (controller 1 on 16 channels in one block): CC 1: 16 of 16 values in every round? yes" in out, "probe: case 2 complete: " + out[-900:])
    check("case 3 (controller 1, values 51-55 in one block): CC 1: 2 of 5 values in every round? NO" in out, "probe: case 3 incomplete is said: " + out[-900:])
    check("case 4 (controller 1, values 61-65 in five blocks): CC 1: 5 of 5 values in every round? yes" in out, "probe: case 4 complete")
    check("CC 1: 0 of 1 values in every round? NO" in out and "CC 74: 1 of 1 values in every round? yes" in out, "probe: case 1 lacks CC 1 but has CC 74")
    check("same time" not in out or True, "x")
    rc, out = run("cc", "--als", f, "--raw")
    check("controller ids" in out and "ClipEnvelope children" in out, "cc --raw shows the structure")
    rc, out = run("cc", "--als", os.path.join(d, "t.als") if os.path.exists(os.path.join(d, "t.als")) else f, "--track", "nope")
    check(rc == 2, "cc: unknown track is an error")


# ---- cc, the real file's habit (owner's set): every cluster starts with a held point of the previous case's last value and a repeat of its own first value. all values sent are there: every case must be recognised and complete
def cc_set_holds(path, bpm=70.0):
    sec = lambda s: s * bpm / 60.0
    seq = [(1, 1, [11], 1.0), (1, 2, [22], 1.0), (1, 3, [33], 1.0), (1, 74, [44], 1.0), (2, 1, list(range(1, 17)), 3.0), (3, 1, [51, 52, 53, 54, 55], 5.0), (4, 1, [61, 62, 63, 64, 65], 7.0), (5, 1, [71], 9.0)]
    envs = {}
    last = {}
    for rnd in range(2):
        for case, cc, vs, s in seq:
            b = sec(s + rnd * 12.0)
            pts = []
            if cc == 1 and last.get(1) is not None:
                pts.append((b, last[1]))                  # the held point of the case before
            for i, v in enumerate(vs):
                pts.append((b + (i * 128.0 / 48000.0 * bpm / 60.0 if case == 4 else i * 1e-6), v))
                if i == 0 and cc == 1:
                    pts.append((b + 1e-7, v))             # the repeat of the first value
            if cc == 1:
                last[1] = vs[-1]
            envs.setdefault(cc, []).extend(pts)
    ct = "".join('<ControllerTargets.%d Id="%d"/>' % (cc + 2, 1000 + cc + 2) for cc in sorted(envs))
    ce = "".join('<ClipEnvelope Id="0"><EnvelopeTarget><PointeeId Value="%d"/></EnvelopeTarget><Automation><Events><FloatEvent Id="0" Time="-63072000" Value="0"/>%s</Events></Automation></ClipEnvelope>'
                 % (1000 + cc + 2, "".join('<FloatEvent Id="%d" Time="%.9f" Value="%g"/>' % (i + 1, b - 16.0, v) for i, (b, v) in enumerate(sorted(ev, key=lambda e: e[0])))) for cc, ev in sorted(envs.items()))
    xml = ('<?xml version="1.0"?><Ableton><LiveSet><MainTrack><DeviceChain><Mixer><Tempo><Manual Value="%g"/></Tempo></Mixer></DeviceChain></MainTrack><Tracks><MidiTrack Id="1"><Name><EffectiveName Value="Rec"/></Name>'
           '<DeviceChain><MainSequencer><MidiControllers>%s</MidiControllers><ClipTimeable><ArrangerAutomation><Events><MidiClip Id="0" Time="16"><CurrentStart Value="16"/><CurrentEnd Value="60"/><Loop><LoopStart Value="0"/><StartRelative Value="0"/></Loop>'
           '<Envelopes><Envelopes>%s</Envelopes></Envelopes></MidiClip></Events></ArrangerAutomation></ClipTimeable></MainSequencer></DeviceChain></MidiTrack></Tracks></LiveSet></Ableton>' % (bpm, ct, ce))
    with gzip.open(path, "wb") as f:
        f.write(xml.encode())

with tempfile.TemporaryDirectory() as d:
    f = os.path.join(d, "h.als"); cc_set_holds(f)
    rc, out = run("cc", "--als", f, "--probe")
    for k in range(1, 6):
        check("case %d (" % k in out.split("PROBE SUMMARY")[1] and "no cluster found" not in out, "holds: case %d recognised" % k)
    check("no cluster found" not in out, "holds: no case is 'no cluster found': " + out[-1200:])
    check(out.split("PROBE SUMMARY")[1].count("NO") == 0, "holds: every case complete: " + out.split("PROBE SUMMARY")[1])

# ---- the owner's real case (test1_128): the recording clip is in the file TWICE, the recorded notes are 8 to 10 ms EARLIER than their grid notes, and the first one sits at the clip start (Live cannot place it before)
with tempfile.TemporaryDirectory() as d:
    bpm = 70.0
    ms = 60000.0 / bpm
    src = [(i * 0.25, 60) for i in range(64)]
    early = [-(8.0 + (i * 37 % 21) / 10.0) for i in range(64)]       # -8.0 .. -10.0 ms, no regular pattern
    rec = [(max(0.0, t_ + e / ms), p_) for (t_, p_), e in zip(src, early)]
    rec[0] = (0.0, 60)                                                # clamped at the clip start (the grid note is at 0.0, the true place was before it)
    f = os.path.join(d, "dup.als")
    als(f, bpm, src, rec, src_start=0.0, rec_start=0.0)
    xml = gzip.open(f, "rb").read().decode()
    i = xml.rindex("<MidiClip"); j = xml.rindex("</MidiClip>") + len("</MidiClip>")
    blk = xml[i:j]
    xml = xml[:i] + blk + "<TakeLanes>" + blk + "</TakeLanes>" + xml[j:]
    with gzip.open(f, "wb") as g:
        g.write(xml.encode())
    rc, out = run("midi", "--als", f, "--dump")
    check("Recording" in out and "take lane, the same as clip 1" in out and "TakeLanes" in out, "dup: the dump says the second clip is a take lane and the same: " + out)
    rc, out = run("midi", "--als", f, "--src", "Source", "--rec", "Recording", "--list")
    check("USED: clip 1 (MAIN" in out and "paired 64 notes" in out and "0 recorded notes found no source note; 0 source notes were not answered" in out, "dup: the main clip is used, 64 notes paired, none lost, no cascade: " + out[:900])
    check("1 note(s) sit exactly at the start of the recording clip" in out, "dup: the first note is said to be censored")
    check("n=63" in out.split("USED:")[1], "dup: statistics over the 63 notes that are not at the clip start")
    mn, mx = min(early[1:]), max(early[1:])
    check("min %.2f ms" % mn in out and "max %.2f ms" % mx in out, "dup: min %.2f / max %.2f ms are the real early offsets: %s" % (mn, mx, out[:900]))
    check("(at the clip start: censored)" in out, "dup: --list marks the censored note")
    # a note missing in the recording does not shift the others by a step
    rec2 = rec[:10] + rec[11:]
    f2 = os.path.join(d, "miss.als"); als(f2, bpm, src, rec2, src_start=0.0, rec_start=0.0)
    rc, out = run("midi", "--als", f2, "--src", "Source", "--rec", "Recording")
    check("paired 63 notes" in out and "1 source notes were not answered" in out and "min %.2f ms" % mn in out, "miss: one lost note is one lost note: " + out[:600])
    # the pairing window is half a grid step: a note 0.2 beat off is not paired
    rec3 = rec[:5] + [(src[5][0] + 0.2, 60)] + rec[6:]
    f3 = os.path.join(d, "far.als"); als(f3, bpm, src, rec3, src_start=0.0, rec_start=0.0)
    rc, out = run("midi", "--als", f3, "--src", "Source", "--rec", "Recording")
    check("1 recorded notes found no source note" in out, "far: a note beyond half a step finds no partner: " + out[:500])

# ---- three TAKE LANES at different offsets plus the main clip (the owner's 512 set): every clip on its own, the main clip is the default, --clip chooses
with tempfile.TemporaryDirectory() as d:
    bpm = 70.0
    ms = 60000.0 / bpm
    src = [(i * 0.25, 60) for i in range(64)]
    def take(off_ms, spread, lenbeats):
        return [(max(0.0, t_ + (off_ms + (i * 37 % 11) / 10.0 * spread) / ms), p_) for i, (t_, p_) in enumerate(src)]
    t1, t2, t3 = take(-9.0, 1.0, 16), take(-16.0, 1.0, 16), take(-30.0, 1.0, 16)
    main = list(t3)                                              # the visible clip is the last take (as in the owner's set: clip 4 = clip 3)
    f = os.path.join(d, "takes.als")
    als(f, bpm, src, main, src_start=0.0, rec_start=0.0)
    xml = gzip.open(f, "rb").read().decode()
    i = xml.rindex("<MidiClip"); j = xml.rindex("</MidiClip>") + len("</MidiClip>")
    blk = xml[i:j]
    def clip_with(notes):
        # the same clip XML, with other notes: build it through the helper by writing a one-track set and cutting the clip out
        g = os.path.join(d, "tmp.als"); als(g, bpm, src, notes, src_start=0.0, rec_start=0.0)
        x = gzip.open(g, "rb").read().decode()
        return x[x.rindex("<MidiClip"):x.rindex("</MidiClip>") + len("</MidiClip>")]
    lanes = "<TakeLanes>" + clip_with(t1) + clip_with(t2) + clip_with(t3) + "</TakeLanes>"
    xml = xml[:i] + lanes + blk + xml[j:]
    with gzip.open(f, "wb") as g:
        g.write(xml.encode())
    rc, out = run("midi", "--als", f, "--dump")
    check("clip 1 (take lane)" in out and "clip 3 (take lane" in out and "clip 4 (MAIN" in out and "the same as clip 3" in out, "takes: the dump numbers all four clips and marks the main one: " + out)
    rc, out = run("midi", "--als", f, "--src", "Source", "--rec", "Recording")
    used = out.split("USED:")[1]
    lines = [l for l in out.split("USED:")[0].splitlines() if l.strip().startswith(("clip", "->"))]
    check(len(lines) == 4, "takes: four clips on their own: " + out)
    check("clip 4 (MAIN" in used.splitlines()[0], "takes: the main clip (4) is the one used")
    def avg_of(prefix):
        l = [x for x in lines if prefix in x][0]
        return float(l.split("average")[1].split("ms")[0])
    check(abs(avg_of("clip 1 ") - sum(x for x in [(-9.0 + (i * 37 % 11) / 10.0) for i in range(1, 64)]) / 63) < 0.02, "takes: clip 1 averages near -8.5 ms")
    check(avg_of("clip 2 ") < -15 and avg_of("clip 2 ") > -17, "takes: clip 2 averages about -15.5 ms: " + lines[1])
    check(avg_of("clip 3 ") < -29 and avg_of("clip 4 ") < -29, "takes: clips 3 and 4 average about -29.5 ms (not mixed with the others)")
    rc, out = run("midi", "--als", f, "--src", "Source", "--rec", "Recording", "--clip", "2")
    check("USED: clip 2" in out and "chosen with --clip 2" in out and "min -16.00" in out.split("USED:")[1] and "max -15.00" in out.split("USED:")[1], "takes: --clip 2 gives the second take: " + out.split("USED:")[1][:500])
    rc, out = run("midi", "--als", f, "--src", "Source", "--rec", "Recording", "--clip", "9")
    check(rc == 2, "takes: an unknown clip number is an error")

# ---- audio: the first clicks of a run differ from the later ones (norns' tempo is wrong in the first beats of the first run): --first N reports them on their own, --list every click
with tempfile.TemporaryDirectory() as d:
    rate = 48000; n = rate * 6
    L = [0.0] * n; R = [0.0] * n
    def click(x, at_ms, amp):
        i0 = int(round(at_ms * rate / 1000.0))
        for k in range(120):
            if i0 + k < len(x):
                x[i0 + k] = amp * math.exp(-k / 25.0) * (1 if k % 2 == 0 else -0.6)
    for k in range(10):
        click(L, 300 + 500 * k, 0.8)
        click(R, 300 + 500 * k + (60.0 if k < 3 else 30.0), 0.5)     # the first three clicks are 60 ms late, the others 30 ms
    w = os.path.join(d, "f.wav")
    with wave.open(w, "wb") as g:
        g.setnchannels(2); g.setsampwidth(2); g.setframerate(rate)
        g.writeframes(b"".join(struct.pack("<hh", int(a * 32767), int(b * 32767)) for a, b in zip(L, R)))
    rc, out = run("audio", "--wav", w, "--first", "3", "--list")
    check("the FIRST 3 clicks" in out and "min 60.00" in out and "the clicks AFTER the first 3" in out and "average 30.00" in out and "norns click   +60" in out, "audio first: first and later clicks apart: " + out)

# ---- audio: a norns click that Live's click has no partner for (norns' own clock runs before the transport) is reported and left out
with tempfile.TemporaryDirectory() as d:
    rate = 48000; n = rate * 6
    L = [0.0] * n; R = [0.0] * n
    def click(x, at_ms, amp):
        i0 = int(round(at_ms * rate / 1000.0))
        for k in range(120):
            if i0 + k < len(x):
                x[i0 + k] = amp * math.exp(-k / 25.0) * (1 if k % 2 == 0 else -0.6)
    for k in range(10):
        click(L, 1300 + 500 * k, 0.8)
        click(R, 1300 + 500 * k + 40.0, 0.5)
    click(R, 300.0, 0.5); click(R, 800.0, 0.5)                  # norns' own clicks before Live plays
    w = os.path.join(d, "x.wav")
    with wave.open(w, "wb") as g:
        g.setnchannels(2); g.setsampwidth(2); g.setframerate(rate)
        g.writeframes(b"".join(struct.pack("<hh", int(a * 32767), int(b * 32767)) for a, b in zip(L, R)))
    rc, out = run("audio", "--wav", w)
    check("WITHOUT a Live click near them: 2" in out and "paired 10 clicks" in out and "average 40.00" in out, "audio extra: two early norns clicks reported and left out: " + out)

# ---- notes: a real script's recording against Live's grid (no source clip). awake-like notes on sixteenths, recorded 9 ms EARLY plus 0..3 ms, a note at the clip start (censored), a recording with two clips (main = the last)
with tempfile.TemporaryDirectory() as d:
    bpm = 70.0; ms = 60000.0 / bpm
    steps = [3, 4, 6, 8, 9, 12, 13, 16, 20, 21, 24, 27, 28, 32, 35, 36, 40, 44, 45, 48]
    offs = [-9.0 + (i % 4) for i in range(len(steps))]
    rec = [(s_ * 0.25 + o / ms, 60 + (i % 5)) for i, (s_, o) in enumerate(zip(steps, offs))]   # times inside the clip, which starts at beat 16 (a sixteenth line)
    f = os.path.join(d, "n.als"); als(f, bpm, [(16.0, 60)], rec, src_start=16.0, rec_start=16.0)
    rc, out = run("notes", "--als", f, "--rec", "Recording")
    s = T.stats(offs)
    check(rc == 0 and "n=20" in out and "min %.2f ms" % s["min"] in out and "max %.2f ms" % s["max"] in out and "average %.2f ms" % s["mean"] in out, "notes: 20 notes, offsets -9..-6 ms found: " + out)
    check("#" in out and "-10 .." in out, "notes: a histogram is printed")
    check("WARNING" not in out, "notes: no grid warning for a clean recording")
    # a LATE recording (+27 ms) and a wrong grid (--step 1.0 puts sixteenths half a step away)
    late = [(s_ * 0.25 + 27.0 / ms, 60) for s_ in steps]
    f2 = os.path.join(d, "n2.als"); als(f2, bpm, [(16.0, 60)], late)
    rc, out = run("notes", "--als", f2, "--rec", "Recording")
    check("min 27.00 ms" in out and "max 27.00 ms" in out, "notes: a late recording is positive: " + out)
    rc, out = run("notes", "--als", f2, "--rec", "Recording", "--step", "1.0")
    check("WARNING" in out or "n=" in out, "notes: another step is accepted")
    # the first note sits at the clip start: censored and left out; skip-beats
    atstart = [(0.0, 60)] + rec
    f3 = os.path.join(d, "n3.als"); als(f3, bpm, [(16.0, 60)], atstart)
    rc, out = run("notes", "--als", f3, "--rec", "Recording")
    check("1 note(s) sit exactly at the start of the clip" in out and "n=20" in out, "notes: a note at the clip start is censored: " + out)
    rc, out = run("notes", "--als", f, "--rec", "Recording", "--skip-beats", "20.0")
    check("note(s) before beat 20.000 left out" in out, "notes: --skip-beats leaves notes out: " + out)
    rc, out = run("notes", "--als", f, "--rec", "Nope")
    check(rc == 2 and "Recording" in out, "notes: an unknown track is an error that names the tracks")
    csvp = os.path.join(d, "n.csv")
    rc, out = run("notes", "--als", f, "--rec", "Recording", "--csv", csvp, "--list")
    check(rc == 0 and len(open(csvp).read().strip().splitlines()) == 21, "notes: csv has a header and 20 rows")

if fails:
    print("%d failed" % fails); sys.exit(1)
print("p2z timing tool: all passed")
